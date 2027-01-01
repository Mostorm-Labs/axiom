#pragma once
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/resources/resource_budget_manager.hpp"
#include "canvas/render/render_cache.hpp"
#include "include/core/SkPicture.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkSurface.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkRect.h"
#include "include/core/SkRegion.h"
#include "render_execution.hpp"
#include <array>
#include <functional>
#include "source_retention.hpp"

namespace canvas::render::internal {
inline constexpr int kCompactCoverageTileExtent = 256;

// Denser fountain coverage maps fewer output pixels to a tile of the same size.
inline int compactCoverageScale(const foundation::InkBrushConfig& config, bool gpu) {
    return gpu && foundation::usesContinuousFountainJoin(config) ? 2 : 1;
}

// Render-owner temporary resources only. Eight slots cover GPU/CPU full/edge
// tile extents (up to 2 MiB before backend COW/driver residency);
// Canonical callers use copy-on-write snapshots. A preview may sample its own
// scratch inside the same ordered GPU command stream.
class CompactCoverageTargets final {
 public:
    std::shared_ptr<resources::ResourceBudgetManager> budget;
    void setValidationPressure(ValidationPressure pressure){pressure_=std::move(pressure);}
    sk_sp<SkSurface> acquire(SkCanvas&,int width,int height,bool compatible,CompactRasterWork*,bool scalar=false);
    struct Allocation final {
        sk_sp<SkSurface> surface;
        ExecutionRoute outcome=ExecutionRoute::kRejected;
        ExecutionReason reason=ExecutionReason::kInvalidGeometry;
    };
    Allocation acquire(SkCanvas&,int,int,const ExecutionDecision&,CompactRasterWork*,bool scalar=false);
    std::size_t residentBytes() const noexcept {
        std::size_t bytes = 0;
        for (const auto& slot : slots_) if (slot.surface) bytes += slot.surface->imageInfo().computeMinByteSize();
        return bytes;
    }
    void useOrderedPreviewReads() noexcept { orderedPreviewReads_ = true; }
    sk_sp<SkImage> sample(SkSurface& target) const {
        return orderedPreviewReads_ ? target.makeTemporaryImage() : target.makeImageSnapshot();
    }
    void clear() noexcept {for(auto& slot:slots_)slot=Slot{};}
 private:
    struct Slot {sk_sp<SkSurface> surface;resources::ResourceLease lease;bool scalar=false;const void* context=nullptr;ExecutionBasis basis{};std::uint64_t used=0;};
    bool orderedPreviewReads_ = false;
    std::array<Slot,8> slots_{};
    ValidationPressure pressure_;
    std::uint64_t tick_=0;
};
// One device tile at a time, max-combined before material is applied once.
// No pointer to a FramePlan survives a yield. The owner validates source and
// target revisions before resuming with the current immutable knot span.
class CompactStrokeRasterJob final {
 public:
    CompactStrokeRasterJob(SkCanvas&,const foundation::InkBrushConfig&,
        std::span<const foundation::InkKnot>,const CompactDeviceGrid* = nullptr,bool compatible=false,
        std::shared_ptr<resources::ResourceBudgetManager> budget=nullptr,
        std::size_t maxRecordedBytes=RenderCacheOptions{}.maxEntryBytes,
        std::function<void(std::size_t)> reclaim={},bool canonicalReplay=false,std::shared_ptr<const PreparedNavigationGeometry> prepared=nullptr,bool directConsumer=false,bool whiteOnly=false);
    bool step(SkCanvas&,const foundation::InkBrushConfig&,std::span<const foundation::InkKnot>,
        std::uint64_t seed,CompactCoverageTargets&,bool compatible,CompactRasterWork*,
        foundation::BoardColorMode mode=foundation::BoardColorMode::kLight,V1Coverage* round=nullptr,
        const SkRegion* bodyRegion=nullptr);
    [[nodiscard]] bool resourcePending()const noexcept{return resourcePending_;}
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    void diagnosticCursor(std::uint64_t& primitive,std::uint64_t& knot,int& x,int& y,bool& done)const noexcept {
        primitive=preparedPrimitive_;knot=knot_;x=x_;y=y_;done=done_;
    }
#endif
 private:
    std::shared_ptr<const PreparedNavigationGeometry> prepared_;
    std::size_t preparedPrimitive_=0;
    bool directConsumer_=false,whiteOnly_=false;
    int coverageScale_=1;
    SkMatrix matrix_{};
    SkIRect clip_{},deviceClip_{};
    SkRect support_{};
    SkRegion interior_{},tileInterior_{};
    resources::ResourceLease interiorLease_;
    sk_sp<SkSurface> correction_;
    bool hybrid_=false;
    bool canCull_=false,done_=false,resourcePending_=false;
    int x_=0,y_=0;
    std::size_t knot_=0;
    double distance_=0,totalDistance_=0;
    std::optional<ink::CompactContourCompiler> contour_;
    sk_sp<SkSurface> tile_;
    struct ContourRecord {
        sk_sp<SkPicture> picture;resources::ResourceLease lease;SkRect bounds{};
        std::optional<ink::CompactContourCompiler> checkpoint;
        bool empty=true;
    };
    struct RecordGroup {SkRect bounds{};std::size_t end=0;};
    static constexpr std::size_t recordsPerGroup=16,selectionChecksPerStep=32;
    std::vector<ContourRecord> contourRecords_;
    std::vector<RecordGroup> recordGroups_;
    std::shared_ptr<resources::ResourceBudgetManager> recordBudget_;
    resources::ResourceLease recordStorageLease_;
    SkRect recordBounds_{};
    std::size_t recordLimit_=0,recordBytes_=0,recordStorageBytes_=0;
    bool recordComplete_=false,picturesEnabled_=false;
    bool canonicalReplay_=false;
    SkBlendMode contourBlend_=SkBlendMode::kLighten;
    std::function<void(std::size_t)> reclaim_;
    void recordContour(const foundation::InkBrushConfig&,const ink::CompactContour&,ink::CompactContourCompiler);
    void appendRecord(ContourRecord);
    void abandonRecords() noexcept;
    void abandonPictures() noexcept;
};
}
