// Disposable navigation pixels stay outside the canonical scene and rendering caches.
#include "navigation_overview.hpp"
#include "navigation_pixel_validity.hpp"
#include "skia_render_cache_internal.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/navigation_sources.hpp"
#include "canvas/text/text_layout.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace canvas::render::internal {
namespace {
// A single draw or lookup must fit an idle opportunity even before it can
// yield. Larger inputs remain eligible for the regular tile scheduler.
constexpr std::size_t overviewBodyLimit = 32;
constexpr std::size_t overviewMaskLimit = 64;
constexpr std::size_t overviewKnotLimit = 512;
constexpr std::size_t overviewSegmentLimit = 256;
constexpr std::size_t overviewPixelLimit = 4U * 1024 * 1024;
constexpr std::size_t mobileOverviewPixelLimit = 512U * 1024;
constexpr std::size_t mobileDetailPixelLimit = 2U * 1024 * 1024;
constexpr std::size_t overviewPatchLimit = 512U * 1024;
constexpr std::size_t overviewMemoryLimit = 48U * 1024 * 1024;

// The compact overview is rasterized on the input thread. A larger memory tier
// can afford a larger image but does not buy more time before the next move.
// Estimate repeated raster work from projected ink bounds and erase passes.
// Four full planes at the ordinary 512 Ki pixel resolution are the target.
std::size_t inkPixelLimit(const FramePlan& plan, std::size_t limit) {
    const auto& view = plan.frame.worldViewport;
    const double area = double(view.right - view.left) * (view.bottom - view.top);
    if (!(area > 0)) return limit;
    double work = 0;
    for (const auto& entry : plan.referenceDrawList.entries) {
        if (!entry.contributesPixels || !isInkReference(entry)) continue;
        const auto& b = entry.record.worldBounds;
        const auto width = std::min(b.right, view.right) - std::max(b.left, view.left);
        const auto height = std::min(b.bottom, view.bottom) - std::max(b.top, view.top);
        if (width > 0 && height > 0)
            work += double(width) * height * (1. + entry.record.eraseMasks.size());
    }
    if (!(work > 0)) return limit;
    // Use discrete sizes so a small insertion can reuse the prior pixel grid.
    while (limit > 128U * 1024 && work * limit > area * (4 * mobileOverviewPixelLimit))
        limit = std::max<std::size_t>(128U * 1024, limit / 2);
    return limit;
}

struct OverviewRect {
    int left, top, right, bottom;
    int width() const { return right - left; }
    int height() const { return bottom - top; }
    bool operator==(const OverviewRect&) const = default;
};
std::optional<OverviewRect> overviewRect(double x0, double y0, double x1, double y1, int pad) {
    // Bound both the integral narrowing and precision of the Skia device matrix.
    constexpr double limit = 1 << 20;
    if (!(x0 >= -limit && y0 >= -limit && x1 <= limit && y1 <= limit && x0 <= x1 && y0 <= y1)) return {};
    return OverviewRect{int(std::floor(x0))-pad, int(std::floor(y0))-pad,
                        int(std::ceil(x1))+pad, int(std::ceil(y1))+pad};
}
struct OverviewSurface {
    resources::ResourceLease pixels;
    sk_sp<SkSurface> surface;
    std::size_t bytes = 0;
};

bool overviewDirectEntry(const ReferenceTraversalEntry& entry, SkiaTextResources* text) {
    if (!entry.record.eraseMasks.empty() || entry.record.properties.entries.size() > 32) return false;
    if (const auto* shape = std::get_if<ShapeReferenceCommand>(&entry.command)) {
        if (shape->showExpandButton) return false;
        const auto& content = shape->content.get();
        for (const auto& property : entry.record.properties.entries) {
            const auto* fill = std::get_if<semantic::FillStyleValue>(&property.value);
            const auto* pattern = fill ? std::get_if<semantic::PatternFillV1>(fill) : nullptr;
            if (pattern && !(std::hypot(content.width,content.height) <= 512*pattern->gap)) return false;
        }
        const auto& layout = shape->labelLayout;
        if (!layout) return !shape->content.get().label.has_value();
        if (!text || layout->runs.size() > 64 || layout->paragraphs.size() > 128 ||
            layout->lines.size() > 128 || layout->decorations.size() > 256) return false;
        std::size_t glyphCount = 0;
        for (const auto& run : layout->runs) {
            if (run.glyphs.size() > 1024-glyphCount) return false;
            glyphCount += run.glyphs.size();
        }
        return true;
    }
    if (std::holds_alternative<ConnectorReferenceCommand>(entry.command)) {
        const auto* route = std::get_if<scene::ConnectorGeometry>(&entry.record.derivedGeometry);
        return route && route->route.size() <= 512 && route->sketchObstacles.size() <= 128;
    }
    if (const auto* path = std::get_if<VectorPathReferenceCommand>(&entry.command))
        return path->content.get().geometry.commands.size() <= overviewSegmentLimit;
    return false;
}
}

