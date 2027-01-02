// Actual Render startup work regression. Full coverage eligibility stays intact.
#define main settledPriorCanonicalMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "canvas/ink/brush_package_catalog.hpp"
#include "navigation_ink_scene.hpp"
#include <array>
#include <chrono>
#include <set>
#include <thread>
#include "../src/skia_navigation_tiles.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
namespace {
testing::NavigationInkScene zoomSources(unsigned count, bool masked, bool local=false){
 std::vector<semantic::ObjectRecord> result;
 for(unsigned line=0;line<count;++line){semantic::ObjectRecord object;object.id=ObjectId::fromUint64(500+line);object.kind=semantic::ObjectKind::kVectorStroke;object.kind_version=3;
  semantic::CompactStrokeContent content;content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;content.stroke.seed=line+42;
  if (local) {
   // Only the last short stroke reaches beyond the retained right edge.
   const double x = line + 1 == count ? 1190 : 600;
   content.stroke.knots = {{x,400,32768},{x+20,400,32768}};
  } else for(unsigned i=0;i<=1600;++i){const auto t=double(i)/1600;content.stroke.knots.push_back({600+900*std::sin(4*3.141592653589793*t),400+line*4+600*std::sin(6*3.141592653589793*t),32768});}
  object.content=content;if(masked)object.erase_masks={{ObjectId::fromUint64(800+line),semantic::SweptCircleMask{{{{{430,150},16},{{430,534},16},{430,278},{430,406}}}}}};
  result.push_back(std::move(object));
 }return {std::move(result), 1};
}
FramePlan startupPlan(SkiaSurfaceProvider& target,const std::vector<ReferenceTraversalEntry>& entries,unsigned dpr){
 FrameState frame{ViewId{1},CameraState{{600,400},1,0,CameraGeneration{1}},{0,0,1200,800},{1200,800,1200*dpr,800*dpr,float(dpr),1},semantic::SemanticGeneration{1},SceneRevision{1},SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{1},{0,0,1200,800}};
 ReferenceDrawList draw{frame};draw.viewportClip={0,0,1200,800};draw.entries=entries;return FramePlan{frame,std::move(draw)};
}
void highDensityInsertedInk(SkiaSurfaceProvider& target, bool raster) {
    constexpr unsigned dpr = 4, width = 420, height = 144;
    require(target.resize(width * dpr, height * dpr).code == BackendSubmissionCode::kAccepted,
            "high density ink target");
    auto ink = [&](unsigned id, bool longStroke) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(id);
        object.kind = semantic::ObjectKind::kVectorStroke;
        object.kind_version = 3;
        semantic::CompactStrokeContent content;
        content.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
        content.stroke.config.size = 24;
        content.stroke.seed = id;
        content.stroke.knots = longStroke
            ? std::vector<foundation::InkKnot>{{48, 55, 32768}, {190, 90, 32768}, {336, 55, 32768}}
            : std::vector<foundation::InkKnot>{{18, 25, 32768}, {48, 25, 32768}};
        if (raster && longStroke) {
            // Software patches have an 8 Ki-pixel cap. Keep a separate DPR4
            // raster witness and preserve the original wide Metal stroke.
            content.stroke.config.size = 6;
            content.stroke.knots = {{100,75,32768}, {110,76,32768}, {120,75,32768}};
        }
        object.content = content;
        auto scene = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{id});
        return ReferenceTraversalEntry{scene.records.front(), true, CompactStrokeReferenceCommand{content}};
    };
    auto plan = [&](unsigned generation, std::vector<ReferenceTraversalEntry> entries) {
        const FrameState frame{ViewId{1}, {{width/2, height/2}, 1, 0, CameraGeneration{1}}, {0,0,width,height},
            {width,height,width*dpr,height*dpr,dpr,1}, semantic::SemanticGeneration{generation}, SceneRevision{generation},
            SurfaceGeneration{target.generation()}, MetricsGeneration{1}, FrameId{generation}, {0,0,width,height}};
        ReferenceDrawList draw{frame};
        draw.viewportClip = frame.viewportClip;
        draw.entries = std::move(entries);
        return FramePlan{frame, std::move(draw)};
    };
    const auto old = ink(1, false), added = ink(2, true);
    const auto before = plan(1, {old}), after = plan(2, {old,added});
    SkiaRenderer renderer;
    const auto original = renderer.renderFrame(target, before);
    require(original.code == BackendSubmissionCode::kAccepted, "high density canonical source");
    const auto pixels = [&] {
        std::vector<std::uint8_t> result(width * height * dpr * dpr * 4);
        require(target.readbackRgba(result).code == BackendSubmissionCode::kAccepted, "DPR4 raster readback");
        return result;
    };
    const auto previous = raster ? pixels() : std::vector<std::uint8_t>{};
    renderer.noteIndependentInkInsert(added.record.objectId, added.record.worldBounds, 1, 1, 2, 2);
    const NavigationSourceQuery noRepair = [](const auto&, auto&, auto&) { return false; };
    const auto result = renderer.renderNavigation(target, {1,0,0}, after.frame, noRepair, false, nullptr, {}, &after);
    require(result.code == BackendSubmissionCode::kAccepted && renderer.navigationWork().presented &&
            renderer.navigationWork().retainedFraction > .999, "DPR4 ink waited for regional repair");
    if (raster) {
        const auto current = pixels();
        const auto index = (75 * dpr * width * dpr + 110 * dpr) * 4;
        require(!std::equal(previous.begin() + index, previous.begin() + index + 4, current.begin() + index),
                "DPR4 retained the old frame without drawing the inserted stroke");
    }
}

