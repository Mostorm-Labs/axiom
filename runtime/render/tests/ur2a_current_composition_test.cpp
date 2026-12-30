#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "../src/skia_navigation_tiles.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "object_store_mutator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include <cassert>
#include <cstdio>
using namespace canvas;
using namespace canvas::render;
namespace canvas::render::internal {
struct ContinuousZoomProbe {
    static void slowFirstContour(SkiaNavigationTiles& tiles) {
        using Stage = SkiaNavigationTiles::Checkpoint;
        tiles.checkpointCosts_[unsigned(Stage::CompactFinish)].observe(4000);
    }
};
}
namespace {
struct Fixture {
 semantic::ReferenceObjectStore store;
 RuntimeScene scene;
 std::vector<ObjectId> ids;
 Fixture(){
  for(unsigned i=1;i<=2;++i){
   semantic::ObjectRecord r;r.id=ObjectId::fromUint64(i);r.kind=semantic::ObjectKind::kVectorStroke;r.kind_version=3;
   semantic::CompactStrokeContent c;const auto brush=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4);assert(brush);
   c.stroke.config=*brush.package.compactConfig;c.stroke.config.size=28;c.stroke.config.opacity=.5;
   c.stroke.config.color={.1,.2,.7,1};c.stroke.seed=42;
   for(unsigned k=0;k<40;++k)c.stroke.knots.push_back({20.+k*5.,65.+i*5.,40000});
   r.content=std::move(c);r.placement.order_key=semantic::OrderKey({std::uint8_t(i)});
   if(i==2)r.transform={1,.12,.06,1,3,5};
   semantic::VectorPathGeometry path;path.commands={semantic::MoveTo{{88,20}},semantic::LineTo{{108,20}},semantic::LineTo{{108,115}},semantic::LineTo{{88,115}},semantic::ClosePath{}};
   r.erase_masks={{ObjectId::fromUint64(70+i),semantic::FilledPathMask{std::move(path)}}};
   assert(semantic::internal::ObjectStoreMutator::insertFresh(store,r));ids.push_back(r.id);
  }
  assert(scene.replace({store,semantic::SemanticGeneration{2}}));
 }
 FrameState frame(unsigned dpr,std::uint64_t surface)const{
  return {ViewId{1},CameraState{{128,64},1,0,CameraGeneration{2}},{0,0,256,128},
    {256,128,256*dpr,128*dpr,float(dpr),1},semantic::SemanticGeneration{2},SceneRevision{2},
    SurfaceGeneration{surface},MetricsGeneration{1},FrameId{2},{0,0,256,128}};
 }
 ReferenceDrawList references(const FrameState& f)const{
  VisibilityResult v{.sceneGeneration=f.sceneGeneration,.sceneReadToken=f.sceneReadToken,.queryWorldRect=f.worldViewport,.candidatesExamined=ids.size(),.visibleRecords=ids.size(),.backToFront=ids};
  const auto r=DirectReferenceSource::buildNavigation(f,v,scene);assert(r);assert(r.value().canonicalBytes.empty());return r.value();
 }
};
std::vector<std::uint8_t> oracle(const FramePlan& p){
 const auto& m=p.frame.metrics;const auto info=SkImageInfo::Make(m.physicalWidth,m.physicalHeight,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
 auto s=SkSurfaces::Raster(info);assert(s);assert(internal::drawReferencePlanToSkCanvas(*s->getCanvas(),p).code==BackendSubmissionCode::kAccepted);
 std::vector<std::uint8_t> pixels(m.physicalWidth*m.physicalHeight*4);assert(s->readPixels(info,pixels.data(),m.physicalWidth*4,0,0));return pixels;
}

void coldContourEstimateCannotStarveTheNextStroke() {
    Fixture fixture;
    RasterSkiaSurfaceProvider target;
    assert(target.resize(256, 128).code == BackendSubmissionCode::kAccepted);
    const auto frame = fixture.frame(1, target.generation());
    const auto refs = fixture.references(frame);
    const NavigationSourceQuery query = [&](const auto&, auto& entries, NavigationSourceDiagnostics& d) {
        entries = refs.entries;
        d.sceneStamped = true;
        d.semanticGeneration = 2;
        d.sceneRevision = 2;
        return true;
    };
    internal::SkiaNavigationTiles tiles;
    auto budget = std::make_shared<resources::ResourceBudgetManager>();
    RenderCacheOptions options;
    const auto advance = [&] {
        auto result = tiles.render(target, {1, 0, 0}, frame, query, 1, options, budget);
        assert(result.code == BackendSubmissionCode::kAccepted);
    };
    // Stop after the first masked source, then reproduce an expensive cold finish.
    options.navigationMaxSteps = 1;
    for (unsigned i = 0; i < 32 && tiles.work.sourceSteps == 0; ++i) advance();
    assert(tiles.work.sourceSteps == 1 && target.presentCount() == 0);
    internal::ContinuousZoomProbe::slowFirstContour(tiles);
    options.navigationMaxSteps = 64;
    options.navigationMicroseconds = 0;
    for (unsigned i = 0; i < 4; ++i) advance();
    assert(tiles.work.sourceSteps == 1 && target.presentCount() == 0);
    options.navigationMicroseconds = 2000;
    for (unsigned i = 0; i < 32 && !tiles.work.presented; ++i) advance();
    assert(tiles.work.presented && tiles.work.coverageComplete && target.presentCount() == 1);
}
}
int main(){
 coldContourEstimateCannotStarveTheNextStroke();
 for(unsigned dpr:{1U,2U,4U}){
  Fixture fixture;RasterSkiaSurfaceProvider provider;assert(provider.resize(256*dpr,128*dpr).code==BackendSubmissionCode::kAccepted);
  const auto frame=fixture.frame(dpr,provider.generation());const auto refs=fixture.references(frame);
  foundation::DocumentBackground background;background.color={.3F,.5F,.4F,1};
  const auto plan=FramePlanBuilder::build(frame,refs,background);assert(plan);
  SkiaRenderer renderer;
  const NavigationSourceQuery query=[&](const auto&,auto& entries,NavigationSourceDiagnostics& d){entries=refs.entries;d.sceneStamped=true;d.semanticGeneration=2;d.sceneRevision=2;return true;};
  {
    SkiaRenderer retained;
    assert(retained.renderFrame(provider, plan.value()).code == BackendSubmissionCode::kAccepted);
    const NavigationBackdrop backdrop{plan.value().background, plan.value().colorMode};
    const auto navigate = [&](const FrameState& current, const NavigationBackdrop& policy) {
        return retained.renderNavigation(provider, {1,0,0}, current, query, false, nullptr, {},
                                         nullptr, false, nullptr, {}, nullptr, &policy).code;
    };
    assert(navigate(frame, backdrop) == BackendSubmissionCode::kAccepted);
    assert(retained.navigationWork().presented);
    // Compare the same camera and selection with and without a fresh plan.
    // The overlay belongs to the current pose, outside the cached pixels.
    const FrameState zoomed{frame.viewId, {{128,64},2,0,CameraGeneration{3}}, {64,32,192,96},
        frame.metrics, frame.sceneGeneration, frame.sceneReadToken, frame.surfaceGeneration,
        frame.metricsGeneration, FrameId{3}, frame.viewportClip};
    EditingOverlay overlay(zoomed);
    EditingOverlayInput selected{};
    selected.selectedObject = fixture.ids.front();
    selected.worldBounds = {90,50,140,82};
    selected.selected = true;
    assert(overlay.update(selected));
    const auto zoomPlan = FramePlanBuilder::build(zoomed, fixture.references(zoomed), background);
    assert(zoomPlan);
    const auto pixels = [&](bool reuse) {
        SkiaRenderer other;
        assert(other.renderFrame(provider, plan.value()).code == BackendSubmissionCode::kAccepted);
        const auto status = other.renderNavigation(provider, {2,-128,-64}, zoomed, query, false,
            &overlay, {}, reuse ? nullptr : &zoomPlan.value(), false, nullptr, {}, nullptr,
            reuse ? &backdrop : nullptr);
        assert(status.code == BackendSubmissionCode::kAccepted && other.navigationWork().presented);
        std::vector<std::uint8_t> rgba(256*dpr*128*dpr*4);
        assert(provider.readbackRgba(rgba).code == BackendSubmissionCode::kAccepted);
        return rgba;
    };
    assert(pixels(false) == pixels(true));
    const auto count = provider.presentCount();
    auto changed = backdrop;
    changed.background.color[1] = .2F;
    assert(navigate(frame, changed) != BackendSubmissionCode::kAccepted);
    changed = backdrop;
    changed.colorMode = foundation::BoardColorMode::kDark;
    assert(navigate(frame, changed) != BackendSubmissionCode::kAccepted);
    const FrameState edited{frame.viewId,frame.camera,frame.worldViewport,frame.metrics,
        frame.sceneGeneration,SceneRevision{3},frame.surfaceGeneration,frame.metricsGeneration,
        frame.frameId,frame.viewportClip};
    assert(navigate(edited, backdrop) != BackendSubmissionCode::kAccepted);
    retained.invalidatePresentationResources();
    assert(navigate(frame, backdrop) != BackendSubmissionCode::kAccepted);
    assert(provider.presentCount() == count);
  }
  bool presented=false;
  for(unsigned i=0;i<8192&&!presented;++i){const auto r=renderer.renderNavigation(provider,{1,0,0},frame,query,false,nullptr,{},&plan.value());assert(r.code!=BackendSubmissionCode::kRejected);presented=renderer.navigationWork().presented;}
  assert(presented);const auto before=provider.presentCount();
  // A different plan identity cannot certify these pixels, even on the same GPU target.
  auto wrong=FramePlan{FrameState{ViewId{999},frame.camera,frame.worldViewport,frame.metrics,frame.sceneGeneration,frame.sceneReadToken,frame.surfaceGeneration,frame.metricsGeneration,frame.frameId,frame.viewportClip},refs,background};
  assert(renderer.renderNavigation(provider,{1,0,0},frame,query,false,nullptr,{},&wrong).code!=BackendSubmissionCode::kAccepted);
  assert(provider.presentCount()==before);
  for(bool transparent:{false,true}){
   const auto p=FramePlanBuilder::build(frame,refs,background,transparent,true);assert(p);SkiaRenderer independent;RenderCacheOptions noCache;noCache.enabled=false;independent.setRenderCacheOptions(noCache);
   assert(independent.renderFrame(provider,p.value()).code==BackendSubmissionCode::kAccepted);
   std::vector<std::uint8_t> actual(256*dpr*128*dpr*4);assert(provider.readbackRgba(actual).code==BackendSubmissionCode::kAccepted);assert(actual==oracle(p.value()));
   if(transparent){const auto count=provider.presentCount();assert(renderer.renderNavigation(provider,{1,0,0},frame,query,false,nullptr,{},&p.value()).code!=BackendSubmissionCode::kAccepted);assert(provider.presentCount()==count);}
  }
  std::printf("{\"dpr\":%u,\"current_composition_without_exact\":true,\"independent_canonical_pixels\":true,\"transparent_and_wrong_frame_rejected\":true}\n",dpr);
 }
}