// The rasterizer already shares identical bodies and cuts within a job.
// Keep those CPU patches (and their original leases) indexed by paint order
// for a later insert. No stroke payload or full-size per-object layer is kept.
struct NavigationOverview::Replay {
    struct Patch {
        OverviewRect rect;
        resources::ResourceLease pixels;
        sk_sp<SkImage> image;
    };
    struct Entry {
        std::shared_ptr<const Patch> body;
        std::array<std::shared_ptr<const Patch>, 16> cuts;
        std::shared_ptr<const Patch> masked;
    };
    std::vector<Entry> entries;
    std::size_t bytes = 0;
};

struct NavigationOverview::Job {
    struct Body {
        std::size_t source;
        std::shared_ptr<const Replay::Patch> patch;
    };
    using MaskSegment = std::array<float,9>; // radius and four world-space points
    struct Mask {
        std::vector<MaskSegment> segments;
        std::shared_ptr<const Replay::Patch> patch;
    };
    std::shared_ptr<Replay> replay;
    OverviewRect damage{};
    bool copiedBackdrop = false;
    std::shared_ptr<resources::ResourceBudgetManager> budget;
    std::size_t entryLimit = 0, byteLimit = 0, navigationLimit = 0, sharedLimit = 0, cached = 0;
    std::size_t entry = 0, mask = 0, segment = 0, cut = 0;
    OverviewSurface plane, object;
    sk_sp<SkSurface> erasableInk;
    OverviewRect objectRect{};
    std::vector<Body> bodies;
    std::vector<Mask> masks;
    double sx = 0, sy = 0, tx = 0, ty = 0;
    bool higherResolution = false;
    bool adaptiveRaster = false;
    bool canResume = false;

    std::optional<std::uint64_t> reserve(std::size_t bytes) const {
        if (bytes > entryLimit || bytes > byteLimit || cached+object.bytes > byteLimit-bytes) return {};
        // Required scene data also counts toward global usage. Apply the
        // optional navigation limit to navigation images, and admit their
        // bytes against the same shared ceiling used by retained frames.
        if (bytes>navigationLimit || budget->used(resources::ResourceClass::kNavigation)>navigationLimit-bytes ||
            bytes>sharedLimit || budget->used()>sharedLimit-bytes) return {};
        return budget->reserve(resources::ResourceClass::kNavigation,bytes,true);
    }

    OverviewSurface allocate(const SkImageInfo& info, std::size_t extra, bool final = false) {
        // A8 masks can cover four times as many pixels within the same
        // scratch bytes as a color patch. Keep broad erase sweeps in the job.
        const auto patchLimit = higherResolution && info.colorType()==kAlpha_8_SkColorType
            ? mobileDetailPixelLimit : overviewPatchLimit;
        if (info.width()<=0 || info.height()<=0 || info.width()>4096 || info.height()>4096 ||
            std::size_t(info.width())*info.height() > (final ? overviewPixelLimit : patchLimit)) return {};
        const auto pixels = info.computeMinByteSize();
        // The finished image is a CPU raster also uploaded to the device.
        const auto bytes = (final ? 2*pixels : pixels) + extra + 256;
        auto token = reserve(bytes);
        if (!token) return {};
        OverviewSurface result{resources::ResourceLease(budget,*token),SkSurfaces::Raster(info),bytes};
        return result;
    }

    bool inkChanges(const FramePlan& prior, const FramePlan& plan, std::size_t& first, SkIRect& dirty) const {
        const auto& before = prior.referenceDrawList;
        const auto& after = plan.referenceDrawList;
        if (prior.frame.metrics != plan.frame.metrics || prior.frame.worldViewport != plan.frame.worldViewport ||
            before.worldToView != after.worldToView || before.viewportClip != after.viewportClip ||
            prior.background != plan.background || prior.transparentBackground || plan.transparentBackground ||
            prior.isolateEraseMasks != plan.isolateEraseMasks || before.entries.size() > after.entries.size()) return false;
        // Every old source must be unchanged and in the same relative order.
        // In particular, adding a stroke may have rerouted a connector.
        const std::span<const ReferenceTraversalEntry> entries = after.entries;
        const std::span<const ReferenceTraversalEntry> original = before.entries;
        std::size_t i = 0;
        first = entries.size();
        dirty = SkIRect::MakeEmpty();
        for (std::size_t j = 0; j < entries.size(); ++j) {
            const auto& next = entries[j];
            if (i < original.size() && original[i].record.objectId == next.record.objectId) {
                const auto change = maskPixelDifference(original.subspan(i, 1), entries.subspan(j, 1));
                if (!change.compatible || change.damage) return false;
                ++i;
                continue;
            }
            if (!std::holds_alternative<CompactStrokeReferenceCommand>(next.command) ||
                next.presentationEraseActive || !next.presentationEraseMasks.empty()) return false;
            const auto& b = next.record.worldBounds;
            const auto rect = overviewRect(b.left*sx+tx, b.top*sy+ty, b.right*sx+tx, b.bottom*sy+ty, 2);
            if (!rect) return false;
            dirty.join(SkIRect::MakeLTRB(rect->left, rect->top, rect->right, rect->bottom));
            first = std::min(first, j);
        }
        return i == original.size();
    }