// Count the coarse grid's subregions that can actually expose new pixels.
// A stroke crossing several regions is allowed one visit in each, never a
// replay of every source for each strip within the same region.
unsigned exposedRegions(const FrameState& frame, float scale, int level) {
    const auto& old = frame.worldViewport;
    const auto dx = 600 * (1 - scale), dy = 400 * (1 - scale);
    const foundation::WorldRect visible{-dx/scale,-dy/scale,(1200-dx)/scale,(800-dy)/scale};
    TileGrid grid;
    int coarse = level - 1;
    const auto span = std::max(visible.right-visible.left, visible.bottom-visible.top);
    while (std::ldexp(256., -coarse) < span) --coarse;
    unsigned count = 0;
    for (auto key : grid.coverage(visible, coarse, 4)) {
        for (unsigned i=1; i<=16; ++i) {
            key.region = static_cast<std::uint8_t>(i);
            const auto area = grid.bounds(key);
            if (area.intersects(visible) && (area.left < old.left || area.top < old.top ||
                area.right > old.right || area.bottom > old.bottom)) ++count;
        }
    }
    return count;
}

void runStartup(SkiaSurfaceProvider& target, unsigned dpr, unsigned count, bool masked,
                nlohmann::json& rows, bool local=false) {
    require(target.resize(1200*dpr,800*dpr).code == BackendSubmissionCode::kAccepted,"startup target");
    const auto scene = zoomSources(count, masked, local);
    const auto plan = startupPlan(target, scene.entries(), dpr);
    SkiaRenderer renderer;
    for (unsigned attempt=0;;++attempt) {
        const auto result = renderer.renderFrame(target, plan);
        if (result.code == BackendSubmissionCode::kAccepted) break;
        require(attempt < 1024 && result.code == BackendSubmissionCode::kRetry,"startup canonical setup");
    }

    std::set<std::array<float,4>> regions;
    std::set<ObjectId> sources;
    std::size_t visits = 0;
    const NavigationSourceQuery query = [&](const foundation::WorldRect& region,
            std::vector<ReferenceTraversalEntry>& entries, NavigationSourceDiagnostics& stamp) {
        if (!scene.query(plan.frame, region, entries, stamp)) return false;
        require(regions.insert({region.left,region.top,region.right,region.bottom}).second,
                "repeated the same exposure query");
        std::set<ObjectId> inRegion;
        for (const auto& entry : entries) {
            require(inRegion.insert(entry.record.objectId).second, "duplicated stroke in exposure query");
            sources.insert(entry.record.objectId);
        }
        visits += entries.size();
        return true;
    };
    const auto canonical = renderer.submissionCount(), beforePresents = target.presentCount();
    const auto scale = float(std::pow(.5,1./24));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    NavigationWork work;
    unsigned turns = 0, waits = 0;
    do {
        const auto throttles = work.gpuThrottles;
        const auto result = renderer.renderNavigation(target, {scale,600*(1-scale),400*(1-scale)},
                                                      plan.frame, query, false, nullptr, {}, &plan);
        require(result.code == BackendSubmissionCode::kAccepted, "startup navigation returned failure");
        work = renderer.navigationWork();
        ++turns;
        if (work.presented) break;
        require(target.presentCount() == beforePresents, "unqualified exposure presented");
        if (work.gpuThrottles != throttles) {
            ++waits;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    } while (turns - waits < 64 && std::chrono::steady_clock::now() < deadline);

    const auto limit = exposedRegions(plan.frame, scale, work.selectedLevel);
    rows.push_back({{"count",count},{"masked",masked},{"local",local},{"dpr",dpr},
        {"first_opportunity",turns},{"gpu_waits",waits},{"exposed_regions",limit},
        {"unique_sources",sources.size()},{"source_visits",visits},{"source_steps",work.sourceSteps},
        {"gpu_contours",work.gpuContourPrimitives},{"cpu_coarse_starts",work.coarseMaskStarts},
        {"initializations",work.initializations},{"queries",work.queries},
        {"tested",work.contourPrimitivesTested},{"drawn",work.contourPrimitivesDrawn},
        {"tiles",work.tilesBuilt},{"budget_bytes",work.retainedBytes}});
    std::cout << rows.back().dump() << std::endl;
    require(work.presented && work.coverageComplete && target.presentCount() == beforePresents+1,
            "startup failed to present complete coverage");
    require(renderer.submissionCount() == canonical,"navigation created canonical receipt");
    require(!regions.empty() && regions.size() <= limit && work.sourceSteps == visits,
            "exposure repeated a region or replayed its sources");
    require(sources.size() == (local ? 1 : count) && visits <= limit * sources.size(),
            "exposure ignored spatial filtering");
    require(work.contourPrimitivesDrawn > 0 && work.contourPrimitivesDrawn <= work.contourPrimitivesTested,
            "invalid exposure contour work");
#if defined(__APPLE__)
    const auto acquired = target.acquire();
    require(acquired.code == SkiaSurfaceAcquireCode::kAcquired,"startup GPU check");
    const bool gpu = acquired.frame.surface->recordingContext() != nullptr;
    target.release();
    if (gpu && !masked) require(work.gpuContourPrimitives > 0 && work.coarseMaskStarts == 0,
                                "PREPARED_UNMASKED_COARSE_EXCLUDED_FROM_GPU");
#endif
}

std::vector<std::uint8_t> readAll(SkiaSurfaceProvider& target,unsigned dpr){std::vector<std::uint8_t> bytes(1200*800*dpr*dpr*4);require(target.readbackRgba(bytes).code==BackendSubmissionCode::kAccepted,"full navigation pixels");return bytes;}

void zoomRevealsConnector(SkiaSurfaceProvider& target, unsigned dpr) {
    require(target.resize(1200 * dpr, 800 * dpr).code == BackendSubmissionCode::kAccepted,
            "connector zoom surface");
    semantic::ObjectRecord connector;
    connector.id = ObjectId::fromUint64(851);
    connector.kind = semantic::ObjectKind::kConnector;
    connector.kind_version = 1;
    semantic::ConnectorContent path;
    path.start.value = semantic::FreePointEndpoint{{1240, 400}};
    path.end.value = semantic::FreePointEndpoint{{1350, 400}};
    connector.content = path;
    connector.properties.entries = {{0x101U, semantic::StrokeStyleValue{
        semantic::SolidStroke{{.2F, .3F, .7F, 1}, 24}}}};
    auto projected = projectRuntimeScene({&connector, 1}, semantic::SemanticGeneration{1});
    const ReferenceTraversalEntry entry{projected.records.front(), true, ConnectorReferenceCommand{path}};
    require(entry.record.worldBounds.left > 1200, "connector must start outside the retained view");

    SkiaRenderer renderer;
    const auto settled = startupPlan(target, {}, dpr);
    require(renderer.renderFrame(target, settled).code == BackendSubmissionCode::kAccepted,
            "settle before exposing connector");
    const auto canonical = renderer.submissionCount();
    const auto presents = target.presentCount();
    const NavigationSourceQuery query = [&](const foundation::WorldRect& region,
                                            std::vector<ReferenceTraversalEntry>& entries,
                                            NavigationSourceDiagnostics& diagnostics) {
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = 1;
        diagnostics.sceneRevision = 1;
        if (entry.record.worldBounds.intersects(region)) entries.push_back(entry);
        return true;
    };
    const CanonicalViewportTransform zoomOut{.75F, 150, 100};
    for (unsigned attempt = 0; attempt < 64 && !renderer.navigationWork().coverageComplete; ++attempt) {
        const auto result = renderer.renderNavigation(target, zoomOut, settled.frame, query,
                                                       false, nullptr, {}, nullptr, true);
        require(result.code == BackendSubmissionCode::kAccepted,
                "navigation declined a visible connector on cold zoom");
        require(target.presentCount() == presents && !renderer.navigationWork().presented,
                "preparing navigation must not change the displayed frame");
    }
    require(renderer.navigationWork().coverageComplete, "prewarm must cover the newly exposed connector");
    require(renderer.renderNavigation(target, zoomOut, settled.frame, query).code == BackendSubmissionCode::kAccepted,
            "submit prepared connector navigation");
    const auto work = renderer.navigationWork();
    require(work.presented && work.coverageComplete, "connector must appear in complete navigation feedback");
    require(renderer.submissionCount() == canonical, "connector feedback must not publish a canonical receipt");
    const auto pixels = readAll(target, dpr);
    const auto channelAt = [&](unsigned x, unsigned y, unsigned channel) {
        return pixels[((y * dpr) * 1200 * dpr + x * dpr) * 4 + channel];
    };
    require(channelAt(1120, 400, 0) < 130 && channelAt(1120, 400, 2) > 150,
            "connector shaft missing from newly exposed pixels");
    require(channelAt(1120, 436, 0) == 255, "connector painted past its support");
}

sk_sp<SkSurface> coldCoarseReference(SkiaSurfaceProvider& provider,const std::vector<ReferenceTraversalEntry>& entries,
    const CanonicalViewportTransform& camera,unsigned dpr,const sk_sp<SkImage>& retained){
 auto acquired=provider.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"oracle target context");
 auto result=acquired.frame.surface->makeSurface(acquired.frame.surface->imageInfo());provider.release();require(bool(result),"oracle full surface");result->getCanvas()->clear(SK_ColorWHITE);
 const foundation::WorldRect visible{-camera.translationX/camera.scale,-camera.translationY/camera.scale,(1200-camera.translationX)/camera.scale,(800-camera.translationY)/camera.scale};
 TileGrid grid;int coarse=int(std::ceil(std::log2(camera.scale*dpr)))-1;while(std::ldexp(256.,-coarse)<std::max(visible.right-visible.left,visible.bottom-visible.top))--coarse;
 const auto keys=grid.coverage(visible,coarse,256);const auto density=std::ldexp(1.F,coarse);
 // Full cold source surfaces at the same absolute tile/grid and density.
 // No partial job regions, cache or old tile validity participates here.
 for(auto key:keys){auto b=grid.bounds(key);auto material=result->makeSurface(result->imageInfo().makeWH(260,260));auto coverage=result->makeSurface(SkImageInfo::MakeN32Premul(260,260));material->getCanvas()->clear(SK_ColorTRANSPARENT);material->getCanvas()->translate(2-b.left*density,2-b.top*density);material->getCanvas()->scale(density,density);
  for(const auto& entry:entries){if(const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&entry.command)){auto* c=coverage->getCanvas();c->resetMatrix();c->clear(SK_ColorBLACK);c->setMatrix(material->getCanvas()->getTotalMatrix());const auto& t=entry.record.transform;c->concat(SkMatrix::MakeAll(t.a,t.c,t.tx,t.b,t.d,t.ty,0,0,1));drawCompactCoverageToSkCanvas(*c,compact->content.get().stroke.config,compact->content.get().stroke.knots);if(!entry.record.eraseMasks.empty())drawEraseMasksToSkCanvas(*c,entry);
    auto* m=material->getCanvas();m->save();m->concat(SkMatrix::MakeAll(t.a,t.c,t.tx,t.b,t.d,t.ty,0,0,1));compositeCompactCoverageToSkCanvas(*m,*coverage->makeImageSnapshot(),compact->content.get().stroke.config,compact->content.get().stroke.seed);m->restore();
   }else {auto* m=material->getCanvas();m->save();const auto& t=entry.record.transform;m->concat(SkMatrix::MakeAll(t.a,t.c,t.tx,t.b,t.d,t.ty,0,0,1));drawValidatedIsolatedEntryToSkCanvas(*m,entry,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr);m->restore();}}
  const auto l=std::max(b.left,visible.left),t=std::max(b.top,visible.top),rr=std::min(b.right,visible.right),bb=std::min(b.bottom,visible.bottom);
  const auto src=SkRect::MakeLTRB((l-b.left)*density+2,(t-b.top)*density+2,(rr-b.left)*density+2,(bb-b.top)*density+2);
  const auto dst=SkRect::MakeLTRB((l*camera.scale+camera.translationX)*dpr,(t*camera.scale+camera.translationY)*dpr,(rr*camera.scale+camera.translationX)*dpr,(bb*camera.scale+camera.translationY)*dpr);
  result->getCanvas()->drawImageRect(material->makeImageSnapshot(),src,dst,SkSamplingOptions(SkFilterMode::kLinear),nullptr,SkCanvas::kFast_SrcRectConstraint);
 }
 if(retained){auto* c=result->getCanvas();c->save();c->clipRect(SkRect::MakeLTRB(camera.translationX*dpr,camera.translationY*dpr,(1200*camera.scale+camera.translationX)*dpr,(800*camera.scale+camera.translationY)*dpr));c->drawColor(SK_ColorWHITE,SkBlendMode::kSrc);c->translate(camera.translationX*dpr,camera.translationY*dpr);c->scale(camera.scale,camera.scale);c->drawImage(retained,0,0,SkSamplingOptions(SkFilterMode::kLinear));c->restore();}
 return result;
}
void pixelGuards(SkiaSurfaceProvider& target,SkiaSurfaceProvider& cold,SkiaSurfaceProvider& finalReference,unsigned dpr,bool gpu){
 auto entries=zoomSources(1,true).entries();auto content=std::get<CompactStrokeReferenceCommand>(entries[0].command).content.get();content.stroke.config.opacity=.55;content.stroke.config.color={.12,.2,.5,1};content.stroke.config.family=foundation::InkFamily::kMarker;content.stroke.config.markerAngle=.7;content.stroke.config.markerFlatness=.25;entries[0].record.content=content;entries[0].command=CompactStrokeReferenceCommand{content};
 semantic::ObjectRecord background; background.id=ObjectId::fromUint64(900);background.kind=semantic::ObjectKind::kShape;background.kind_version=1;background.content=semantic::ShapeContent{1,3000,2200};background.transform.tx=-900;background.transform.ty=-700;background.properties.entries={{0x100U,semantic::FillStyleValue{semantic::SolidFill{{.3F,.7F,.4F,1}}}}};
 auto projected=projectRuntimeScene({&background,1},semantic::SemanticGeneration{1});ReferenceTraversalEntry backdrop{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(background.content)}};
 auto foreground=backdrop;foreground.record.objectId=ObjectId::fromUint64(901);foreground.record.transform.tx=560;foreground.record.transform.ty=0;foreground.record.content=semantic::ShapeContent{1,40,800};foreground.command=ShapeReferenceCommand{std::get<semantic::ShapeContent>(foreground.record.content.get())};foreground.record.properties.entries={{0x100U,semantic::FillStyleValue{semantic::SolidFill{{.8F,.3F,.2F,1}}}}};
 entries.insert(entries.begin(),backdrop);entries.push_back(foreground);
 require(target.resize(1200*dpr,800*dpr).code==BackendSubmissionCode::kAccepted&&cold.resize(1200*dpr,800*dpr).code==BackendSubmissionCode::kAccepted&&finalReference.resize(1200*dpr,800*dpr).code==BackendSubmissionCode::kAccepted,"pixel providers");
 const auto current=startupPlan(target,entries,dpr);SkiaRenderer renderer;
 for(unsigned i=0;;++i){auto r=renderer.renderFrame(target,current);if(r.code==BackendSubmissionCode::kAccepted)break;require(i<512,"pixel canonical setup");}
 auto oldAcquire=target.acquire();auto oldImage=oldAcquire.frame.surface->makeImageSnapshot();target.release();const auto old=readAll(target,dpr);const auto receipts=renderer.submissionCount();
 NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out,NavigationSourceDiagnostics& stamp){out=entries;stamp.sceneStamped=true;stamp.semanticGeneration=1;stamp.sceneRevision=1;return true;};
 std::vector<CanonicalViewportTransform> cameras{{float(std::pow(.5,1./24)),float(600*(1-std::pow(.5,1./24))),float(400*(1-std::pow(.5,1./24)))}};
 for(const auto camera:cameras){
  auto expectedSurface=coldCoarseReference(cold,entries,camera,dpr,oldImage);std::vector<std::uint8_t> expected(1200*800*dpr*dpr*4);auto info=SkImageInfo::Make(1200*dpr,800*dpr,kRGBA_8888_SkColorType,kPremul_SkAlphaType);require(expectedSurface->readPixels(info,expected.data(),1200*dpr*4,0,0),"independent full grid read");
  for(unsigned i=0;i<256;++i){const auto previous=target.presentCount();const auto throttles=renderer.navigationWork().gpuThrottles;
   auto r=renderer.renderNavigation(target,camera,current.frame,query);require(r.code==BackendSubmissionCode::kAccepted,"pixel navigation");const auto work=renderer.navigationWork();
   require(work.gpuContourPrimitives<=1000000,"invalid contour accounting");
   if(target.presentCount()>previous){require(work.coverageComplete,"incomplete navigation presented");const auto actual=readAll(target,dpr);
    unsigned changed=0,maxDelta=0;for(std::size_t p=0;p<actual.size();++p){const auto delta=unsigned(std::abs(int(actual[p])-int(expected[p])));changed+=delta>0;maxDelta=std::max(maxDelta,delta);}std::cout<<"samegrid comparison dpr="<<dpr<<" gpu="<<gpu<<" changedchannels="<<changed<<" max="<<maxDelta<<std::endl;
    for(std::size_t p=0;p<actual.size();++p)if(std::abs(int(actual[p])-int(expected[p]))>2){
      std::cerr<<"qualified grid/retained mismatch dpr="<<dpr<<" channel="<<p<<" actual="<<unsigned(actual[p])<<" expected="<<unsigned(expected[p])<<std::endl;
      require(false,"complete scaled viewport differs from independent cold-grid+sharp retained composition");}
   }else require(!work.presented,"present flag without provider");
   if(work.presented)break;
   if(work.gpuThrottles!=throttles)std::this_thread::sleep_for(std::chrono::milliseconds(1));
   require(i<255,"pixel navigation incomplete");
  }
  require(renderer.submissionCount()==receipts,"navigation generated canonical receipt");
 }
 const auto camera=cameras.back();auto frame=current.frame;ReferenceDrawList draw{frame};draw.entries=entries;draw.viewportClip={0,0,1200,800};draw.worldToView={camera.scale,0,0,camera.scale,camera.translationX,camera.translationY};FramePlan final{frame,std::move(draw)};
 RenderCacheOptions disabled;disabled.enabled=false;SkiaRenderer direct;direct.setRenderCacheOptions(disabled);
 for(unsigned i=0;;++i){auto r=renderer.renderFrame(target,final);if(r.code==BackendSubmissionCode::kAccepted)break;require(i<256,"final exact converge");}
 auto refFrame=startupPlan(finalReference,entries,dpr);ReferenceDrawList refDraw{refFrame.frame};refDraw.entries=entries;refDraw.viewportClip={0,0,1200,800};refDraw.worldToView={camera.scale,0,0,camera.scale,camera.translationX,camera.translationY};FramePlan independent{refFrame.frame,std::move(refDraw)};require(direct.renderFrame(finalReference,independent).code==BackendSubmissionCode::kAccepted,"final independent Direct");const auto actual=readAll(target,dpr),expected=readAll(finalReference,dpr);
 if(!gpu)require(actual==expected,"final exact Raster changed pixels");
 else {unsigned bad=0;for(std::size_t i=0;i<actual.size();++i)bad+=std::abs(int(actual[i])-int(expected[i]))>2;require(!bad,"final exact GPU prepared changed Direct pixels");}
 std::cout<<"pixel guards DPR"<<dpr<<" gpu="<<gpu<<" complete/masks/opacity/shapes/finalDirect\n";
}

}
int main(int argc,char** argv){try{nlohmann::json rows=nlohmann::json::array();
 if(argc==2&&std::string_view(argv[1])=="--connector"){RasterSkiaSurfaceProvider target;zoomRevealsConnector(target,1);return 0;}
 if(argc==2 && std::string_view(argv[1])=="--high-density-ink-raster"){
    RasterSkiaSurfaceProvider target;
    highDensityInsertedInk(target,true);
    return 0;
 }
#if defined(__APPLE__)
 const auto pool=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"Metal context");NativeMetalTarget target(completion);
 if(argc==2 && std::string_view(argv[1])=="--high-density-ink"){highDensityInsertedInk(target,false);return 0;}
 runStartup(target,2,1,false,rows);runStartup(target,2,3,true,rows);runStartup(target,2,2,false,rows,true);NativeMetalTarget cold(completion),reference(completion);for(unsigned dpr:{1U,2U,4U})pixelGuards(target,cold,reference,dpr,true);(void)pool;
#else
 RasterSkiaSurfaceProvider target;runStartup(target,2,1,false,rows);runStartup(target,2,3,true,rows);runStartup(target,2,2,false,rows,true);
#endif
 RasterSkiaSurfaceProvider raster,coldRaster,refRaster;pixelGuards(raster,coldRaster,refRaster,1,false);
 if(argc>1)std::ofstream(argv[1])<<rows.dump(2)<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
