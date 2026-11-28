#pragma once

#include "canvas/render/preview_surface.hpp"
#include "canvas/render/render_cache.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/skia_surface_provider.hpp"
#include "compact_raster_internal.hpp"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <optional>
#include <unordered_map>

namespace canvas::render::internal {

foundation::InkBrushConfig previewCompactConfig(foundation::InkBrushConfig, const PreviewStyleOverride&);
bool isGpuMaterialContour(const PreviewGeometry::Contour&, const SkSurface&);

// The captured PreviewGeometry owns the chunks until this frame ends.
struct MaterialPreviewFrame {
    struct Contour {
        std::vector<const ink::BrushPreviewDelta::Chunk*> additions;
        std::vector<foundation::InkKnot> directKnots;
    };
    std::vector<Contour> contours;
};

// Owns only v5/v6 GPU preview resources. Stable coverage is keyed by contact;
// all contacts draw into a single scratch target in the provider's command order.
class MaterialPreviewCache final {
public:
    MaterialPreviewCache(SkiaSurfaceProvider&, SkSurface&, const PreviewGeometry&);
    bool matches(const SkSurface&, const PreviewGeometry&) const;
    BackendSubmissionResult prepare(SkSurface&, const PreviewGeometry&, const PreviewStyleOverride&,
                                    const RenderCacheOptions&, const std::shared_ptr<resources::ResourceBudgetManager>&,
                                    std::size_t otherScratchBytes, MaterialPreviewFrame&);
    std::uint64_t draw(SkCanvas&, const PreviewGeometry&, const PreviewGeometry::Contour&,
                       const foundation::InkBrushConfig&, const MaterialPreviewFrame::Contour&);
    bool contains(std::uint64_t session) const { return entries_.contains(session); }
    void erase(std::uint64_t session) { entries_.erase(session); }
    bool empty() const { return entries_.empty(); }
    std::size_t retainedBytes() const;
    std::size_t temporaryBytes() const;

    SkiaSurfaceProvider& provider;
    const sk_sp<GrDirectContext> context;
private:
    using Chunk = ink::BrushPreviewDelta::Chunk;
    struct Plane {
        resources::ResourceLease lease;
        sk_sp<SkSurface> surface;
    };
    struct Entry {
        Plane stable;
        std::shared_ptr<const Chunk> prefix;
        foundation::InkBrushConfig config;
        std::uint64_t seed = 0;
        bool initialized = false;
    };

    const SkSurface* target_;
    std::shared_ptr<GpuCompletionService> completion_;
    std::uint64_t document_, generation_;
    CanonicalViewportTransform viewport_;
    float px_, py_;
    int width_, height_;
    std::size_t planeBytes_;
    std::optional<resources::ResourceLease> metadata_;
    Plane scratch_;
    std::unordered_map<std::uint64_t, Entry> entries_;
    CompactCoverageTargets tiles_;
    void stageContours(const SkSurface&, const PreviewGeometry&, MaterialPreviewFrame&) const;
};

} // namespace canvas::render::internal