    bool insertInk(const FramePlan& prior, const FramePlan& plan) {
        const auto& entries = plan.referenceDrawList.entries;
        std::size_t first = entries.size();
        SkIRect dirty = SkIRect::MakeEmpty();
        if (!canResume || entries.size() != prior.referenceDrawList.entries.size() + 1 ||
            entries.size() > kNavigationOverviewEntryLimit || entries.size() > replay->entries.capacity() ||
            !inkChanges(prior, plan, first, dirty)) return false;
        // A split raster can only accept an insertion in its writable ink suffix.
        if (erasableInk && (entries[first].record.placement.parent_id ||
            !entries[first].record.properties.entries.empty() ||
            std::any_of(entries.begin() + first, entries.end(), [](const auto& e) {
                return e.contributesPixels && !isInkReference(e);
            }))) return false;
        canResume = false;
        if (first <= entry && object.surface) {
            // A half-applied sweep is not a reusable body with complete cuts.
            replay->entries[entry] = {};
            object = {};
        }
        if (first < entry) {
            // The new stroke belongs behind painted ink. Replay the completed
            // patches in order, keeping the expensive body and mask rasters.
            drawReferenceBackgroundToSkCanvas(*plane.surface->getCanvas(), plan);
            if (erasableInk) erasableInk->getCanvas()->clear(SK_ColorTRANSPARENT);
            entry = 0;
        }
        replay->entries.insert(replay->entries.begin() + first, Replay::Entry{});
        for (auto& body : bodies) if (body.source >= first) ++body.source;
        return true;
    }

    bool reuseInk(const FramePlan& plan, const Previous& old) {
        const auto& original = old.plan.referenceDrawList.entries;
        const auto& entries = plan.referenceDrawList.entries;
        std::size_t first = entries.size();
        SkIRect dirty = SkIRect::MakeEmpty();
        if (old.image.dimensions() != plane.surface->imageInfo().dimensions() ||
            bool(old.layers) != bool(erasableInk) || !inkChanges(old.plan, plan, first, dirty)) return false;
        if (replay && old.layers.replay) {
            const auto& source = *old.layers.replay;
            if (source.entries.size() != original.size() || source.bytes > byteLimit - cached) return false;
            std::size_t i = 0;
            for (std::size_t j = 0; j < entries.size() && i < original.size(); ++j)
                if (original[i].record.objectId == entries[j].record.objectId)
                    replay->entries[j] = source.entries[i++];
            cached += source.bytes;
            replay->bytes = source.bytes;
        }
        auto* canvas = plane.surface->getCanvas();
        if (erasableInk) {
            canvas->drawImage(old.layers.backdrop, 0, 0);
            erasableInk->getCanvas()->drawImage(old.layers.ink, 0, 0);
            copiedBackdrop = true;
        } else {
            canvas->drawImage(&old.image, 0, 0);
        }
        if (first == original.size()) {
            entry = first;
            return true;
        }
        // Imported order keys can place a new stroke under old ink. Restore
        // only its footprint, then replay that rectangle in painter order.
        if (!dirty.intersect(plane.surface->imageInfo().bounds())) {
            entry = entries.size();
            return true;
        }
        damage = {dirty.left(), dirty.top(), dirty.right(), dirty.bottom()};
        auto* destination = erasableInk ? erasableInk->getCanvas() : canvas;
        SkAutoCanvasRestore restore(destination, true);
        destination->clipIRect(dirty);
        if (erasableInk) destination->clear(SK_ColorTRANSPARENT);
        else drawReferenceBackgroundToSkCanvas(*destination, plan);
        return true;
    }

