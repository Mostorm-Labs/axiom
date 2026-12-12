#pragma once
#include "canvas/render/frame_plan.hpp"
#include "canvas/render/render_cache.hpp"
#include "canvas/resources/resource_budget_manager.hpp"
#include "include/core/SkImage.h"
#include <memory>

namespace canvas::render {
class ImageResourceResolver;
class SkiaTextResources;
namespace internal {
class SkiaRenderCache;

// A single private CPU raster job. The caller establishes a validated plan and
// binds the lifetime to a Scene, camera, surface and resource generation.
class NavigationOverview final {
public:
    enum class Status { kPending, kReady, kUnavailable };
    struct Replay;
    struct InkLayers {
        resources::ResourceLease pixels;
        sk_sp<SkImage> backdrop, ink;
        std::shared_ptr<const Replay> replay;
        explicit operator bool() const { return backdrop && ink; }
    };
    // Borrowed for the first step only, from the same target and resource epoch.
    struct Previous {
        const FramePlan& plan;
        const SkImage& image;
        const InkLayers& layers;
    };
    NavigationOverview();
    ~NavigationOverview();
    // Take over an unpublished ink raster only after validating both plans.
    bool resumeInkInsert(NavigationOverview&, const FramePlan&, const FramePlan&);
    Status advance(const FramePlan&, const RenderCacheOptions&,
                   const std::shared_ptr<resources::ResourceBudgetManager>&,
                   ImageResourceResolver*, SkiaTextResources*, SkiaRenderCache*,
                   bool reducedResolution = false, const Previous* previous = nullptr,
                   bool adaptiveInk = false);
    sk_sp<SkImage> takeImage();
    resources::ResourceLease takeLease();
    InkLayers takeInkLayers() { return std::move(layers_); }
private:
    struct Job;
    std::unique_ptr<Job> job_;
    sk_sp<SkImage> image_;
    resources::ResourceLease lease_;
    InkLayers layers_;
    bool useBaselineResolution_ = false;
};
}
}
