#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/skia_surface_provider.hpp"
#include "../src/temporary_overlay_layout.hpp"

#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <vector>

int main() {
    using namespace canvas::render;
    RasterSkiaSurfaceProvider provider;
    assert(provider.describe().backend == RenderTargetBackend::kRaster);
    assert(provider.acquire().code == SkiaSurfaceAcquireCode::kUnavailable);
    assert(provider.resize(32U, 32U).code == BackendSubmissionCode::kAccepted);

    SkiaRenderer renderer;
    const canvas::ink::BrushPrimitive primitive{16.0F, 16.0F, 8.0F, 0.0F, 1.0F,
                                                canvas::ink::BrushRepresentation::kVector};
    assert(renderer.renderPrimitives(provider, {&primitive, 1U}, 1.0F, 0.0F, 0.0F).code ==
           BackendSubmissionCode::kAccepted);
    assert(renderer.submissionCount() == 1U);
    std::vector<std::uint8_t> pixels(32U * 32U * 4U);
    assert(provider.readbackRgba(pixels).code == BackendSubmissionCode::kAccepted);
    assert(provider.readbackCount() == 1U);
    assert(provider.cpuCopyCount() == 1U);
    auto acquired = provider.acquire();
    assert(acquired.code == SkiaSurfaceAcquireCode::kAcquired);
    assert(acquired.frame.surface != nullptr);
    assert(provider.present().code == BackendSubmissionCode::kAccepted);
    provider.release();
    // renderPrimitives owns the complete submit/present path; this explicit
    // present is a second presentation and must be observable.
    assert(provider.presentCount() == 2U);
    assert(provider.resize(64U, 64U).code == BackendSubmissionCode::kAccepted);
    assert(provider.acquire().frame.generation > acquired.frame.generation);
    provider.release();

    const FrameState frame{
        ViewId{1}, CameraState{canvas::foundation::WorldPoint{0.0F, 0.0F}, 1.0F, 0.0F,
                               CameraGeneration{1}},
        canvas::foundation::WorldRect{0.0F, 0.0F, 64.0F, 64.0F},
        SurfaceMetrics{64.0F, 64.0F, 64U, 64U, 1.0F, 1.0F},
        canvas::semantic::SemanticGeneration{1}, canvas::foundation::SceneRevision{1},
        SurfaceGeneration{1}, MetricsGeneration{1}, FrameId{1}};
    ReferenceDrawList drawList{
        frame, canvas::foundation::WorldRect{0.0F, 0.0F, 64.0F, 64.0F}, 0U, 0U,
        WorldToViewAffine{}, canvas::foundation::WorldRect{0.0F, 0.0F, 64.0F, 64.0F},
        {}, ReferenceTraversalDiagnostics{}, ReferenceDrawList::kCanonicalEncodingVersion,
        CanonicalByteOrder::kLittleEndian, {}, {}};
    const FrameState staleFrame{
        frame.viewId, frame.camera, frame.worldViewport, frame.metrics,
        frame.sceneGeneration, frame.sceneReadToken, SurfaceGeneration{2},
        frame.metricsGeneration, frame.frameId};
    FramePlan stalePlan{staleFrame, drawList};
    assert(renderer.renderFrame(provider, stalePlan).code == BackendSubmissionCode::kRejected);
    const FrameState backgroundFrame{
        frame.viewId, frame.camera, frame.worldViewport, frame.metrics,
        frame.sceneGeneration, frame.sceneReadToken, SurfaceGeneration{provider.generation()},
        frame.metricsGeneration, frame.frameId};
    ReferenceDrawList backgroundList{
        backgroundFrame, canvas::foundation::WorldRect{0,0,64,64}, 0U, 0U,
        WorldToViewAffine{}, canvas::foundation::WorldRect{0,0,64,64},
        {}, ReferenceTraversalDiagnostics{}, ReferenceDrawList::kCanonicalEncodingVersion,
        CanonicalByteOrder::kLittleEndian, {}, {}};
    canvas::foundation::DocumentBackground background;
    background.color = {0,0,1,1}; background.patternColor = {1,0,0,1};
    std::vector<std::uint8_t> backgroundPixels(64U*64U*4U);
    const auto renderBackground = [&] {
        const auto plan = FramePlanBuilder::build(backgroundFrame, backgroundList, background);
        assert(plan && renderer.renderFrame(provider, plan.value()).code == BackendSubmissionCode::kAccepted);
        assert(provider.readbackRgba(backgroundPixels).code == BackendSubmissionCode::kAccepted);
    };
    const auto red = [&](unsigned x,unsigned y) { return backgroundPixels[(y*64U+x)*4U]; };
    renderBackground();
    assert(red(12,12) == 0 && backgroundPixels[(12U*64U+12U)*4U+2U] == 255);
    const auto greenNear = [&](int x, int y) {
        for (int dy=-2; dy<=2; ++dy) for (int dx=-2; dx<=2; ++dx) {
            const auto i=(static_cast<unsigned>(y+dy)*64U+static_cast<unsigned>(x+dx))*4U;
            if (backgroundPixels[i]<90 && backgroundPixels[i+1]>180 && backgroundPixels[i+2]<90) return true;
        }
        return false;
    };
    auto oval=std::make_shared<TemporaryContour>();
    oval->ovalWidth=40; oval->ovalHeight=20; oval->transform.tx=10; oval->transform.ty=10;
    renderer.setTemporaryBounds({{10,10,50,30,0x00ee00,false,nullptr,oval},
                                 {4,40,20,54,0x00ee00,false,nullptr}});
    renderBackground();
    assert(greenNear(30,10) && !greenNear(10,10) && greenNear(4,47));
    const auto target=canvas::foundation::ObjectId::fromUint64(42);
    renderer.setTemporaryBounds({{10,10,50,30,0xee1122,false,nullptr,oval,target,0},
                                 {10,10,50,30,0x00ee00,false,nullptr,oval,target,1}});
    renderBackground();
    const auto pixelIs=[&](unsigned x,unsigned y,bool wantRed) {
        const auto i=(y*64U+x)*4U;
        return wantRed ? backgroundPixels[i]>180 && backgroundPixels[i+1]<90 && backgroundPixels[i+2]<90
                       : backgroundPixels[i]<90 && backgroundPixels[i+1]>180 && backgroundPixels[i+2]<90;
    };
    assert(pixelIs(30,9,true) && pixelIs(30,6,false));
    renderer.setTemporaryBounds({{10,10,50,30,0x00ee00,false,nullptr,oval,target,0}});
    renderBackground();assert(pixelIs(30,9,false));
    using canvas::render::internal::TemporaryLabelRequest;
    using canvas::render::internal::TemporaryLayoutRect;
    const std::vector<TemporaryLabelRequest> labels{{195,145,110,50,true},{200,150,110,50,true},
                                                     {205,155,110,50,true},{395,295,120,45,true}};
    const std::vector<TemporaryLayoutRect> tips{{192,142,213,166},{197,147,218,171},
                                                 {202,152,223,176},{392,292,400,300}};
    const auto placements=canvas::render::internal::placeTemporaryLabels(labels,tips,400,300);
    assert(placements==canvas::render::internal::placeTemporaryLabels(labels,tips,400,300));
    for (std::size_t i=0;i<placements.size();++i) {
        assert(placements[i]);const auto& a=*placements[i];
        assert(a.left>=0 && a.top>=0 && a.right<=400 && a.bottom<=300);
        for (const auto& tip:tips) assert(!canvas::render::internal::temporaryRectsIntersect(a,tip));
        for (std::size_t j=0;j<i;++j) assert(!canvas::render::internal::temporaryRectsIntersect(a,*placements[j]));
    }
    auto rotated=std::make_shared<TemporaryContour>();
    constexpr double q=0.7071067811865476;
    rotated->transform={q,q,-q,q,32-5*q,32-15*q};
    rotated->path.commands={canvas::semantic::MoveTo{{0,0}},canvas::semantic::LineTo{{20,0}},
                            canvas::semantic::LineTo{{20,10}},canvas::semantic::LineTo{{0,10}},canvas::semantic::ClosePath{}};
    renderer.setTemporaryBounds({{21,21,43,43,0x00ee00,false,nullptr,rotated}});
    renderBackground();
    assert(greenNear(36,28) && !greenNear(21,21));
    canvas::RuntimeSceneRecord vectorRecord;
    vectorRecord.kind=canvas::semantic::ObjectKind::kVectorPath;
    canvas::semantic::VectorPathContent vectorContent;
    vectorContent.geometry.commands={canvas::semantic::MoveTo{{10,10}},canvas::semantic::QuadTo{{30,0},{50,10}},
                                     canvas::semantic::LineTo{{50,30}},canvas::semantic::ClosePath{}};
    vectorRecord.content=vectorContent;
    auto vectorContour=std::make_shared<TemporaryContour>();
    vectorContour->nativeOutline=internal::makeTemporaryNativeOutline(vectorRecord);
    assert(vectorContour->nativeOutline);
    renderer.setTemporaryBounds({{10,0,50,30,0x00ee00,false,nullptr,vectorContour}});
    renderBackground();assert(greenNear(30,5) && !greenNear(10,2));
    canvas::RuntimeSceneRecord brushRecord;
    brushRecord.kind=canvas::semantic::ObjectKind::kVectorStroke;
    canvas::semantic::BrushStrokeContent brushContent;
    brushContent.stroke.snapshot.paint.alpha=1;brushContent.stroke.snapshot.paint.opacity=1;
    brushContent.stroke.vector_output.outline={{10,10},{50,10},{50,30},{10,30}};
    brushRecord.content=brushContent;
    auto brushContour=std::make_shared<TemporaryContour>();
    brushContour->nativeOutline=internal::makeTemporaryNativeOutline(brushRecord);
    assert(brushContour->nativeOutline);
    renderer.setTemporaryBounds({{10,10,50,30,0x00ee00,false,nullptr,brushContour}});
    renderBackground();assert(greenNear(30,10) && !greenNear(30,20));
    canvas::RuntimeSceneRecord compactRecord;
    compactRecord.kind=canvas::semantic::ObjectKind::kVectorStroke;
    canvas::semantic::CompactStrokeContent compactContent;
    compactContent.stroke.config.version=2;compactContent.stroke.config.algorithmVersion=4;
    compactContent.stroke.config.signalVersion=3;compactContent.stroke.config.size=12;
    compactContent.stroke.knots={{10,20,32768},{30,20,32768},{50,20,32768}};
    compactRecord.content=compactContent;
    auto compactContour=std::make_shared<TemporaryContour>();
    compactContour->nativeOutline=internal::makeTemporaryNativeOutline(compactRecord);
    assert(compactContour->nativeOutline);
    renderer.setTemporaryBounds({{4,14,56,26,0x00ee00,false,nullptr,compactContour}});
    renderBackground();assert(greenNear(30,14) && !greenNear(30,20));
    compactContent.stroke.config=canvas::foundation::InkBrushConfig{};
    compactContent.stroke.config.size=12;
    compactRecord.content=compactContent;
    compactContour->nativeOutline=internal::makeTemporaryNativeOutline(compactRecord);
    assert(compactContour->nativeOutline);
    renderer.setTemporaryBounds({{4,14,56,26,0x00ee00,false,nullptr,compactContour}});
    renderBackground();assert(greenNear(30,14) && !greenNear(30,20));
    compactContent.stroke.knots[0].pressure=20000;compactContent.stroke.knots[1].pressure=30000;
    compactContent.stroke.knots[2].pressure=40000;
    compactRecord.content=compactContent;
    compactContour->nativeOutline=internal::makeTemporaryNativeOutline(compactRecord);
    assert(compactContour->nativeOutline);
    renderer.setTemporaryBounds({{4,14,56,26,0x00ee00,false,nullptr,compactContour}});
    renderBackground();assert(greenNear(30,14) && !greenNear(30,20));
    compactContent.stroke.knots.resize(513,compactContent.stroke.knots.back());
    compactRecord.content=compactContent;
    assert(!internal::makeTemporaryNativeOutline(compactRecord));
    canvas::RuntimeSceneRecord linkRecord;
    linkRecord.kind=canvas::semantic::ObjectKind::kConnector;
    linkRecord.content=canvas::semantic::ConnectorContent{};
    canvas::scene::ConnectorGeometry route;
    route.start={10,10};route.end={50,30};route.route={{10,10},{10,30},{50,30}};route.arrow_end=true;
    linkRecord.derivedGeometry=route;
    auto linkContour=std::make_shared<TemporaryContour>();
    linkContour->nativeOutline=internal::makeTemporaryNativeOutline(linkRecord);
    assert(linkContour->nativeOutline);
    renderer.setTemporaryBounds({{8,8,52,32,0x00ee00,false,nullptr,linkContour}});
    renderBackground();assert(greenNear(10,20) && greenNear(30,30) && !greenNear(30,20));
    renderer.setTemporaryBounds({});
    background.mode = canvas::foundation::BackgroundMode::kDots;
    renderBackground(); assert(red(24,24) > 100 && red(12,12) == 0 && red(24,12) == 0);
    background.mode = canvas::foundation::BackgroundMode::kGrid;
    renderBackground(); assert(red(24,12) > 0 && red(12,12) == 0);

    background.color = {1,1,1,1};
    background.patternColor = {0,0,0,1};
    background.mode = canvas::foundation::BackgroundMode::kParchment;
    renderBackground();
    const auto parchment = backgroundPixels;
    assert(red(12,12) < 255 && red(12,12) != red(48,12));
    renderBackground(); assert(backgroundPixels == parchment);
    background.mode = canvas::foundation::BackgroundMode::kNotebook;
    renderBackground();
    assert(red(12,12) > 200 && red(12,24)+30 < red(12,12) && red(48,24)+30 < red(48,12));

    const auto navigationPlan = [&](float zoom,float x,float y,std::uint64_t sequence) {
        const canvas::foundation::WorldRect world{-x/zoom,-y/zoom,(64-x)/zoom,(64-y)/zoom};
        const FrameState current{
            backgroundFrame.viewId, CameraState{{(32-x)/zoom,(32-y)/zoom},zoom,0,CameraGeneration{sequence}},
            world, backgroundFrame.metrics, backgroundFrame.sceneGeneration, backgroundFrame.sceneReadToken,
            backgroundFrame.surfaceGeneration, backgroundFrame.metricsGeneration, FrameId{sequence}};
        const ReferenceDrawList list{
            current, world, 0U, 0U, WorldToViewAffine{zoom,0,0,zoom,x,y},
            canvas::foundation::WorldRect{0,0,64,64}, {}, ReferenceTraversalDiagnostics{},
            ReferenceDrawList::kCanonicalEncodingVersion, CanonicalByteOrder::kLittleEndian, {}, {}};
        return FramePlanBuilder::build(current,list,background);
    };
    // A small pan of a complete plane needs only a Scene-empty strip proof.
    // It must present the new pattern phase even with no tile-source work.
    const NavigationSourceQuery noTiles = [](const auto&, auto&, auto&) { return false; };
    const NavigationBackgroundQuery emptyStrips = [](const auto&) { return true; };
    using canvas::foundation::BackgroundMode;
    for (const auto mode : {BackgroundMode::kDots, BackgroundMode::kGrid, BackgroundMode::kNotebook, BackgroundMode::kParchment}) {
        background.mode = mode;
        renderBackground();
        const auto panned = navigationPlan(1,6,5,2);
        const auto canonical = renderer.submissionCount();
        const auto presents = provider.presentCount();
        assert(panned && renderer.renderNavigation(provider,{1,6,5},panned.value().frame,noTiles,false,nullptr,emptyStrips,&panned.value()).code ==
                         BackendSubmissionCode::kAccepted);
        assert(renderer.navigationWork().presented && provider.presentCount() == presents+1 && renderer.submissionCount() == canonical);
        assert(provider.readbackRgba(backgroundPixels).code == BackendSubmissionCode::kAccepted);
        const auto feedback = backgroundPixels;
        assert(renderer.renderFrame(provider,panned.value()).code == BackendSubmissionCode::kAccepted);
        assert(provider.readbackRgba(backgroundPixels).code == BackendSubmissionCode::kAccepted);
        for (std::size_t i=0;i<feedback.size();++i) {
            // The exposed strips are painted at the current camera. Retained
            // parchment can differ by one channel value from shader rounding.
            const bool retainedGrain = mode==BackgroundMode::kParchment && i/4%64 >= 6 && i/4/64 >= 5;
            assert(std::abs(int(feedback[i])-int(backgroundPixels[i])) <= (retainedGrain ? 1 : 0));
        }
    }

    background.mode = BackgroundMode::kGrid;
    renderBackground();
    const auto zoomed = navigationPlan(2,-32,-32,3);
    assert(zoomed);
    const auto& current = zoomed.value().frame;
    const NavigationSourceQuery emptyTiles = [&](const auto& region, auto&, auto& diagnostics) {
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = current.sceneGeneration.value();
        diagnostics.sceneRevision = current.sceneReadToken.value();
        diagnostics.sceneEmptyProof = NavigationSceneEmptyProof{region,diagnostics.semanticGeneration,
            diagnostics.sceneRevision,current.viewId.value(),current.surfaceGeneration.value(),current.metricsGeneration.value()};
        return true;
    };
    for (unsigned attempt=0;attempt<16;++attempt) {
        assert(renderer.renderNavigation(provider,{2,-32,-32},current,emptyTiles,false,nullptr,emptyStrips,&zoomed.value()).code ==
               BackendSubmissionCode::kAccepted);
        if (renderer.navigationWork().presented) break;
    }
    assert(renderer.navigationWork().presented && renderer.navigationWork().retainedFraction == 0);
    assert(provider.readbackRgba(backgroundPixels).code == BackendSubmissionCode::kAccepted);
    const auto zoomFeedback = backgroundPixels;
    assert(renderer.renderFrame(provider,zoomed.value()).code == BackendSubmissionCode::kAccepted);
    assert(provider.readbackRgba(backgroundPixels).code == BackendSubmissionCode::kAccepted);
    assert(zoomFeedback == backgroundPixels);
    return 0;
}