    bool start(const FramePlan& plan, const RenderCacheOptions& options,
               const std::shared_ptr<resources::ResourceBudgetManager>& owner, bool reducedResolution,
               bool useBaselineResolution, const Previous* previous, bool adaptiveInk) {
        const auto& frame=plan.frame;
        const auto& a=plan.referenceDrawList.worldToView;
        if (!owner || !options.enabled || plan.transparentBackground ||
            plan.background.mode!=foundation::BackgroundMode::kPlain || plan.background.color[3]!=1 ||
            plan.referenceDrawList.entries.size()>kNavigationOverviewEntryLimit ||
            !(a.a>0 && a.a==a.d && a.b==0 && a.c==0) ||
            !(frame.metrics.logicalWidth>0 && frame.metrics.logicalHeight>0) ||
            !frame.metrics.physicalWidth || !frame.metrics.physicalHeight ||
            plan.referenceDrawList.viewportClip!=foundation::WorldRect{0,0,frame.metrics.logicalWidth,frame.metrics.logicalHeight}) return false;
        budget=owner;
        entryLimit=options.maxEntryBytes;
        // Preserve the existing mobile resolution through the high (256 MiB)
        // cache tier. Larger budgets can retain more pixels while each paint
        // step keeps the same scratch limit.
        const auto mobilePixels=reducedResolution && !useBaselineResolution
            ? std::clamp(options.maxBytes/512, mobileOverviewPixelLimit, mobileDetailPixelLimit)
            : mobileOverviewPixelLimit;
        // The composed image, backdrop and ink layer each charge a CPU raster
        // and an upload. Allow the extra pixels without consuming patch space.
        const auto detailBytes=(mobilePixels-mobileOverviewPixelLimit)*24;
        byteLimit=std::min(options.maxBytes,overviewMemoryLimit+detailBytes);
        navigationLimit=options.maxBytes;
        // Desktop prewarm leaves room for two full-size exact buffers. Metal
        // already keeps exact work in the shared pool and can reclaim the
        // overview when that work needs space. Keep one coverage tile free.
        const auto physicalPixels=std::uint64_t(frame.metrics.physicalWidth)*frame.metrics.physicalHeight;
        if (!reducedResolution && physicalPixels>=options.sharedMaxBytes/8) return false;
        const auto exactBytes=reducedResolution ? 256U*256U*4U : std::size_t(physicalPixels)*8;
        if (exactBytes>=options.sharedMaxBytes) return false;
        sharedLimit=options.sharedMaxBytes-exactBytes;
        const bool keepRasters = reducedResolution && std::none_of(plan.referenceDrawList.entries.begin(),
            plan.referenceDrawList.entries.end(), [](const auto& e) {
                return e.presentationEraseActive || !e.presentationEraseMasks.empty();
            });
        adaptiveRaster = adaptiveInk && keepRasters;
        // Charge one insertion slot up front. Never grow an admitted replay
        // or resume a clipped replay of a previously published image.
        canResume = adaptiveRaster && !previous && plan.referenceDrawList.entries.size() < kNavigationOverviewEntryLimit;
        const auto slots = plan.referenceDrawList.entries.size() + (canResume ? 1U : 0U);
        const auto replayBytes = keepRasters ? sizeof(Replay) + slots*sizeof(Replay::Entry) : 0;
        const auto metadata=sizeof(Job)+replayBytes+overviewBodyLimit*sizeof(Body)+overviewMaskLimit*sizeof(Mask)+
            overviewSegmentLimit*sizeof(MaskSegment);
        auto bytes=std::min({entryLimit, byteLimit, sharedLimit});
        if (reducedResolution) {
            const auto used=budget->used(), navigation=budget->used(resources::ResourceClass::kNavigation);
            if (used>=sharedLimit || navigation>=navigationLimit) return false;
            const auto remaining=std::min(sharedLimit-used,navigationLimit-navigation);
            bytes=std::min(bytes,remaining/2);
        }
        if (bytes<=metadata+256) return false;
        const auto desiredPixels = adaptiveRaster ? inkPixelLimit(plan, mobilePixels) : mobilePixels;
        const auto pixelLimit=std::min(reducedResolution ? desiredPixels : overviewPixelLimit,
                                       (bytes-metadata-256)/8);
        if (!pixelLimit) return false;
        auto scale=std::min({1., std::sqrt(double(pixelLimit)/double(physicalPixels)),
            4096./frame.metrics.physicalWidth, 4096./frame.metrics.physicalHeight});
        if (reducedResolution)
            scale=std::min({scale,frame.metrics.logicalWidth/(a.a*frame.metrics.physicalWidth),
                frame.metrics.logicalHeight/(a.d*frame.metrics.physicalHeight)});
        auto width=std::max(1, int(frame.metrics.physicalWidth*scale));
        auto height=std::max(1, int(frame.metrics.physicalHeight*scale));
        // The exact frame may release memory between the two jobs. Keep the
        // old pixel grid during an insert instead of enlarging it mid-gesture.
        if (previous && previous->plan.frame.worldViewport == frame.worldViewport &&
            previous->image.width() <= width && previous->image.height() <= height) {
            width = previous->image.width();
            height = previous->image.height();
        }
        higherResolution=reducedResolution && std::size_t(width)*height>mobileOverviewPixelLimit;
        const double dx=width/double(frame.metrics.logicalWidth);
        const double dy=height/double(frame.metrics.logicalHeight);
        sx=a.a*dx; sy=a.d*dy; tx=a.tx*dx; ty=a.ty*dy;
        if (!(sx>0 && sx<=1 && sy>0 && sy<=1 && std::isfinite(tx) && std::isfinite(ty))) return false;
        plane=allocate(SkImageInfo::MakeN32Premul(width,height),metadata,true);
        if (!plane.surface) return false;
        cached=plane.bytes;
        damage = {0, 0, width, height};
        if (keepRasters) {
            replay = std::make_shared<Replay>();
            replay->entries.reserve(slots);
            replay->entries.resize(plan.referenceDrawList.entries.size());
        }
        if (reducedResolution && (!previous || previous->layers || !keepRasters)) {
            // A single sweep can clip the whole writable ink suffix. The
            // complete paint order must prove that every contributing ink
            // source belongs to that suffix, including inherited locks.
            bool sawInk = false, separable = true;
            for (const auto& candidate : plan.referenceDrawList.entries) {
                if (!candidate.contributesPixels) continue;
                if (isInkReference(candidate)) {
                    sawInk = true;
                    separable &= std::holds_alternative<CompactStrokeReferenceCommand>(candidate.command) &&
                        candidate.record.properties.entries.empty() && !candidate.record.placement.parent_id &&
                        !candidate.presentationEraseActive && candidate.presentationEraseMasks.empty();
                } else if (sawInk) {
                    separable = false;
                    break;
                }
            }
            if (sawInk && separable) {
                // One raster and upload per layer. Taking the backdrop
                // snapshot before the final blend also pins its CPU pixels.
                const auto extra = plane.surface->imageInfo().computeMinByteSize()*4;
                if (auto token=reserve(extra)) {
                    resources::ResourceLease lease(budget,*token);
                    erasableInk=SkSurfaces::Raster(plane.surface->imageInfo());
                    if (erasableInk) {
                        erasableInk->getCanvas()->clear(SK_ColorTRANSPARENT);
                        layerLease=std::move(lease);
                        cached+=extra;
                    }
                }
                // Keep live erase available when the board supports a split
                // ink layer. Retry with fewer pixels if that layer won't fit.
                if (!erasableInk && higherResolution) return false;
            }
        }
        bodies.reserve(overviewBodyLimit); masks.reserve(overviewMaskLimit);
        if (!previous || !reuseInk(plan, *previous))
            drawReferenceBackgroundToSkCanvas(*plane.surface->getCanvas(),plan);
        return true;
    }

