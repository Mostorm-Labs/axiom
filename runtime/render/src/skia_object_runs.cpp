#include "skia_render_cache_internal.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "include/core/SkCanvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace canvas::render::internal {
namespace {
constexpr std::size_t kMinObjects = 4;

// Never cross a stroke, a destination-dependent clear, or an editor
// affordance. A table is already an expensive group even on its own.
bool eligible(const ReferenceTraversalEntry& entry, foundation::ObjectId active) {
    if (entry.record.objectId == active || !entry.contributesPixels || entry.geometryChunked ||
        entry.presentationOpacity != 1 || entry.presentationEraseActive ||
        !entry.presentationEraseMasks.empty() || !entry.record.eraseMasks.empty()) return false;
    return std::visit([](const auto& command) {
        using T = std::decay_t<decltype(command)>;
        if constexpr (std::is_same_v<T, ShapeReferenceCommand> ||
                      std::is_same_v<T, StickyReferenceCommand> ||
                      std::is_same_v<T, RichTextReferenceCommand>) return !command.showExpandButton;
        if constexpr (std::is_same_v<T, ImageReferenceCommand>) return !command.showCropSource;
        if constexpr (std::is_same_v<T, TableReferenceCommand>) return !command.activeCell;
        return std::is_same_v<T, SectionReferenceCommand> || std::is_same_v<T, ConnectorReferenceCommand> ||
               std::is_same_v<T, VectorPathReferenceCommand>;
    }, entry.command);
}

// A shifted image is exact only on the same physical pixel grid. A pan
// revealing content previously outside the crop requires a new raster.
bool translatedCrop(const SkMatrix& old, const SkMatrix& current, SkIRect& crop, const SkIRect& needed) {
    if (old.getScaleX() != current.getScaleX() || old.getScaleY() != current.getScaleY() ||
        old.getSkewX() != current.getSkewX() || old.getSkewY() != current.getSkewY()) return false;
    const double dx = double(current.getTranslateX()) - old.getTranslateX();
    const double dy = double(current.getTranslateY()) - old.getTranslateY();
    if (std::abs(dx) > 1e8 || std::abs(dy) > 1e8 || std::floor(dx) != dx || std::floor(dy) != dy)
        return false;
    crop.offset(int(dx), int(dy));
    return crop.contains(needed);
}
} // namespace

void SkiaRenderCache::clearObjectRuns() noexcept {
    objectRuns_.clear();
    objectPixels.bytes = 0;
}

void SkiaRenderCache::discardObjectRun(std::list<ObjectRun>::iterator it) noexcept {
    objectPixels.bytes -= it->bytes;
    objectRuns_.erase(it);
    ++objectPixels.evictions;
}

void SkiaRenderCache::pruneObjectRuns() noexcept {
    for (auto it = objectRuns_.begin(); it != objectRuns_.end();) {
        const bool stale = std::any_of(it->stamps.begin(), it->stamps.end(), [&](const auto& stamp) {
            const auto* group = groups_.find(stamp.id);
            if (!group) return true;
            auto revisions = group->revisions;
            // A single image is composited at its current ordinal. A culled
            // neighbour shifting the list cannot change the image pixels.
            if (it->stamps.size() == 1 && stamp.imageId) revisions.order = 0;
            return revisions != stamp.revisions;
        });
        if (stale) discardObjectRun(it++);
        else ++it;
    }
}

