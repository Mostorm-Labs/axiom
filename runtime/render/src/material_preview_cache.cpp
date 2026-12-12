#include "material_preview_cache.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include <algorithm>
#include <limits>

namespace canvas::render::internal {
namespace {
using resources::ResourceClass;
using resources::ResourceBudgetManager;
using resources::ResourceLease;

BackendSubmissionResult denied(const ResourceBudgetManager& budget, ResourceClass kind,
                               std::size_t bytes, bool critical = false) {
    if (budget.reserveAvailability(kind, bytes, critical) == ResourceBudgetManager::ReserveAvailability::kUnavailable)
        return BackendSubmissionResult::rejected("material preview exceeds available quota");
    return BackendSubmissionResult::retry("material preview allocation pending");
}
void applyViewport(SkCanvas& canvas, const PreviewGeometry& geometry) {
    canvas.scale(geometry.logicalToPhysicalX, geometry.logicalToPhysicalY);
    canvas.translate(geometry.viewport.translationX, geometry.viewport.translationY);
    canvas.scale(geometry.viewport.scale, geometry.viewport.scale);
}
}

foundation::InkBrushConfig previewCompactConfig(foundation::InkBrushConfig config, const PreviewStyleOverride& style) {
    if (!style.preferCapturedPaint) {
        if (style.overrideColor) config.color = {style.red, style.green, style.blue, 1.0};
        if (style.overrideOpacity) {
            config.color[3] = 1.0;
            config.opacity = std::clamp(style.opacityMultiplier, 0.0F, 1.0F);
        }
    }
    config.color = foundation::boardColor(style.colorMode, config.color);
    return config;
}
bool isGpuMaterialContour(const PreviewGeometry::Contour& c, const SkSurface& target) {
    return c.compactChunks && c.compactConfig && GrAsDirectContext(target.recordingContext()) &&
           (c.compactConfig->algorithmVersion == 5 || c.compactConfig->algorithmVersion == 6);
}
MaterialPreviewCache::MaterialPreviewCache(SkiaSurfaceProvider& owner, SkSurface& target, const PreviewGeometry& g)
    : provider(owner), context(sk_ref_sp(GrAsDirectContext(target.recordingContext()))),
      target_(&target), completion_(owner.gpuCompletionService()), document_(g.documentEpoch),
      generation_(g.surfaceGeneration.value()), viewport_(g.viewport), px_(g.logicalToPhysicalX),
      py_(g.logicalToPhysicalY), width_(target.width()), height_(target.height()),
      planeBytes_(std::size_t(width_) * height_ * 4) {}
bool MaterialPreviewCache::matches(const SkSurface& surface, const PreviewGeometry& g) const {
    return target_ == &surface && context.get() == surface.recordingContext() && document_ == g.documentEpoch &&
           generation_ == g.surfaceGeneration.value() && width_ == surface.width() && height_ == surface.height() &&
           viewport_.scale == g.viewport.scale && viewport_.translationX == g.viewport.translationX &&
           viewport_.translationY == g.viewport.translationY && px_ == g.logicalToPhysicalX && py_ == g.logicalToPhysicalY;
}
std::size_t MaterialPreviewCache::retainedBytes() const {
    return planeBytes_ * std::count_if(entries_.begin(), entries_.end(),
        [](const auto& item) { return bool(item.second.stable.surface); });
}
std::size_t MaterialPreviewCache::temporaryBytes() const {
    return tiles_.residentBytes() + (scratch_.surface ? planeBytes_ : 0);
}
BackendSubmissionResult MaterialPreviewCache::prepare(SkSurface& surface, const PreviewGeometry& g,
    const PreviewStyleOverride& style, const RenderCacheOptions& options, const std::shared_ptr<ResourceBudgetManager>& budget,
    std::size_t otherScratchBytes, MaterialPreviewFrame& frame) {
    const auto active = [&](const auto& c) { return isGpuMaterialContour(c, surface); };
    const auto count = std::size_t(std::count_if(g.contours.begin(), g.contours.end(), active));
    const auto capacity = std::min(options.maxBytes, options.sharedMaxBytes);
    if (count > options.maxEntries || options.maxEntries > (std::numeric_limits<std::size_t>::max() - 4096) / 512)
        return BackendSubmissionResult::rejected("too many material preview entries");
    const auto metadataBytes = 4096 + options.maxEntries * 512;
    if (!metadata_) {
        const auto token = budget->reserve(ResourceClass::kRecorded, metadataBytes, false);
        if (!token) return denied(*budget, ResourceClass::kRecorded, metadataBytes);
        metadata_ = ResourceLease(budget, *token);
    }
    std::erase_if(entries_, [&](const auto& item) {
        return std::none_of(g.contours.begin(), g.contours.end(), [&](const auto& c) {return c.session == item.first && active(c);});
    });
    // Preserve the existing clipped Direct route for screens that can never
    // fit a stable/temporary pair, including conservative and ultrawide hosts.
    // Transient pressure on an otherwise viable retained frame is retried.
    const auto afterMetadata = capacity - std::min(capacity, metadataBytes);
    const auto available = afterMetadata - std::min(afterMetadata, otherScratchBytes);
    frame.contours.reserve(count);
    // Above the established cutoff the device-tile grid is pixel-significant,
    // especially for textured strokes crossing a high-DPR viewport edge.
    const bool tiled = planeBytes_ > 16U*1024*1024 || planeBytes_ > options.maxEntryBytes ||
        planeBytes_ > available / (count + 1);
    if (tiled) {
        scratch_ = {};
        for (auto& [session, entry] : entries_) entry = {};
        for (const auto& c : g.contours) if (active(c)) entries_.try_emplace(c.session);
        const auto clip = surface.getCanvas()->getDeviceClipBounds();
        const int fullWidth = std::min(256, clip.width()), fullHeight = std::min(256, clip.height());
        const int edgeWidth = clip.width() % 256, edgeHeight = clip.height() % 256;
        const int widths[]{fullWidth, edgeWidth == fullWidth ? 0 : edgeWidth};
        const int heights[]{fullHeight, edgeHeight == fullHeight ? 0 : edgeHeight};
        tiles_.budget = budget;
        tiles_.useOrderedPreviewReads();
        for (const int w : widths) for (const int h : heights) {
            if (!w || !h) continue;
            const auto bytes = std::size_t(w) * h * 4;
            if (bytes > options.maxEntryBytes)
                return BackendSubmissionResult::rejected("material preview tile exceeds entry limit");
            ExecutionDecision decision;
            decision.route = ExecutionRoute::kGpu;
            decision.context = context.get();
            decision.allowCpuFallback = false;
            decision.maximumTargetBytes = options.maxEntryBytes;
            if (!tiles_.acquire(*surface.getCanvas(), w, h, decision, nullptr).surface)
                return denied(*budget, ResourceClass::kScratch, bytes, true);
        }
        stageContours(surface, g, frame);
        return BackendSubmissionResult::accepted();
    }
    tiles_.clear();
    const auto allocate = [&](Plane& plane, ResourceClass kind) {
        const auto token = budget->reserve(kind, planeBytes_, false);
        if (!token) return false;
        ResourceLease lease(budget, *token);
        auto target = surface.makeSurface(surface.imageInfo());
        if (!target) return false;
        plane.lease = std::move(lease);
        plane.surface = std::move(target);
        return true;
    };
    if (!scratch_.surface && !allocate(scratch_, ResourceClass::kScratch))
        return denied(*budget, ResourceClass::kScratch, planeBytes_);
    for (const auto& c : g.contours) if (active(c)) {
        auto& entry = entries_[c.session];
        const auto config = previewCompactConfig(*c.compactConfig, style);
        auto prefix = c.compactChunks->previous;
        while (prefix && prefix != entry.prefix) prefix = prefix->previous;
        if (entry.stable.surface && (entry.seed != c.compactSeed || entry.config != config || prefix != entry.prefix))
            entry = {};
        if (!entry.stable.surface) {
            if (!allocate(entry.stable, ResourceClass::kRaster))
                return denied(*budget, ResourceClass::kRaster, planeBytes_);
            entry.seed = c.compactSeed;
            entry.config = config;
            // Clear at first draw. Admission, including all other contacts,
            // can still fail without writing any GPU target.
        }
    }
    stageContours(surface, g, frame);
    return BackendSubmissionResult::accepted();
}
void MaterialPreviewCache::stageContours(const SkSurface& surface, const PreviewGeometry& g, MaterialPreviewFrame& frame) const {
    for (const auto& c : g.contours) {
        if (!isGpuMaterialContour(c, surface)) continue;
        auto& pending = frame.contours.emplace_back();
        const auto& entry = entries_.at(c.session);
        for (auto chunk = c.compactChunks->previous.get(); chunk && chunk != entry.prefix.get(); chunk = chunk->previous.get())
            pending.additions.push_back(chunk);
        std::reverse(pending.additions.begin(), pending.additions.end());
        if (!entry.stable.surface) {
            // Small-view coverage shares each chunk's boundary sample. Large
            // views preserve the original Direct path's repeated join stamp.
            const auto append = [&](const Chunk& chunk) {
                auto first = chunk.knots.begin();
                if (planeBytes_ <= 16U*1024*1024 && !pending.directKnots.empty() &&
                    first != chunk.knots.end() && pending.directKnots.back() == *first) ++first;
                pending.directKnots.insert(pending.directKnots.end(), first, chunk.knots.end());
            };
            for (const auto* chunk : pending.additions) append(*chunk);
            append(*c.compactChunks);
        }
    }
}
std::uint64_t MaterialPreviewCache::draw(SkCanvas& canvas, const PreviewGeometry& g,
    const PreviewGeometry::Contour& c, const foundation::InkBrushConfig& config, const MaterialPreviewFrame::Contour& pending) {
    auto& entry = entries_.at(c.session);
    const auto& tail = *c.compactChunks;
    if (!entry.stable.surface) {
        drawCompactStrokeToSkCanvas(canvas, config, pending.directKnots, c.compactSeed, nullptr, nullptr, nullptr, true, &tiles_);
        return pending.directKnots.size();
    }

    std::uint64_t generated = 0;
    const auto drawChunk = [&](SkCanvas& target, const Chunk& chunk) {
        drawCompactCoverageToSkCanvas(target, config, chunk.knots, chunk.startDistance, tail.totalDistance, c.compactSeed);
        generated += chunk.knots.size();
    };
    entry.stable.lease.markGpuUse();
    scratch_.lease.markGpuUse();
    auto* stable = entry.stable.surface->getCanvas();
    if (!entry.initialized) {
        stable->clear(SK_ColorBLACK);
        entry.initialized = true;
    }
    stable->save();
    applyViewport(*stable, g);
    for (const auto* chunk : pending.additions) drawChunk(*stable, *chunk);
    stable->restore();
    entry.prefix = tail.previous;
    auto* scratch = scratch_.surface->getCanvas();
    scratch->resetMatrix();
    scratch->clear(SK_ColorBLACK);
    scratch->drawImage(entry.stable.surface->makeTemporaryImage(), 0, 0);
    applyViewport(*scratch, g);
    drawChunk(*scratch, tail);
    compositeCompactCoverageToSkCanvas(canvas, *scratch_.surface->makeTemporaryImage(), config, c.compactSeed);
    return generated;
}
} // namespace canvas::render::internal