    std::shared_ptr<const Replay::Patch> body(const FramePlan& plan, const CompactStrokeReferenceCommand& compact,
                     SkiaRenderCache* cache) {
        const auto& e=plan.referenceDrawList.entries[entry];
        const auto& t=e.record.transform;
        const auto& b=e.record.worldBounds;
        const auto& content=compact.content.get();
        const auto& stroke=content.stroke;
        const auto& config=stroke.config;
        const bool contour = config.algorithmVersion == 4 && config.materialVersion == 2 &&
            (config.family == foundation::InkFamily::kRound || config.family == foundation::InkFamily::kMarker);
        const bool textured = (config.algorithmVersion == 6 && config.family == foundation::InkFamily::kChalk) ||
            (config.algorithmVersion == 5 && config.family == foundation::InkFamily::kCrayon);
        if ((!contour && !textured) || stroke.knots.empty() || stroke.knots.size()>2048 ||
            !e.record.properties.entries.empty() || t.a!=1 || t.d!=1 || t.b!=0 || t.c!=0 ||
            !semantic::validCompactStroke(stroke)) return nullptr;
        const auto rect=overviewRect((b.left-t.tx)*sx,(b.top-t.ty)*sy,
                                     (b.right-t.tx)*sx,(b.bottom-t.ty)*sy,3);
        if (!rect) return nullptr;
        // The pressure/material painter shades its support on the CPU.
        // Limit a synchronous textured draw to one coverage tile's area.
        if (textured && std::size_t(rect->width()) * rect->height() > 256U * 256U) return nullptr;
        for (const auto& item:bodies) {
            if (item.patch->rect != *rect) continue;
            const auto& source = std::get<CompactStrokeReferenceCommand>(plan.referenceDrawList.entries[item.source].command);
            if (&source.content.get()==&content || source.content.get()==content) return item.patch;
        }
        // A translated copy can use the raster above even if it was offscreen
        // in the exact frame. Only a new body needs prepared geometry.
        const auto ready=cache ? cache->readyBody(e,PreparedConsumer::kDirect) : nullptr;
        if (stroke.knots.size()>overviewKnotLimit &&
            (!ready || !ready->isContour() || ready->primitiveCount()>8192)) return nullptr;
        // This is a bounded lookup for duplicates. New, distinct bodies
        // are still admitted against the same raster byte limits.
        if (bodies.size() == overviewBodyLimit) bodies.erase(bodies.begin());
        // The existing ink renderer may use an additional coverage surface.
        auto raster=allocate(SkImageInfo::MakeN32Premul(rect->width(),rect->height()),
                             std::size_t(rect->width())*rect->height()*4);
        if (!raster.surface) return nullptr;
        auto* canvas=raster.surface->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        canvas->translate(static_cast<SkScalar>(-rect->left), static_cast<SkScalar>(-rect->top));
        canvas->scale(float(sx),float(sy));
        drawInkBodyToSkCanvas(*canvas,e,nullptr,nullptr,nullptr,nullptr,false,nullptr,false,ready.get());
        auto image=raster.surface->makeImageSnapshot();
        if (!image) return nullptr;
        cached+=raster.bytes;
        if (replay) replay->bytes += raster.bytes;
        auto patch = std::make_shared<Replay::Patch>(*rect, std::move(raster.pixels), std::move(image));
        bodies.push_back({entry, patch});
        return patch;
    }

