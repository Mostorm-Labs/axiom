#include "canvas/render/runtime_app_binding.hpp"
#include "canvas/render/skia_surface_provider.hpp"

#include <cassert>
#include <memory>
#include <vector>
#include <limits>

struct CancelSink final : canvas::render::SessionCancelSink {
    int calls = 0;
    std::vector<canvas::input::PointerKey> keys;
    void onSessionCancel(const canvas::input::PlatformInteractionIngressResult& result) noexcept override {
        ++calls;
        for (const auto& sample : result.normalized.samples) keys.push_back(sample.key);
    }
};

namespace {
canvas::render::RenderTargetInfo info(const char* id) {
    return {id, canvas::render::RenderTargetKind::kCpuRaster,
            canvas::render::RenderTargetBackend::kRaster,
            canvas::render::RenderTargetFormat::kRgba8888,
            {32.0F, 32.0F, 32U, 32U, 1.0F, 1.0F},
            {false, false, false, true, false, false}};
}
}

int main() {
    using namespace canvas::render;
    RuntimeAppBinding binding{ViewId{1}, SurfaceProfile{info("cpu"),
                                                        std::make_unique<RasterSkiaSurfaceProvider>()}};
    CancelSink sink;
    binding.setSessionCancelSink(&sink);
    assert(binding.registerInputSource({7U, "android"}));
    assert(!binding.registerInputSource({7U, "android"}));
    canvas::input::PlatformPointerBatch batch;
    batch.samples.push_back({7U, 3U, 1U, 1U, 4.0F, 5.0F, 0.5F, 0.0F, 0.0F,
                             {}, {}, canvas::input::SampleProvenance::kConfirmedCurrent,
                             canvas::input::PointerPhase::kDown});
    const auto result = binding.submit(7U, batch);
    assert(result.accepted && result.normalized.samples.size() == 1U);
    assert(result.normalized.samples.front().key.valid());
    assert(binding.unregisterInputSource(7U, 2U, 2U));
    assert(sink.calls == 1 && sink.keys.size() == 1U && sink.keys.front() == result.normalized.samples.front().key);
    assert(binding.submit(7U, batch).accepted == false);
    assert(binding.registerInputSource({7U, "android"}));
    assert(!binding.submit(7U, batch).accepted);
    batch.samples.front().sequence = 3U;
    assert(binding.submit(7U, batch).accepted);
    assert(binding.registerSurfaceProfile(
               SurfaceProfile{info("second"), std::make_unique<RasterSkiaSurfaceProvider>()}) ==
           SurfaceProviderDisposition::kCommitted);
    assert(binding.selectRenderProfile("second", RenderTargetFormat::kRgba8888) ==
           SurfaceProviderDisposition::kCommitted);
    assert(binding.surfaces().activeInfo().profileId == "second");
    assert(binding.surfaces().lifecycle().current().surfaceGeneration.value() == 2U);
    assert(binding.selectRenderProfile("cpu", RenderTargetFormat::kRgba8888) ==
           SurfaceProviderDisposition::kCommitted);
    assert(binding.surfaces().activeInfo().profileId == "cpu");
    assert(binding.registerPreviewSurfaceProfile(SurfaceProfile{
        info("preview"), std::make_unique<RasterSkiaSurfaceProvider>()}) ==
        SurfaceProviderDisposition::kCommitted);
    const auto previewBefore = binding.previewSurfaces()->lifecycle().current();
    assert(binding.previewSurfaces()->lifecycle().replace({previewBefore.viewId,
        SurfaceGeneration{std::numeric_limits<std::uint64_t>::max() - 1U},
        previewBefore.metricsGeneration, previewBefore.metrics}) == SurfaceLifecycleDisposition::kReplaced);
    auto* canonical = binding.surfaces().activeProvider();
    const auto physicalBefore = canonical->describe().metrics.physicalWidth;
    const auto generationBefore = canonical->generation();
    std::optional<SurfaceProfile> noCanonical, noPreview;
    assert(binding.updateSurfacePair({64.0F, 64.0F, 64U, 64U, 1.0F, 1.0F},
        noCanonical, noPreview, false, false, [] { return true; }) ==
        SurfaceProviderDisposition::kGenerationExhausted);
    assert(canonical->describe().metrics.physicalWidth == physicalBefore);
    assert(canonical->generation() == generationBefore);
    assert(binding.surfaces().lifecycle().available());
    // A resize keeps both providers and publishes their new generations together.
    RuntimeAppBinding pair{ViewId{2}, SurfaceProfile{info("main"),
                                                     std::make_unique<RasterSkiaSurfaceProvider>()}};
    assert(pair.registerPreviewSurfaceProfile(SurfaceProfile{
        info("overlay"), std::make_unique<RasterSkiaSurfaceProvider>()}) ==
        SurfaceProviderDisposition::kCommitted);
    auto* mainProvider = pair.surfaces().activeProvider();
    auto* overlayProvider = pair.previewSurfaces()->activeProvider();
    const auto mainBefore = pair.surfaces().lifecycle().current();
    const auto overlayBefore = pair.previewSurfaces()->lifecycle().current();
    assert(pair.updateSurfacePair({64.0F, 64.0F, 64U, 64U, 1.0F, 1.0F},
        noCanonical, noPreview, false, false, [] { return true; }) ==
        SurfaceProviderDisposition::kCommitted);
    assert(pair.surfaces().activeProvider() == mainProvider);
    assert(pair.previewSurfaces()->activeProvider() == overlayProvider);
    assert(mainProvider->generation() == mainBefore.surfaceGeneration.value() + 1U);
    assert(overlayProvider->generation() == overlayBefore.surfaceGeneration.value() + 1U);

    // Admission can expire after both active providers have been resized.
    // Neither side may remain presentable with a stale generation.
    int checks = 0;
    assert(pair.updateSurfacePair({80.0F, 64.0F, 80U, 64U, 1.0F, 1.0F},
        noCanonical, noPreview, false, false, [&] { return ++checks < 2; }) ==
        SurfaceProviderDisposition::kStaleFrame);
    assert(!pair.surfaces().lifecycle().available());
    assert(!pair.previewSurfaces()->lifecycle().available());
    return 0;
}