bool SkiaRenderCache::drawObjectRun(SkCanvas& canvas, const FramePlan& plan, std::size_t& index,
                                    std::size_t end, const SkMatrix& world,
                                    ImageResourceResolver* images, SkiaTextResources* text) try {
    if (!canonicalObjects_ || !sourceAdmission_ || !options.enabled || !options.maxEntries || !budget ||
        !surface_ || index >= end) return false;
    // A settling plane has the same device mapping and surface format as
    // the canonical target. A crop or an arbitrary layer does not.
    if (canvas.getSurface() != surface_ &&
        !(settlingObjects_ && settlingRuns_ && composite_ && canvas.getSurface() == composite_.get())) return false;
    const auto& entries = plan.referenceDrawList.entries;
    const auto& first = entries[index];
    if (!eligible(first, activeSource_)) return false;
    const auto& metrics = plan.frame.metrics;
    const auto device = SkMatrix::Scale(metrics.physicalWidth / metrics.logicalWidth,
                                        metrics.physicalHeight / metrics.logicalHeight);
    if (canvas.getTotalMatrix() != device) return false;
    const auto basis = SkMatrix::Concat(device, world);
    const auto clip = canvas.getDeviceClipBounds();
    if (clip.isEmpty() || !basis.isFinite()) return false;

    const auto cap = std::min(options.maxBytes, options.sharedMaxBytes / 2);
    const auto limit = std::min(cap, options.maxEntryBytes);
    const auto info = surface_->imageInfo().makeAlphaType(kPremul_SkAlphaType);
    const auto bytesPerPixel = info.bytesPerPixel();
    if (bytesPerPixel <= 0 || info.alphaType() != kPremul_SkAlphaType) return false;
    // Fixed windows bound rebuilds after a one-object edit. An intervening
    // active object splits its window without shifting all later windows.
    const auto stop = index + std::min(end - index, kObjectRunLength - index % kObjectRunLength);
    std::array<ObjectStamp, kObjectRunLength> stamps;
    std::size_t count = 0;
    auto crop = SkIRect::MakeEmpty();
    const bool table = std::holds_alternative<TableReferenceCommand>(first.command);
    const bool splitImages = imageCount_ >= kImageBatchThreshold;
    const bool singleImage = splitImages && std::holds_alternative<ImageReferenceCommand>(first.command);
    for (auto i = index; i < stop; ++i) {
        const auto& entry = entries[i];
        if (i != index && (table || singleImage || std::holds_alternative<TableReferenceCommand>(entry.command) ||
                           (splitImages && std::holds_alternative<ImageReferenceCommand>(entry.command)) ||
                           !eligible(entry, activeSource_))) break;
        const auto* group = groups_.find(entry.record.objectId);
        if (!group) break;
        // At thumbnail scale repeated subpixel outlines accumulate
        // rounding differently on transparent 8-bit surfaces. Preserve
        // the direct AA sequence used by dense local damage repair.
        if (std::holds_alternative<ShapeReferenceCommand>(entry.command)) {
            const auto& b = entry.record.worldBounds;
            const auto size = basis.mapRect(SkRect::MakeLTRB(b.left, b.top, b.right, b.bottom));
            if (size.width() < 8 && size.height() < 8) break;
        }
        const auto bounds = objectDeviceBounds(entry, world, device);
        if (!bounds.isFinite() || bounds.isEmpty()) break;
        auto visible = bounds.roundOut();
        if (!visible.intersect(clip)) break;
        auto combined = crop;
        combined.join(visible);
        if (std::uint64_t(combined.width()) * combined.height() > limit / bytesPerPixel) break;
        std::uint32_t imageId = 0;
        if (const auto* image = std::get_if<ImageReferenceCommand>(&entry.command)) {
            if (!images) break;
            const auto raster = images->resolveSkImage(image->content.get().resource_id);
            if (!raster) break;
            imageId = raster->uniqueID();
        }
        crop = combined;
        auto revisions = group->revisions;
        if (singleImage) revisions.order = 0;
        stamps[count++] = {entry.record.objectId, revisions, entry.record.visualBounds,
                           entry.record.geometryBounds, entry.colorMode, imageId};
    }
    if (!count || (!table && !singleImage && count < kMinObjects)) return false;
    const auto composite = [&](const ObjectRun& run, SkIRect rect) {
        (void)run.pixels.markGpuUse();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.resetMatrix();
        canvas.drawImage(run.image, float(rect.left()), float(rect.top()));
        index += count - 1;
    };
    for (auto it = objectRuns_.begin(); it != objectRuns_.end(); ++it) {
        if (it->stamps.front().id != stamps.front().id) continue;
        auto translated = it->crop;
        if (it->hasText == bool(text) && it->stamps.size() == count &&
            std::equal(it->stamps.begin(), it->stamps.end(), stamps.begin()) &&
            translatedCrop(it->matrix, basis, translated, crop)) {
            it->used = tick_;
            objectRuns_.splice(objectRuns_.begin(), objectRuns_, it);
            composite(*it, translated);
            ++objectPixels.hits;
            work.hits += count;
            objectPixels.reusedObjects += count;
            return true;
        }
        discardObjectRun(it);
        break;
    }

    const std::size_t pixels = std::size_t(crop.width()) * crop.height() * bytesPerPixel;
    const std::size_t metadata = sizeof(ObjectRun) + count * sizeof(ObjectStamp) + 256;
    if (metadata > cap - pixels) return false;
    const auto bytes = metadata + pixels;
    const auto evict = [&] {
        // Do not churn an oversized visible set within a single frame.
        if (objectRuns_.empty() || objectRuns_.back().used == tick_) return false;
        discardObjectRun(std::prev(objectRuns_.end()));
        return true;
    };
    while (objectRuns_.size() >= options.maxEntries || objectPixels.bytes > cap - bytes)
        if (!evict()) { ++objectPixels.denials; return false; }

    // Optional leases share the renderer's soft and hard limits. The
    // renderer's existing GPU epoch retires both cold writes and hot reads.
    const auto reserve = [&](resources::ResourceClass kind, std::size_t amount) {
        auto token = budget->reserve(kind, amount, false);
        while (!token && evict()) token = budget->reserve(kind, amount, false);
        return token;
    };
    const auto record = reserve(resources::ResourceClass::kRecorded, metadata);
    if (!record) { ++objectPixels.denials; return false; }
    ObjectRun run;
    run.metadata = resources::ResourceLease(budget, *record);
    const auto token = reserve(resources::ResourceClass::kRaster, pixels);
    if (!token) { ++objectPixels.denials; return false; }
    run.pixels = resources::ResourceLease(budget, *token);
    run.stamps.assign(stamps.begin(), stamps.begin() + count);
    run.crop = crop;
    run.matrix = basis;
    run.bytes = bytes;
    run.hasText = bool(text);
    run.used = tick_;
    auto layer = canvas.makeSurface(info.makeWH(crop.width(), crop.height()));
    if (!layer) return false;
    (void)run.pixels.markGpuUse();
    auto& target = *layer->getCanvas();
    target.clear(SK_ColorTRANSPARENT);
    target.translate(-float(crop.left()), -float(crop.top()));
    // Re-enter only the validated Direct range, with no cache recursion.
    // Transparent SrcOver pixels never contain the page or lower ink.
    drawValidatedReferenceRangeToSkCanvas(target, plan, index, index + count, images, text);
    run.image = layer->makeImageSnapshot();
    if (!run.image) return false;
    objectRuns_.push_front(std::move(run));
    objectPixels.bytes += bytes;
    ++objectPixels.builds;
    work.rasterizedGroups += count;
    composite(objectRuns_.front(), crop);
    return true;
} catch (const std::bad_alloc&) {
    ++objectPixels.denials;
    return false;
}
} // namespace canvas::render::internal