    bool addMask(std::span<const semantic::EraseCubicSegment> part, const semantic::Transform2D& t) {
        std::vector<MaskSegment> segments;
        segments.reserve(part.size());
        double x0=INFINITY,y0=INFINITY,x1=-INFINITY,y1=-INFINITY;
        for (const auto& s:part) {
            if (!(s.p0.radius>0 && s.p1.radius>0 && std::isfinite(s.p0.radius) && std::isfinite(s.p1.radius))) return false;
            MaskSegment values{};
            values[0]=float(std::max(s.p0.radius,s.p1.radius));
            if (!(values[0]>0 && values[0]<=std::numeric_limits<float>::max()/2)) return false;
            std::size_t index=1;
            for (const auto& point:{s.p0.position,s.control1,s.control2,s.p1.position}) {
                // Canonical paths narrow local coordinates to SkScalar before
                // applying the pose. Reject coordinates that would lose a
                // material fraction of a device pixel through cancellation.
                if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
                    std::abs(double(float(point.x))-point.x)*sx>.01 ||
                    std::abs(double(float(point.y))-point.y)*sy>.01) return false;
                const float x=float(point.x+t.tx), y=float(point.y+t.ty);
                if (!std::isfinite(x) || !std::isfinite(y) ||
                    std::abs(double(x)-(point.x+t.tx))*sx>.01 ||
                    std::abs(double(y)-(point.y+t.ty))*sy>.01) return false;
                values[index++]=x; values[index++]=y;
                x0=std::min(x0,double(x)-values[0]); y0=std::min(y0,double(y)-values[0]);
                x1=std::max(x1,double(x)+values[0]); y1=std::max(y1,double(y)+values[0]);
            }
            segments.push_back(values);
        }
        auto it=std::find_if(masks.begin(),masks.end(),[&](const auto& m){return m.segments==segments;});
        if (it==masks.end()) {
            auto rect=overviewRect(x0*sx+tx,y0*sy+ty,x1*sx+tx,y1*sy+ty,2);
            if (!rect || masks.size()>=overviewMaskLimit) return false;
            rect->left=std::max(0,rect->left); rect->top=std::max(0,rect->top);
            rect->right=std::min(plane.surface->width(),rect->right);
            rect->bottom=std::min(plane.surface->height(),rect->bottom);
            if (rect->width()<=0 || rect->height()<=0) return true;
            auto raster=allocate(SkImageInfo::MakeA8(rect->width(),rect->height()),segments.capacity()*sizeof(MaskSegment));
            if (!raster.surface) return false;
            auto* canvas=raster.surface->getCanvas();
            canvas->clear(SK_ColorTRANSPARENT); canvas->translate(float(tx-rect->left),float(ty-rect->top)); canvas->scale(float(sx),float(sy));
            // SrcOver alpha is the complement of sequential Clear coverage.
            // Apply it to the individual stroke before compositing in z-order.
            SkPaint fill;fill.setColor(SK_ColorWHITE);fill.setAntiAlias(true);fill.setStyle(SkPaint::kStroke_Style);
            fill.setStrokeCap(SkPaint::kRound_Cap);fill.setStrokeJoin(SkPaint::kRound_Join);
            for (const auto& s:segments) {
                SkPathBuilder path;path.moveTo(s[1],s[2]);path.cubicTo(s[3],s[4],s[5],s[6],s[7],s[8]);
                fill.setStrokeWidth(2*s[0]);canvas->drawPath(path.detach(),fill);
            }
            auto image=raster.surface->makeImageSnapshot();
            if (!image) return false;
            cached+=raster.bytes;
            if (replay) replay->bytes += raster.bytes;
            masks.push_back({std::move(segments),
                std::make_shared<Replay::Patch>(*rect, std::move(raster.pixels), std::move(image))});
            it=std::prev(masks.end());
        }
        if (replay) replay->entries[entry].cuts[cut] = it->patch;
        applyMask(*it->patch);
        return true;
    }

    // This scratch surface is private CPU N32 premul until the stroke is
    // sealed. Repeatedly drawing sparse A8 images through the general Skia
    // pipeline is expensive on the input thread. Skip transparent pixels and preserve
    // the rounding of each individual DstOut, including overlapping cuts.
    bool applyRasterMask(const Replay::Patch& patch) {
        const int left = std::max(patch.rect.left, objectRect.left);
        const int right = std::min(patch.rect.right, objectRect.right);
        const int top = std::max(patch.rect.top, objectRect.top);
        const int bottom = std::min(patch.rect.bottom, objectRect.bottom);
        if (left >= right || top >= bottom) return true;
        SkPixmap dst, alpha;
        if (!patch.image->peekPixels(&alpha) || alpha.colorType() != kAlpha_8_SkColorType) return false;
        object.surface->notifyContentWillChange(SkSurface::kRetain_ContentChangeMode);
        if (!object.surface->peekPixels(&dst) || dst.colorType() != kN32_SkColorType ||
            dst.alphaType() != kPremul_SkAlphaType) return false;
        for (int y = top; y < bottom; ++y) {
            auto* pixels = dst.writable_addr32(left - objectRect.left, y - objectRect.top);
            const auto* maskRow = alpha.addr8(left - patch.rect.left, y - patch.rect.top);
            for (int x = 0; x < right - left; ++x) {
                if (!maskRow[x]) continue;
                if (maskRow[x] == 255) {
                    pixels[x] = 0;
                    continue;
                }
                // Two independent 16-bit lanes, rounded division by 255.
                const auto scale = 255U - maskRow[x];
                const auto attenuate = [scale](std::uint32_t channels) {
                    constexpr auto lanes = 0x00ff00ffU;
                    const auto n = (channels & lanes) * scale + 0x00800080U;
                    return ((n + ((n >> 8) & lanes)) >> 8) & lanes;
                };
                pixels[x] = attenuate(pixels[x]) | (attenuate(pixels[x] >> 8) << 8);
            }
        }
        return true;
    }

    void applyMask(const Replay::Patch& patch) {
        if (adaptiveRaster && applyRasterMask(patch)) return;
        SkPaint erase;erase.setColor(SK_ColorWHITE);erase.setBlendMode(SkBlendMode::kDstOut);
        object.surface->getCanvas()->drawImage(patch.image,
            static_cast<SkScalar>(patch.rect.left - objectRect.left),
            static_cast<SkScalar>(patch.rect.top - objectRect.top), SkSamplingOptions{}, &erase);
    }

    bool step(const FramePlan& plan,ImageResourceResolver* images,SkiaTextResources* text,SkiaRenderCache* cache) {
        const auto& e=plan.referenceDrawList.entries[entry];
        if (!e.contributesPixels) {++entry;return true;}
        if (e.presentationOpacity!=1 || (!e.presentationEraseActive && !e.presentationEraseMasks.empty())) return false;
        if (!object.surface) {
            const auto& b=e.record.worldBounds;
            auto clip=overviewRect(b.left*sx+tx,b.top*sy+ty,b.right*sx+tx,b.bottom*sy+ty,2);
            if (!clip) return false;
            clip->left=std::max(damage.left,clip->left); clip->top=std::max(damage.top,clip->top);
            clip->right=std::min(damage.right,clip->right); clip->bottom=std::min(damage.bottom,clip->bottom);
            if (clip->width()<=0||clip->height()<=0) {++entry;return true;}
            const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&e.command);
            if (!compact) {
                if (copiedBackdrop) { ++entry; return true; }
                if (e.presentationEraseActive || !overviewDirectEntry(e,text)) return false;
                // The canonical shape/connector painter may allocate an opacity
                // layer over its clip. Reserve the full bounded device region.
                const auto bytes=std::size_t(clip->width())*clip->height()*4;
                const auto token=reserve(bytes);
                if (!token) return false;
                resources::ResourceLease scratch(budget,*token);
                auto* canvas=plane.surface->getCanvas();
                SkAutoCanvasRestore restore(canvas,true);
                canvas->clipIRect(SkIRect::MakeLTRB(clip->left,clip->top,clip->right,clip->bottom));
                canvas->scale(float(plane.surface->width())/plan.frame.metrics.physicalWidth,
                              float(plane.surface->height())/plan.frame.metrics.physicalHeight);
                drawValidatedReferenceRangeToSkCanvas(*canvas,plan,entry,entry+1,images,text,true,nullptr,nullptr);
                ++entry;return true;
            }
            if (e.record.eraseMasks.size()>16 || e.presentationEraseMasks.size()>8) return false;
            if (replay && replay->entries[entry].masked) {
                const auto& patch = *replay->entries[entry].masked;
                auto* canvas = (erasableInk ? erasableInk : plane.surface)->getCanvas();
                SkAutoCanvasRestore restore(canvas, true);
                canvas->clipIRect(SkIRect::MakeLTRB(clip->left, clip->top, clip->right, clip->bottom));
                canvas->drawImage(patch.image, float(patch.rect.left), float(patch.rect.top));
                ++entry;
                return true;
            }
            const bool reused = replay && replay->entries[entry].body;
            const auto ink = reused ? replay->entries[entry].body : body(plan, *compact, cache);
            if (!ink) return false;
            object=allocate(SkImageInfo::MakeN32Premul(clip->width(),clip->height()),0);
            if (!object.surface) return false;
            objectRect=*clip;
            const auto& t=e.record.transform;
            auto* canvas=object.surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
            canvas->drawImage(ink->image,float(tx+t.tx*sx+ink->rect.left-clip->left),
                              float(ty+t.ty*sy+ink->rect.top-clip->top),SkSamplingOptions(SkFilterMode::kLinear));
            mask=segment=cut=0;
            if (reused) {
                for (const auto& savedCut : replay->entries[entry].cuts)
                    if (savedCut) applyMask(*savedCut);
                mask = e.record.eraseMasks.size();
            } else if (replay) {
                replay->entries[entry].body = ink;
            }
        }
        const auto permanent = e.record.eraseMasks.size();
        if (mask < permanent + e.presentationEraseMasks.size()) {
            const auto& record = mask < permanent ? e.record.eraseMasks[mask] : e.presentationEraseMasks[mask - permanent];
            const auto* sweep = std::get_if<semantic::SweptCircleMask>(&record.geometry);
            if (!sweep || sweep->segments.empty() ||
                (replay && cut >= replay->entries[entry].cuts.size())) return false;
            // Keep the same per-step path budget for a long imported sweep.
            // Publish the stroke only after every part has been applied.
            const auto n = std::min(overviewSegmentLimit, sweep->segments.size() - segment);
            if (!addMask(std::span(sweep->segments).subspan(segment, n), e.record.transform)) return false;
            ++cut;
            segment += n;
            if (segment == sweep->segments.size()) { ++mask; segment = 0; }
            return true;
        }
        auto image=object.surface->makeImageSnapshot();
        if (!image) return false;
        auto* output = erasableInk ? erasableInk.get() : plane.surface.get();
        output->getCanvas()->drawImage(image, static_cast<SkScalar>(objectRect.left), static_cast<SkScalar>(objectRect.top));
        // When the pool has room, keep the already cut patch for strokes
        // with repeated erases. Otherwise keep just the shared body and cuts.
        // A partial replay must never replace a complete source patch.
        if (replay && e.record.eraseMasks.size() > 1 && damage == OverviewRect{0, 0,
                plane.surface->width(), plane.surface->height()} && cached + object.bytes <= byteLimit / 2 &&
            budget->used() + byteLimit < sharedLimit &&
            budget->used(resources::ResourceClass::kNavigation) + byteLimit < navigationLimit) {
            replay->entries[entry].masked = std::make_shared<Replay::Patch>(
                objectRect, std::move(object.pixels), std::move(image));
            cached += object.bytes;
            replay->bytes += object.bytes;
        }
        object={}; ++entry; return true;
    }
    resources::ResourceLease layerLease;
};

NavigationOverview::NavigationOverview() = default;
NavigationOverview::~NavigationOverview() = default;
bool NavigationOverview::resumeInkInsert(NavigationOverview& source, const FramePlan& before, const FramePlan& after) {
    if (job_ || image_ || !source.job_ || !source.job_->insertInk(before, after)) return false;
    job_ = std::move(source.job_);
    return true;
}
NavigationOverview::Status NavigationOverview::advance(const FramePlan& plan,const RenderCacheOptions& options,
        const std::shared_ptr<resources::ResourceBudgetManager>& budget,ImageResourceResolver* images,
        SkiaTextResources* text,SkiaRenderCache* cache,bool reducedResolution,const Previous* previous,
        bool adaptiveInk) {
    if (image_) return Status::kReady;
    const auto unavailable = [&] {
        const bool retry = job_ && job_->higherResolution;
        job_.reset();
        layers_={};
        if (!retry) return Status::kUnavailable;
        useBaselineResolution_=true;
        return Status::kPending;
    };
    try {
        if (!job_) {
            job_=std::make_unique<Job>();
            if (!job_->start(plan,options,budget,reducedResolution,useBaselineResolution_,previous,adaptiveInk)) return unavailable();
        }
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::microseconds(
            std::min<std::uint64_t>(kNavigationOverviewBudget.count(), options.navigationMicroseconds));
        const auto size=plan.referenceDrawList.entries.size();
        // Allow up to four cached ink mask applications per ordinary step.
        // Keep the hard deadline after every chunk, even on cache hits.
        for (unsigned units=0; units<64*4 && job_->entry<size;) {
            const bool continuingMask = job_->adaptiveRaster && job_->object.surface;
            const auto masks = job_->masks.size();
            if (!job_->step(plan,images,text,cache)) return unavailable();
            units += continuingMask && job_->object.surface && masks == job_->masks.size() ? 1 : 4;
            if (std::chrono::steady_clock::now()>=deadline) return Status::kPending;
        }
        if (job_->entry!=size) return Status::kPending;
        if (job_->erasableInk) {
            layers_={std::move(job_->layerLease),job_->plane.surface->makeImageSnapshot(),
                job_->erasableInk->makeImageSnapshot(), {}};
            if (!layers_) return unavailable();
            job_->plane.surface->getCanvas()->drawImage(layers_.ink,0,0);
        }
        layers_.replay = std::move(job_->replay);
        image_=job_->plane.surface->makeImageSnapshot();
        if (!image_) return unavailable();
        lease_=std::move(job_->plane.pixels);
        job_.reset();
        return Status::kReady;
    } catch (const std::bad_alloc&) {
        return unavailable();
    } catch (const std::runtime_error&) {
        // The synchronous compact painter reports a failed scratch allocation
        // this way. The regular tile path can retry with its smaller buffers.
        return unavailable();
    }
}
sk_sp<SkImage> NavigationOverview::takeImage() {return std::move(image_);}
resources::ResourceLease NavigationOverview::takeLease() {return std::move(lease_);}
}
