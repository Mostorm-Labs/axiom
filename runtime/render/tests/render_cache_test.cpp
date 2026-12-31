#include "canvas/semantic/operation_payload.hpp"
#if defined(__APPLE__) && !defined(G5_TEST_WEBGL)
#include <future>
#endif
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/material_erase_hit.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "navigation_ink_scene.hpp"
#include "canvas/scene/scene_types.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/image_resource.hpp"
#include "../src/skia_navigation_tiles.hpp"
#include "../src/body_demand.hpp"
#include "../src/navigation_pixel_validity.hpp"
#include "../src/navigation_source_snapshot.hpp"
#include "../src/skia_render_cache_internal.hpp"
#include "../src/render_execution.hpp"
#include "../src/transient_display_state.hpp"
#include "canvas/render/skia_text_resources.hpp"
#include "../src/compact_raster_internal.hpp"
#include "../src/compact_contour_skia_path.hpp"
#include "../src/skia_geometry_internal.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include "include/core/SkPathUtils.h"
#include "include/utils/SkNoDrawCanvas.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkSurface.h"
#include <type_traits>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>
#if defined(G5_TEST_WEBGL)
#include "exact_contour_replay_oracle.hpp"
#include "navigation_alpha_mask_oracle.hpp"
#include "exact_contour_locality_oracle.hpp"
#include "reference_draw_stream_oracle.hpp"
#include "canvas/render/webgl_surface_backend.hpp"
#include "include/core/SkColorSpace.h"
#include "../src/compact_raster_internal.hpp"
#include "../src/skia_prepared_geometry.hpp"
#include "../src/skia_gpu_lifetime.hpp"
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

using namespace canvas;
using namespace canvas::render;
namespace canvas::render {
struct HidpiPreviewQualification {
    static auto submit(SkiaRenderer& renderer, SkiaSurfaceProvider& target,
                       const std::shared_ptr<const FramePlan>& demand) {
        EditingOverlay overlay(demand->frame);
        return renderer.prepareTransientFrame(target,*demand,&overlay,{},true,false,demand);
    }
    static auto validated(const SkiaRenderer& renderer) {
        return renderer.validatedFrozenErase_.lock();
    }
};
}
namespace canvas::render::internal {
struct ContinuousZoomProbe {
    static void primeCosts(SkiaNavigationTiles& tiles, double displayUs, double setupUs) {
        for (auto& cost : tiles.displayCosts_) cost.observe(displayUs);
        tiles.checkpointCosts_[unsigned(SkiaNavigationTiles::Checkpoint::Setup)].observe(setupUs);
    }
};
}
namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int finishNative(int code){
#if defined(G5_TEST_WEBGL)
    EM_ASM({window.result.code=$0;window.result.nativeDone=true;},code);
#endif
    return code;
}
#if defined(G5_TEST_WEBGL)
// Test-owned browser App. Production readback remains disabled; this reads
// pixels only outside the measured loop to compare the actual GPU targets.
class TestSurface final : public SkiaSurfaceProvider {
    std::unique_ptr<WebGlSurfaceProvider> provider_;
    std::uint64_t generation_=0,presents_=0;
    bool lost_=false;
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE nativeContext_=0;
  public:
    sk_sp<SkSurface> alternate;
    void forgetAppContextForTest(){if(nativeContext_)emscripten_webgl_destroy_context(nativeContext_);nativeContext_=0;}
    bool completionSupported=true;
    std::shared_ptr<GpuCompletionService> gpuCompletionService()const noexcept override{return completionSupported&&provider_?provider_->gpuCompletionService():nullptr;}
    RenderTargetInfo describe()const noexcept override{return provider_->describe();}
    SkiaSurfaceAcquireResult acquire()noexcept override{
        if(lost_)return SkiaSurfaceAcquireResult::rejected(SkiaSurfaceAcquireCode::kLost,"lost");
        auto r=provider_->acquire();
        if(r.code==SkiaSurfaceAcquireCode::kAcquired){
            r.frame.generation=generation_;
            if(alternate)r.frame.surface=alternate.get();
        }
        return r;}
    void release()noexcept override{provider_->release();}
    BackendSubmissionResult present()noexcept override{++presents_;return provider_->present();}
    BackendSubmissionResult lose()noexcept override{lost_=true;return BackendSubmissionResult::accepted();}
    BackendSubmissionResult resize(std::uint32_t width,std::uint32_t height)noexcept override{
        if(!provider_){
            static unsigned next=0;const auto id=++next;
            EM_ASM({const c=document.createElement('canvas');c.id='cache-'+$0;c.width=$1;c.height=$2;document.body.append(c);},id,width,height);
            const auto selector=std::string("#cache-")+std::to_string(id);
            EmscriptenWebGLContextAttributes a;emscripten_webgl_init_context_attributes(&a);
            a.majorVersion=2;a.alpha=true;a.antialias=false;a.depth=false;a.stencil=true;a.premultipliedAlpha=true;a.preserveDrawingBuffer=true;
            const auto context=emscripten_webgl_create_context(selector.c_str(),&a);
            if(context<=0||emscripten_webgl_make_context_current(context)!=EMSCRIPTEN_RESULT_SUCCESS)return BackendSubmissionResult::rejected("GPU test context");
            nativeContext_=context;provider_=WebGlSurfaceProvider::fromCurrentContext(width,height);
        }
        ++generation_;lost_=false;return provider_&&provider_->ready()?BackendSubmissionResult::accepted():BackendSubmissionResult::rejected("GPU test provider");}
    BackendSubmissionResult readbackRgba(std::span<std::uint8_t> data)noexcept override{
        const auto a=acquire();if(a.code!=SkiaSurfaceAcquireCode::kAcquired)return BackendSubmissionResult::rejected("readback acquire");
        const auto info=SkImageInfo::Make(256,128,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
        const bool ok=a.frame.surface->readPixels(info,data.data(),256*4,0,0);release();
        return ok?BackendSubmissionResult::accepted():BackendSubmissionResult::rejected("GPU test readback");}
    std::uint64_t generation()const noexcept override{return generation_;}
    BackendSubmissionResult advanceGeneration()noexcept override{++generation_;return BackendSubmissionResult::accepted();}
    std::uint64_t readbackCount()const noexcept override{return 0;}
    std::uint64_t cpuCopyCount()const noexcept override{return 0;}
    std::uint64_t presentCount()const noexcept override{return presents_;}
};
#else
using TestSurface=RasterSkiaSurfaceProvider;
#endif
FramePlan plan(std::uint64_t frameId, std::vector<ReferenceTraversalEntry> entries,
               std::uint64_t generation = 1, WorldToViewAffine transform = {},
               foundation::WorldRect clip = {0,0,256,128},
               foundation::DocumentBackground background = {}, bool transparent=false, float dpr=1) {
    FrameState frame{ViewId{1}, CameraState{{0,0},1,0,CameraGeneration{1}},
        {0,0,256,128}, {256/dpr,128/dpr,256,128,dpr,dpr}, semantic::SemanticGeneration{frameId},
        SceneRevision{frameId}, SurfaceGeneration{generation}, MetricsGeneration{1}, FrameId{frameId}};
    ReferenceDrawList list{frame}; list.viewportClip=clip;
    list.worldToView=transform; list.entries=std::move(entries);
    return FramePlan{frame, std::move(list),background,transparent};
}

void checkBackgroundBatching() {
    using foundation::BackgroundMode;
    class PatternCounter final : public SkNoDrawCanvas {
    public:
        PatternCounter() : SkNoDrawCanvas(256, 128) {}
        unsigned rects = 0, marks = 0;
        void onDrawRect(const SkRect&, const SkPaint& paint) override {
            require(paint.getShader(), "missing background shader");
            ++rects;
        }
        void onDrawPoints(PointMode, size_t, const SkPoint[], const SkPaint&) override { ++marks; }
        void onDrawOval(const SkRect&, const SkPaint&) override { ++marks; }
    };
    const auto draw = [](BackgroundMode mode, WorldToViewAffine camera, float dpr = 1,
                         foundation::WorldRect clip = {0, 0, 256, 128}) {
        const foundation::DocumentBackground paper{mode, {0, 0, 1, 1}, {1, 0, 0, .5F}};
        const auto frame = plan(1, {}, 1, camera, clip, paper, false, dpr);
        PatternCounter count;
        internal::drawReferenceBackgroundToSkCanvas(count, frame);
        require(count.rects == 1 && count.marks == 0, "background must use one shader rect");
        SkBitmap pixels;
        pixels.allocN32Pixels(256, 128);
        SkCanvas canvas(pixels);
        internal::drawReferenceBackgroundToSkCanvas(canvas, frame);
        return pixels;
    };
    const auto red = [](const SkBitmap& bitmap, int x, int y) {
        return int(SkColorGetR(bitmap.getColor(x, y)));
    };
    // Replay the recorded GPU shader on raster. The integrated weights are
    // native Ganesh drawCircle references for this fractional camera phase.
    for (const auto& [dpr, expected] : {std::pair{1.F, 5.70}, {1.5F, 10.74}, {2.F, 18.55}}) {
        const foundation::DocumentBackground paper{BackgroundMode::kDots, {0, 0, 0, 1}, {1, 1, 1, 1}};
        const auto frame = plan(1, {}, 1, {1.25, 0, 0, 1.25, -43.25, 72.75},
                                {0, 0, 256, 128}, paper, false, dpr);
        SkPictureRecorder recorder;
        internal::drawReferenceBackgroundToSkCanvas(*recorder.beginRecording(256, 128), frame);
        SkBitmap result;
        result.allocN32Pixels(256, 128);
        SkCanvas canvas(result);
        canvas.clear(SK_ColorBLACK);
        canvas.drawPicture(recorder.finishRecordingAsPicture());
        double sum = 0, xMoment = 0, yMoment = 0;
        const int size = static_cast<int>(30 * dpr);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const double coverage = red(result, x, y) / 255.;
                sum += coverage;
                xMoment += coverage * (x + .5);
                yMoment += coverage * (y + .5);
            }
        }
        require(std::abs(sum / expected - 1) < .04, "dot contrast changed at fractional phase");
        require(std::hypot(xMoment / sum - 16.75 * dpr, yMoment / sum - 12.75 * dpr) < .08,
                "dot AA shifted center");
    }
    // An integral number of both 24-unit cells and 512-unit paper repeats.
    // Converting this translation to float first would lose the subpixel pan.
    constexpr double shift = 1536.0 * 1'000'000;
    for (auto mode : {BackgroundMode::kDots, BackgroundMode::kGrid, BackgroundMode::kNotebook}) {
        const auto nearby = draw(mode, {1, 0, 0, 1, -3.25, 5.75}, 2);
        const auto distant = draw(mode, {1, 0, 0, 1, shift - 3.25, 5.75 - shift}, 2);
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 256; ++x) {
                require(nearby.getColor(x, y) == distant.getColor(x, y), "large pan changed pattern phase");
            }
        }
        require(red(nearby, 41, 59) >= 125 && red(nearby, 35, 52) < 25, "HiDPI pattern phase");
    }
    const auto grid = draw(BackgroundMode::kGrid, {1, 0, 0, 1, .5, .5});
    require(std::abs(red(grid, 24, 12) - 128) <= 1 && std::abs(red(grid, 24, 24) - 192) <= 1,
            "translucent grid must composite both strokes at crossings");
    const auto dense = draw(BackgroundMode::kDots, {.5, 0, 0, .5, 0, 0});
    const auto sparse = draw(BackgroundMode::kDots, {.499, 0, 0, .499, 0, 0});
    require(red(dense, 12, 12) > 100 && !red(sparse, 12, 12) && red(sparse, 24, 24) > 100,
            "12 logical pixel density threshold");
    const auto wide = draw(BackgroundMode::kGrid, {}, 1, {8, 0, 12300, 128});
    require(!red(wide, 0, 12) && !red(wide, 24, 12) && red(wide, 48, 12) > 55,
            "clip and 512-cell density cap");
    const auto fractional = draw(BackgroundMode::kGrid, {.67, 0, 0, .67, -2.5, 0}, 1.25F);
    require(red(fractional, 17, 9) > 70 && red(fractional, 238, 9) > 70 && !red(fractional, 230, 9),
            "fractional tile pitch rounded during repetition");
    const auto rotated = draw(BackgroundMode::kNotebook, {0, 1, -1, 0, 0, 0});
    require(red(rotated, 24, 12) > 55 && red(rotated, 12, 24) < 25, "rotated notebook rules");
}

ReferenceTraversalEntry stroke(std::uint64_t id, double y=40) {
    semantic::ObjectRecord object; object.id=ObjectId::fromUint64(id);
    object.kind=semantic::ObjectKind::kVectorStroke; object.kind_version=3;
    foundation::InkBrushConfig config; config.size=24; config.opacity=.55;
    object.content=semantic::CompactStrokeContent{{config,id,{{20,y,32768},{225,y+20,48000}}}};
    auto projection=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
    return {projection.records.front(),true,CompactStrokeReferenceCommand{std::get<semantic::CompactStrokeContent>(object.content)}};
}
std::vector<std::uint8_t> pixels(SkiaSurfaceProvider& provider) {
    std::vector<std::uint8_t> output(256*128*4);
    require(provider.readbackRgba(output).code==BackendSubmissionCode::kAccepted,"readback");
    return output;
}
void checkCommittedEraseHandoff() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256,128).code == BackendSubmissionCode::kAccepted, "cut target");
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.maxEntries = 2;
    require(renderer.setRenderCacheOptions(options), "cut cache setup");
    RenderPreparationBudget budget;
    budget.maxGroups = 1;
    const auto draw = [&](const auto& demand, const SkiaRenderer::CommittedErase* proof = nullptr) {
        return renderer.renderRetainedFrame(target, demand, nullptr, &budget, proof).code;
    };
    const auto settle = [&](const auto& demand) {
        for (unsigned i = 0; i < 100; ++i) {
            const auto code = draw(demand);
            if (code == BackendSubmissionCode::kAccepted) return;
            require(code == BackendSubmissionCode::kRetry, "cut preparation failed");
        }
        require(false, "cut did not converge");
    };
    std::vector<ReferenceTraversalEntry> entries{stroke(1),stroke(2),stroke(3)};
    foundation::DocumentBackground paper;
    paper.color = {.7f,.8f,.9f,1};
    const auto make = [&](unsigned n) {
        return std::make_shared<const FramePlan>(plan(n,entries,1,{}, {0,0,256,128},paper));
    };
    semantic::SweptCircleMask previous;
    previous.segments.push_back({{{210,20},8},{{210,90},8},{210,30},{210,70}});
    unsigned priorId = 200;
    for (auto& entry : entries)
        entry.record.eraseMasks.push_back({ObjectId::fromUint64(++priorId),previous});
    settle(make(1));
    const auto before = pixels(target);
    // Manifest commit and resource availability both invalidate render caches.
    renderer.refreshImageAndFontResources();
    renderer.refreshImageAndFontResources();
    unsigned maskId = 100;
    for (unsigned x : {60,120,180}) {
        semantic::SweptCircleMask mask;
        mask.segments.push_back({{{double(x),20},8},{{double(x),90},8},{double(x),30},{double(x),70}});
        for (auto& e : entries)
            e.record.eraseMasks.push_back({ObjectId::fromUint64(++maskId),mask});
    }
    // New IDs deliberately sort ahead of the retained history.
    for (auto& entry : entries)
        std::sort(entry.record.eraseMasks.begin(),entry.record.eraseMasks.end(),
                  [](const auto& a,const auto& b) { return a.id < b.id; });
    semantic::ObjectRecord shape;
    shape.id = ObjectId::fromUint64(4);
    shape.kind = semantic::ObjectKind::kShape;
    shape.kind_version = 1;
    shape.content = semantic::ShapeContent{0,80,100};
    shape.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,0,1,1}}}});
    const auto projection = projectRuntimeScene({&shape,1},semantic::SemanticGeneration{2});
    entries.push_back({projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}});
    // The host inserts an image below the existing ink. A colored shape
    // exercises the same traversal without a platform image provider.
    shape.id = ObjectId::fromUint64(6);
    shape.content = semantic::ShapeContent{0,150,100};
    shape.properties.entries.clear();
    shape.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,1,0,1}}}});
    const auto under = projectRuntimeScene({&shape,1},semantic::SemanticGeneration{2});
    entries.insert(entries.begin(),ReferenceTraversalEntry{under.records.front(),true,
        ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}});
    entries.push_back(stroke(5,100));
    const auto demand = make(6);
    const auto submitted = renderer.submissionCount();
    const SkiaRenderer::CommittedErase proof{3,9,entries.back().record.objectId};
    require(draw(demand,&proof) == BackendSubmissionCode::kRetry &&
            renderer.submissionCount() == submitted, "feedback became a canonical receipt");
    const auto early = pixels(target);
    for (unsigned i = 0; i < 100; ++i) {
        const auto code = draw(demand,&proof);
        if (code == BackendSubmissionCode::kAccepted) break;
        require(i < 99 && code == BackendSubmissionCode::kRetry && pixels(target) == early,
                "cut reverted or repeatedly preempted canonical work");
    }
    const auto final = pixels(target);
    for (unsigned x : {60,120,180}) {
        const auto offset = 4*(50*256+x);
        require(!std::equal(before.begin()+offset,before.begin()+offset+4,final.begin()+offset),
                "cut sample did not change");
        require(std::equal(early.begin()+offset,early.begin()+offset+4,final.begin()+offset),
                "committed cut or occluder missing before catch-up");
    }
}

void checkStagedGroupRetry() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"group target");
    auto acquired=target.acquire();
    auto storage=std::make_unique<internal::SkiaRenderCache>();
    auto& cache=*storage;
    cache.budget=std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{64*1024*1024,128*1024*1024});
    auto original=std::make_shared<const FramePlan>(plan(1,{stroke(72)}));
    auto replacement=std::make_shared<const FramePlan>(plan(1,{stroke(73)}));
    const auto admit=[&](const auto& owner,unsigned epoch) {
        cache.begin(*owner,&target,*acquired.frame.surface,epoch,{},false,
                    RenderTargetBackend::kRaster,owner);
        cache.stageInkAppend(*owner);
        return cache.scenePixelsUnchanged();
    };
    require(!admit(original,1) && admit(original,1),"immutable retry lost its groups");
    require(!admit(replacement,1),"replacement inherited prior groups");
    require(!admit(original,1),"restoration missed group change");
    require(!admit(original,2),"resource epoch inherited old pixels");
    cache.clear();
    require(!admit(original,2) && admit(original,2),"group rebuild after clear");
}

void checkFrozenComposite() {
    TestSurface target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"frozen target");
    SkiaRenderer renderer;
    const auto draw=[&](const std::shared_ptr<const FramePlan>& demand) {
        for (unsigned attempt=0;attempt<128;++attempt) {
            const auto result=HidpiPreviewQualification::submit(renderer,target,demand);
            require(HidpiPreviewQualification::validated(renderer)==demand,"frozen validation owner");
            if (result.code==BackendSubmissionCode::kAccepted) return pixels(target);
            require(result.code==BackendSubmissionCode::kRetry,"frozen composite rejected");
        }
        throw std::runtime_error("frozen composite never submitted");
    };
    auto original=std::make_shared<const FramePlan>(plan(1,{stroke(72)}));
    const auto first=draw(original);
    require(first==draw(original),"same frozen composite changed pixels");
    auto changed=stroke(72);
    semantic::SweptCircleMask mask;
    mask.segments.push_back({{{100,10},12},{{100,90},12},{100,40},{100,60}});
    changed.presentationEraseActive=true;
    changed.presentationEraseMasks.push_back({{},std::move(mask)});
    auto cut=std::make_shared<const FramePlan>(plan(1,{changed}));
    require(first!=draw(cut),"same generation replacement lost the cut");
    require(first==draw(original),"cancel retained old mask pixels");
    original.reset();
    require(!HidpiPreviewQualification::validated(renderer),"validation retained the plan");
}

void checkBodyDemandAdmission() {
    // One frame opportunity per four inputs. Resident and texture-only
    // entries do not require new contour bodies.
    std::vector<unsigned> entries(10000);
    for (unsigned i=0; i<entries.size(); ++i) entries[i]=i%7;
    std::size_t visits=0;
    const auto count=[&](bool staged, std::size_t prior) {
        visits=0;
        return canvas::render::internal::bodyDemandForAdmission(entries,512,staged,prior,
            [&](unsigned brush){ ++visits; return brush<3; });
    };
    require(count(false,0)==4287,"initial admission needs the exact staging threshold");
    require(count(true,513)==513 && visits<1200,"staged retry rescanned the full prefix");
    require(count(true,2048)==2048,"larger staging threshold");
    entries.resize(1400);
    require(count(true,2048)==600 && visits==1400,"shrinking demand must reopen admission");
    entries.resize(1000);
    require(count(true,0)==429 && visits==1000,"resident demand must be exact");
}

#if defined(G5_TEST_WEBGL)
void checkResidentTextureReuse() {
    // Keep brush resources fixed. Switching to a textured brush can itself
    // allocate a texture of the same size as this small test target.
    TestSurface target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"texture reuse target");
    SkiaRenderer renderer;
    RenderPreparationBudget slice;
    slice.maxGroups=64;
    slice.maxMicroseconds=1000000;
    const auto package=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",7);
    std::vector<ReferenceTraversalEntry> entries;
    bool replayed=false;
    for(unsigned i=0;i<16;++i){
        auto entry=stroke(800+i,20+i*3);
        auto body=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config=*package.package.compactConfig;
        entry.command=CompactStrokeReferenceCommand{body};
        entry.record.content=body;
        entries.push_back(std::move(entry));
        auto demand=plan(100+i,entries);
        const auto before=renderer.renderCacheWork();
        // Include the navigation snapshot. The renderer scratch counters
        // alone miss textures allocated inside Ganesh at the transition.
        EM_ASM({
            const p=WebGL2RenderingContext.prototype;
            Module.savedStorage=p.texStorage2D;
            Module.planeCount=0;
            p.texStorage2D=function(target,levels,format,width,height){
                if(width===256 && height===128)++Module.planeCount;
                return Module.savedStorage.apply(this,arguments);
            };
        });
        const auto submitted=renderer.renderFrame(target,demand,nullptr,&slice);
        const auto planes=EM_ASM_INT({
            WebGL2RenderingContext.prototype.texStorage2D=Module.savedStorage;
            delete Module.savedStorage;
            return Module.planeCount;
        });
        require(submitted.code==BackendSubmissionCode::kAccepted,"resident ink append");
        require(entries.size()==1 || planes==0,"allocated a new full texture on resident append");
        if(i && renderer.renderCacheWork().hits==before.hits+1)replayed=true;
    }
    require(replayed,"texture reuse fixture missed resident append");
}

void checkResidentInkAppend(TestSurface& target) {
    // Stay below both the entry and byte limits. The previous plane should
    // cover every completed stroke, including translucent textured overlap.
    SkiaRenderer renderer;
    TestSurface reference;
    require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"resident reference");
    RenderPreparationBudget slice;
    slice.maxGroups=64;
    slice.maxMicroseconds=1000000;
    std::vector<ReferenceTraversalEntry> entries;
    bool sparse=false,dense=false;
    const auto append=[&](const char* profile,unsigned revision) {
        const auto package=ink::BrushPackageCatalog{}.loadDefault(profile,revision);
        auto entry=stroke(900+entries.size(),35+entries.size()*2);
        auto body=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config=*package.package.compactConfig;
        entry.command=CompactStrokeReferenceCommand{body};
        entry.record.content=body;
        entries.push_back(std::move(entry));
        auto demand=plan(200+entries.size(),entries);
        const auto before=renderer.renderCacheWork();
        require(renderer.renderFrame(target,demand,nullptr,&slice).code==BackendSubmissionCode::kAccepted,
                "resident ink append");
        const auto after=renderer.renderCacheWork();
        // Each crop is distinct in this fixture. Cross the copy cost as
        // the accumulated crop area grows, independently of stroke count.
        if(entries.size()>1 && before.retainedBytes<256*128*4){
            sparse=true;
            require(after.scratchAllocations==before.scratchAllocations && after.hits>before.hits,
                    "copied a full plane for a sparse resident prefix");
        }else if(entries.size()>1){
            dense=true;
            require(after.scratchAllocations==before.scratchAllocations,
                    "allocated a private plane for a fully resident append");
            // The ready suffix uses the regular cache draw path exactly once.
            require(after.hits==before.hits+1,"redrew resident ink prefix on append");
        }
        // The scratch is warm after the first stroke. A private copy of the
        // completed plane must survive binding the very same replay source.
        require(after.scratchAllocations<=before.scratchAllocations+1,
                "allocated a second work surface for the same ink prefix");
        SkiaRenderer fresh;
        require(fresh.renderFrame(reference,demand,nullptr,&slice).code==BackendSubmissionCode::kAccepted &&
                pixels(target)==pixels(reference),"resident ink append bytes");
    };
    append("round-handdrawn",7);
    append("fountain-pen-v1",10);
    append("watercolor-lite-v1",4);
    append("highlighter-compact-v1",1);
    append("crayon-wax-v1",8);
    append("chalk-compact-v1",6);
    append("pencil-compact-v1",4);

    require(sparse && dense,"resident fixture did not cross plane copy cost");

    // Growth alone is insufficient. Remove the bottom stroke and append
    // two others, keeping the same target, camera and background.
    entries.erase(entries.begin());
    entries.push_back(stroke(990,12));
    entries.push_back(stroke(991,85));
    const auto replaced=plan(208,entries);
    SkiaRenderer fresh;
    require(renderer.renderFrame(target,replaced,nullptr,&slice).code==BackendSubmissionCode::kAccepted &&
            fresh.renderFrame(reference,replaced,nullptr,&slice).code==BackendSubmissionCode::kAccepted &&
            pixels(target)==pixels(reference),"changed prefix retained stale ink");
}

void checkStagedInkAppend(TestSurface& target) {
    // Exercise the GPU working-set path without changing the production quota.
    RenderCacheOptions options;
    options.maxEntries=2;
    SkiaRenderer renderer;
    require(renderer.setRenderCacheOptions(options),"staged ink options");
    std::vector<ReferenceTraversalEntry> entries;
    const auto append=[&](unsigned i) {
        auto entry=stroke(800+i,15+i*6);
        auto body=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config.version=2;
        body.stroke.config.algorithmVersion=4;
        body.stroke.config.signalVersion=3;
        if(i==10 || i==11){
            const auto texture=i==10 ? ink::BrushPackageCatalog{}.loadDefault("crayon-wax-v1",8)
                                     : ink::BrushPackageCatalog{}.loadDefault("chalk-compact-v1",6);
            body.stroke.config=*texture.package.compactConfig;
        }
        entry.command=CompactStrokeReferenceCommand{body};
        entry.record.content=body;
        entries.push_back(std::move(entry));
    };
    for(unsigned i=0;i<8;++i)append(i);
    RenderPreparationBudget slice;
    slice.maxGroups=2;
    slice.maxMicroseconds=1000000;
    const auto finish=[&](unsigned frame) {
        auto demand=plan(frame,entries);
        for(unsigned i=0;i<32;++i){
            auto code=renderer.renderFrame(target,demand,nullptr,&slice).code;
            if(code==BackendSubmissionCode::kAccepted)return i+1;
            require(code==BackendSubmissionCode::kRetry,"staged ink rejection");
        }
        throw std::runtime_error("staged ink retry limit");
    };
    require(finish(100)>1,"staged ink fixture");
    // The previous plane is independent of the current DXGI drawable.
    // Simulate the swap on the same GPU context without resizing the view.
    auto acquired=target.acquire();
    require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"append rotation acquire");
    auto* surface=acquired.frame.surface;
    target.alternate=surface->makeSurface(surface->imageInfo());
    target.release();
    require(bool(target.alternate),"append rotation surface");
    for(unsigned i=8;i<12;i+=2){
        append(i);
        append(i+1);
        require(finish(100+i)==1,"replayed the completed GPU ink prefix");
    }
    TestSurface reference;
    require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"staged reference");
    const auto compare=[&](unsigned frame){
        SkiaRenderer fresh;
        require(fresh.setRenderCacheOptions(options),"staged reference options");
        RenderPreparationBudget all=slice;
        all.maxGroups=64;
        require(fresh.renderFrame(reference,plan(frame,entries),nullptr,&all).code==BackendSubmissionCode::kAccepted &&
                pixels(target)==pixels(reference),"staged ink append bytes");
    };
    compare(112);
    const auto last=entries.back();
    entries.pop_back();
    require(finish(113)==1,"undo rebuilt the preceding ink plane");
    compare(113);
    entries.push_back(last);
    require(finish(114)==1,"redo rebuilt the preceding ink plane");
    compare(114);
    entries.erase(entries.begin()+2);
    append(15);
    append(16);
    require(finish(115)>1,"stale staged ink after deletion");
    compare(115);
    target.alternate.reset();
}
#endif

void checkBoundCoverageDenial() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"coverage surface");
    auto acquired=target.acquire();
    const auto entry=stroke(720);
    const auto demand=plan(1,{entry});
    const auto& mark=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{1,1});
    internal::CompactCoverageTargets targets;
    targets.budget=budget;
    RenderCacheWork work{};
    internal::RenderExecutionScope execution(internal::ExecutionPurpose::kCanonical,demand,
        *acquired.frame.surface,&target,1,false,1,work);
    execution.bindTargets(targets);
    // V1 inside a mixed staged frame receives the cache targets through
    // the execution scope. Quota denial must reach the owner's retry path.
    bool retry=false;
    try {
        internal::drawCompactStrokeToSkCanvas(*acquired.frame.surface->getCanvas(),
            mark.config,mark.knots,mark.seed);
    } catch(const std::bad_alloc&) { retry=true; }
    require(retry && execution.pending() && !execution.rejected() && !target.presentCount(),
            "scoped coverage denial escaped preparation retry");
    // Staged canonical and transient paths bypass the normal prepare()
    // wrapper. A denied mixed legacy draw must not escape either path.
    internal::SkiaRenderCache cache;
    cache.budget=std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{1024*1024,8*1024*1024});
    auto& surface=*acquired.frame.surface;
    for (bool direct : {false,true}) {
        cache.begin(demand,&target,surface,1,{},direct);
        cache.stageInkAppend(demand);
        internal::PreparationAllowance allowance;
        require(cache.prepareWorkingSet(*surface.getCanvas(),demand,allowance,nullptr,nullptr,direct)==
                    internal::SkiaRenderCache::Preparation::kResourcePending &&
                !cache.compositePreparedFrame(*surface.getCanvas()) && !target.presentCount(),
                "denied working set published partial pixels");
    }
    target.release();
}

// The centreline can be close and still have no visible material. In
// particular, a prior partial erase must protect a whole-stroke neighbour.
void checkMaterialEraseFootprint() {
    using Hit = SelectionGeometryHit;
    const semantic::Transform2D grid{1.5, 0, 0, 1.5, .25, -.375};
    const foundation::WorldPoint centre{217, 150};
    for (const auto& [profile, revision] : {
             std::pair{"pencil-compact-v1", 4}, std::pair{"chalk-compact-v1", 6},
             std::pair{"crayon-wax-v1", 8}, std::pair{"watercolor-lite-v1", 4}}) {
        const auto brush = ink::BrushPackageCatalog{}.loadDefault(profile, revision);
        require(brush && brush.package.compactConfig, "missing texture preset");
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(910);
        object.kind = semantic::ObjectKind::kVectorStroke;
        object.kind_version = 3;
        object.transform.tx = 20;
        auto query = [&](double y) {
            const auto projection = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
            require(projection.records.size() == 1, "missing texture record");
            return internal::materialEraseHit(projection.records.front(), {217, float(y)}, 9, grid);
        };
        object.content = semantic::CompactStrokeContent{
            {*brush.package.compactConfig, 910, {{100,400,32768},{900,0,32768}}}};
        require(query(150) == Hit::kMiss, "whole eraser selected transparent bounds");
        object.content = semantic::CompactStrokeContent{
            {*brush.package.compactConfig, 910, {{100,150,32768},{900,150,32768}}}};
        require(query(150) == Hit::kHit, "whole eraser missed visible material");
        require(query(159.5) == Hit::kHit, "whole eraser missed an edge-only contact");
        const auto mask = interaction::partialEraseGeometry(std::span(&centre, 1), object.transform, 35);
        require(bool(mask), "texture erase test mask");
        object.erase_masks.push_back({ObjectId::fromUint64(920), *mask});
        require(query(150) == Hit::kMiss, "whole eraser selected an old cut");
    }
}

// A frozen eraser can precede a newly written stroke. The live mask must
// not erase that stroke, and an oversized texture board must yield even
// though it has no compact contour bodies to prepare.
void checkCohortSweepReuse() {
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.maxEntryBytes = 192 * 1024;
    require(renderer.setRenderCacheOptions(options), "cohort cache budget");
    const auto brush = ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 7);
    semantic::SweptCircleMask sweep;
    for (int j = 0; j != 16; ++j) {
        const double y = 8 * j;
        sweep.segments.push_back({{{96, y}, 9}, {{96, y + 8}, 9}, {96, y + 2}, {96, y + 6}});
    }
    const semantic::EraseMaskGeometry mask{sweep};
    auto cohort = renderer.exactQueryCohort(true);
    for (unsigned i = 0; i < 160; ++i) {
        auto entry = stroke(910 + i, 20 + i * .35);
        auto body = std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config = *brush.package.compactConfig;
        entry.record.content = body;
        require(renderer.intersectEraseGeometry(entry.record, mask) == SelectionGeometryHit::kHit,
                "churn in erase result memo changed shared sweep hit");
    }
    const auto work = renderer.renderCacheWork().maskHistory;
    require(work.queryPathBuilds == 1, "cohort result memo displaced the active query path");

    for (auto& segment : sweep.segments) {
        segment.p0.position.x = segment.p1.position.x = 260;
        segment.control1.x = segment.control2.x = 260;
    }
    auto entry = stroke(910, 20);
    auto body = std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    body.stroke.config = *brush.package.compactConfig;
    entry.record.content = body;
    require(renderer.intersectEraseGeometry(entry.record, sweep) == SelectionGeometryHit::kMiss,
            "different sweep returned prior cohort result");
}

void checkTextureEraseHandoff(bool wholeStroke = false, const char* profile = "chalk-compact-v1",
                              unsigned revision = 6) {
    using Cache = internal::SkiaRenderCache;
    const auto brush = ink::BrushPackageCatalog{}.loadDefault(profile, revision);
    require(bool(brush) && brush.package.compactConfig.has_value(), "texture brush preset");
    semantic::SweptCircleMask mask;
    mask.segments.push_back({{{96, 10}, 12}, {{96, 115}, 12}, {96, 45}, {96, 80}});
    std::vector<ReferenceTraversalEntry> entries;
    for (unsigned i = 0; i < 5; ++i) {
        auto entry = stroke(910 + i, 12 + 19 * i);
        auto body = std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config = *brush.package.compactConfig;
        entry.command = CompactStrokeReferenceCommand{body};
        entry.record.content = body;
        entry.presentationEraseActive = !wholeStroke;
        if (i < 4) {
            if (wholeStroke) entry.presentationOpacity = .2F;
            else entry.presentationEraseMasks = {{{}, mask}};
        }
        entries.push_back(std::move(entry));
    }
    const auto demand = plan(15, entries);
    const auto info = SkImageInfo::MakeN32Premul(256, 128);
    auto actual = SkSurfaces::Raster(info), expected = SkSurfaces::Raster(info);
    Cache cache, oracle;
    cache.options.maxEntries = 2;
    cache.budget = std::make_shared<resources::ResourceBudgetManager>();
    oracle.budget = std::make_shared<resources::ResourceBudgetManager>();
    oracle.begin(demand, &oracle, *expected, 1, {}, true);
    require(oracle.drawTransientScene(*expected->getCanvas(), demand, nullptr, nullptr, true),
            "texture handoff reference");
    auto advance = [&] {
        cache.begin(demand, &cache, *actual, 1, {}, true, RenderTargetBackend::kWebGL2);
        internal::PreparationAllowance allowance;
        allowance.limits.maxGroups = 2;
        allowance.limits.maxMicroseconds = 1000000;
        require(cache.prepareBodies(*actual->getCanvas(), demand, allowance) == Cache::Preparation::kReady,
                "texture handoff admission");
        return cache.prepareWorkingSet(*actual->getCanvas(), demand, allowance, nullptr, nullptr, true);
    };
    require(advance() == Cache::Preparation::kPending && !cache.completedFrame(),
            "texture handoff bypassed the slice or exposed a partial frame");
    require(advance() == Cache::Preparation::kPending && advance() == Cache::Preparation::kReady &&
            cache.compositePreparedFrame(*actual->getCanvas()), "texture handoff failed to resume");
    std::vector<std::uint32_t> a(256 * 128), b(a.size());
    require(actual->readPixels(info, a.data(), 256 * 4, 0, 0) &&
            expected->readPixels(info, b.data(), 256 * 4, 0, 0) && a == b,
            "texture handoff changed the cuts or erased the new stroke");
    cache.begin(demand, &cache, *actual, 1, {}, true, RenderTargetBackend::kPlatform);
    require(!cache.stagedBodies(), "texture handoff leaked to another backend");
    cache.begin(demand, &cache, *actual, 1, {}, true, RenderTargetBackend::kWebGL2);
    cache.begin(demand, &cache, *actual, 1, {}, false, RenderTargetBackend::kWebGL2);
    require(!cache.stagedBodies(), "texture handoff leaked to canonical preparation");

    if (wholeStroke) return;

    // The head erase may commit one pump before the following brush. Its
    // masks are then canonical, but the appended brush is still transient.
    for (unsigned i = 0; i < 4; ++i) {
        entries[i].presentationEraseMasks = {};
        entries[i].record.eraseMasks.push_back({ObjectId::fromUint64(930 + i), mask});
    }
    const auto suffix = plan(16, entries);
    cache.begin(suffix, &cache, *actual, 1, {}, true, RenderTargetBackend::kWebGL2);
    internal::PreparationAllowance allowance;
    allowance.limits.maxGroups = 2;
    require(cache.prepareWorkingSet(*actual->getCanvas(), suffix, allowance, nullptr, nullptr, true) ==
                Cache::Preparation::kPending && !cache.completedFrame(),
            "pending brush bypassed the slice after erase commit");
}

void checkPendingPencilReplay() {
    using Cache = internal::SkiaRenderCache;
    const auto brush = ink::BrushPackageCatalog{}.loadDefault("pencil-compact-v1", 4);
    require(bool(brush) && brush.package.compactConfig->algorithmVersion == 6 &&
            brush.package.compactConfig->materialVersion == 8, "pencil revision");
    semantic::SweptCircleMask mask;
    mask.segments.push_back({{{96, 10}, 12}, {{96, 115}, 12}, {96, 45}, {96, 80}});
    std::vector<ReferenceTraversalEntry> entries;
    entries.reserve(2001);
    for (unsigned i = 0; i <= 2000; ++i) {
        auto entry = stroke(910 + i, 12 + i % 80);
        auto body = std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config = *brush.package.compactConfig;
        entry.command = CompactStrokeReferenceCommand{body};
        entry.record.content = body;
        entry.presentationEraseActive = true;
        if (i < 2000) {
            entry.record.eraseMasks.push_back({ObjectId::fromUint64(4000 + i), mask});
            entry.presentationEraseMasks = {{{}, mask}};
        }
        entries.push_back(std::move(entry));
    }
    const auto frame = plan(17, std::move(entries));
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256, 128));
    Cache cache;
    cache.budget = std::make_shared<resources::ResourceBudgetManager>();
    for (int turn = 0; turn != 2; ++turn) {
        cache.begin(frame, &cache, *surface, 1, {}, true, RenderTargetBackend::kWebGL2);
        internal::PreparationAllowance allowance;
        allowance.limits.maxGroups = 2;
        allowance.limits.maxMicroseconds = 1000000;
        require(cache.prepareBodies(*surface->getCanvas(), frame, allowance) == Cache::Preparation::kReady,
                "pencil admission");
        require(cache.stagedBodies() &&
                cache.prepareWorkingSet(*surface->getCanvas(), frame, allowance, nullptr, nullptr, true) ==
                    Cache::Preparation::kPending && !cache.completedFrame() && allowance.steps == 2,
                "pencil replay bypassed the slice or exposed an incomplete image");
    }
}

void checkDenseTextureMaskBudget() {
    using Cache = internal::SkiaRenderCache;
    const auto brush = ink::BrushPackageCatalog{}.loadDefault("chalk-compact-v1", 6);
    std::vector<ReferenceTraversalEntry> entries;
    for (unsigned i = 0; i < 7; ++i) {
        auto entry = stroke(920 + i, 12 + 15*i);
        auto body = std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        body.stroke.config = *brush.package.compactConfig;
        entry.command = CompactStrokeReferenceCommand{body};
        entry.record.content = body;
        for (unsigned k = 0; k < 20; ++k) {
            const double x = 24 + k*10;
            semantic::SweptCircleMask mask;
            for (unsigned j = 0; j < 7; ++j) {
                const double y = 5 + j*16;
                mask.segments.push_back({{{x,y},3},{{x,y+16},3},{x,y+5},{x,y+11}});
            }
            entry.record.eraseMasks.push_back({ObjectId::fromUint64(1000 + i*20 + k), mask});
        }
        entries.push_back(std::move(entry));
    }
    const auto demand = plan(18, entries);
    const auto info = SkImageInfo::MakeN32Premul(256, 128);
    auto actual = SkSurfaces::Raster(info), reference = SkSurfaces::Raster(info);
    Cache cache;
    cache.budget = std::make_shared<resources::ResourceBudgetManager>();
    RenderPreparationBudget slice;
    slice.maxGroups = 64;
    slice.maxMicroseconds = 1000000;
    slice.maxCoverageSteps = 4096;
    const auto advance = [&] {
        cache.begin(demand,&cache,*actual,1,{},false,RenderTargetBackend::kWebGL2);
        return cache.prepare(*actual->getCanvas(),demand,slice,nullptr,nullptr);
    };
    require(advance()==Cache::Preparation::kPending && !cache.completedFrame(),
            "canonical direct texture history bypassed the WebGL mask budget");
    require(advance()==Cache::Preparation::kReady && cache.compositePreparedFrame(*actual->getCanvas()),
            "canonical texture mask slice lost its prefix");
    Cache oracle;
    oracle.budget = std::make_shared<resources::ResourceBudgetManager>();
    oracle.begin(demand,&oracle,*reference,1,{},true);
    require(oracle.drawTransientScene(*reference->getCanvas(),demand,nullptr,nullptr,true),
            "texture reference draw");
    std::vector<std::uint32_t> a(256*128), b(a.size());
    require(actual->readPixels(info,a.data(),256*4,0,0) && reference->readPixels(info,b.data(),256*4,0,0)
            && a==b,"canonical texture history changed ordered pixels");
}

void checkGrowingInkStream() {
    RasterSkiaSurfaceProvider target, reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"ink stream surfaces");
    SkiaRenderer renderer, direct;
    RenderCacheOptions options;
    options.maxEntries=1;
    require(renderer.setRenderCacheOptions(options) && direct.setRenderCacheOptions({.enabled=false}),
            "ink stream policy");
    RenderPreparationBudget slice;
    slice.maxGroups=4;
    slice.maxMicroseconds=1000000;
    std::vector<ReferenceTraversalEntry> entries;
    for(unsigned i=0;i<8;++i) entries.push_back(stroke(100+i,20+i*8));
    // One long first stroke must not restart at its first coverage step
    // on each appended contact, even before a composite plane exists.
    {
        SkiaRenderer slow;
        auto mark=stroke(500);
        auto content=std::get<CompactStrokeReferenceCommand>(mark.command).content.get();
        content.stroke.knots.clear();
        for(unsigned i=0;i<240;++i)
            content.stroke.knots.push_back({20.+i*.85,40.+std::sin(i*.06)*15,32768});
        mark.command=CompactStrokeReferenceCommand{content};
        mark.record.content=content;
        RenderPreparationBudget one=slice;
        one.maxCoverageSteps=1;
        require(slow.renderFrame(target,plan(190,{mark}),nullptr,&one).code==BackendSubmissionCode::kRetry,
                "first stroke did not yield");
        const auto misses=slow.renderCacheWork().misses;
        auto next=plan(191,{mark,entries.front()});
        require(slow.renderFrame(target,next,nullptr,&one).code==BackendSubmissionCode::kRetry &&
                slow.renderCacheWork().misses==misses,"append restarted unfinished stroke");
        BackendSubmissionResult result;
        unsigned attempts=0;
        do {
            result=slow.renderFrame(target,next,nullptr,&one);
            require(++attempts<200,"unfinished stroke never converged");
        } while(result.code==BackendSubmissionCode::kRetry);
        require(result.code==BackendSubmissionCode::kAccepted &&
                direct.renderFrame(reference,next).code==BackendSubmissionCode::kAccepted &&
                pixels(target)==pixels(reference),"unfinished stroke changed on append");
        // A later job must survive when earlier strokes are already resident.
        // Repeat the eight-contact burst while deliberately limiting coverage.
        SkiaRenderer growing;
        std::vector<ReferenceTraversalEntry> batch(entries.begin(),entries.end()-1);
        require(growing.renderFrame(target,plan(192,batch)).code==BackendSubmissionCode::kAccepted,
                "seed resident ink");
        batch.push_back(mark);
        const auto presents=target.presentCount();
        require(growing.renderFrame(target,plan(193,batch),nullptr,&one).code==BackendSubmissionCode::kRetry,
                "later stroke did not yield");
        const auto started=growing.renderCacheWork().misses;
        for(unsigned n=0;n<8;++n)batch.push_back(stroke(600+n,30+n));
        const auto burst=plan(194,batch);
        require(growing.renderFrame(target,burst,nullptr,&one).code==BackendSubmissionCode::kRetry &&
                growing.renderCacheWork().misses==started && target.presentCount()==presents,
                "append restarted an interrupted non-leading stroke");
        attempts=0;
        do {
            result=growing.renderFrame(target,burst,nullptr,&one);
            require(++attempts<300,"burst never presented");
        } while(result.code==BackendSubmissionCode::kRetry);
        require(result.code==BackendSubmissionCode::kAccepted &&
                direct.renderFrame(reference,burst).code==BackendSubmissionCode::kAccepted &&
                pixels(target)==pixels(reference),"resumed burst changed pixels");
    }
    // A completed ink plane must remain reusable across a burst even when
    // retaining all individual crops would exhaust the shared pool.
    {
        SkiaRenderer limited;
        RenderCacheOptions cap;
        cap.sharedMaxBytes=1536*1024;
        cap.maxBytes=cap.sharedMaxBytes;
        cap.maxEntryBytes=128*1024;
        require(limited.setRenderCacheOptions(cap),"bounded ink options");
        std::vector<ReferenceTraversalEntry> batch;
        auto finish=[&](unsigned frame) {
            auto demand=plan(frame,batch);
            for(unsigned tick=0;tick<128;++tick){
                auto status=limited.renderFrame(target,demand,nullptr,&slice).code;
                if(status==BackendSubmissionCode::kAccepted){
                    require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted &&
                            pixels(target)==pixels(reference),"bounded ink lost pixels");
                    return;
                }
                require(status==BackendSubmissionCode::kRetry,"bounded ink rejected");
            }
            require(false,"bounded ink failed to drain");
        };
        for(unsigned i=0;i<48;++i)batch.push_back(stroke(400+i,20+i%64));
        finish(151);
        auto before=limited.renderCacheWork().rasterizedGroups;
        for(unsigned i=0;i<4;++i)batch.push_back(stroke(500+i,60+i));
        finish(152);
        require(limited.renderCacheWork().rasterizedGroups<=before+4,"bounded append rebuilt its prefix");
        // Append faster than a slice can finish, then stop. Never expose
        // an incomplete prefix, and compare the drained result byte for byte.
        for(unsigned frame=153;frame<158;++frame){
            for(unsigned i=0;i<6;++i)batch.push_back(stroke(frame*10+i,20+i*9));
            const auto presents=target.presentCount();
            const auto demand=plan(frame,batch);
            const auto status=limited.renderFrame(target,demand,nullptr,&slice).code;
            if(status==BackendSubmissionCode::kAccepted){
                require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted &&
                        pixels(target)==pixels(reference),"growing ink changed order");
            }else{
                require(status==BackendSubmissionCode::kRetry && target.presentCount()==presents,
                        "growing ink exposed an unfinished plane");
            }
        }
        finish(157);
        batch.erase(batch.begin()+1);
        finish(158);
        limited.clearRenderCache();
        require(limited.renderCacheWork().entries==0 && limited.renderCacheWork().retainedBytes==0,
                "bounded ink kept resident crops after release");
    }
    const auto before=target.presentCount();
    bool shown=false;
    for(unsigned step=0;step<12;++step) {
        const auto demand=plan(200+step,entries);
        const auto result=renderer.renderFrame(target,demand,nullptr,&slice);
        if(result.code==BackendSubmissionCode::kAccepted) {
            require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted &&
                    pixels(target)==pixels(reference),"appended stream differs from direct");
            if(shown) return;
            shown=true;
        } else {
            require(result.code==BackendSubmissionCode::kRetry && target.presentCount()==before+shown,
                    "partial growing stream published");
        }
        entries.push_back(stroke(2000+2*step,30+step));
        entries.push_back(stroke(2001+2*step,50+step));
    }
    require(false,"continuous appends starved presentation");
}

void checkMarqueeSceneReuse() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "marquee target");
    SkiaRenderer renderer;
    const auto original = plan(1, {stroke(4801)});
    require(renderer.renderFrame(target, original).code == BackendSubmissionCode::kAccepted,
            "marquee initial scene");
    const auto base = pixels(target);
    const auto rasterizations = renderer.rasterizationCount();
    const auto nextPlan = [&](std::uint64_t id, const ReferenceTraversalEntry& entry) {
        const auto& previous = original.frame;
        const FrameState frame{previous.viewId, previous.camera, previous.worldViewport, previous.metrics,
            previous.sceneGeneration, previous.sceneReadToken, previous.surfaceGeneration,
            previous.metricsGeneration, FrameId{id}, previous.viewportClip};
        ReferenceDrawList draw{frame};
        draw.viewportClip = original.referenceDrawList.viewportClip;
        draw.worldToView = original.referenceDrawList.worldToView;
        draw.entries = {entry};
        return FramePlan{frame, std::move(draw)};
    };
    const auto drag = nextPlan(2, original.referenceDrawList.entries.front());
    EditingOverlay marquee{drag.frame};
    marquee.acquisitionOutline = {{40, 20}, {140, 20}, {140, 75}, {40, 75}};
    require(renderer.renderTransientOverlay(target, drag, &marquee).code == BackendSubmissionCode::kAccepted,
            "draw acquisition outline over retained scene");
    require(pixels(target) != base, "acquisition outline was not presented");
    require(renderer.rasterizationCount() == rasterizations, "marquee rebuilt the unchanged scene");
    const auto released = nextPlan(3, original.referenceDrawList.entries.front());
    require(renderer.renderFrame(target, released).code == BackendSubmissionCode::kAccepted,
            "remove acquisition outline");
    require(pixels(target) == base && renderer.rasterizationCount() == rasterizations,
            "release must restore the exact scene without rebuilding it");
    const auto changed = nextPlan(4, stroke(4801, 65));
    require(renderer.renderTransientOverlay(target, changed, &marquee).code == BackendSubmissionCode::kAccepted &&
            renderer.rasterizationCount() > rasterizations,
            "a different painted source must invalidate marquee pixel reuse");
}
// Real browser GPU completion requires an event-loop turn between owner ticks.
// Keep that yield in the private harness; production never sleeps or waits.
template<class... Args>
BackendSubmissionResult navigate(SkiaRenderer& renderer, SkiaSurfaceProvider& provider,
    const CanonicalViewportTransform& camera, Args&&... args) {
#if defined(G5_TEST_WEBGL)
    emscripten_sleep(1);
#endif
    return renderer.renderNavigation(provider,camera,std::forward<Args>(args)...);
}
class FailingPresent final : public SkiaSurfaceProvider {
  public:
    TestSurface raster;bool fail=true;
    std::shared_ptr<GpuCompletionService> gpuCompletionService()const noexcept override{return raster.gpuCompletionService();}
    RenderTargetInfo describe()const noexcept override{return raster.describe();}
    SkiaSurfaceAcquireResult acquire()noexcept override{return raster.acquire();}
    void release()noexcept override{raster.release();}
    BackendSubmissionResult present()noexcept override{return fail?BackendSubmissionResult::retry("injected present failure"):raster.present();}
    BackendSubmissionResult resize(std::uint32_t w,std::uint32_t h)noexcept override{return raster.resize(w,h);}
    BackendSubmissionResult readbackRgba(std::span<std::uint8_t> d)noexcept override{return raster.readbackRgba(d);}
    std::uint64_t generation()const noexcept override{return raster.generation();}
    BackendSubmissionResult advanceGeneration()noexcept override{return raster.advanceGeneration();}
    std::uint64_t readbackCount()const noexcept override{return raster.readbackCount();}
    std::uint64_t cpuCopyCount()const noexcept override{return raster.cpuCopyCount();}
    std::uint64_t presentCount()const noexcept override{return raster.presentCount();}
};
}
void checkRetainedBackground(TestSurface& target,TestSurface& reference){
    auto entry=stroke(82001);auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    c.stroke.knots={{80,60,32768},{150,70,32768}};std::get<CompactStrokeReferenceCommand>(entry.command).content=c;entry.record.content=c;
    entry.record.worldBounds={32,12,198,118};const auto frame=plan(820,{entry});
    SkiaRenderer cached,direct;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
    cached.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    require(cached.renderFrame(target,frame).code==BackendSubmissionCode::kAccepted,"background proof source");
    NavigationSourceQuery sources=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    unsigned proofs=0;NavigationBackgroundQuery background=[&](const foundation::WorldRect& region){++proofs;return !region.intersects(entry.record.worldBounds);};
    const auto presents=target.presentCount();
    require(navigate(cached,target,{1,8,4},frame.frame,sources,false,nullptr,background).code==BackendSubmissionCode::kAccepted&&
            target.presentCount()==presents+1&&cached.navigationWork().presented,
            "known-empty exposed border held navigation behind tile preparation");
    require(proofs>0&&proofs<=4&&cached.submissionCount()==1,"background proof exceeded query cap or emitted canonical receipt");
    const auto feedback=pixels(target);
    require(direct.renderFrame(reference,plan(821,{entry},1,{1,0,0,1,8,4})).code==BackendSubmissionCode::kAccepted&&feedback==pixels(reference),
            "empty-border reprojection changed translated pixels");
    const auto zoomPresents=target.presentCount(),zoomQueries=cached.navigationWork().queries;
    require(navigate(cached,target,{.9F,12.8F,6.4F},frame.frame,sources,false,nullptr,background).code==BackendSubmissionCode::kAccepted&&
            target.presentCount()==zoomPresents+1&&cached.navigationWork().queries-zoomQueries<=4,
            "four empty zoom-out borders lost immediate complete feedback or exceeded query cap");
    SkiaRenderer guarded;options.navigationMaxQueries=1;guarded.setRenderCacheOptions(options);
    require(guarded.renderFrame(target,frame).code==BackendSubmissionCode::kAccepted,"negative background source");
    unsigned failures=0;NavigationBackgroundQuery unknown=[&](const foundation::WorldRect&){++failures;return false;};
    const auto before=target.presentCount();
    for(unsigned i=0;;++i){const auto queries=guarded.navigationWork().queries;
        require(navigate(guarded,target,{1,8,0},frame.frame,sources,false,nullptr,unknown).code==BackendSubmissionCode::kAccepted,"unknown exposure fallback");
        require(guarded.navigationWork().queries-queries<=1,"background proof bypassed shared query budget");
        if(i==0)require(target.presentCount()==before,"unknown exposure falsely certified complete viewport");
        if(!guarded.navigationWork().pending)break;require(i<127,"failed background proof starved tile convergence");
    }
    require(failures==1,"failed exposure proof repeated and starved coverage");
}

void checkRetainedViewportEdge() {
    for (const auto crossesEdge : {false, true}) {
        RasterSkiaSurfaceProvider target, reference;
        require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted &&
                reference.resize(256, 128).code == BackendSubmissionCode::kAccepted,
                "retained viewport edge targets");
        SkiaRenderer renderer, direct;
        auto entry = ReferenceTraversalEntry{};
        const semantic::ShapeContent rectangle{1, 60, 40};
        entry.record.objectId = ObjectId::fromUint64(82501);
        entry.record.kind = semantic::ObjectKind::kShape;
        entry.record.kindVersion = 1;
        entry.record.content = rectangle;
        entry.record.geometryBounds = entry.record.visualBounds = {0, 0, 60, 40};
        const float left = crossesEdge ? -4.0F : 0.0F;
        entry.record.transform.tx = left;
        entry.record.worldBounds = {left, 0, left + 60, 40};
        entry.command = ShapeReferenceCommand{rectangle};
        entry.contributesPixels = true;
        const auto exact = plan(825, {entry}, target.generation());
        require(renderer.renderFrame(target, exact).code == BackendSubmissionCode::kAccepted,
                "retained viewport edge source");
        const auto initial = target.presentCount();
        const NavigationSourceQuery noTiles = [](const auto&, auto&, auto&) { return false; };
        const NavigationBackgroundQuery empty = [&](const auto& region) {
            return !region.intersects(entry.record.worldBounds);
        };
        const auto result = renderer.renderNavigation(target, {.5F, 64, 32}, exact.frame,
            noTiles, false, nullptr, empty);
        if (crossesEdge) {
            require(target.presentCount() == initial, "uncovered shape was replaced with background");
        } else {
            require(result.code == BackendSubmissionCode::kAccepted &&
                    target.presentCount() == initial + 1 && renderer.navigationWork().coverageComplete,
                    "geometry inside the retained viewport prevented empty border proof");
            const auto zoomed = plan(826, {entry}, reference.generation(), {.5, 0, 0, .5, 64, 32});
            require(direct.renderFrame(reference, zoomed).code == BackendSubmissionCode::kAccepted &&
                    pixels(target) == pixels(reference), "viewport edge zoom changed pixels");
        }
    }
}

void checkParentProbeDoesNotBlockNavigation() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "parent probe target");
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.navigationMicroseconds = 50'000;
    renderer.setRenderCacheOptions(options);

    semantic::ObjectRecord shape;
    shape.id = ObjectId::fromUint64(82502);
    shape.kind = semantic::ObjectKind::kShape;
    shape.kind_version = 1;
    shape.content = semantic::ShapeContent{1, 32, 32};
    // The visibility assertion below samples the interior. The canonical
    // default is NoFill, so make that witness explicit.
    shape.properties.entries = {
        {0x100U, semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}}};
    shape.transform.tx = 272;
    shape.transform.ty = 36;
    const auto projected = projectRuntimeScene({&shape, 1}, semantic::SemanticGeneration{1});
    const ReferenceTraversalEntry entry{projected.records.front(), true,
        ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}};
    const auto exact = plan(827, {entry}, target.generation());
    require(renderer.renderFrame(target, exact).code == BackendSubmissionCode::kAccepted,
            "parent probe retained viewport");
    const auto presents = target.presentCount();

    unsigned parentProbes = 0, sourceQueries = 0;
    const NavigationBackgroundQuery backgroundOnly = [&](const auto& region) {
        if (region.right - region.left > 400) {
            ++parentProbes;
            // Force the optional coarse-parent probe to overrun its slice.
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
        }
        return !region.intersects(entry.record.worldBounds);
    };
    const NavigationSourceQuery source = [&](const auto& region, auto& entries, auto& diagnostics) {
        ++sourceQueries;
        if (region.intersects(entry.record.worldBounds)) entries.push_back(entry);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = exact.frame.sceneGeneration.value();
        diagnostics.sceneRevision = exact.frame.sceneReadToken.value();
        return true;
    };
    for (unsigned attempt = 0; attempt < 16 && target.presentCount() == presents; ++attempt) {
        require(renderer.renderNavigation(target, {.8F, 0, 0}, exact.frame, source, false,
                    nullptr, backgroundOnly, &exact).code == BackendSubmissionCode::kAccepted,
                "parent probe navigation request");
        if (attempt == 0) {
            require(parentProbes == 1 && sourceQueries == 0 && target.presentCount() == presents,
                    "test must exhaust the first slice in the background probe");
        }
    }
    require(sourceQueries > 0 && renderer.navigationWork().coverageComplete &&
            target.presentCount() == presents + 1, "slow parent probe starved the visible tile queries");
    const auto rgba = pixels(target);
    const auto inside = (38 * 256 + 230) * 4;
    require(rgba[inside] > 240 && rgba[inside + 1] < 16 && rgba[inside + 2] < 16,
            "first complete feedback lost a newly visible shape");
}

std::vector<ReferenceTraversalEntry> zoomShapeAndConnector(double x,
                                                           semantic::Vec2 end = {118, 64}) {
    semantic::ObjectRecord shape;
    shape.id = ObjectId::fromUint64(81001);
    shape.kind = semantic::ObjectKind::kShape;
    shape.kind_version = 1;
    shape.transform.tx = x;
    shape.transform.ty = 30;
    shape.content = semantic::ShapeContent{1, 22, 20};
    shape.properties.entries = {
        {0x100U, semantic::FillStyleValue{semantic::SolidFill{{0, 0, 1, 1}}}}};
    semantic::ObjectRecord connector;
    connector.id = ObjectId::fromUint64(81002);
    connector.kind = semantic::ObjectKind::kConnector;
    connector.kind_version = 1;
    semantic::ConnectorContent route;
    route.routing = semantic::ConnectorRouting::kOrthogonal;
    route.start.value = semantic::AttachedEndpoint{shape.id, semantic::StablePortAnchor{3}};
    route.end.value = semantic::FreePointEndpoint{end};
    connector.content = route;
    connector.properties.entries = {
        {0x101U, semantic::StrokeStyleValue{semantic::SolidStroke{{1, 0, 0, 1}, 6}}}};
    const auto scene = projectRuntimeScene(std::array{shape, connector});
    return std::vector<ReferenceTraversalEntry>{
        {*scene.find(shape.id),
         true,
         ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}},
        {*scene.find(connector.id), true, ConnectorReferenceCommand{route}}};
}

void checkDenseTransientOrder() {
    RasterSkiaSurfaceProvider target,reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"transient repair targets");
    SkiaRenderer renderer,oracle;
    RenderCacheOptions limits;
    limits.maxEntries=2;
    require(renderer.setRenderCacheOptions(limits) && oracle.setRenderCacheOptions({.enabled=false}),
            "transient repair limits");
    const auto build=[](double x,bool recolor){
        auto entries=zoomShapeAndConnector(x);
        for(unsigned i=0;i<70;++i){
            semantic::ObjectRecord shape;
            shape.id=ObjectId::fromUint64(82000+i);
            shape.kind=semantic::ObjectKind::kShape;
            shape.kind_version=1;
            shape.transform.tx=8+(i%12)*20;
            shape.transform.ty=6+(i/12)*19;
            shape.content=semantic::ShapeContent{1+i%3,19,17};
            shape.properties.entries={{0x100U,semantic::FillStyleValue{
                semantic::SolidFill{{.05F,recolor?.3F:.7F,.3F,.6F}}}}};
            const auto projected=projectRuntimeScene({&shape,1});
            entries.push_back({projected.records.front(),true,
                ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}});
        }
        return entries;
    };
    const auto compare=[&](const FramePlan& frame,const EditingOverlay& overlay){
        require(renderer.renderTransientOverlay(target,frame,&overlay).code==BackendSubmissionCode::kAccepted &&
                oracle.renderTransientOverlay(reference,frame,&overlay).code==BackendSubmissionCode::kAccepted,
                "transient patch failed to present");
        require(pixels(target)==pixels(reference),"static patch changed z-order, edges or old pose");
    };
    for(const auto x:{17.,55.,96.,38.}){
        auto entries=build(x,x==38.);
        const auto& active=entries.front().record;
        const EditingOverlayInput selected{.selectedObject=active.objectId,.worldBounds=active.worldBounds,
            .objectTransform=active.transform,.selected=true,.active=true};
        const auto frame=plan(610,std::move(entries),target.generation());
        EditingOverlay overlay(frame.frame);
        require(overlay.update(selected),"active shape overlay");
        compare(frame,overlay);
    }
    for(const auto opacity:{.2F,.4F,.8F}){
        auto entries=build(24,false);
        entries.push_back(stroke(82086));
        entries.back().presentationOpacity=opacity;
        foundation::DocumentBackground paper;
        paper.mode=foundation::BackgroundMode::kNotebook;
        paper.patternColor={.3F,.4F,.6F,.5F};
        const auto frame=plan(611,std::move(entries),target.generation(),{},{0,0,256,128},paper);
        compare(frame,EditingOverlay(frame.frame));
    }
    // A change in any old group must invalidate a trailing-append witness.
    RenderGroupManager groups;
    auto scene=build(17,false);
    const foundation::WorldRect clip{0,0,256,128};
    require(!groups.update(scene,clip,1).unchangedPrefix,"unseeded prefix");
    scene.push_back(stroke(82088));
    require(groups.update(scene,clip,1).unchangedPrefix,"unchanged base and one append");
    require(groups.update(scene,clip,1).unchangedPrefix,"identical retry");
    std::swap(scene[1],scene[2]);
    require(!groups.update(scene,clip,1).unchangedPrefix,"reordered prefix");
    scene.back().presentationOpacity=.2F;
    require(!groups.update(scene,clip,1).unchangedPrefix,"preview opacity entered prefix");
    scene.pop_back();
    require(!groups.update(scene,clip,1).unchangedPrefix,"removed source entered prefix");
    require(!groups.update(scene,clip,2).unchangedPrefix,"changed resource epoch entered prefix");
}

// A thin elbow can join a preceding rectangle's AA batch when distant
// shapes are omitted. Check the displayed pixels, including the old endpoint,
// against an uncached full draw at a fractional camera offset and 2x density.
void checkDenseLocalEditCoverage(unsigned fillOnlyCount) {
    TestSurface target, reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted, "dense edit surfaces");
    SkiaRenderer renderer, oracle;
    require(oracle.setRenderCacheOptions({.enabled=false}),"uncached dense edit reference");
    const auto box=[](unsigned id,double x) {
        semantic::ObjectRecord shape;
        shape.id=ObjectId::fromUint64(id);
        shape.kind=semantic::ObjectKind::kShape;
        shape.kind_version=1;
        shape.transform.tx=x;
        shape.transform.ty=100;
        shape.content=semantic::ShapeContent{1,28,24};
        shape.properties.entries={
            {0x100U,semantic::FillStyleValue{semantic::SolidFill{{.25F,.55F,.85F,1}}}},
            {0x101U,semantic::StrokeStyleValue{semantic::SolidStroke{{.1F,.2F,.3F,1},2}}}};
        return shape;
    };
    std::vector<ReferenceTraversalEntry> scene;
    // The SDK projects a distinct empty label layout even on unlabelled
    // shapes. Also cover a change of stroke style just before the endpoint.
    runtime::MemoryResourceProvider resources;
    text::RichTextLayoutService layouts(resources,{128,1});
    for (unsigned i=0;i<1024+fillOnlyCount;++i) {
        auto shape=box(90000+i,960+(i%4)*32);
        if (i>=1024) shape.properties.entries.pop_back();
        const auto projection=projectRuntimeScene({&shape,1},{},&layouts);
        const auto& record=projection.records.front();
        require(record.textLayout!=nullptr,"missing empty shape layout");
        scene.push_back({record,true,ShapeReferenceCommand{
            std::get<semantic::ShapeContent>(shape.content),record.textLayout}});
    }
    const auto source=box(81001,95), obstacle=box(81003,455);
    semantic::ObjectRecord wire;
    wire.id=ObjectId::fromUint64(81002);
    wire.kind=semantic::ObjectKind::kConnector;
    wire.kind_version=1;
    semantic::ConnectorContent route;
    route.routing=semantic::ConnectorRouting::kOrthogonal;
    route.start.value=semantic::AttachedEndpoint{source.id,semantic::StablePortAnchor{2}};
    route.end.value=semantic::FreePointEndpoint{{900,112}};
    wire.content=route;
    wire.properties.entries={{0x101U,semantic::StrokeStyleValue{semantic::SolidStroke{{1,0,0,1},2}}}};
    RenderPreparationBudget slice{};
    std::uint64_t serial=0;
    auto check=[&](bool blocked) {
        std::vector<semantic::ObjectRecord> objects{source,wire};
        if (blocked) objects.push_back(obstacle);
        const auto projection=projectRuntimeScene(objects);
        auto entries=scene;
        for (const auto& obj:objects) {
            const auto* record=projection.find(obj.id);
            require(record!=nullptr,"dense edit scene projection");
            if (obj.id==wire.id) {
                const auto* path=std::get_if<scene::ConnectorGeometry>(&record->derivedGeometry);
                require(path && (blocked ? path->route.size()>2 : path->route.size()==2),
                        "dense edit did not switch between straight and detour");
                entries.push_back({*record,true,ConnectorReferenceCommand{route}});
            } else {
                entries.push_back({*record,true,ShapeReferenceCommand{
                    std::get<semantic::ShapeContent>(obj.content)}});
            }
        }
        const auto frame=plan(++serial,std::move(entries),target.generation(),
                              {.11146067,0,0,.11146067,8.067,20.965},{0,0,128,64},{},false,2);
        const auto before=renderer.renderCacheWork().directGroups;
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        require(renderer.renderFrame(target,frame,nullptr,&slice).code==BackendSubmissionCode::kAccepted &&
                oracle.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted,"dense edit submission");
        const auto actual=pixels(target);
        require(actual==pixels(reference),"dense edit AA differs from full paint");
        const auto draws=renderer.renderCacheWork().directGroups-before;
        if (serial==1) require(draws>=scene.size(),"missing dense reference scene");
        else require(draws>0 && draws<16,"dense edit repainted scene");
        return actual;
    };
    const auto original=check(false);
    const auto edited=check(true);
    require(original!=edited && check(false)==original && check(true)==edited,"dense edit undo/redo pixels");
}

void checkLocalEditPresentation() {
    RasterSkiaSurfaceProvider target, reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted, "local edit surfaces");
    SkiaRenderer renderer, oracle;
    require(oracle.setRenderCacheOptions({.enabled=false}),"disable reference cache");
    std::vector<ReferenceTraversalEntry> scene;
    for (unsigned i=0;i<1024;++i) {
        auto shape=zoomShapeAndConnector(180+i%40).front();
        shape.record.objectId=ObjectId::fromUint64(90000+i);
        scene.push_back(std::move(shape));
    }
    auto link=zoomShapeAndConnector(35);
    scene.insert(scene.end(),link.begin(),link.end());
    scene.push_back(stroke(81300));
    RenderPreparationBudget slice{};
    std::uint64_t serial=0;
    auto check=[&](bool local, WorldToViewAffine camera={}, foundation::DocumentBackground background={}) {
        const auto frame=plan(++serial,scene,target.generation(),camera,{0,0,256,128},background);
        // A full repaint may composite retained groups. Account for both
        // fresh rasterization and cache hits to distinguish local repair.
        const auto before=renderer.renderCacheWork();
        auto result=renderer.renderFrame(target,frame,nullptr,&slice);
        for (unsigned i=0;i<32 && result.code==BackendSubmissionCode::kRetry;++i)
            result=renderer.renderFrame(target,frame,nullptr,&slice);
        require(result.code==BackendSubmissionCode::kAccepted,"local edit submission");
        require(oracle.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted &&
                pixels(target)==pixels(reference),"local edit differs from full paint");
        const auto after=renderer.renderCacheWork();
        const auto draws=(after.rasterizedGroups-before.rasterizedGroups)+(after.hits-before.hits);
        require(local ? draws<16 : draws>=1024, local ? "unchanged shapes repainted" : "unsafe scene reuse");
    };
    check(false);
    check(true); // A new scene revision with no visible changes.
    const auto original=pixels(target);
    auto moved=zoomShapeAndConnector(58,{122,70});
    std::copy(moved.begin(),moved.end(),scene.begin()+1024);
    check(true);
    require(original!=pixels(target),"moving the attached shape had no visible effect");
    auto obstacle=zoomShapeAndConnector(96).front();
    obstacle.record.objectId=ObjectId::fromUint64(81301);
    scene.insert(scene.end()-1,obstacle);
    check(true);
    scene.erase(scene.end()-2);
    std::copy(link.begin(),link.end(),scene.begin()+1024);
    check(true);
    require(original==pixels(target),"undo left old route pixels");
    std::swap(scene[1024],scene[1025]);
    check(false);
    std::swap(scene[1024],scene[1025]);
    check(false);
    renderer.invalidatePresentationResources();
    check(false);
    scene[1024].presentationOpacity=.5F;
    check(false);
    scene[1024].presentationOpacity=1;
    check(false);
    check(false,{1,0,0,1,4,2});
    foundation::DocumentBackground grid;
    grid.mode=foundation::BackgroundMode::kGrid;
    check(false,{1,0,0,1,4,2},grid);
    std::copy(moved.begin(),moved.end(),scene.begin()+1024);
    check(true,{1,0,0,1,4,2},grid);
}

// Two frame opportunities between wheel inputs. A full rebuild of the unrelated
// masked ink cannot finish in that interval; a visible result must still carry
// the new paint order, positions and connector, including the cleared pixels.
void checkZoomInAfterEdit(bool moveShape) {
    RasterSkiaSurfaceProvider target, reference;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted &&
                reference.resize(256, 128).code == BackendSubmissionCode::kAccepted,
            "edit zoom surfaces");
    const auto round =
        *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
    const auto makeStroke =
        [&](unsigned id, double x1, double x2, double y, std::array<double, 4> color) {
            auto config = round;
            config.size = 16;
            config.color = color;
            semantic::ObjectRecord object;
            object.id = ObjectId::fromUint64(id);
            object.kind = semantic::ObjectKind::kVectorStroke;
            object.kind_version = 3;
            object.content = semantic::CompactStrokeContent{
                {config, id, {{x1, y, 32768}, {(x1 + x2) / 2, y, 32768}, {x2, y, 32768}}}};
            const auto scene = projectRuntimeScene({&object, 1});
            return ReferenceTraversalEntry{
                scene.records.front(),
                true,
                CompactStrokeReferenceCommand{
                    std::get<semantic::CompactStrokeContent>(object.content)}};
        };
    auto before = zoomShapeAndConnector(52);
    for (unsigned i = 0; i < 16; ++i) {
        auto dense = makeStroke(81100 + i, 150, 230, 28 + 4 * i, {0, 0, 0, 1});
        semantic::SweptCircleMask cut;
        cut.segments.push_back({{{172, 15}, 4}, {{172, 110}, 4}, {172, 40}, {172, 80}});
        dense.record.eraseMasks.push_back({ObjectId::fromUint64(81200 + i), std::move(cut)});
        before.push_back(std::move(dense));
    }
    before.push_back(makeStroke(81004, 94, 118, 84, {0, 1, 0, 1}));
    auto after = before;
    if (moveShape) {
        const auto moved = zoomShapeAndConnector(88);
        require(moved[1].record.derivedGeometry != before[1].record.derivedGeometry,
                "bound connector must reroute");
        std::copy(moved.begin(), moved.end(), after.begin());
    } else {
        after.insert(after.end() - 1, makeStroke(81005, 62, 108, 84, {1, 0, 0, .6}));
    }

    // A local edit must not hide an unrelated reorder or a changed overlay.
    auto unproven = after;
    std::swap(unproven[2], unproven[3]);
    require(!internal::navigationPixelDamage(before, unproven, true),
            "reordered old ink accepted for reuse");
    unproven = after;
    unproven.back().presentationOpacity = .5;
    require(!internal::navigationPixelDamage(before, unproven, true),
            "changed foreground opacity accepted for reuse");

    SkiaRenderer renderer, direct;
    RenderCacheOptions options;
    options.navigationMaxSteps = 8;
    options.navigationMicroseconds = 100'000;
    renderer.setRenderCacheOptions(options);
    const auto initial = plan(1, before, target.generation());
    require(renderer.renderFrame(target, initial).code == BackendSubmissionCode::kAccepted,
            "initial edit zoom scene");
    std::vector<std::pair<int, int>> witnesses{
        {63, 40}, {99, 40}, {74, 84}, {101, 84}, {159, 56}, {172, 56}};
    if (moveShape) {
        const auto oldPixels = pixels(target);
        require(direct.renderFrame(reference, plan(2, after, reference.generation())).code ==
                    BackendSubmissionCode::kAccepted,
                "settle moved rectangle and rerouted connector");
        const auto movedPixels = pixels(reference);
        // Look for an interior point on each shaft which is clear paper in the
        // other pose, so the test doesn't depend on the router's choice of bend.
        const auto routeWitness = [](const auto& ink, const auto& paper) -> std::pair<int, int> {
            for (int y = 48; y < 74; ++y) {
                for (int x = 48; x < 128; ++x) {
                    bool interior = true;
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) {
                            const auto at = ((y + dy) * 256 + x + dx) * 4;
                            interior &= ink[at] > 245 && ink[at + 1] < 12 && ink[at + 2] < 12 &&
                                        paper[at] > 245 && paper[at + 1] > 245 &&
                                        paper[at + 2] > 245;
                        }
                    if (interior)
                        return {x, y};
                }
            }
            throw std::runtime_error("missing distinct connector shaft in reference images");
        };
        witnesses.push_back(routeWitness(oldPixels, movedPixels));
        witnesses.push_back(routeWitness(movedPixels, oldPixels));
    }
    const NavigationSourceQuery query = [&](const auto& area, auto& entries, auto& proof) {
        for (const auto& e : after)
            if (e.record.worldBounds.intersects(area))
                entries.push_back(e);
        proof.sceneStamped = true;
        proof.semanticGeneration = proof.sceneRevision = 2;
        return true;
    };
    unsigned positions = 0;
    for (unsigned step = 1; step <= 6; ++step) {
        const float scale = 1 + step * .125F, tx = (1 - scale) * 108, ty = (1 - scale) * 64;
        const auto current = plan(2, after, target.generation(), {scale, 0, 0, scale, tx, ty});
        const auto count = target.presentCount();
        for (unsigned frame = 0; frame < 2 && target.presentCount() == count; ++frame)
            (void)renderer.renderNavigation(
                target, {scale, tx, ty}, current.frame, query, false, nullptr, {}, &current);
        if (target.presentCount() == count)
            continue;
        ++positions;
        require(direct.renderFrame(reference, current).code == BackendSubmissionCode::kAccepted,
                "direct edit zoom oracle");
        const auto actual = pixels(target), expected = pixels(reference);
        // Old and new rectangle, exposed route, inserted and foreground ink,
        // plus old pigment and its existing cut. Compare interior samples.
        for (const auto& [x, y] : witnesses) {
            const auto at = (unsigned(y * scale + ty) * 256 + unsigned(x * scale + tx)) * 4;
            for (unsigned c = 0; c < 4; ++c)
                require(std::abs(int(actual[at + c]) - expected[at + c]) <= 10,
                        "zoom feedback used stale or double-painted pixels");
        }
    }
    require(positions >= 4,
            "edit followed by six zoom-in inputs starved the intermediate positions");
}

enum class DragRelease { kMatching, kNewEndpoint, kNewRoute };
void checkDragPreviewZoomHandoff(DragRelease release) {
    const bool changed = release != DragRelease::kMatching;
    RasterSkiaSurfaceProvider target, reference;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted &&
                reference.resize(256, 128).code == BackendSubmissionCode::kAccepted,
            "drag handoff surfaces");
    const auto scene = [&](const auto& entries, unsigned revision, unsigned camera, float zoom) {
        const float tx = 128 * (1 - zoom), ty = 64 * (1 - zoom);
        const FrameState frame{ViewId{1},
                               {{128, 64}, zoom, 0, CameraGeneration{camera}},
                               {-tx / zoom, -ty / zoom, (256 - tx) / zoom, (128 - ty) / zoom},
                               {256, 128, 256, 128, 1, 1},
                               semantic::SemanticGeneration{revision},
                               SceneRevision{revision},
                               SurfaceGeneration{target.generation()},
                               MetricsGeneration{1},
                               FrameId{camera},
                               {0, 0, 256, 128}};
        ReferenceDrawList list{frame};
        list.entries = entries;
        list.worldToView = {zoom, 0, 0, zoom, tx, ty};
        list.viewportClip = frame.viewportClip;
        return FramePlan{frame, std::move(list)};
    };
    SkiaRenderer renderer, direct;
    const auto lastMove = zoomShapeAndConnector(90);
    const auto preview = scene(lastMove, 1, 1, 1);
    EditingOverlay overlay(preview.frame);
    require(overlay.update({.selectedObject = lastMove[0].record.objectId,
                            .worldBounds = lastMove[0].record.worldBounds,
                            .selected = true,
                            .active = true,
                            .frameStyle = SelectionFrameStyle::kPadded}),
            "drag selection");
    require(renderer.renderTransientOverlay(target, preview, &overlay, {}, true).code ==
                BackendSubmissionCode::kAccepted,
            "paint last drag position with selection chrome");
    const auto dragPixels = pixels(target);
    require(direct.renderFrame(reference, preview).code == BackendSubmissionCode::kAccepted,
            "clean drag reference");
    const auto clean = pixels(reference);

    // Cancel or a superseding input can leave the Scene generation unchanged.
    // The preview must still qualify against the current ordered source list.
    const auto committed = release == DragRelease::kNewEndpoint ? zoomShapeAndConnector(56)
                           : release == DragRelease::kNewRoute
                               ? zoomShapeAndConnector(90, {138, 82})
                               : lastMove;
    const auto current = scene(committed, changed ? 1 : 2, 2, 1.5F);
    const auto initial = target.presentCount();
    bool allowTileQueries = false;
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& proof) {
        if (!allowTileQueries && region != preview.frame.worldViewport)
            return false;
        for (const auto& e : committed)
            if (e.record.worldBounds.intersects(region))
                entries.push_back(e);
        proof.sceneStamped = true;
        proof.semanticGeneration = proof.sceneRevision = current.frame.sceneGeneration.value();
        return true;
    };
    const auto zoom = [&] {
        (void)renderer.renderNavigation(
            target, {1.5F, -64, -32}, current.frame, query, false, nullptr, {}, &current);
    };
    zoom();
    if (changed) {
        allowTileQueries = true;
        for (unsigned i = 0; i < 32 && target.presentCount() == initial; ++i)
            zoom();
    }
    require(target.presentCount() > initial, "zoom could not present the completed drag preview");
    require(direct.renderFrame(reference, current).code == BackendSubmissionCode::kAccepted,
            "zoom reference");
    const auto actual = pixels(target), expected = pixels(reference);
    const auto sample = [](int x, int y) {
        return (int((y + .5) * 1.5 - 32) * 256 + int((x + .5) * 1.5 - 64)) * 4;
    };
    for (const auto x : {67, 101}) {
        const auto at = sample(x, 40);
        for (unsigned c = 0; c < 4; ++c)
            require(std::abs(int(actual[at + c]) - expected[at + c]) <= 2,
                    "wrong drag endpoint in zoom frame");
    }
    if (changed) {
        unsigned changedRouteSamples = 0;
        for (int y = 49; y < 85; ++y)
            for (int x = 50; x < 142; ++x) {
                const auto base = (y * 256 + x) * 4, at = sample(x, y);
                const bool wasShaft =
                    clean[base] > 245 && clean[base + 1] < 16 && clean[base + 2] < 16;
                const bool wasPaper =
                    clean[base] > 245 && clean[base + 1] > 245 && clean[base + 2] > 245;
                const bool nowShaft =
                    expected[at] > 245 && expected[at + 1] < 16 && expected[at + 2] < 16;
                const bool nowPaper =
                    expected[at] > 245 && expected[at + 1] > 245 && expected[at + 2] > 245;
                if (!(wasShaft && nowPaper) && !(wasPaper && nowShaft))
                    continue;
                // Ignore anti-aliased edges of the reference route.
                const auto minG = std::min({expected[at + 1],
                                            expected[at - 8 + 1],
                                            expected[at + 8 + 1],
                                            expected[at - 2 * 256 * 4 + 1],
                                            expected[at + 2 * 256 * 4 + 1]});
                const auto maxG = std::max({expected[at + 1],
                                            expected[at - 8 + 1],
                                            expected[at + 8 + 1],
                                            expected[at - 2 * 256 * 4 + 1],
                                            expected[at + 2 * 256 * 4 + 1]});
                if (maxG - minG > 16)
                    continue;
                require(std::abs(int(actual[at + 1]) - expected[at + 1]) < 50,
                        "superseded connector in zoom feedback");
                ++changedRouteSamples;
            }
        require(changedRouteSamples > 4, "superseded route needs visibly different pixels");
    }
    // Compare the moved handle pixels against clean paper in the exact reference.
    unsigned chrome = 0;
    for (int y = 22; y < 57; ++y)
        for (int x = 82; x < 120; ++x) {
            const auto native = (y * 256 + x) * 4, zoomed = sample(x, y);
            if (dragPixels[native] >= 170 || clean[native] < 250 || clean[native + 1] < 250 ||
                clean[native + 2] < 250 || expected[zoomed] < 250 || expected[zoomed + 1] < 250 ||
                expected[zoomed + 2] < 250)
                continue;
            bool solidPaper = true;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    const auto q = ((y + dy) * 256 + x + dx) * 4;
                    solidPaper &= clean[q] > 250 && clean[q + 1] > 250 && clean[q + 2] > 250;
                }
            if (!solidPaper)
                continue;
            require(actual[zoomed] > 235 && actual[zoomed + 1] > 235 && actual[zoomed + 2] > 235,
                    "selection chrome was baked into the retained image");
            ++chrome;
        }
    require(chrome > 8, "drag produced no testable selection outline");
}

void checkNavigationPaperHoles(bool translated) {
    for (const bool touchesGutter : {false, true}) {
        RasterSkiaSurfaceProvider target;
        require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "paper hole target");
        const auto view = plan(825, {}, target.generation());
        internal::SkiaNavigationTiles tiles;
        internal::RetainedNavigationSource retained;
        retained.bounds = {0, 0, 160, 128};
        retained.density = 1;
        retained.translated = translated;
        if (!translated) retained.completeWithInk = [](SkCanvas&, internal::SkiaGpuLifetime&) { return true; };
        const foundation::WorldRect content = touchesGutter
            ? foundation::WorldRect{148, 36, 159, 68} : foundation::WorldRect{48, 36, 59, 68};
        retained.draw = [&](SkCanvas& canvas, const auto&) {
            SkPaint ink;
            ink.setColor(SK_ColorBLUE);
            canvas.drawRect(SkRect::MakeLTRB(content.left, content.top, content.right, content.bottom), ink);
        };
        unsigned queries = 0;
        const NavigationBackgroundQuery background = [&](const auto& area) {
            ++queries;
            require(area.left <= 158 && area.right >= 258, "paper hole query omitted the sampling gutter");
            return !content.intersects(area);
        };
        const NavigationSourceQuery noTiles = [](const auto&, auto&, auto&) { return false; };
        RenderCacheOptions options;
        options.navigationMicroseconds = 1'000'000;
        options.navigationMaxQueries = 1;
        const auto before = target.presentCount();
        auto result = tiles.render(target, {1, 0, 0}, view.frame, noTiles, 1, options,
            std::make_shared<resources::ResourceBudgetManager>(), false, &retained, nullptr, nullptr,
            {}, {}, {}, {}, 0xffffffffU, {}, true, {}, background);
        require(queries == 1 && tiles.work.queries == 1, "paper hole proof exceeded its query quota");
        if (touchesGutter) {
            require(target.presentCount() == before && !tiles.work.coverageComplete,
                    "paper was presented next to unproven ink");
        } else {
            require(result.code == BackendSubmissionCode::kAccepted && tiles.work.coverageComplete &&
                    target.presentCount() == before + 1, "proven hole did not reveal the retained ink");
            const auto actual = pixels(target);
            require(actual[(45 * 256 + 52) * 4] == 0 && actual[(45 * 256 + 201) * 4] == 255,
                    "an empty paper strip erased retained ink or left a hole");
        }
    }
}

void checkAppendedStrokeNavigation(const char* profile = nullptr, bool coveredByLaterInk = false) {
    const bool confirmedInsert = profile != nullptr;
    const bool textured = confirmedInsert && std::string_view(profile) != "round-handdrawn";
    RasterSkiaSurfaceProvider target, reference;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted &&
            reference.resize(256, 128).code == BackendSubmissionCode::kAccepted,
            "append navigation targets");
    const auto rectangle = [](unsigned id, double x, semantic::ColorValue color) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(id);
        object.kind = semantic::ObjectKind::kShape;
        object.kind_version = 1;
        object.transform.tx = x;
        object.transform.ty = 34;
        object.content = semantic::ShapeContent{1, 36, 36};
        object.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{color}}}};
        const auto projected = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
        return ReferenceTraversalEntry{projected.records.front(), true,
            ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
    };
    auto oldShape = rectangle(82511, 26, {0, 0, 1, 1});
    auto layout = std::make_shared<text::TextLayoutSnapshot>();
    layout->digest = "append-test-layout";
    oldShape.record.textLayout = layout;
    std::get<ShapeReferenceCommand>(oldShape.command).labelLayout = layout;
    const auto exposed = rectangle(82512, 274, {1, 0, 0, 1});
    auto appended = stroke(82513);
    auto ink = std::get<CompactStrokeReferenceCommand>(appended.command).content.get();
    ink.stroke.config = *ink::BrushPackageCatalog{}.loadDefault(
        profile ? profile : "round-handdrawn", textured ? 3 : 4).package.compactConfig;
    ink.stroke.config.opacity = .55F;
    ink.stroke.config.size = 18;
    ink.stroke.knots = {{80, 62, 32768}, {110, 62, 32768}, {152, 62, 32768}};
    semantic::ObjectRecord object;
    object.id = appended.record.objectId;
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    object.content = ink;
    appended.record = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{2}).records.front();
    appended.command = CompactStrokeReferenceCommand{ink};

    SkiaRenderer renderer, direct;
    RenderCacheOptions options;
    options.navigationMicroseconds = 50'000;
    renderer.setRenderCacheOptions(options);
    std::vector<ReferenceTraversalEntry> original{oldShape};
    auto foreground = appended;
    if (coveredByLaterInk) {
        auto upper = ink;
        upper.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
        upper.stroke.config.color = {0, 0, 1, 1};
        upper.stroke.config.opacity = 1;
        upper.stroke.config.size = 24;
        upper.stroke.knots = {{110, 40, 32768}, {110, 86, 32768}};
        object.id = ObjectId::fromUint64(82515);
        object.content = upper;
        foreground.record = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1}).records.front();
        foreground.command = CompactStrokeReferenceCommand{upper};
        original.push_back(foreground);
    }
    const auto before = plan(825, std::move(original), target.generation());
    require(renderer.renderFrame(target, before).code == BackendSubmissionCode::kAccepted,
            "append navigation initial pixels");
    const auto submits = renderer.submissionCount(), presents = target.presentCount();
    // Scene recovery may publish new immutable wrappers for the same layout.
    auto rebuilt = oldShape;
    rebuilt.record.textLayout = std::make_shared<text::TextLayoutSnapshot>(*layout);
    std::get<ShapeReferenceCommand>(rebuilt.command).labelLayout = rebuilt.record.textLayout;
    std::vector<ReferenceTraversalEntry> edited{rebuilt, exposed, appended};
    if (coveredByLaterInk) edited.push_back(foreground);
    const auto current = plan(826, std::move(edited), target.generation(), {.8, 0, 0, .8, 0, 0});
    auto offscreen = rectangle(82514, 350, {1, 0, 0, 1});
    offscreen.command = GroupReferenceCommand{};
    offscreen.contributesPixels = false;
    const FramePlan* scene = &current;
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& diagnostics) {
        for (const auto& entry : scene->referenceDrawList.entries)
            if (region.intersects(entry.record.worldBounds)) entries.push_back(entry);
        if (scene == &current && region.intersects(offscreen.record.worldBounds)) entries.push_back(offscreen);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = scene->frame.sceneGeneration.value();
        diagnostics.sceneRevision = scene->frame.sceneReadToken.value();
        return true;
    };
    const NavigationBackgroundQuery background = [&](const auto& region) {
        return std::none_of(scene->referenceDrawList.entries.begin(),
            scene->referenceDrawList.entries.end(),
            [&](const auto& entry) { return region.intersects(entry.record.worldBounds); });
    };
    if (confirmedInsert)
        renderer.noteIndependentInkInsert(appended.record.objectId, appended.record.worldBounds, before.frame.sceneGeneration.value(),
            before.frame.sceneReadToken.value(), current.frame.sceneGeneration.value(), current.frame.sceneReadToken.value());
    for (unsigned attempt = 0; attempt < 12 && target.presentCount() == presents; ++attempt)
        require(navigate(renderer, target, {.8F, 0, 0}, current.frame, query, false, nullptr,
                         background, &current).code == BackendSubmissionCode::kAccepted,
                "append navigation request");
    const auto work = renderer.navigationWork();
    require(work.presented && work.retainedFraction > .5,
            "single appended stroke discarded the unaffected viewport");
    if (confirmedInsert) {
        require(work.regionalPlaneQueries == 0, "a confirmed ink insert revalidated the whole viewport");
        // At .8 zoom a full retained plane covers .64 of the viewport.
        require(coveredByLaterInk ? work.retainedFraction < .63 : work.retainedFraction > .639,
                "ink patch ignored the order of overlapping strokes");
    }
    require(renderer.submissionCount() == submits, "append feedback submitted a canonical frame");
    require(direct.renderFrame(reference, current).code == BackendSubmissionCode::kAccepted,
            "append independent pixels");
    const auto actual = pixels(target), expected = pixels(reference);
    for (const auto& [x, y] : {std::pair{36, 40}, std::pair{89, 50}, std::pair{230, 40}}) {
        // Zoom feedback resamples the original material texture. Compare
        // its deposited pigment over the whole footprint below.
        if (textured && !coveredByLaterInk && x == 89) continue;
        const auto start = (y * 256 + x) * 4;
        for (int channel = 0; channel < 4; ++channel)
            require(std::abs(int(actual[start + channel]) - int(expected[start + channel])) <= 2,
                    "append feedback changed an interior pixel or drew the stroke twice");
    }
    if (textured) {
        unsigned deposited = 0, referenceInk = 0;
        for (int y = 30; y < 70; ++y) for (int x = 53; x < (coveredByLaterInk ? 76 : 134); ++x) {
            const auto offset = (y * 256 + x) * 4;
            deposited += 255 - actual[offset];
            referenceInk += 255 - expected[offset];
        }
        require(referenceInk > 500 && deposited * 4 > referenceInk * 3 &&
                deposited * 4 < referenceInk * 5, "zoom feedback lost or duplicated textured ink");
    }
    if (confirmedInsert && !textured && !coveredByLaterInk) {
        auto overlay = ink;
        overlay.stroke.config.color = {1, 0, 0, 1};
        overlay.stroke.knots = {{106, 52, 32768}, {106, 90, 32768}};
        object.id = ObjectId::fromUint64(82516);
        object.content = overlay;
        const ReferenceTraversalEntry second{projectRuntimeScene({&object, 1}).records.front(), true,
                                              CompactStrokeReferenceCommand{overlay}};
        const auto both = plan(827, {rebuilt, exposed, appended, second}, target.generation(), {.8, 0, 0, .8, 0, 0});
        const auto undoSecond = plan(828, {rebuilt, exposed, appended}, target.generation(), {.8, 0, 0, .8, 0, 0});
        const auto undoFirst = plan(829, {rebuilt, exposed}, target.generation(), {.8, 0, 0, .8, 0, 0});
        renderer.noteIndependentInkInsert(second.record.objectId, second.record.worldBounds, 826, 826, 827, 827);
        for (const auto* update : {&both, &undoSecond, &undoFirst}) {
            scene = update;
            const auto initial = target.presentCount();
            for (unsigned attempt = 0; attempt < 16 && target.presentCount() == initial; ++attempt)
                (void)navigate(renderer, target, {.8F, 0, 0}, scene->frame, query, false, nullptr, background, scene);
            require(target.presentCount() > initial,
                    update == &both ? "second added stroke not presented" : "undo not presented");
            require(direct.renderFrame(reference, *scene).code == BackendSubmissionCode::kAccepted,
                    "subsequent edit reference frame");
            const auto actual = pixels(target), expected = pixels(reference);
            for (const auto [x,y] : {std::pair{72,50}, std::pair{85,50}, std::pair{85,61}}) {
                const auto offset = (y*256+x)*4;
                for (unsigned channel = 0; channel < 4; ++channel)
                    require(std::abs(int(actual[offset+channel])-int(expected[offset+channel])) <= 3,
                            "a subsequent edit reused stale or double-painted ink");
            }
        }
    }

}

void checkTranslatedEdgeQueries() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "edge strip target");
    const auto makeStroke = [](std::uint64_t id, double left, double right, double cutX) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(id);
        object.kind = semantic::ObjectKind::kVectorStroke;
        object.kind_version = 3;
        semantic::CompactStrokeContent content;
        content.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
        content.stroke.config.size = 8;
        content.stroke.seed = id;
        content.stroke.knots = {{left, 60, 32768}, {right, 60, 32768}};
        object.content = content;
        semantic::SweptCircleMask mask;
        for (unsigned i = 0; i < 200; ++i) {
            mask.segments.push_back({{{cutX, 40}, 6}, {{cutX, 80}, 6}, {cutX, 52}, {cutX, 68}});
        }
        object.erase_masks = {{ObjectId::fromUint64(id + 100), std::move(mask)}};
        const auto scene = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
        return ReferenceTraversalEntry{scene.records.front(), true, CompactStrokeReferenceCommand{content}};
    };
    const auto inside = makeStroke(85701, 256, 269, 258);
    const auto exposed = makeStroke(85702, 260, 350, 304);
    const FrameState basis{ViewId{1}, {{160, 64}, 1, 0, CameraGeneration{1}},
        {32, 0, 288, 128}, {256, 128, 256, 128, 1, 1}, semantic::SemanticGeneration{857},
        SceneRevision{857}, SurfaceGeneration{target.generation()}, MetricsGeneration{1},
        FrameId{857}, {0, 0, 256, 128}};
    ReferenceDrawList firstDraw{basis};
    firstDraw.worldToView = {1, 0, 0, 1, -32, 0};
    firstDraw.viewportClip = basis.viewportClip;
    firstDraw.entries = {inside, exposed};
    const FramePlan initial{basis, std::move(firstDraw)};
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.navigationMaxSteps = 4;
    options.navigationMicroseconds = 1'000'000;
    renderer.setRenderCacheOptions(options);
    require(renderer.renderFrame(target, initial).code == BackendSubmissionCode::kAccepted, "edge strip initial frame");

    unsigned relevantQueries = 0, narrowQueries = 0;
    const NavigationSourceQuery query = [&](const auto& region, auto& out, auto& diagnostics) {
        const bool includesInside = region.intersects(inside.record.worldBounds);
        if (includesInside) out.push_back(inside);
        if (region.intersects(exposed.record.worldBounds)) {
            if (relevantQueries++ == 0)
                require(!includesInside, "translated edge queried already covered masked ink");
            if (!includesInside) ++narrowQueries;
            out.push_back(exposed);
        }
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = initial.frame.sceneGeneration.value();
        diagnostics.sceneRevision = initial.frame.sceneReadToken.value();
        if (out.empty()) {
            const auto& f = initial.frame;
            diagnostics.sceneEmptyProof = NavigationSceneEmptyProof{region, f.sceneGeneration.value(),
                f.sceneReadToken.value(), f.viewId.value(), f.surfaceGeneration.value(), f.metricsGeneration.value()};
        }
        return true;
    };
    unsigned intermediate = 0;
    for (unsigned move = 1; move <= 20; ++move) {
        const auto dx = 32 + int(move) * 2;
        const FrameState frame{basis.viewId, {{128.F + dx, 64.F}, 1, 0, CameraGeneration{1 + move}},
            {float(dx), 0, float(dx + 256), 128}, basis.metrics, basis.sceneGeneration, basis.sceneReadToken,
            basis.surfaceGeneration, basis.metricsGeneration, FrameId{857 + move}, basis.viewportClip};
        ReferenceDrawList draw{frame};
        draw.worldToView = {1, 0, 0, 1, -double(dx), 0};
        draw.viewportClip = frame.viewportClip;
        draw.entries = {inside, exposed};
        const FramePlan panned{frame, std::move(draw)};
        const auto result = navigate(renderer, target, {1, -float(dx), 0}, frame, query, false, nullptr,
                                     NavigationBackgroundQuery{}, &panned);
        require(result.code == BackendSubmissionCode::kAccepted, result.message.c_str());
        if (!renderer.navigationWork().presented || dx < 66) continue;
        require(renderer.navigationWork().coverageComplete, "edge strip presented incomplete coverage");
        const auto rgba = pixels(target);
        const auto red = [&](int worldX) { return rgba[(60 * 256 + worldX - dx) * 4]; };
        require(red(292) < 150 && red(304) > 240 && red(316) < 150,
                "exposed strip lost the ink or the historic cut");
        ++intermediate;
    }
    require(narrowQueries == 1 && intermediate >= 2, "edge strip lost preparation progress across drag inputs");
}

void checkMovingRegionalPreparation() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "moving region target");
    semantic::ObjectRecord object;
    object.id = ObjectId::fromUint64(85901);
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    semantic::CompactStrokeContent content;
    content.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
    content.stroke.config.size = 12;
    content.stroke.knots = {{448, 60, 32768}, {500, 60, 32768}};
    object.content = content;
    semantic::SweptCircleMask mask;
    for (unsigned n = 0; n < 200; ++n)
        mask.segments.push_back({{{470, 48}, 6}, {{470, 72}, 6}, {470, 56}, {470, 64}});
    object.erase_masks = {{ObjectId::fromUint64(85902), std::move(mask)}};
    const auto scene = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{859});
    const ReferenceTraversalEntry entry{scene.records.front(), true, CompactStrokeReferenceCommand{content}};

    internal::SkiaNavigationTiles tiles;
    const auto budget = std::make_shared<resources::ResourceBudgetManager>();
    internal::RetainedNavigationSource retained;
    retained.bounds = {-100, 0, 440, 256};
    retained.density = 1;
    retained.draw = [](SkCanvas&, const auto&) {};
    RenderCacheOptions options;
    options.navigationMaxSteps = 1;
    options.navigationMicroseconds = 1'000'000;
    unsigned queries = 0;
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& diagnostics) {
        ++queries;
        if (region.intersects(entry.record.worldBounds)) entries.push_back(entry);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = 859;
        diagnostics.sceneRevision = 859;
        return true;
    };
    const auto frame = [&](unsigned tick, float left) {
        const FrameState state{ViewId{1}, {{left + 256, 128}, .5F, 0, CameraGeneration{tick}},
            {left, 0, left + 512, 256}, {256, 128, 256, 128, 1, 1}, semantic::SemanticGeneration{859},
            SceneRevision{859}, SurfaceGeneration{target.generation()}, MetricsGeneration{1},
            FrameId{tick}, {0, 0, 256, 128}};
        require(tiles.render(target, {.5F, -left / 2, 0}, state, query, 1, options, budget, false,
            &retained, nullptr, nullptr, {}, {}, {}, {}, 0xffffffffU, {}, true).code == BackendSubmissionCode::kAccepted,
            "moving region navigation frame");
    };
    const auto presents = target.presentCount();
    frame(1, -32);
    require(queries == 1 && tiles.work.initializations == 0 && target.presentCount() == presents,
        "first slice must admit regional source work without publishing incomplete coverage");
    frame(2, -8);
    require(queries == 1 && tiles.work.initializations == 0,
        "moving viewport restarted a still-useful regional source");
    options.navigationMaxSteps = 64;
    for (unsigned tick = 3; tick < 28 && target.presentCount() == presents; ++tick) frame(tick, -8);
    require(tiles.work.coverageComplete && target.presentCount() == presents + 1,
        "resumed region did not converge on the moved viewport");
    const auto rgba = pixels(target);
    const auto red = [&](unsigned worldX) { return rgba[(30 * 256 + (worldX + 8) / 2) * 4]; };
    require(red(456) < 150 && red(470) > 240 && red(492) < 150,
        "converged region lost the existing cut or the newly exposed ink");
}

void checkForegroundOverRestoredNavigation(bool restoreStartsInSourcePreparation = false) {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "restored prewarm target");
    std::vector<ReferenceTraversalEntry> oldRegion;
    if (restoreStartsInSourcePreparation) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(86000);
        object.kind = semantic::ObjectKind::kVectorStroke;
        object.kind_version = 3;
        semantic::CompactStrokeContent content;
        content.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
        content.stroke.config.size = 12;
        content.stroke.knots = {{360, 60, 32768}, {385, 60, 32768}};
        object.content = content;
        semantic::SweptCircleMask mask;
        for (unsigned n = 0; n < 200; ++n)
            mask.segments.push_back({{{370, 48}, 6}, {{370, 72}, 6}, {370, 56}, {370, 64}});
        object.erase_masks = {{ObjectId::fromUint64(86200), std::move(mask)}};
        const auto scene = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{860});
        oldRegion.push_back({scene.records.front(), true, CompactStrokeReferenceCommand{content}});
    }
    const auto shape = [&](unsigned id, float x, float y) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(id);
        object.kind = semantic::ObjectKind::kShape;
        object.kind_version = 1;
        object.transform.tx = x;
        object.transform.ty = y;
        object.content = semantic::ShapeContent{1, 96, 96};
        object.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{{0, 0, 1, 1}}}}};
        const auto scene = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{860});
        return ReferenceTraversalEntry{scene.records.front(), true,
            ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
    };
    for (unsigned n = 0; n < 32; ++n) oldRegion.push_back(shape(86001 + n, 370, 30 + 6 * n));
    const auto entering = shape(86101, 880, 48);
    unsigned queries = 0;
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& diagnostics) {
        ++queries;
        for (const auto& entry : oldRegion)
            if (region.intersects(entry.record.worldBounds)) entries.push_back(entry);
        if (region.intersects(entering.record.worldBounds)) entries.push_back(entering);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = 860;
        diagnostics.sceneRevision = 860;
        return true;
    };
    internal::SkiaNavigationTiles tiles;
    const auto budget = std::make_shared<resources::ResourceBudgetManager>();
    RenderCacheOptions options;
    options.navigationMaxSteps = 1;
    options.navigationMicroseconds = 1'000'000;
    const auto frame = [&](unsigned tick, float zoom, float left, bool prepareOnly) {
        const FrameState state{ViewId{1}, {{left + 128 / zoom, 64 / zoom}, zoom, 0, CameraGeneration{tick}},
            {left, 0, left + 256 / zoom, 128 / zoom}, {256, 128, 256, 128, 1, 1}, semantic::SemanticGeneration{860},
            SceneRevision{860}, SurfaceGeneration{target.generation()}, MetricsGeneration{1},
            FrameId{tick}, {0, 0, 256, 128}};
        require(tiles.render(target, {zoom, -left * zoom, 0}, state, query, 1, options, budget, false,
            nullptr, nullptr, nullptr, {}, {}, {}, {}, 0xffffffffU, {}, true, {}, {}, {}, nullptr,
            prepareOnly).code == BackendSubmissionCode::kAccepted, "restored prewarm navigation frame");
    };
    const auto presents = target.presentCount();
    frame(1, .95F, 0, true);
    unsigned foregroundTick = 2;
    if (restoreStartsInSourcePreparation) {
        require(queries == 1 && tiles.work.initializations == 0 && tiles.work.pending &&
                target.presentCount() == presents, "restore did not yield in source preparation");
        options.navigationMaxSteps = 8;
        frame(foregroundTick++, .95F, 0, false);
        options.navigationMaxSteps = 1;
    }
    require(queries == 1 && tiles.work.initializations == 1 && tiles.work.pending &&
            target.presentCount() == presents, "test did not admit overlapping restored prewarm work");
    constexpr float foregroundLeft = 352;
    frame(foregroundTick++, .25F, foregroundLeft, false);
    require(queries > 1, "restored prewarm consumed the visible coarse coverage opportunity");
    require(tiles.work.suspendedRefinements == 1, "foreground did not preserve the overlapping prewarm job");
    require(target.presentCount() == presents, "foreground published before coarse coverage was ready");
    options.navigationMaxSteps = 64;
    for (unsigned tick = foregroundTick; tick < 28 && target.presentCount() == presents; ++tick)
        frame(tick, .25F, foregroundLeft, false);
    require(tiles.work.presented && tiles.work.coverageComplete && target.presentCount() == presents + 1,
        "visible foreground never converged after preempting restored prewarm");
    const auto rgba = pixels(target);
    const auto enteringPixel = (20 * 256 + int((900 - foregroundLeft) * .25F)) * 4;
    require(rgba[enteringPixel] < 16 && rgba[enteringPixel + 1] < 16 && rgba[enteringPixel + 2] > 240,
        "foreground coverage omitted the newly visible shape");
}

void checkMovingPanOverMaskedInk() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "dense pan target");
    std::vector<ReferenceTraversalEntry> entries;
    const auto config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
    for (unsigned i = 0; i < 8; ++i) {
        semantic::ObjectRecord object;
        object.id = ObjectId::fromUint64(86000 + i);
        object.kind = semantic::ObjectKind::kVectorStroke;
        object.kind_version = 3;
        semantic::CompactStrokeContent content;
        content.stroke.config = config;
        content.stroke.config.size = 20;
        content.stroke.seed = i + 1;
        for (unsigned j = 0; j < 96; ++j) {
            content.stroke.knots.push_back({224. + j * 2., 60. + i, 32768});
        }
        object.content = content;
        semantic::SweptCircleMask mask;
        mask.segments.push_back({{{272, 40}, 8}, {{272, 88}, 8}, {272, 56}, {272, 72}});
        object.erase_masks = {{ObjectId::fromUint64(86100 + i), std::move(mask)}};
        const auto projected = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
        entries.push_back({projected.records.front(), true, CompactStrokeReferenceCommand{content}});
    }
    const auto initial = plan(860, entries, target.generation());
    SkiaRenderer renderer;
    RenderCacheOptions options;
    // Use work counts rather than host speed to limit progress on each camera update.
    options.navigationMaxSteps = 8;
    options.navigationMicroseconds = 1'000'000;
    renderer.setRenderCacheOptions(options);
    require(renderer.renderFrame(target, initial).code == BackendSubmissionCode::kAccepted,
            "dense pan initial frame");
    const NavigationSourceQuery query = [&](const auto& region, auto& out, auto& diagnostics) {
        for (const auto& entry : entries)
            if (region.intersects(entry.record.worldBounds)) out.push_back(entry);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = initial.frame.sceneGeneration.value();
        diagnostics.sceneRevision = initial.frame.sceneReadToken.value();
        return true;
    };
    unsigned showingInkAndGap = 0;
    for (unsigned move = 1; move <= 16; ++move) {
        const int dx = int(move * 4);
        const auto& base = initial.frame;
        const FrameState frame{base.viewId, {{128.F + dx, 64.F}, 1, 0, CameraGeneration{1 + move}},
            {float(dx), 0, float(dx + 256), 128}, base.metrics, base.sceneGeneration,
            base.sceneReadToken, base.surfaceGeneration, base.metricsGeneration, FrameId{860 + move},
            {0, 0, 256, 128}};
        ReferenceDrawList list{frame};
        list.worldToView = {1, 0, 0, 1, -double(dx), 0};
        list.viewportClip = frame.viewportClip;
        list.entries = entries;
        const FramePlan panned{frame, std::move(list)};
        const auto result = navigate(renderer, target, {1, -float(dx), 0}, panned.frame, query,
                                     false, nullptr, NavigationBackgroundQuery{}, &panned);
        require(result.code == BackendSubmissionCode::kAccepted, "dense pan navigation rejected");
        if (!renderer.navigationWork().presented || dx < 32) continue;
        require(renderer.navigationWork().coverageComplete, "dense pan presented an incomplete viewport");
        const auto rgba = pixels(target);
        const auto red = [&](int worldX) { return rgba[((64 * 256) + worldX - dx) * 4]; };
        require(red(272) > 240 && red(286) < 80,
                "dense pan feedback lost the erased gap or exposed ink at the wrong camera");
        ++showingInkAndGap;
    }
    require(showingInkAndGap >= 2, "moving dense frontier did not produce intermediate camera frames");
}

// A frozen cut is absent from the canonical sources until the worker commits.
void checkPanDuringFrozenErase() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "pending pan target");
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.navigationMicroseconds = 1000000;
    renderer.setRenderCacheOptions(options);
    auto ink = stroke(86160);
    const auto initial = plan(8, {ink}, target.generation());
    require(renderer.renderFrame(target, initial).code == BackendSubmissionCode::kAccepted, "pending pan baseline");
    const auto before = pixels(target);
    auto live = ink;
    semantic::SweptCircleMask mask;
    mask.segments.push_back({{{96, 20}, 10}, {{96, 80}, 10}, {96, 40}, {96, 60}});
    live.presentationEraseActive = true;
    live.presentationEraseMasks = {{{}, mask}};
    const auto erased = plan(8, {live}, target.generation());
    EditingOverlay bare(erased.frame);
    TransientDisplayIdentity identity;
    identity.owner = std::make_shared<int>(1);
    identity.contributionCount = 1;
    identity.contributions[0] = {100, 2};
    require(renderer.renderTransientOverlay(target, erased, &bare, identity).code == BackendSubmissionCode::kAccepted,
            "pending pan erase preview");
    const auto cut = pixels(target);
    const int at = (47 * 256 + 96) * 4;
    require(cut[at] > before[at] + 30, "missing erase witness");

    semantic::ObjectRecord path;
    path.id = ObjectId::fromUint64(86161);
    path.kind = semantic::ObjectKind::kVectorPath;
    path.kind_version = 1;
    path.transform.tx = 270;
    semantic::VectorPathContent vector;
    vector.geometry.commands = {semantic::MoveTo{{0,29}}, semantic::LineTo{{32,29}},
                                semantic::LineTo{{32,56}}, semantic::LineTo{{0,56}}, semantic::ClosePath{}};
    path.content = vector;
    auto projection = projectRuntimeScene({&path,1}, semantic::SemanticGeneration{1});
    ReferenceTraversalEntry emerging{projection.records.front(), true, VectorPathReferenceCommand{vector}};
    const auto pan = plan(8, {ink, emerging}, target.generation(), {1,0,0,1,-32,0});
    const auto pannedErase = plan(8, {live, emerging}, target.generation(), {1,0,0,1,-32,0});
    const NavigationSourceQuery query = [&](const auto& area, auto& out, auto& stamps) {
        for (const auto* e : {&ink, &emerging})
            if (e->record.worldBounds.intersects(area)) out.push_back(*e);
        stamps.sceneStamped = true;
        stamps.semanticGeneration = stamps.sceneRevision = 8;
        return true;
    };
    const auto panOnce = [&](const FramePlan& preview) {
        return renderer.renderNavigation(target, {1,-32,0}, pan.frame, query, false, &bare, {}, &pan, false,
                                         &preview, identity);
    };
    const auto count = target.presentCount();
    for (unsigned tries = 0; target.presentCount() == count && tries < 8; ++tries)
        require(panOnce(pannedErase).code == BackendSubmissionCode::kAccepted, "pending pan rejected");
    const auto moved = pixels(target);
    require(target.presentCount() > count && renderer.navigationWork().coverageComplete &&
            moved[at - 32*4] == cut[at] && moved[(40*256+245)*4] < 250,
            "pending pan omitted the cut or newly exposed ink");
    auto longer = live;
    auto changed = mask;
    changed.segments[0].p1.position.x += 6;
    longer.presentationEraseMasks = {{{}, changed}};
    const auto stale = plan(8, {longer, emerging}, target.generation(), {1,0,0,1,-32,0});
    const auto lastCount = target.presentCount();
    require(panOnce(stale).code == BackendSubmissionCode::kRetry && target.presentCount() == lastCount,
            "pending pan displayed an old erase suffix");
    // An erase that goes outside the retained image cannot borrow pre-erase
    // tiles there. The complete transient route must supply those pixels.
    changed.segments[0].p1.position.x = 261;
    longer.presentationEraseMasks = {{{}, changed}};
    const auto crossing = plan(8, {longer, emerging}, target.generation(), {1,0,0,1,-32,0});
    require(panOnce(crossing).code == BackendSubmissionCode::kRetry && target.presentCount() == lastCount,
            "pending pan exposed pre-erase pixels beyond the retained frame");

    const auto checkZoom = [&](CanonicalViewportTransform camera, std::uint64_t generation,
                               const NavigationSourceQuery& sources, bool pending) {
        const WorldToViewAffine transform{camera.scale, 0, 0, camera.scale,
                                          camera.translationX, camera.translationY};
        const auto composition = plan(generation, {ink, emerging}, target.generation(), transform);
        const auto preview = plan(generation, {live, emerging}, target.generation(), transform);
        const auto count = target.presentCount();
        for (unsigned tries = 0; target.presentCount() == count && tries < 8; ++tries) {
            const auto result = renderer.renderNavigation(target, camera, composition.frame, sources,
                false, pending ? &bare : nullptr, {}, &composition, false, pending ? &preview : nullptr, identity);
            require(result.code == BackendSubmissionCode::kAccepted, result.message.c_str());
        }
        const auto shown = pixels(target);
        const auto redAt = [&](int x, int y) {
            const int px = int(x * camera.scale + camera.translationX);
            const int py = int(y * camera.scale + camera.translationY);
            return shown[(py * 256 + px)*4];
        };
        require(target.presentCount() > count && renderer.navigationWork().coverageComplete &&
                redAt(96, 47) > 245 && redAt(120, 49) < 240,
                "erase zoom must submit both the cut and surviving ink");
        if (camera.scale < 1) require(redAt(277, 40) < 245, "erase zoom-out omitted exposed ink");
    };
    checkZoom({2, -92, -50}, 8, query, true);
    checkZoom({.8F, -6, 10}, 8, query, true);

    const semantic::EraseMaskRecord permanent{ObjectId::fromUint64(86162), mask};
    const semantic::AddEraseMasksOp edit{{{ink.record.objectId, {permanent}}}};
    renderer.noteFrozenEraseCommit(identity, edit, 8, 8, 9, 9);
    ink.record.eraseMasks.push_back(permanent);
    const auto committed = plan(9, {ink, emerging}, target.generation(), {1,0,0,1,-30,0});
    const NavigationSourceQuery published = [&](const auto& area, auto& out, auto& stamps) {
        query(area, out, stamps);
        stamps.semanticGeneration = stamps.sceneRevision = 9;
        return true;
    };
    require(renderer.renderNavigation(target, {1,-30,0}, committed.frame, published, false, nullptr, {},
                                      &committed).code == BackendSubmissionCode::kAccepted &&
            renderer.navigationWork().presented, "commit discarded the proven erase display and its frontier");
    const auto afterCommit = pixels(target);
    require(afterCommit[at-30*4] == cut[at] && afterCommit[(40*256+247)*4] < 250,
            "committed pan lost the erase or entering path");
    checkZoom({2, -88, -48}, 9, published, false);
    checkZoom({.8F, -10, 10}, 9, published, false);
}

void checkLargeFrozenEraseNavigation() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "large erase target");
    SkiaRenderer renderer;
    RenderCacheOptions options;
    options.navigationMicroseconds = 1000000;
    renderer.setRenderCacheOptions(options);

    std::vector<foundation::WorldPoint> trace;
    constexpr unsigned segments = 152;
    constexpr unsigned strokes = 92;
    for (unsigned i = 0; i <= segments; ++i)
        trace.push_back({96, 20 + 60.0F*i/segments});

    std::vector<ReferenceTraversalEntry> canonical, erased;
    for (unsigned i = 0; i < strokes; ++i) {
        auto entry = stroke(86170 + i);
        const auto offset = static_cast<float>(i) / strokes * 6;
        entry.record.transform.tx = offset;
        for (auto* rect : {&entry.record.geometryBounds, &entry.record.visualBounds, &entry.record.worldBounds}) {
            rect->left += offset;
            rect->right += offset;
        }
        canonical.push_back(entry);
        const auto mask = interaction::partialEraseGeometry(trace, entry.record.transform, 10);
        require(mask && std::get<semantic::SweptCircleMask>(*mask).segments.size() == segments,
                "large erase requires the full repeated mask");
        entry.presentationEraseActive = true;
        entry.presentationEraseMasks.push_back({{}, *mask});
        erased.push_back(std::move(entry));
    }
    const auto original = plan(10, canonical, target.generation());
    const auto renderUntilAccepted = [&](const auto& submit) {
        for (unsigned tries = 0; tries < 1024; ++tries) {
            const auto result = submit();
            if (result.code == BackendSubmissionCode::kAccepted) return;
            require(result.code == BackendSubmissionCode::kRetry, result.message.c_str());
        }
        require(false, "large erase setup did not render");
    };
    renderUntilAccepted([&]{ return renderer.renderFrame(target, original); });
    const auto before = pixels(target);
    const auto shown = plan(10, erased, target.generation());
    EditingOverlay bare(shown.frame);
    TransientDisplayIdentity identity;
    identity.owner = std::make_shared<int>(1);
    identity.contributionCount = 1;
    identity.contributions[0] = {100, trace.size()};
    renderUntilAccepted([&]{ return renderer.renderTransientOverlay(target, shown, &bare, identity); });
    const auto cut = pixels(target);
    const auto red = [](const auto& rgba, int x) { return rgba[(47 * 256 + x) * 4]; };
    require(red(cut, 96) > 245 && red(before, 96) < 80 && red(cut, 120) < 80,
            "large erase setup must remove ink only inside cut");

    const auto backgroundOnly = [&](const auto& region) {
        return std::none_of(canonical.begin(), canonical.end(), [&](const auto& source) {
            return source.record.worldBounds.intersects(region);
        });
    };
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& stamps) {
        for (const auto& source : canonical)
            if (source.record.worldBounds.intersects(region)) entries.push_back(source);
        stamps.sceneStamped = true;
        stamps.semanticGeneration = stamps.sceneRevision = 10;
        return true;
    };
    const foundation::WorldRect worldHull{86, 10, 106, 90};
    for (const int delta : {8, 16, 24}) {
        const WorldToViewAffine transform{1, 0, 0, 1, -double(delta), 0};
        const auto pan = plan(10, canonical, target.generation(), transform);
        const auto preview = plan(10, erased, target.generation(), transform);
        const auto count = target.presentCount();
        const auto result = renderer.renderNavigation(target, {1, -float(delta), 0}, pan.frame, query,
            false, &bare, backgroundOnly, &pan, false, &preview, identity, &worldHull);
        require(result.code == BackendSubmissionCode::kAccepted, result.message.c_str());
        const auto current = pixels(target);
        require(target.presentCount() == count + 1 && renderer.navigationWork().coverageComplete &&
                red(current, 96 - delta) == red(cut, 96) && red(current, 120 - delta) == red(cut, 120),
                "large frozen erase must move the surviving ink and cut in the same frame");
    }

    const WorldToViewAffine transform{1, 0, 0, 1, -30, 0};
    const auto pan = plan(10, canonical, target.generation(), transform);
    const auto lastCount = target.presentCount();
    const auto rejects = [&](const auto& current, const auto& preview, const auto& stamp) {
        const auto result = renderer.renderNavigation(target, {1, -30, 0}, current.frame, query,
            false, &bare, backgroundOnly, &current, false, &preview, stamp, &worldHull);
        return result.code == BackendSubmissionCode::kRetry && target.presentCount() == lastCount;
    };
    const auto preview = plan(10, erased, target.generation(), transform);
    auto oldSuffix = identity;
    --oldSuffix.contributions[0].samples;
    require(rejects(pan, preview, oldSuffix), "cached erase range did not reject a different suffix");

    auto mutated = erased;
    auto& changed = std::get<semantic::SweptCircleMask>(mutated.front().presentationEraseMasks[0].geometry);
    changed.segments.back().p1.position.x += 8;
    const auto differentMask = plan(10, std::move(mutated), target.generation(), transform);
    require(rejects(pan, differentMask, identity), "cached erase range did not reject a different mask");

    auto reordered = erased;
    std::swap(reordered[0], reordered[1]);
    const auto differentOrder = plan(10, std::move(reordered), target.generation(), transform);
    require(rejects(pan, differentOrder, identity), "cached erase range did not reject changed source order");

    const auto nextScene = plan(11, canonical, target.generation(), transform);
    const auto nextPreview = plan(11, erased, target.generation(), transform);
    require(rejects(nextScene, nextPreview, identity), "cached erase range did not reject a different scene");

    semantic::AddEraseMasksOp edit;
    std::vector<RuntimeSceneRecord> targets;
    for (unsigned i = 0; i < strokes; ++i) {
        auto mask = erased[i].presentationEraseMasks.front();
        mask.id = ObjectId::fromUint64(87000 + i);
        edit.items.push_back({canonical[i].record.objectId, {mask}});
        targets.push_back(canonical[i].record);
        canonical[i].record.eraseMasks.push_back(std::move(mask));
    }
    std::sort(edit.items.begin(), edit.items.end(), [](const auto& a, const auto& b) {
        return a.object_id < b.object_id;
    });
    renderer.noteFrozenEraseCommit(identity, edit, 10, 10, 11, 11, &worldHull, targets);
    const auto committed = plan(11, canonical, target.generation(), {2, 0, 0, 2, -84, -47});
    // A query cannot supply new pixels here. This zoom is contained by
    // the old frame and must use coverage qualified at the commit.
    const NavigationSourceQuery unavailable = [](const auto&, auto&, auto&) { return false; };
    const auto result = renderer.renderNavigation(target, {2, -84, -47}, committed.frame, unavailable,
        false, nullptr, {}, &committed);
    require(result.code == BackendSubmissionCode::kAccepted && target.presentCount() == lastCount + 1,
            "dense commit discarded already painted erase coverage");
    const auto afterCommit = pixels(target);
    require(red(afterCommit, 108) > 245 && red(afterCommit, 156) < 80,
            "dense commit zoom restored erased ink or lost surviving ink");
}

void checkIdleQueryDoesNotBlockFrontier() {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256, 128).code == BackendSubmissionCode::kAccepted, "frontier target");
    SkiaRenderer renderer;
    auto outside = stroke(82521, 54);
    auto content = std::get<CompactStrokeReferenceCommand>(outside.command).content.get();
    for (auto& knot : content.stroke.knots) knot.x += 270;
    outside.command = CompactStrokeReferenceCommand{content};
    outside.record.content = content;
    outside.record.geometryBounds = outside.record.visualBounds =
        outside.record.worldBounds = {270, 40, 513, 94};
    const auto exact = plan(825, {}, target.generation());
    require(renderer.renderFrame(target, exact).code == BackendSubmissionCode::kAccepted,
            "frontier initial pixels");
    const auto current = plan(825, {outside}, target.generation(), {.8, 0, 0, .8, 0, 0});
    const auto presents = target.presentCount();
    bool idle = true;
    unsigned idleQueries = 0;
    const NavigationSourceQuery query = [&](const auto& region, auto& entries, auto& diagnostics) {
        if (idle) {
            ++idleQueries;
            // A cold idle query may exceed an interactive slice even when
            // the same source is already available in the next opportunity.
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
        if (region.intersects(outside.record.worldBounds)) entries.push_back(outside);
        diagnostics.sceneStamped = true;
        diagnostics.semanticGeneration = current.frame.sceneGeneration.value();
        diagnostics.sceneRevision = current.frame.sceneReadToken.value();
        return true;
    };
    require(navigate(renderer, target, {.8F, 0, 0}, current.frame, query, false, nullptr,
                     NavigationBackgroundQuery{}, &current, true).code == BackendSubmissionCode::kAccepted &&
            idleQueries == 1 && target.presentCount() == presents, "idle source was not staged privately");
    idle = false;
    for (unsigned attempt = 0; attempt < 16 && target.presentCount() == presents; ++attempt)
        require(navigate(renderer, target, {.8F, 0, 0}, current.frame, query, false, nullptr,
                         NavigationBackgroundQuery{}, &current).code == BackendSubmissionCode::kAccepted,
                "frontier navigation request");
    require(target.presentCount() == presents + 1 && renderer.navigationWork().coverageComplete,
            "idle query estimate prevented foreground coverage");
}

void checkExactCachePressure(TestSurface& target,TestSurface& reference){
    auto entry=stroke(8391);const auto frame=plan(839,{entry});
    SkiaRenderer cached,direct;RenderCacheOptions options;
    options.maxBytes=4*1024*1024;options.maxEntryBytes=options.maxBytes;
    options.navigationMaxSteps=4096;options.navigationMicroseconds=1000000;
    cached.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    require(cached.renderFrame(target,frame).code==BackendSubmissionCode::kAccepted,"pressure source frame");
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    for(unsigned i=0;;++i){
        require(navigate(cached,target,{1,8,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"pressure navigation");
        if(!cached.navigationWork().pending)break;
        require(i<128,"pressure navigation did not converge");
    }
    require(cached.navigationWork().retainedBytes>0,"pressure test did not retain world tiles");
    const auto evictions=cached.navigationWork().evictions;
    const auto exact=plan(840,{entry},1,{1,0,0,1,8,0});RenderPreparationBudget budget;
    for(unsigned i=0;;++i){
        const auto result=cached.renderFrame(target,exact,nullptr,&budget);
        if(result.code==BackendSubmissionCode::kAccepted)break;
        require(result.code==BackendSubmissionCode::kRetry&&i<128,"pressure exact did not converge");
    }
    require(cached.navigationWork().evictions==evictions&&cached.navigationWork().retainedBytes>0,
            "exact preparation discarded useful navigation tiles without actual admission pressure");
    require(direct.renderFrame(reference,exact).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(reference),"pressure eviction changed exact pixels");
    const auto presents=target.presentCount();
    const auto submissions = cached.submissionCount();
    const auto boundQuery = [&](const FrameState& basis) -> NavigationSourceQuery {
        return [&, basis](const auto&, auto& out, NavigationSourceDiagnostics& stamp) {
            out = {entry};
            stamp.sceneStamped = true;
            stamp.semanticGeneration = basis.sceneGeneration.value();
            stamp.sceneRevision = basis.sceneReadToken.value();
            return true;
        };
    };
    const NavigationBackgroundQuery paper = [](const auto&) { return true; };
    for (const auto& invalid : {query, boundQuery(frame.frame)}) {
        const auto refused = navigate(cached,target,{1,16,0},exact.frame,invalid,false,nullptr,paper);
        require(refused.code == BackendSubmissionCode::kRetry && target.presentCount() == presents &&
                cached.submissionCount() == submissions && pixels(target) == pixels(reference),
                "missing or stale cross-scene binding published feedback");
    }
    require(navigate(cached,target,{1,16,0},exact.frame,boundQuery(exact.frame),false,nullptr,paper).code==BackendSubmissionCode::kAccepted&&
            target.presentCount()==presents+1,"exact pressure eviction lost retained-image navigation feedback");
    require(cached.submissionCount() == submissions, "navigation qualified a canonical receipt");
}
void checkCriticalNavigationPressure(TestSurface& target){
    // A conservative Scene query can include offscreen ink. Above the soft
    // cache limit, that ink must still have a budgeted local replay rather
    // than forcing the exposed viewport to wait for every source knot.
    auto entry=stroke(8392);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.knots.clear();
    for(unsigned i=0;i<2048;++i)content.stroke.knots.push_back({-900.+i*1.2,-400.+std::sin(i*.07)*23,32768});
    entry.record.content=content;entry.record.worldBounds={-1000,-500,2000,128};
    entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{1024*1024,4*1024*1024});
    const auto token=budget->reserve(resources::ResourceClass::kCanonicalFrame,1024*1024,true);
    require(bool(token),"critical navigation pressure setup");resources::ResourceLease pressure(budget,*token);
    internal::SkiaNavigationTiles nav;RenderCacheOptions options;
    options.navigationMaxSteps=8;options.navigationMicroseconds=1000000;
    const auto frame=plan(8392,{entry},target.generation(),{}, {0,0,64,32},{},false,4);
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    require(nav.render(target,{1,0,0},frame.frame,query,1,options,budget).code==BackendSubmissionCode::kAccepted,
            "critical navigation admission");
    require(nav.work.presented&&nav.work.coverageComplete&&nav.work.preparedGeometryBuilds==1,
            "offscreen short ink delayed visible coverage under soft pressure");
    require(nav.work.contourPrimitivesTested==0&&budget->used()>1024*1024&&budget->used()<=4*1024*1024,
            "critical navigation lost locality or shared hard-cap accounting");
    const auto actual=pixels(target);
    require(std::all_of(actual.begin(),actual.end(),[](auto c){return c==255;}),
            "offscreen pressure source painted visible pixels");
}
void checkCompletionProviderLifetime(TestSurface& target){
#if defined(G5_TEST_WEBGL)
    SkiaRenderer renderer;auto owned=std::make_unique<TestSurface>();
    require(owned->resize(256,128).code==BackendSubmissionCode::kAccepted,"retired context setup");
    std::weak_ptr<GpuCompletionService> context=owned->gpuCompletionService();
    require(!context.expired()&&renderer.renderFrame(*owned,plan(8391,{stroke(8391)})).code==BackendSubmissionCode::kAccepted,"retired context frame");
    renderer.clearRenderCache();owned.reset();
    require(!context.expired(),"provider destruction abandoned unfinished tracked context");
    for(unsigned i=0;i<128&&!context.expired();++i){emscripten_sleep(1);renderer.serviceResourceRetirements();}
    require(context.expired(),"replaced provider completion context leaked");
    target.completionSupported=false;SkiaRenderer unsupported;
    require(unsupported.renderFrame(target,plan(8391,{stroke(8391)})).code==BackendSubmissionCode::kAccepted,"unsupported provider lost Direct fallback");
    require(unsupported.renderCacheWork().retainedBytes==0,"unsupported GPU completion admitted optional cache");
    const auto frame=plan(8391,{stroke(8391)});
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=frame.referenceDrawList.entries;return true;};
    require(unsupported.renderNavigation(target,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kRetry,"unsupported provider accepted unsafe navigation cache");
    target.completionSupported=true;
    auto missing=std::make_unique<TestSurface>();require(missing->resize(256,128).code==BackendSubmissionCode::kAccepted,"missing context setup");
    auto abandoned=missing->gpuCompletionService();missing->forgetAppContextForTest();abandoned->service();
    require(abandoned->state()->abandoned.load()&&!abandoned->state()->physicalLost.load(),"deleted app handle masqueraded as physical GPU completion");
#else
    (void)target;
#endif
}
void checkCoverageReclaimFeasibility(TestSurface& target){
    checkCompletionProviderLifetime(target);
    constexpr std::size_t mib=1024*1024;
    auto entry=stroke(8392);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    entry.record.content=content;entry.command=CompactStrokeReferenceCommand{content};
    const auto frame=plan(8392,{entry});
    for(auto pressureClass:{resources::ResourceClass::kRecorded,resources::ResourceClass::kScratch})for(bool feasible:{false,true}){
        internal::SkiaNavigationTiles nav;
        auto retirement=std::make_shared<internal::GpuResourceRetirement>();
        RenderCacheOptions options;options.maxBytes=4*mib;options.maxEntryBytes=options.maxBytes;
        options.navigationMaxSteps=64;options.navigationMicroseconds=1000000;
        auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{4*mib,12*mib});
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
        for(unsigned i=0;;++i){
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(1);
#endif
            require(nav.render(target,{1,0,0},frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted,"coverage reclaim setup");
            if(!nav.work.pending)break;require(i<256,"coverage reclaim setup stalled");
        }
        (void)pixels(target);retirement->service(); // private oracle drain, never production wait
#if defined(G5_TEST_WEBGL)
        for(unsigned i=0;i<128&&budget->pendingGpuEpochCount();++i){emscripten_sleep(1);retirement->service();}
#endif
        const auto usage=budget->snapshot(resources::ResourceClass::kNavigationTile);
        require(usage.staging==0&&usage.pendingRelease==0,"completed navigation retained transient staging charge");
        nav.work.retainedBytes=usage.used;
        const auto retained=nav.work.retainedBytes;const auto evictions=nav.work.evictions;
        require(retained>0,"coverage reclaim fixture retained no work");
        const auto pressure=budget->reserve(pressureClass,(feasible?4*mib+4096-budget->used():4*mib),true);
        require(bool(pressure),"coverage pressure fixture reservation");
        resources::ResourceLease lease(budget,*pressure);
        nav.reclaimForExact(budget,4*mib,4096,frame.frame,&target,1);
        if(feasible){
            require(nav.work.evictions>evictions&&budget->used()<=4*mib-4096,"feasible exact admission was starved by coverage retention");
            const auto admitted=budget->reserve(resources::ResourceClass::kRecorded,4096,false);
            require(bool(admitted),"necessary reclaim did not admit optional recording");
            budget->release(*admitted);
            const auto masks=nav.work.coarseMaskStarts,built=nav.work.tilesBuilt;
            options.navigationMaxSteps=1;
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(1);
#endif
            require(nav.render(target,{1,-8,0},frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted&&nav.work.presented,
                "optional recording discarded the completed frontier needed by the next camera demand");
            require(nav.work.coarseMaskStarts==masks&&nav.work.tilesBuilt==built,"feasible reclaim forced a completed frontier to be rebuilt");
        }else{
            require(nav.work.evictions==evictions&&nav.work.retainedBytes==retained,"impossible optional admission discarded reusable coverage");
            const auto masks=nav.work.coarseMaskStarts,built=nav.work.tilesBuilt;
            require(masks>0,"reclaim reuse fixture never built coarse coverage");
            options.navigationMaxSteps=1;
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(1);
#endif
            require(nav.render(target,{2,0,0},frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted&&nav.work.presented,
                "next camera demand could not present preserved complete coverage");
            require(nav.work.coarseMaskStarts==masks&&nav.work.tilesBuilt==built,"next camera demand repeated completed coarse coverage");
        }
        const auto foreign=std::make_shared<resources::ResourceBudgetManager>();
        const auto foreignToken=foreign->reserve(resources::ResourceClass::kScratch,4*mib,true);
        require(bool(foreignToken),"foreign reclaim fixture reservation");
        resources::ResourceLease foreignLease(foreign,*foreignToken);
        const auto beforeForeign=nav.work.retainedBytes;const auto evictedBeforeForeign=nav.work.evictions;
        nav.reclaimForExact(foreign,4*mib,4096,frame.frame,&target,1);
        require(nav.work.retainedBytes==beforeForeign&&nav.work.evictions==evictedBeforeForeign,"foreign budget discarded completed coverage");
    }
    // A bounded cache can contain the old coarse frontier, its parent and the
    // current sharp cell. Optional prewarm must not trade the frontier away.
    internal::SkiaNavigationTiles nav;
        auto retirement=std::make_shared<internal::GpuResourceRetirement>();
    RenderCacheOptions options;options.maxBytes=4*mib;options.maxEntries=3;
    options.navigationMaxSteps=64;options.navigationMicroseconds=1000000;
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{4*mib,12*mib});
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    for(auto camera:{CanonicalViewportTransform{1,0,0},CanonicalViewportTransform{2,0,0}}){
        for(unsigned i=0;;++i){
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(1);
#endif
            require(nav.render(target,camera,frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted,"prewarm reuse setup");
            if(!nav.work.pending)break;require(i<256,"prewarm reuse setup stalled");
        }
    }
    for(unsigned i=0;;++i){
        require(nav.render(target,{2,0,0},frame.frame,query,1,options,budget,true,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted,"prewarm reuse admission");
        if(!nav.work.pending)break;require(i<256,"prewarm reuse did not yield");
    }
    const auto masks=nav.work.coarseMaskStarts,built=nav.work.tilesBuilt;options.navigationMaxSteps=1;
    require(nav.render(target,{1,-8,0},frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted&&nav.work.presented,
        "optional prewarm evicted reusable frontier coverage");
    require(nav.work.coarseMaskStarts==masks&&nav.work.tilesBuilt==built,"prewarm forced frontier replay");
}
void checkNavigationSharpOverlap(TestSurface& target,TestSurface& reference){
    std::vector<ReferenceTraversalEntry> entries;
    for(unsigned i=0;i<56;++i){semantic::ObjectRecord o;o.id=ObjectId::fromUint64(91000+i);
        o.kind=semantic::ObjectKind::kShape;o.kind_version=1;o.content=semantic::ShapeContent{1,1,96};
        o.transform.tx=16+i*4;o.transform.ty=16;
        const auto projection=projectRuntimeScene({&o,1},semantic::SemanticGeneration{1});
        entries.push_back({projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(o.content)}});
    }
    const auto frame=plan(910,entries);SkiaRenderer cached,direct;RenderCacheOptions options;
    options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;options.navigationMaxQueries=4;
    cached.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    require(cached.renderFrame(target,frame).code==BackendSubmissionCode::kAccepted,"sharp overlap source");
    require(direct.renderFrame(reference,plan(911,entries,1,{1,0,0,1,8,0})).code==BackendSubmissionCode::kAccepted,"sharp overlap reference");
    const auto expected=pixels(reference);NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
    for(unsigned i=0;i<256;++i){
        require(navigate(cached,target,{1,8,0},frame.frame,query,false,nullptr,
                NavigationBackgroundQuery{[](const foundation::WorldRect&){return true;}}).code==BackendSubmissionCode::kAccepted,"sharp overlap navigation");
        if(cached.navigationWork().presented)require(pixels(target)==expected,"coarse coverage replaced sharper retained content during pan");
        if(!cached.navigationWork().pending)break;
        require(i<255,"sharp overlap refinement did not converge");
    }
    require(cached.submissionCount()==1,"navigation quality emitted a canonical submission");
}
// A populated frontier cannot be certified by empty-background proof. Every
// submitted overlap retains its original sharp pixels while cold cells fill.
void checkNavigationColdFrontier(TestSurface& target,TestSurface& reference){
    std::vector<ReferenceTraversalEntry> entries;
    for(unsigned i=0;i<68;++i){semantic::ObjectRecord o;o.id=ObjectId::fromUint64(92000+i);
        o.kind=semantic::ObjectKind::kShape;o.kind_version=1;o.content=semantic::ShapeContent{1,1,96};
        o.transform.tx=16+i*4;o.transform.ty=16;
        const auto projection=projectRuntimeScene({&o,1},semantic::SemanticGeneration{1});
        entries.push_back({projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(o.content)}});
    }
    const auto frame=plan(920,entries);SkiaRenderer cached,direct;RenderCacheOptions options;
    options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;cached.setRenderCacheOptions(options);
    RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    require(cached.renderFrame(target,frame).code==BackendSubmissionCode::kAccepted,"cold frontier source");
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
    unsigned presents=0;double previousLow=1;
    const auto run=[&](CanonicalViewportTransform camera,bool compareOverlap){
        require(direct.renderFrame(reference,plan(921,entries,1,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY})).code==BackendSubmissionCode::kAccepted,"cold reference");
        const auto expected=pixels(reference);previousLow=1;
        for(unsigned i=0;;++i){
            const auto result=navigate(cached,target,camera,frame.frame,query,false,nullptr,
                NavigationBackgroundQuery{[](const foundation::WorldRect&){return false;}});
            require(result.code==BackendSubmissionCode::kAccepted,"cold frontier navigation");
            const auto work=cached.navigationWork();
            if(work.presented){++presents;require(work.coverageComplete,"partial cold viewport was presented");
                require(work.lowResolutionFraction<=previousLow+1e-6,"fixed-camera refinement regressed resolution");
                previousLow=work.lowResolutionFraction;
                if(compareOverlap){const auto actual=pixels(target);
                    for(unsigned y=0;y<128;++y)for(unsigned x=0;x<220;++x)for(unsigned c=0;c<4;++c)
                        require(actual[(y*256+x)*4+c]==expected[(y*256+x)*4+c],"cold frontier replaced sharp overlap");}
            }
            if(!work.pending)break;require(i<2048,"cold/zoom refinement did not converge");
        }
        require(cached.navigationWork().maximumUpscale<=1.25&&cached.navigationWork().lowResolutionFraction==0,
                "cold/zoom navigation never recovered adequate resolution");
        if(camera.scale==1)require(pixels(target)==expected,"refined integer-pan pixels differ from Direct");
        // Downsampling an existing high-density source can differ by one AA
        // quantization unit. Canonical equality is required after exact render,
        // not falsely attributed to a resampled navigation image.
        const auto canonical=plan(922,entries,1,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY});
        SkiaRenderer exact;require(exact.renderFrame(target,canonical).code==BackendSubmissionCode::kAccepted&&pixels(target)==expected,
            "post-navigation canonical pixels differ from Direct");
    };
    run({1,-32,0},true);
    run({2,-64,0},false); // cross the density level; no nearest/snap workaround
    run({.5F,-16,0},false);
    require(presents>2&&cached.navigationWork().levelChanges>=2&&cached.submissionCount()==1,
            "cold/zoom oracle missed levels or emitted canonical submission");
}
void checkNavigationRefinementProgress(TestSurface& target){
    std::vector<ReferenceTraversalEntry> entries;
    for(unsigned i=0;i<56;++i){semantic::ObjectRecord o;o.id=ObjectId::fromUint64(93000+i);
        o.kind=semantic::ObjectKind::kShape;o.kind_version=1;o.content=semantic::ShapeContent{1,2,96};
        o.transform.tx=240+i*5;o.transform.ty=16;
        const auto projection=projectRuntimeScene({&o,1},semantic::SemanticGeneration{1});
        entries.push_back({projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(o.content)}});
    }
    SkiaRenderer cached;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
    cached.setRenderCacheOptions(options);const auto frame=plan(930,entries);
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
    for(unsigned i=0;;++i){
        require(navigate(cached,target,{1,-250,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"refinement source");
        // One parent is complete; an applicable detail cell has real progress.
        if(cached.navigationWork().tilesBuilt==1&&cached.navigationWork().sourceSteps>=66)break;
        require(i<512,"detail job never started");
    }
    const auto before=cached.navigationWork();
    for(unsigned i=0;;++i){
        require(navigate(cached,target,{1,-258,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"frontier interruption");
        if(!cached.navigationWork().pending)break;require(i<2048,"suspended detail failed to converge");
    }
    const auto after=cached.navigationWork();
    require(after.suspendedRefinements>before.suspendedRefinements&&after.resumedRefinements>before.resumedRefinements,
            "cold frontier discarded instead of suspending applicable fine progress");
    require(after.cancelledJobs==before.cancelledJobs&&after.lowResolutionFraction==0,
            "frontier cancelled applicable detail or left persistent resolution debt");
    require(cached.submissionCount()==0,"derived refinement manufactured canonical receipt");
}
void checkAffineStrokes(TestSurface& target,TestSurface& reference){
    const semantic::Transform2D transforms[]={{1,0,0,1,12,8},{.9,.15,-.1,.8,10,5},{1.1,0,0,.75,-5,4}};
    for(const auto& transform:transforms)for(bool mixed:{false,true}){
        auto entry=stroke(81001);auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        c.stroke.knots.clear();for(unsigned i=0;i<256;++i)c.stroke.knots.push_back({20.+i*.75,55.+std::sin(i*.17)*18,32768});
        std::get<CompactStrokeReferenceCommand>(entry.command).content=c;entry.record.content=c;entry.record.transform=transform;entry.record.worldBounds={0,0,256,128};
        auto entries=std::vector{entry};
        if(mixed){semantic::ObjectRecord o;o.id=ObjectId::fromUint64(81002);o.kind=semantic::ObjectKind::kShape;o.kind_version=1;
            o.content=semantic::ShapeContent{1,100,80};o.transform.tx=70;o.transform.ty=20;
            const auto projection=projectRuntimeScene({&o,1},semantic::SemanticGeneration{1});
            entries.insert(entries.begin(),{projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(o.content)}});}
        const auto frame=plan(810,entries);SkiaRenderer cached,direct;RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
#if defined(G5_TEST_WEBGL)
        // This existing oracle freezes strict CPU bytes. Canonical GPU AA is
        // covered separately by the three-profile geometric-boundary oracle.
        RenderCacheOptions cpuParity;cpuParity.gpuCoverageCandidate=false;cached.setRenderCacheOptions(cpuParity);
#endif
        RenderPreparationBudget budget;budget.maxCoverageSteps=1;budget.maxGroups=1;budget.maxMicroseconds=1000000;
        const auto presents=target.presentCount();
        require(cached.renderFrame(target,frame,nullptr,&budget).code==BackendSubmissionCode::kRetry&&target.presentCount()==presents,
                "transformed stroke bypassed cooperative preparation");
        unsigned attempts=0;BackendSubmissionResult r;
        do{r=cached.renderFrame(target,frame,nullptr,&budget);require(++attempts<128,"affine preparation did not converge");}while(r.code==BackendSubmissionCode::kRetry);
        require(r.code==BackendSubmissionCode::kAccepted,"affine prepared frame rejected");
        const auto actual=pixels(target);
        require(direct.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted,"affine direct frame");
        const auto expected=pixels(reference);
        if(actual!=expected){unsigned n=0,max=0;for(std::size_t i=0;i<actual.size();++i){if(actual[i]!=expected[i]&&n<4)std::cerr<<"pixel "<<(i/4)%256<<','<<(i/4)/256<<" actual="<<int(actual[i])<<" expected="<<int(expected[i])<<'\n';n+=actual[i]!=expected[i];max=std::max(max,unsigned(std::abs(int(actual[i])-int(expected[i]))));}std::cerr<<"affine mixed="<<mixed<<" a="<<transform.a<<" b="<<transform.b<<" tx="<<transform.tx<<" differences="<<n<<" max="<<max<<'\n';}
        require(actual==expected,"affine cached/direct pixels differ");
        const auto rasterized=cached.renderCacheWork().rasterizedGroups;
        require(rasterized==1+std::uint64_t(mixed)&&cached.renderCacheWork().directGroups==std::uint64_t(mixed),"affine stroke still drew synchronously after preparation");
        require(cached.renderFrame(target,plan(811,entries),nullptr,&budget).code==BackendSubmissionCode::kAccepted&&
                cached.renderCacheWork().rasterizedGroups==rasterized+std::uint64_t(mixed)&&pixels(target)==actual,"affine warm raster not retained");
        SkiaRenderer nav;RenderCacheOptions options;options.navigationMicroseconds=1000000;nav.setRenderCacheOptions(options);
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
        for(unsigned n=0;;++n){
            require(navigate(nav,target,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"transformed stroke disabled navigation coverage");
            if(!nav.navigationWork().pending)break;require(n<127,"affine navigation stalled");
        }
        require(nav.navigationWork().coverageComplete&&nav.navigationWork().contourPrimitivesDrawn>0&&nav.submissionCount()==0,
                "affine navigation missing geometry or manufactured canonical receipt");
        const auto feedback=pixels(target);
        auto geometryOracle=actual;
#if defined(G5_TEST_WEBGL)
        // The strict parity section above intentionally uses CPU coverage.
        // Compare GPU navigation geometry with an independent full
        // Ganesh contour stream, not a CPU/GPU edge-color equality assumption.
        auto background=entries;background.pop_back();
        require(direct.renderFrame(reference,plan(812,background)).code==BackendSubmissionCode::kAccepted,"affine geometry oracle background");
        const auto acquired=reference.acquire();auto* draw=acquired.frame.surface->getCanvas();
        auto coverage=draw->makeSurface(SkImageInfo::MakeN32Premul(256,128));
        require(bool(coverage),"affine GPU geometry oracle target");
        const auto matrix=SkMatrix::MakeAll(float(transform.a),float(transform.c),float(transform.tx),float(transform.b),float(transform.d),float(transform.ty),0,0,1);
        coverage->getCanvas()->clear(SK_ColorBLACK);coverage->getCanvas()->setMatrix(matrix);
        internal::drawCompactContourCoverageToSkCanvas(*coverage->getCanvas(),c.stroke.config,ink::compileCompactContour(c.stroke.config,c.stroke.knots));
        draw->save();draw->concat(matrix);
        internal::compositeCompactCoverageToSkCanvas(*draw,*coverage->makeImageSnapshot(),c.stroke.config,c.stroke.seed);
        draw->restore();reference.release();geometryOracle=pixels(reference);
#endif
        unsigned error=0;
        for(std::size_t i=0;i<feedback.size();++i)error=std::max(error,unsigned(std::abs(int(feedback[i])-int(geometryOracle[i]))));
        if(error>3)std::cerr<<"nav error="<<error<<" mixed="<<mixed<<" a="<<transform.a<<" b="<<transform.b<<" tx="<<transform.tx<<'\n';
        require(error<=3,"affine navigation did not match canonical geometry");
    }
}
#if defined(G5_TEST_WEBGL)
void checkGpuContours(TestSurface& provider){
    const auto acquired=provider.acquire();auto* canvas=acquired.frame.surface->getCanvas();
    const auto info=SkImageInfo::MakeN32Premul(600,300);
    // Local contour selection must match complete paired paths on
    // the actual Ganesh target as well as the native raster oracle.
    internal::PreparedGeometryCache geometry;
    auto geometryBudget=std::make_shared<resources::ResourceBudgetManager>();
    for(const auto profile:{"round-handdrawn","marker-compact-v1"}){
        auto entry=stroke(889);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault(profile,4).package.compactConfig;
        content.stroke.config.startTaper=45;content.stroke.config.endTaper=70;content.stroke.knots.clear();
        for(unsigned i=0;i<2048;++i)content.stroke.knots.push_back({-350.+i*.8,140.+std::sin(i*.035)*65,static_cast<std::uint16_t>(14000+(i%300)*130)});
        entry.command=CompactStrokeReferenceCommand{content};entry.record.content=content;
        const auto prepared=geometry.get(entry,RenderCacheOptions{},geometryBudget);
        require(prepared&&prepared->isContour(),"GPU contour admission");
        for(unsigned pose:{3U,4U,5U,0U,1U,2U}){
            auto local=canvas->makeSurface(info),full=canvas->makeSurface(info);
            for(auto* surface:{local.get(),full.get()}){
                surface->getCanvas()->clear(SK_ColorBLACK);
                surface->getCanvas()->clipRect(SkRect::MakeLTRB(3,2,575,290));
                if(pose<3){surface->getCanvas()->translate(7.3F,-2.7F);
                    surface->getCanvas()->scale(pose==0?.8F:1.2F,pose==1?.9F:1.1F);
                    if(pose==2)surface->getCanvas()->rotate(11);
                }else{const auto scale=std::ldexp(1.F,int(pose)-4);
                    surface->getCanvas()->translate(2,2);surface->getCanvas()->scale(scale,scale);}
            }
            internal::PreparedGeometryDraw localWork;
            if(pose>=3)for(std::size_t first=0;first<prepared->primitiveCount();first+=32){
                const auto slice=prepared->drawContour(*local->getCanvas(),first,32);localWork.primitivesDrawn+=slice.primitivesDrawn;
            }else localWork=prepared->drawContour(*local->getCanvas());
            // Complete each target before starting the other. Even two full
            // reference streams differ at an AA boundary when queued together
            // on this shared Ganesh context. Readback is test-only, never a
            // production synchronization primitive or a latency measurement.
            std::vector<std::uint8_t> a(600*300*4),b(a.size());
            require(local->readPixels(info,a.data(),2400,0,0),"GPU prepared readback");
            internal::drawCompactContourCoverageToSkCanvas(*full->getCanvas(),content.stroke.config,
                ink::compileCompactContour(content.stroke.config,content.stroke.knots));
            require(full->readPixels(info,b.data(),2400,0,0),"GPU reference readback");
            require(a==b,"GPU local contour differs from full geometry");
            require(localWork.primitivesDrawn<prepared->primitiveCount(),"GPU contour locality missing");
        }
    }
    provider.release();
}
#endif
std::vector<std::uint8_t> checkLargeReplayNavigation(TestSurface& target,bool legacy=false){
    semantic::ObjectRecord object;object.id=ObjectId::fromUint64(88001);
    object.kind=semantic::ObjectKind::kVectorStroke;object.kind_version=3;
    semantic::CompactStrokeContent content;
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.seed=42;
    for(unsigned i=0;i<100000;++i)content.stroke.knots.push_back({i*.5,64.+std::sin(i*.01)*20,32768});
    object.content=content;
    const auto projected=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
    ReferenceTraversalEntry entry{projected.records.front(),true,CompactStrokeReferenceCommand{content}};
    const auto frame=plan(8801,{entry});
    SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=8;
    options.navigationMaxGpuContourPrimitives=32;options.navigationMicroseconds=1000000;
    if(legacy)options.maxEntryBytes=300000;
    nav.setRenderCacheOptions(options);
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    unsigned firstFeedback=0;
    for(unsigned tick=1;tick<=(legacy?4096U:12U);++tick){
        const auto gpu=nav.navigationWork().gpuContourPrimitives;
        require(navigate(nav,target,{1,-8,-4},frame.frame,query).code==BackendSubmissionCode::kAccepted,"large replay navigation rejected");
        require(nav.navigationWork().gpuContourPrimitives-gpu<=32,"large replay bypassed GPU primitive quota");
        if(nav.navigationWork().presented){firstFeedback=tick;break;}
    }
    require(firstFeedback>0,"offscreen v4 history starved complete feedback for12 owner opportunities");
    for(unsigned i=0;nav.navigationWork().pending;++i){
        require(i<(legacy?8192U:128U),"large replay refinement did not converge");
        require(navigate(nav,target,{1,-8,-4},frame.frame,query).code==BackendSubmissionCode::kAccepted,"large replay refinement rejected");
    }
    require(nav.submissionCount()==0,"navigation manufactured canonical submission");
    TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"large replay reference");
    SkiaRenderer direct;RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    require(direct.renderFrame(reference,plan(8801,{entry},1,{1,0,0,1,-8,-4})).code==BackendSubmissionCode::kAccepted,"large replay Direct rejected");
    const auto feedback=pixels(target);
    // Tile feedback has its existing raster sampling; canonical retirement
    // still requires the exact frame, which is compared to Direct separately.
    require(nav.renderFrame(target,plan(8801,{entry},1,{1,0,0,1,-8,-4})).code==BackendSubmissionCode::kAccepted,"large replay canonical frame rejected");
    require(pixels(target)==pixels(reference),"large replay canonical frame changed exact pixels");
    std::cout<<"large navigation legacy="<<legacy<<" first feedback opportunity="<<firstFeedback<<'\n';
    return feedback;
}

void checkStationaryRefinement(double displayUs, double setupUs) {
    RasterSkiaSurfaceProvider target;
    require(target.resize(256,128).code == BackendSubmissionCode::kAccepted, "refinement target");
    const auto frame = plan(8899, {}, target.generation()).frame;
    internal::SkiaNavigationTiles tiles;
    auto budget = std::make_shared<resources::ResourceBudgetManager>();
    RenderCacheOptions options;
    const NavigationSourceQuery empty = [](const auto&, auto&) { return true; };
    const auto advance = [&] {
        require(tiles.render(target, {1,0,0}, frame, empty, 1, options, budget).code ==
                BackendSubmissionCode::kAccepted, "stationary navigation");
    };
    options.navigationMicroseconds = 1000000;
    advance();
    require(tiles.work.presented && tiles.work.pending && tiles.work.maximumUpscale > 1.25,
            "missing coarse first display");
    const auto before = target.presentCount();
    internal::ContinuousZoomProbe::primeCosts(tiles, displayUs, setupUs);
    options.navigationMicroseconds = 2000;
    for (unsigned n = 0; n < 16 && tiles.work.pending; ++n) advance();
    require(!tiles.work.pending && tiles.work.coverageComplete && tiles.work.maximumUpscale <= 1.25 &&
            target.presentCount() > before, "a slow display permanently blocked stationary refinement");
}

void checkCoarseCameraStability(){
    // A display can consume the entire slice or leave too little for setup.
    checkStationaryRefinement(4000, 0);
    checkStationaryRefinement(1500, 1000);
    RasterSkiaSurfaceProvider target;
    require(target.resize(1272,1846).code==BackendSubmissionCode::kAccepted,"portrait coarse surface");
    FrameState frame{ViewId{1},{},{0,0,636,923},{636,923,1272,1846,2,1},
        semantic::SemanticGeneration{8900},SceneRevision{8900},SurfaceGeneration{1},MetricsGeneration{1},FrameId{8900}};
    double prior=0;
    for(float x:{20.F,130.F}){
        SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxQueries=1;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;nav.setRenderCacheOptions(options);
        double span=0;NavigationSourceQuery query=[&](const foundation::WorldRect& bounds,std::vector<ReferenceTraversalEntry>& out){span=bounds.right-bounds.left;out.clear();return true;};
        require(navigate(nav,target,{1.59F,-x*1.59F,-480*1.59F},frame,query).code==BackendSubmissionCode::kAccepted&&span>0,"portrait coarse query");
        if(prior)require(span==prior,"pan changed coarse level solely at a grid boundary");prior=span;
    }
}
semantic::ObjectRecord frontierStroke(unsigned id, std::vector<foundation::InkKnot> knots) {
    semantic::ObjectRecord object;
    object.id = ObjectId::fromUint64(id);
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    semantic::CompactStrokeContent content;
    content.stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.seed = id;
    content.stroke.knots = std::move(knots);
    object.content = std::move(content);
    return object;
}

// The only exposed ink in this fixture is immediately right of x=256,
// above y=128. Paint the whole cell from the original strokes at the
// displayed sample density, independent of navigation jobs and their clips.
std::vector<std::uint8_t> frontierReference(TestSurface& target,
        const std::vector<ReferenceTraversalEntry>& entries, int dx, int dy, bool coarse) {
    const float density = coarse ? .5F : 1.F;
    const int extent = coarse ? 68 : 260;
    auto acquired = target.acquire();
    require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"frontier reference target");
    auto result = acquired.frame.surface->makeSurface(acquired.frame.surface->imageInfo());
    target.release();
    require(bool(result),"frontier reference surface");
    auto material = result->makeSurface(result->imageInfo().makeWH(extent, extent));
    auto coverage = coarse ? SkSurfaces::Raster(SkImageInfo::MakeA8(extent, extent))
                           : result->makeSurface(SkImageInfo::MakeN32Premul(extent, extent));
    require(material && coverage,"frontier reference cell");
    auto* m = material->getCanvas();
    m->clear(SK_ColorTRANSPARENT);
    m->translate(2-256*density, 2);
    m->scale(density, density);
    for (const auto& entry : entries) {
        const auto& stroke = std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
        auto* c = coverage->getCanvas();
        c->clear(coarse ? SK_ColorTRANSPARENT : SK_ColorBLACK);
        c->setMatrix(m->getTotalMatrix());
        internal::drawCompactCoverageToSkCanvas(*c, stroke.config, stroke.knots, 0, -1, stroke.seed);
        internal::compositeCompactCoverageToSkCanvas(*m, *coverage->makeImageSnapshot(), stroke.config, stroke.seed);
    }
    auto* canvas = result->getCanvas();
    canvas->clear(SK_ColorWHITE);
    canvas->drawImageRect(material->makeImageSnapshot(),
        SkRect::MakeXYWH(2, 2+dy*density, dx*density, (128-dy)*density),
        SkRect::MakeXYWH(256-dx, 0, dx, 128-dy), SkSamplingOptions(SkFilterMode::kLinear),
        nullptr, SkCanvas::kFast_SrcRectConstraint);
    std::vector<std::uint8_t> rgba(256*128*4);
    require(result->readPixels(result->imageInfo().makeColorType(kRGBA_8888_SkColorType),
                               rgba.data(), 256*4, 0, 0),"frontier reference readback");
    return rgba;
}

void checkDenseFrontier(TestSurface& target, bool offscreen, bool singleStep) {
    std::vector<semantic::ObjectRecord> strokes;
    for (unsigned line=0; line<5; ++line) {
        std::vector<foundation::InkKnot> knots;
        for (unsigned i=0; i<2048; ++i)
            knots.push_back({(offscreen ? 370. : 110.) + std::sin(i*.017)*80.,
                             64.+std::sin(i*.013+line)*42.,32768});
        strokes.push_back(frontierStroke(89000+line, std::move(knots)));
    }
    strokes.push_back(frontierStroke(89010, {{230,40,32768},{290,80,48000}}));
    testing::NavigationInkScene scene(std::move(strokes), 8901);
    const auto entries = scene.entries();
    const auto frame = plan(8901, entries);
    SkiaRenderer nav;
    RenderCacheOptions options;
    if (singleStep) {
        options.navigationMaxSteps=1;
        options.navigationMaxGpuContourPrimitives=32;
        options.navigationMicroseconds=1000000;
    }
    nav.setRenderCacheOptions(options);
    for(unsigned i=0;;++i){
        const auto r=nav.renderFrame(target,frame);if(r.code==BackendSubmissionCode::kAccepted)break;
        require(i<256&&r.code==BackendSubmissionCode::kRetry,"dense canonical setup");
    }
    const auto canonical=pixels(target);
    const NavigationSourceQuery query = [&](const auto& region, auto& out, NavigationSourceDiagnostics& stamp) {
        return scene.query(frame.frame, region, out, stamp);
    };
    unsigned first=0;
    for(unsigned i=1;i<=8;++i){
        const auto gpu=nav.navigationWork().gpuContourPrimitives;
        require(navigate(nav,target,{1,-4,0},frame.frame,query,false,nullptr,NavigationBackgroundQuery{},&frame).code==BackendSubmissionCode::kAccepted,"dense frontier navigation");
        require(nav.navigationWork().gpuContourPrimitives-gpu<=options.navigationMaxGpuContourPrimitives,"frontier bypassed GPU quota");
        if(nav.navigationWork().presented){first=i;break;}
    }
    require(first>0,"tiny content frontier waited for unrelated dense cell interior");
    require(nav.navigationWork().coarseMaskStarts>0,"frontier fixture did not execute coarse CPU coverage");
    require(nav.navigationWork().alphaMaskStarts>0,"coarse frontier did not reuse qualified A8 coverage");
    require(nav.submissionCount()==1,"frontier forged canonical receipt");
    std::cout<<"dense frontier offscreen="<<offscreen<<" singleStep="<<singleStep
             <<" first feedback opportunity="<<first<<'\n';
    for(const auto [dx,dy]:std::vector<std::pair<int,int>>{{4,0},{8,0},{16,4},{40,12}}){
        if(dx!=4)for(unsigned i=0;;++i){
            require(navigate(nav,target,{1,float(-dx),float(-dy)},frame.frame,query,false,nullptr,NavigationBackgroundQuery{},&frame).code==BackendSubmissionCode::kAccepted,"frontier extension rejected");
            if(nav.navigationWork().presented)break;
            // The heavy variant brings its coils into view on the later pan;
            // unlike first feedback, that geometry must actually be drawn.
            require(i<(offscreen?4096U:32U),"frontier extension stalled");
        }
        const auto actual = pixels(target);
        const auto expected = frontierReference(target, entries, dx, dy, nav.navigationWork().maximumUpscale > 1);
        for(int y=0;y<128;++y)for(int x=0;x<256;++x)for(int channel=0;channel<4;++channel){
            const auto at=(y*256+x)*4+channel;
            if(x>=256-dx||y>=128-dy) {
                require(actual[at]==expected[at],"partial/expanded cell changed frontier pixels or exposed unfinished content");
            } else {
                require(actual[at]==canonical[((y+dy)*256+x+dx)*4+channel],"coarse frontier replaced sharp retained overlap");
            }
        }
        require(nav.navigationWork().retainedBytes<=options.maxBytes,"partial cells exceeded residency budget");
    }
    const auto final=plan(8901,entries,1,{1,0,0,1,-40,-12});
    require(nav.renderFrame(target,final).code==BackendSubmissionCode::kAccepted,"frontier final canonical rejected");
    TestSurface exact;require(exact.resize(256,128).code==BackendSubmissionCode::kAccepted,"frontier exact reference surface");
    SkiaRenderer reference;RenderCacheOptions disabled;disabled.enabled=false;reference.setRenderCacheOptions(disabled);
    require(reference.renderFrame(exact,final).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(exact),"frontier changed exact canonical pixels");
}

void checkFrontierRegionCompaction(TestSurface& target){
    std::vector<semantic::ObjectRecord> strokes;
    for (unsigned line=0; line<5; ++line) {
        std::vector<foundation::InkKnot> knots;
        for (unsigned i=0; i<2048; ++i)
            knots.push_back({490.+std::sin(i*.017)*8.,64.+std::sin(i*.013+line)*12.,32768});
        auto object = frontierStroke(89200+line, std::move(knots));
        std::get<semantic::CompactStrokeContent>(object.content).stroke.config.smoothing=0;
        strokes.push_back(std::move(object));
    }
    strokes.push_back(frontierStroke(89210, {{200,40,32768},{350,90,32768}}));
    strokes.push_back(frontierStroke(89211, {{310,118,32768},{330,118,32768}}));
    testing::NavigationInkScene scene(std::move(strokes), 8920);
    const auto entries = scene.entries();
    const auto frame=plan(8920,entries);SkiaRenderer nav;RenderCacheOptions options;
    options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;options.navigationMaxGpuContourPrimitives=32;nav.setRenderCacheOptions(options);
    for(unsigned i=0;;++i){auto r=nav.renderFrame(target,frame);if(r.code==BackendSubmissionCode::kAccepted)break;require(r.code==BackendSubmissionCode::kRetry&&i<256,"compaction canonical setup");}
    const NavigationSourceQuery query = [&](const auto& region, auto& out, NavigationSourceDiagnostics& stamp) {
        return scene.query(frame.frame, region, out, stamp);
    };
    // Pure translations can reuse the same complete strip. A small zoom plus
    // diagonal movement exposes a staircase inside the right-hand subregion.
    for(unsigned step=1;step<=25;++step){
        for(unsigned i=0;;++i){
            require(navigate(nav,target,{.99F,float(-4*int(step)),float(2*int(step))},frame.frame,query,false,nullptr,NavigationBackgroundQuery{},&frame).code==BackendSubmissionCode::kAccepted,"compaction navigation rejected");
            if(nav.navigationWork().presented)break;
            require(i<32,"small frontier compaction waited for unrelated full-cell ink");
        }
        const auto image=pixels(target);const auto sample=((56+2*step)*256+(248-4*step))*4;
        require(image[sample]<250,"compaction published a blank visible stroke");
        require(nav.navigationWork().retainedBytes<=options.maxBytes,"compaction escaped resource budget");
    }
    require(nav.navigationWork().regionCompactions>0,"compaction fixture never exhausted region metadata");
    // This zoom lies wholly inside the compacted rectangle but reaches a
    // previously unknown inside corner. A metadata-only union would be blank.
    require(navigate(nav,target,{4,-1088,-376},frame.frame,query,false,nullptr,NavigationBackgroundQuery{},&frame).code==BackendSubmissionCode::kAccepted&&nav.navigationWork().presented,
        "compacted corner was not complete coverage");
    require(pixels(target)[(96*256+192)*4]<250,"compaction advertised an unpainted inside corner");
    const auto final=plan(8920,entries,1,{1,0,0,1,-100,50});
    require(nav.renderFrame(target,final).code==BackendSubmissionCode::kAccepted,"compaction final canonical");
    TestSurface full;require(full.resize(256,128).code==BackendSubmissionCode::kAccepted,"compaction reference surface");SkiaRenderer reference;
    RenderCacheOptions direct;direct.enabled=false;reference.setRenderCacheOptions(direct);
    require(reference.renderFrame(full,final).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(full),"compaction changed final Direct pixels");
}

// Catch the oversized full-frame gate escaping cooperative preparation into
// synchronous Direct. The small target reproduces the DPR4 ratio without a
// slow performance threshold or a huge test allocation.
void checkCoverageQuotaDenial(TestSurface& target) {
    const auto acquired=target.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"coverage denial target");
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{64*1024,256*1024});
    const auto token=budget->reserve(resources::ResourceClass::kScratch,200*1024,true);
    require(bool(token),"coverage denial quota");resources::ResourceLease held(budget,*token);
    const auto config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    const std::vector<foundation::InkKnot> knots{{20,40,32768},{225,60,32768}};
    internal::CompactCoverageTargets targets;targets.budget=budget;
    internal::CompactStrokeRasterJob job(*acquired.frame.surface->getCanvas(),config,knots,nullptr,false,budget);
    bool escaped=false,complete=false;
    try{complete=job.step(*acquired.frame.surface->getCanvas(),config,knots,42,targets,false,nullptr);}
    catch(const std::bad_alloc&){escaped=true;}
    require(!escaped&&!complete,"coverage quota denial escaped as bad_alloc instead of yielding");
    held.reset();unsigned attempts=0;
    while(!complete){complete=job.step(*acquired.frame.surface->getCanvas(),config,knots,42,targets,false,nullptr);
        require(++attempts<64,"coverage quota release did not resume job");}
    target.release();
}
void checkOversizedCanonical(TestSurface& target) {
    checkCoverageQuotaDenial(target);
    TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"oversized oracle surface");
    SkiaRenderer cached,direct;RenderCacheOptions options;options.maxBytes=64*1024;options.maxEntryBytes=16*1024;
    cached.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    auto entry=stroke(9821);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.knots.clear();
    for(unsigned i=0;i<160;++i)content.stroke.knots.push_back({20.+i*1.2,50.+std::sin(i*.1)*30,32768});
    entry.record.content=content;entry.command=CompactStrokeReferenceCommand{content};
    const auto demand=plan(9821,{entry},1,{1.1,0,0,1.1,-3.5,-2.5});
    const auto before=pixels(target);const auto presents=target.presentCount();
    RenderPreparationBudget slice;slice.maxCoverageSteps=1;slice.maxGroups=1;
    auto result=cached.renderFrame(target,demand,nullptr,&slice);
    require(result.code==BackendSubmissionCode::kRetry,"oversized canonical escaped to synchronous full-frame Direct");
    require(target.presentCount()==presents&&pixels(target)==before,"oversized preparation published partial pixels");
    require(cached.renderCacheWork().preparationCoverageSteps==1,"oversized preparation ignored one-step limit");
    unsigned attempts=0;
    while(result.code==BackendSubmissionCode::kRetry){
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        result=cached.renderFrame(target,demand,nullptr,&slice);
        require(++attempts<1024,"oversized preparation did not converge");
    }
    require(result.code==BackendSubmissionCode::kAccepted&&target.presentCount()==presents+1,"oversized canonical receipt");
    require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(reference),"oversized preparation changed Direct pixels");
    // A structurally impossible pair must fail explicitly, without touching
    // the presented target, retrying forever, or accepting a Direct frame.
    SkiaRenderer impossible;options.sharedMaxBytes=192*1024;impossible.setRenderCacheOptions(options);
    const auto stable=pixels(target);const auto count=target.presentCount();
    require(impossible.renderFrame(target,demand,nullptr,&slice).code==BackendSubmissionCode::kRejected&&
        pixels(target)==stable&&target.presentCount()==count,"impossible work buffers escaped admission");
    // Non-isolated transformed ink writes into the composite directly. It
    // still needs a coverage tile even though it does not need full scratch.
    auto transformed=entry;transformed.record.transform.tx=2;
    SkiaRenderer compositeOnly;options.sharedMaxBytes=128*1024;compositeOnly.setRenderCacheOptions(options);
    require(compositeOnly.renderFrame(target,plan(9822,{transformed}),nullptr,&slice).code==BackendSubmissionCode::kRejected&&
        pixels(target)==stable&&target.presentCount()==count,"composite-only coverage cannot fit but retries forever");

    // Inject real shared quota pressure, then retire it. No allocator mock:
    // the production cache must keep offscreen progress and resume admission.
    internal::SkiaRenderCache cache;options.sharedMaxBytes=600*1024;cache.options=options;
    cache.budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{64*1024,600*1024});
    const auto token=cache.budget->reserve(resources::ResourceClass::kScratch,400*1024,true);
    require(bool(token),"quota pressure setup");resources::ResourceLease held(cache.budget,*token);
    const auto acquired=target.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"quota target");
    cache.begin(demand,&target,*acquired.frame.surface,0);
    auto preparation=cache.prepare(*acquired.frame.surface->getCanvas(),demand,slice,nullptr,nullptr);
    require(preparation==internal::SkiaRenderCache::Preparation::kResourcePending&&
        cache.work.preparationCoverageSteps==0,"denied scratch escaped into synchronous work");
    require(!cache.compositePreparedFrame(*acquired.frame.surface->getCanvas()),"denied scratch qualified incomplete pixels");
    held.reset();unsigned resumed=0;
    do{preparation=cache.prepare(*acquired.frame.surface->getCanvas(),demand,slice,nullptr,nullptr);
        require(++resumed<1024,"retired quota did not resume work");}
    while(preparation==internal::SkiaRenderCache::Preparation::kPending);
    require(preparation==internal::SkiaRenderCache::Preparation::kReady&&
        cache.compositePreparedFrame(*acquired.frame.surface->getCanvas()),"retired quota failed canonical preparation");
    target.release();require(pixels(target)==pixels(reference),"quota recovery changed exact pixels");
}

// Resident images use one tile allocation after completion; only active
// preparation needs the extra two buffers. A cold viewport must not remain
// blurry solely because planning charges every finished image at peak size.
void checkResidentNavigationDensity(){
    TestSurface target,reference;
    require(target.resize(1024,768).code==BackendSubmissionCode::kAccepted&&reference.resize(1024,768).code==BackendSubmissionCode::kAccepted,"resident density targets");
    semantic::ObjectRecord object;object.id=ObjectId::fromUint64(9870);object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
    object.content=semantic::ShapeContent{1,192,120};object.transform.tx=32;object.transform.ty=40;
    const auto projected=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
    const ReferenceTraversalEntry entry{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
    FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,512,384},
        {512,384,1024,768,2,2},semantic::SemanticGeneration{1},SceneRevision{1},SurfaceGeneration{1},MetricsGeneration{1},FrameId{9870}};
    ReferenceDrawList list{frame};list.viewportClip={0,0,512,384};list.entries={entry};FramePlan canonical{frame,std::move(list)};
    SkiaRenderer cached,direct;RenderCacheOptions options;options.maxBytes=6*1024*1024;
    options.navigationMicroseconds=1000000;cached.setRenderCacheOptions(options);
    RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    unsigned ticks=0;
    do{require(navigate(cached,target,{1,0,0},frame,query,false).code==BackendSubmissionCode::kAccepted,"resident density navigation");
        require(cached.navigationWork().retainedBytes<=options.maxBytes,"resident density escaped tile budget");
        require(++ticks<256,"resident density preparation stalled");
    }while(cached.navigationWork().pending);
    require(cached.navigationWork().maximumUpscale<=1.25&&cached.navigationWork().lowResolutionFraction==0,
        "resident tile capacity left avoidable low-resolution debt");
    require(cached.submissionCount()==0,"navigation density emitted canonical submission");
    require(direct.renderFrame(reference,canonical).code==BackendSubmissionCode::kAccepted,"resident density Direct reference");
    const auto read=[](TestSurface& surface){const auto a=surface.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"resident density read");
        const auto info=a.frame.surface->imageInfo();std::vector<std::uint8_t> bytes(info.computeMinByteSize());
        require(a.frame.surface->readPixels(info,bytes.data(),info.minRowBytes(),0,0),"resident density readback");surface.release();return bytes;};
    require(read(target)==read(reference),"resident density pixels differ from Direct");
}

void checkObsoleteExactNavigation(){
    TestSurface target,reference;require(target.resize(2048,1024).code==BackendSubmissionCode::kAccepted&&reference.resize(2048,1024).code==BackendSubmissionCode::kAccepted,"obsolete exact targets");
    const auto make=[](std::uint64_t scene,std::vector<ReferenceTraversalEntry> entries,WorldToViewAffine transform=WorldToViewAffine{}){
        FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,512,256},
            {512,256,2048,1024,4,4},semantic::SemanticGeneration{scene},SceneRevision{scene},SurfaceGeneration{1},MetricsGeneration{1},FrameId{scene}};
        ReferenceDrawList list{frame};list.viewportClip={0,0,512,256};list.entries=std::move(entries);list.worldToView=transform;
        return FramePlan{frame,std::move(list)};
    };
    auto first=stroke(9871);auto second=stroke(9872,70);
    for(auto* entry:{&first,&second}){auto content=std::get<CompactStrokeReferenceCommand>(entry->command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        content.stroke.knots.clear();for(unsigned i=0;i<160;++i)content.stroke.knots.push_back({10.+i*3.,120.+std::sin(i*.1)*100,32768});
        semantic::ObjectRecord object;object.id=entry->record.objectId;object.kind=semantic::ObjectKind::kVectorStroke;
        object.kind_version=3;object.content=content;
        entry->record=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1}).records.front();entry->command=CompactStrokeReferenceCommand{content};}
    SkiaRenderer cached,direct;RenderCacheOptions options;options.maxBytes=4*1024*1024;options.maxEntryBytes=512*1024;
    options.sharedMaxBytes=24*1024*1024+768*1024;options.navigationMicroseconds=1000000;cached.setRenderCacheOptions(options);
    RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    RenderPreparationBudget slice;slice.maxCoverageSteps=1;slice.maxGroups=1;
    const auto warm=make(9871,{first});BackendSubmissionResult result;unsigned ticks=0;
    do{
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        result=cached.renderFrame(target,warm,nullptr,&slice);require(++ticks<1024,"obsolete exact warmup stalled");
    }while(result.code==BackendSubmissionCode::kRetry);
    require(result.code==BackendSubmissionCode::kAccepted,"obsolete exact warmup");
    const auto pending=make(9872,{first,second});
    require(cached.renderFrame(target,pending,nullptr,&slice).code==BackendSubmissionCode::kRetry,"obsolete exact setup did not suspend");
    const auto steps=cached.renderCacheWork().preparationCoverageSteps,allocations=cached.renderCacheWork().scratchAllocations;
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={first,second};return true;};
    // A matching demand must not throw away its cursor/checkpoints.
    (void)navigate(cached,target,{1,0,0},pending.frame,query,false);
    require(cached.renderFrame(target,pending,nullptr,&slice).code==BackendSubmissionCode::kRetry&&
        cached.renderCacheWork().preparationCoverageSteps==steps+1&&cached.renderCacheWork().scratchAllocations==allocations,"matching navigation discarded exact progress");
    const auto count=cached.submissionCount(),presents=target.presentCount();bool feedback=false;
    for(unsigned i=0;i<512&&!feedback;++i){
        const auto nav=navigate(cached,target,{1.3F,-280,-140},pending.frame,query,false);
        require(nav.code==BackendSubmissionCode::kAccepted,nav.message.c_str());
        feedback=cached.navigationWork().presented;
    }
    require(feedback&&target.presentCount()>presents,"obsolete exact buffers starved renewed navigation");
    require(cached.submissionCount()==count,"obsolete exact cancellation qualified canonical work");
    const auto current=make(9872,{first,second},{1.3F,0,0,1.3F,-280,-140});ticks=0;
    do{
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        result=cached.renderFrame(target,current,nullptr,&slice);require(++ticks<1024,"new-camera exact recovery stalled");
    }while(result.code==BackendSubmissionCode::kRetry);
    require(result.code==BackendSubmissionCode::kAccepted,"new-camera exact recovery");
    require(direct.renderFrame(reference,current).code==BackendSubmissionCode::kAccepted,"new-camera Direct oracle");
    const auto read=[](TestSurface& surface){const auto a=surface.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"obsolete exact read");
        const auto info=a.frame.surface->imageInfo();std::vector<std::uint8_t> bytes(info.computeMinByteSize());
        require(a.frame.surface->readPixels(info,bytes.data(),info.minRowBytes(),0,0),"obsolete exact readback");surface.release();return bytes;};
    require(read(target)==read(reference),"obsolete exact recovery changed canonical pixels");
}

// A qualified zoom-in frame must not discard the wider same-scene coverage
// needed by the next gesture. One bounded tile step cannot rebuild that plane.
void checkRetainedZoomReentry(){
    TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"reentry target");
    SkiaRenderer renderer;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
    renderer.setRenderCacheOptions(options);const auto entry=stroke(9881);
    const auto wide=plan(9881,{entry});
    require(renderer.renderFrame(target,wide).code==BackendSubmissionCode::kAccepted,"reentry wide source");
    const auto widePixels=pixels(target);
    const auto narrow=plan(9881,{entry},1,{2,0,0,2,-128,0});
    require(renderer.renderFrame(target,narrow).code==BackendSubmissionCode::kAccepted,"reentry zoomed canonical");
    const auto canonical=renderer.submissionCount(),presents=target.presentCount();
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    (void)navigate(renderer,target,{1,0,0},wide.frame,query,false);
    require(target.presentCount()==presents+1&&renderer.navigationWork().presented,
        "zoom-in canonical discarded wide coverage before resumed zoom-out");
    require(renderer.submissionCount()==canonical,"reentry feedback emitted canonical receipt");
    const auto resumed=pixels(target);const auto point=(42*256+24)*4;
    require(resumed[point]==widePixels[point]&&resumed[point]<180,"reentry lost content outside zoom-in source");
    const auto outside=target.presentCount();
    (void)navigate(renderer,target,{1,512,0},wide.frame,query,false);
    require(target.presentCount()==outside,"reentry fallback certified unknown outside both images");
    const auto before=target.presentCount();const auto changed=plan(9882,{entry});
    (void)navigate(renderer,target,{1,0,0},changed.frame,query,false);
    require(target.presentCount()==before,"reentry retained source crossed scene identity");
}

// Regressions caught: replacing wide coverage on a repeated exact completion,
// losing that coverage on resumed pan, baking selection chrome into it, or
// reusing it after its Scene/surface/provider binding is no longer valid.
// The renderer has no idle timer. No calls between completion and reentry is
// the deterministic unit equivalent of the browser's 1000ms pause.
void checkMixedNavigationReentry(){
    runtime::MemoryResourceProvider resources;
    const auto imageId=ObjectId::fromUint64(98900);
    // Actual decoded opaque red PNG; large encoded-image load is covered by
    // pause_resume.mjs, not duplicated as a multi-megabyte unit-test asset.
    resources.publish(imageId,{0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,
        0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,
        0x08,0x06,0x00,0x00,0x00,0x1f,0x15,0xc4,0x89,0x00,0x00,0x00,0x0d,0x49,0x44,0x41,
        0x54,0x78,0x9c,0x63,0xf8,0xcf,0xc0,0xf0,0x1f,0x00,0x05,0x00,0x01,0xff,0x89,0x99,
        0x3d,0x1d,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82});
    ImageResourceResolver images(resources);
    std::vector<ReferenceTraversalEntry> entries;
    const auto add=[&](semantic::ObjectKind kind,auto content,auto command,double x,double y){
        semantic::ObjectRecord object;object.id=ObjectId::fromUint64(98901+entries.size());
        object.kind=kind;object.kind_version=1;object.content=content;object.transform.tx=x;object.transform.ty=y;
        const auto projection=projectRuntimeScene({&object,1},semantic::SemanticGeneration{989});
        require(projection.records.size()==1,"mixed reentry fixture projection");
        entries.push_back({projection.records.front(),true,std::move(command)});
    };
    semantic::ImageContent image;image.resource_id.value=imageId;
    image.intrinsic_width=image.intrinsic_height=1;image.width=48;image.height=20;
    add(semantic::ObjectKind::kImage,image,ImageReferenceCommand{image},16,12);
    for(unsigned kind:{1U,2U,3U}){
        const semantic::ShapeContent shape{kind,24,24};
        add(semantic::ObjectKind::kShape,shape,ShapeReferenceCommand{shape},72+kind*36,8);
    }
    const semantic::StickyContent sticky{36,24};
    add(semantic::ObjectKind::kSticky,sticky,StickyReferenceCommand{sticky},212,8);
    semantic::TableContent table;
    table.rows={{ObjectId::fromUint64(98921),12},{ObjectId::fromUint64(98922),12}};
    table.columns={{ObjectId::fromUint64(98923),18},{ObjectId::fromUint64(98924),18}};
    table.cells.resize(4);
    add(semantic::ObjectKind::kTable,table,TableReferenceCommand{table,nullptr},176,100);
    for(unsigned i=0;i<5;++i){
        auto entry=stroke(98930+i);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        content.stroke.config.size=3;content.stroke.knots.clear();
        for(unsigned k=0;k<129;++k)content.stroke.knots.push_back({8+k*1.875,50+i*10+std::sin(k*.2)*4,32768});
        entry.command=CompactStrokeReferenceCommand{content};entry.record.content=content;
        entry.record.worldBounds={4,42,252,104};entries.push_back(std::move(entry));
    }
    const auto original=entries;
    struct Scenario {const char* name;bool pan;unsigned completions;};
    for(const auto scenario:{Scenario{"zoom-out",false,1},Scenario{"pan",true,1},
            Scenario{"repeated zoom-out",false,3},Scenario{"repeated pan",true,3}}){
      for(bool selected:{false,true}){
        TestSurface target,reference;
        require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"mixed reentry surfaces");
        SkiaRenderer renderer(&images),direct(&images);RenderCacheOptions options;
        options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;renderer.setRenderCacheOptions(options);
        RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
        const auto wide=plan(989,entries);EditingOverlay overlay(wide.frame);
        EditingOverlayInput input;input.selected=selected;input.selectedObject=entries.back().record.objectId;
        input.worldBounds={70,70,200,90};require(overlay.update(input),"mixed reentry selection");
        const auto* chrome=selected?&overlay:nullptr;
        require(renderer.renderFrame(target,wide,chrome).code==BackendSubmissionCode::kAccepted,"mixed wide canonical");
        double zoom=1;
        for(unsigned i=0;i<scenario.completions;++i){zoom=2+i;
            const auto narrow=plan(989,entries,1,{zoom,0,0,zoom,-64*zoom,0});
            require(renderer.renderFrame(target,narrow,chrome).code==BackendSubmissionCode::kAccepted,"mixed narrow canonical");
        }
        const CanonicalViewportTransform camera=scenario.pan?
            CanonicalViewportTransform{float(zoom),float(-32*zoom),0}:CanonicalViewportTransform{1,0,0};
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
        const auto presents=target.presentCount(),canonical=renderer.submissionCount();
        const auto result=navigate(renderer,target,camera,wide.frame,query,false,chrome);
        if(target.presentCount()!=presents+1)std::cerr<<"reentry scenario="<<scenario.name<<" selected="<<selected<<'\n';
        require(result.code==BackendSubmissionCode::kAccepted&&target.presentCount()==presents+1&&renderer.navigationWork().presented,
            "mixed paused navigation waited for cold coverage");
        require(renderer.submissionCount()==canonical,"mixed reentry feedback emitted canonical receipt");
        // This red image pixel lies outside every zoomed-in canonical source.
        // A blank present, stale narrow image, or wrong source transform fails.
        const auto feedback=pixels(target);const unsigned x=scenario.pan?unsigned(8*zoom):40,y=scenario.pan?unsigned(20*zoom):20;
        const auto p=(y*256+x)*4;
        require(feedback[p]==255&&feedback[p+1]==0&&feedback[p+2]==0&&feedback[p+3]==255,
            "mixed reentry lost image pixels outside narrow source");
        const auto final=plan(989,entries,1,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY});
        require(renderer.renderFrame(target,final,chrome).code==BackendSubmissionCode::kAccepted&&
            direct.renderFrame(reference,final,chrome).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(reference),
            "mixed reentry changed final canonical pixels");
        require(entries==original,"mixed reentry mutated source data");
      }
    }
    for(unsigned invalidation=0;invalidation<4;++invalidation){
        TestSurface target,foreign;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&
            foreign.resize(256,128).code==BackendSubmissionCode::kAccepted,"reentry invalidation surfaces");
        SkiaRenderer renderer(&images);RenderCacheOptions options;options.navigationMaxSteps=1;renderer.setRenderCacheOptions(options);
        require(renderer.renderFrame(target,plan(989,entries)).code==BackendSubmissionCode::kAccepted&&
            renderer.renderFrame(target,plan(989,entries,1,{2,0,0,2,-128,0})).code==BackendSubmissionCode::kAccepted,
            "reentry invalidation source");
        if(invalidation==1)require(target.advanceGeneration().code==BackendSubmissionCode::kAccepted,"reentry surface generation");
        if(invalidation==3)renderer.clearRenderCache();
        auto& output=invalidation==2?foreign:target;
        const auto current=plan(invalidation==0?990:989,entries,output.generation());
        NavigationSourceQuery unavailable=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>&){return false;};
        const auto before=output.presentCount();
        (void)navigate(renderer,output,{1,0,0},current.frame,unavailable,false);
        require(output.presentCount()==before,"reentry presented invalidated retained pixels");
    }
}

void checkSharedCanonicalNavigation(TestSurface&) {
    TestSurface target,reference;
    require(target.resize(2048,1024).code==BackendSubmissionCode::kAccepted&&reference.resize(2048,1024).code==BackendSubmissionCode::kAccepted,"shared DPR4 targets");
    const auto makePlan=[](std::uint64_t id,std::vector<ReferenceTraversalEntry> entries,WorldToViewAffine transform=WorldToViewAffine{}){
        FrameState f{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,512,256},
            {512,256,2048,1024,4,4},semantic::SemanticGeneration{id},SceneRevision{id},SurfaceGeneration{1},MetricsGeneration{1},FrameId{id}};
        ReferenceDrawList list{f};list.viewportClip={0,0,512,256};list.worldToView=transform;list.entries=std::move(entries);
        return FramePlan{f,std::move(list)};
    };
    const auto read=[](TestSurface& surface){
        const auto a=surface.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"shared frame readback acquire");
        const auto info=a.frame.surface->imageInfo();std::vector<std::uint8_t> bytes(info.computeMinByteSize());
        require(a.frame.surface->readPixels(info,bytes.data(),info.minRowBytes(),0,0),"shared frame readback");surface.release();return bytes;
    };
    // The required fine/coarse tile set fits,but the8MiB frame cannot be
    // duplicated into the4MiB optional cache:the real DPR4 gate relationship.
    SkiaRenderer cached,direct;RenderCacheOptions options;options.maxBytes=4*1024*1024;options.maxEntryBytes=16*1024;
    options.navigationMaxSteps=1;options.navigationMaxQueries=4;
    cached.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
    const auto entry=stroke(9861);const auto frame=makePlan(9861,{entry});RenderPreparationBudget slice;slice.maxCoverageSteps=1;
    unsigned attempts=0;BackendSubmissionResult result;
    do{result=cached.renderFrame(target,frame,nullptr,&slice);require(++attempts<128,"shared frame setup convergence");}
    while(result.code==BackendSubmissionCode::kRetry);
    require(result.code==BackendSubmissionCode::kAccepted,"shared canonical frame setup");
    require(cached.renderCacheWork().preparationBudgetEntries>0,"share fixture did not create a streamed composite");
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
    NavigationBackgroundQuery empty=[](const foundation::WorldRect&){return true;};
    const auto presents=target.presentCount();
    require(navigate(cached,target,{1,4,0},frame.frame,query,false,nullptr,empty).code==BackendSubmissionCode::kAccepted&&
        target.presentCount()==presents+1,"completed canonical pixels were lost at optional snapshot capacity");
    require(direct.renderFrame(reference,makePlan(9862,{entry},{1,0,0,1,4,0})).code==BackendSubmissionCode::kAccepted&&
        read(target)==read(reference),"shared sharp overlap changed Direct pixels");
    const auto count=target.presentCount();const auto changed=makePlan(9863,{entry});
    (void)navigate(cached,target,{1,4,0},changed.frame,query,false,nullptr,empty);
    require(target.presentCount()==count,"shared frame crossed semantic/scene binding");
}
void checkSharedFrameAccounting(TestSurface& target){
    for(bool sampled:{false,true}){
        auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{64*1024,8*1024*1024});
        internal::SkiaRenderCache cache;cache.budget=budget;cache.options.maxBytes=64*1024;cache.options.maxEntryBytes=16*1024;
        const auto frame=plan(9864,{stroke(9864)});RenderPreparationBudget slice;slice.maxCoverageSteps=1;
        const auto write=budget->beginGpuEpoch(internal::GpuResourceRetirement::canonicalAllocations,
            internal::GpuResourceRetirement::canonicalReads);require(bool(write),"shared frame write epoch");
        const auto a=target.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"shared frame accounting acquire");
        cache.begin(frame,&target,*a.frame.surface,0);internal::SkiaRenderCache::Preparation result;
        unsigned attempts=0;
        do{result=cache.prepare(*a.frame.surface->getCanvas(),frame,slice,nullptr,nullptr);require(++attempts<128,"shared accounting convergence");}
        while(result==internal::SkiaRenderCache::Preparation::kPending);
        require(result==internal::SkiaRenderCache::Preparation::kReady&&cache.compositePreparedFrame(*a.frame.surface->getCanvas()),"shared accounting completion");
        target.release();(void)pixels(target); // Test-only real GPU completion before retiring the write epoch.
        require(budget->endGpuEpoch(*write)&&budget->completeGpuEpoch(*write),"shared write retirement");
        auto first=cache.completedFrame(),alias=first;require(bool(first),"completed immutable image");
        cache.clear();first.reset();
        require(budget->used(resources::ResourceClass::kCanonicalFrame)==128*1024,"aliases duplicated or lost the one pixel charge");
        const auto epoch=budget->beginGpuEpoch(internal::GpuResourceRetirement::canonicalAllocations,
            internal::GpuResourceRetirement::canonicalReads);require(bool(epoch),"shared read epoch");
        if(sampled){alias->markGpuUse();const auto draw=target.acquire();require(draw.code==SkiaSurfaceAcquireCode::kAcquired,"shared sample acquire");
            draw.frame.surface->getCanvas()->drawImage(alias->image,0,0);target.release();}
        alias.reset();require(budget->used(resources::ResourceClass::kCanonicalFrame)==(sampled?128*1024:0),
            "shared frame lifetime did not distinguish actual reads from unused retention");
        require(budget->endGpuEpoch(*epoch),"shared read scope end");
        if(sampled)(void)pixels(target);
        require(budget->completeGpuEpoch(*epoch)&&budget->used()==0,"shared frame read retirement leaked");
    }
}
template<class Job>
std::unique_ptr<Job> canonicalReplayJob(SkCanvas& canvas,const foundation::InkBrushConfig& config,
    std::span<const foundation::InkKnot> knots,std::shared_ptr<resources::ResourceBudgetManager> budget){
    using Reclaim=std::function<void(std::size_t)>;
    // The frozen RED oracle remains runnable against the old constructor.
    if constexpr(std::is_constructible_v<Job,SkCanvas&,const foundation::InkBrushConfig&,
        std::span<const foundation::InkKnot>,const internal::CompactDeviceGrid*,bool,
        std::shared_ptr<resources::ResourceBudgetManager>,std::size_t,Reclaim,bool>)
        return std::make_unique<Job>(canvas,config,knots,nullptr,true,budget,8*1024*1024,Reclaim{},true);
    else return std::make_unique<Job>(canvas,config,knots,nullptr,true,budget);
}
void checkCanonicalReplayHeadroom(TestSurface& provider){
    const auto acquired=provider.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"critical replay root");
    const auto info=acquired.frame.surface->imageInfo().makeWH(512,384);
    auto actual=acquired.frame.surface->makeSurface(info),oracle=acquired.frame.surface->makeSurface(info);
    require(actual&&oracle,"critical replay targets");actual->getCanvas()->clear(SK_ColorTRANSPARENT);oracle->getCanvas()->clear(SK_ColorTRANSPARENT);
    auto config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    std::vector<foundation::InkKnot> knots;for(unsigned i=0;i<1024;++i)knots.push_back({5.+i*.49,190.+std::sin(i*.04)*160,32768});
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{64*1024,16*1024*1024});
    const auto token=budget->reserve(resources::ResourceClass::kScratch,2*1024*1024,true);require(bool(token),"critical replay occupied soft quota");
    resources::ResourceLease occupied(budget,*token);internal::CompactCoverageTargets targets;targets.budget=budget;
    internal::CompactRasterWork work;
    {
        auto job=canonicalReplayJob<internal::CompactStrokeRasterJob>(*actual->getCanvas(),config,knots,budget);
        for(unsigned i=0;!job->step(*actual->getCanvas(),config,knots,42,targets,true,&work);++i)
            require(i<10000,"critical replay convergence");
        require(work.compiledContourKnots==knots.size()&&work.contourRecordReplays>0,
            "canonical replay recompiled contour despite bounded hard headroom");
        require(budget->used(resources::ResourceClass::kRecorded)<=8*1024*1024&&budget->used()<=16*1024*1024,"critical replay exceeded admission caps");
    }
    std::vector<std::uint8_t> got(info.computeMinByteSize()),want(got.size());
    require(actual->readPixels(info,got.data(),info.minRowBytes(),0,0),"critical replay readback");
    internal::drawCompactStrokeToSkCanvas(*oracle->getCanvas(),config,knots,42);
    require(oracle->readPixels(info,want.data(),info.minRowBytes(),0,0)&&got==want,"critical replay changed pinned Direct pixels");
    targets.clear();occupied.reset();require(budget->used()==0,"critical replay lease leaked");provider.release();
    // Denial part-way through an admitted canonical stream must preserve the
    // complete checkpoint index and exact fallback,without reclaiming navigation.
    const auto again=provider.acquire();require(again.code==SkiaSurfaceAcquireCode::kAcquired,"critical fallback root");
    auto denied=again.frame.surface->makeSurface(info);require(bool(denied),"critical fallback target");denied->getCanvas()->clear(SK_ColorTRANSPARENT);
    auto limited=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{64*1024,4*1024*1024});
    internal::CompactCoverageTargets limitedTargets;limitedTargets.budget=limited;internal::CompactRasterWork fallback;
    {
        auto job=canonicalReplayJob<internal::CompactStrokeRasterJob>(*denied->getCanvas(),config,knots,limited);
        require(!job->step(*denied->getCanvas(),config,knots,42,limitedTargets,true,&fallback)&&
            limited->used(resources::ResourceClass::kRecorded)>0,"canonical partial denial did not admit first record");
        const auto pressure=limited->reserve(resources::ResourceClass::kScratch,4*1024*1024-limited->used()-132*1024,true);
        require(bool(pressure),"canonical partial hard pressure");resources::ResourceLease pressureLease(limited,*pressure);
        for(unsigned i=0;!job->step(*denied->getCanvas(),config,knots,42,limitedTargets,true,&fallback);++i)
            require(i<10000&&!job->resourcePending(),"canonical partial denial lost bounded checkpoint fallback");
        require(fallback.contourRecordReplays==0&&fallback.checkpointReplayKnots>0,"canonical hard denial did not use exact checkpoints");
    }
    std::vector<std::uint8_t> fallbackPixels(want.size());
    require(denied->readPixels(info,fallbackPixels.data(),info.minRowBytes(),0,0)&&fallbackPixels==want,"canonical hard denial changed Direct pixels");
    limitedTargets.clear();require(limited->used()==0,"canonical hard fallback leaked quota");provider.release();
}

#if defined(G5_TEST_WEBGL)
// Keep real GPU work pending without blocking or reporting false completion.
struct DelayedRetirementPoll final {
    DelayedRetirementPoll(){EM_ASM({const p=WebGL2RenderingContext.prototype;
        window.retirementOriginalPoll=p.clientWaitSync;p.clientWaitSync=function(...args){
            const r=window.retirementOriginalPoll.apply(this,args);return r===this.WAIT_FAILED?r:this.TIMEOUT_EXPIRED;};});}
    ~DelayedRetirementPoll(){restore();}
    void restore(){if(active){EM_ASM({WebGL2RenderingContext.prototype.clientWaitSync=window.retirementOriginalPoll;});active=false;}}
    bool active=true;
};
std::vector<std::uint8_t> retirementPixels(TestSurface& provider){
    const auto a=provider.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"retirement read acquire");
    const auto info=a.frame.surface->imageInfo();std::vector<std::uint8_t> out(info.computeMinByteSize());
    require(a.frame.surface->readPixels(info,out.data(),info.minRowBytes(),0,0),"retirement full readback");provider.release();return out;
}
void checkRetirementFrame(){
    TestSurface target,reference;require(target.resize(1024,768).code==BackendSubmissionCode::kAccepted&&
        reference.resize(1024,768).code==BackendSubmissionCode::kAccepted,"retirement frame targets");
    FrameState state{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,512,384},
        {512,384,1024,768,2,2},semantic::SemanticGeneration{9871},SceneRevision{9871},SurfaceGeneration{1},MetricsGeneration{1},FrameId{9871}};
    ReferenceDrawList list{state};list.viewportClip={0,0,512,384};list.entries={stroke(9871)};
    const FramePlan frame{state,std::move(list)};
    SkiaRenderer cached,direct;RenderCacheOptions options;options.maxBytes=4*1024*1024;
    options.maxEntryBytes=16*1024;options.sharedMaxBytes=8*1024*1024;cached.setRenderCacheOptions(options);
    RenderCacheOptions off;off.enabled=false;direct.setRenderCacheOptions(off);
    RenderPreparationBudget slice;slice.maxCoverageSteps=64;slice.maxMicroseconds=1000000;
    BackendSubmissionResult warm;
    for(unsigned i=0;;++i){warm=cached.renderFrame(target,frame,nullptr,&slice);if(warm.code!=BackendSubmissionCode::kRetry)break;
        require(i<128,"retirement warm frame convergence");emscripten_sleep(1);}
    require(warm.code==BackendSubmissionCode::kAccepted&&cached.renderCacheWork().scratchPeakBytes==3*1024*1024,"retirement frame did not use stable full scratch");
    const auto sharp=retirementPixels(target);const auto canonical=cached.submissionCount();
    DelayedRetirementPoll delayed;
    unsigned queries=0;NavigationSourceQuery unavailable=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>&){++queries;return false;};
    require(navigate(cached,target,{1,0,0},state,unavailable,false).code==BackendSubmissionCode::kAccepted,
        "retirement old feedback setup");
    auto movingList=frame.referenceDrawList;movingList.worldToView={1.2,0,0,1.2,-12,-6};const FramePlan moving{state,std::move(movingList)};
    const auto presents=target.presentCount();
    const auto pending=cached.renderFrame(target,moving,nullptr,&slice);
    require(pending.code==BackendSubmissionCode::kRetry&&target.presentCount()==presents&&cached.submissionCount()==canonical,
        "retirement pressure published partial canonical work");
    const auto feedback=cached.renderNavigation(target,{1,0,0},state);
    delayed.restore();
    require(feedback.code==BackendSubmissionCode::kAccepted&&queries==0&&retirementPixels(target)==sharp,
        "already-retiring scratch caused qualified whole-frame feedback eviction");
    require(cached.submissionCount()==canonical,"retirement feedback manufactured canonical receipt");
    BackendSubmissionResult resumed;
    for(unsigned i=0;;++i){emscripten_sleep(1);resumed=cached.renderFrame(target,moving,nullptr,&slice);
        if(resumed.code!=BackendSubmissionCode::kRetry)break;require(i<256,"retirement frame resume stalled");}
    require(resumed.code==BackendSubmissionCode::kAccepted&&direct.renderFrame(reference,moving).code==BackendSubmissionCode::kAccepted&&
        retirementPixels(target)==retirementPixels(reference),"retirement resume changed Direct canonical pixels");
    std::cout<<"{\"retirement_frame\":\"PASS\",\"canonical_before\":"<<canonical<<",\"canonical_after\":"<<cached.submissionCount()<<"}\n";
}
void checkRetirementCells(){
    constexpr std::size_t mib=1024*1024,hard=12*mib;
    for(bool retiring:{true,false}){
        TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"retirement cell target");
        auto nav=std::make_unique<internal::SkiaNavigationTiles>();auto retirement=std::make_shared<internal::GpuResourceRetirement>();
        auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{4*mib,hard});
        RenderCacheOptions options;options.maxBytes=4*mib;options.maxEntryBytes=4*mib;options.sharedMaxBytes=hard;
        options.navigationMaxSteps=64;options.navigationMicroseconds=1000000;
        auto entry=stroke(9872);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        entry.record.content=content;entry.command=CompactStrokeReferenceCommand{content};const auto frame=plan(9872,{entry});
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
        for(unsigned i=0;;++i){emscripten_sleep(1);
            require(nav->render(target,{1,0,0},frame.frame,query,1,options,budget,false,nullptr,nullptr,nullptr,{}, {},retirement).code==BackendSubmissionCode::kAccepted,"retirement cell warm");
            if(!nav->work.pending)break;require(i<256,"retirement cells setup stalled");}
        (void)retirementPixels(target);
        for(unsigned i=0;budget->pendingGpuEpochCount();++i){emscripten_sleep(1);retirement->service();require(i<128,"retirement warm drain");}
        const auto cells=budget->used(resources::ResourceClass::kNavigationTile);
        const auto evictions=nav->work.evictions;
        require(cells>128*1024,"retirement cells fixture empty");
        DelayedRetirementPoll delayed;resources::ResourceLease pressureLease;sk_sp<SkSurface> pressure;
        const auto a=target.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"retirement pressure acquire");
        {
            internal::SkiaGpuLifetime gpu(*retirement,budget,target,GrAsDirectContext(a.frame.surface->recordingContext()),
                resources::resourceClassMask(resources::ResourceClass::kCanonicalFrame),0);
            require(gpu.ready(),"retirement pressure GPU scope");
            const auto token=budget->reserve(resources::ResourceClass::kCanonicalFrame,8*mib,true);require(bool(token),"retirement pressure lease");
            pressureLease=resources::ResourceLease(budget,*token);pressure=a.frame.surface->makeSurface(SkImageInfo::MakeN32Premul(2048,1024));
            require(bool(pressure),"retirement pressure physical surface");pressure->getCanvas()->clear(SK_ColorRED);
            a.frame.surface->getCanvas()->drawImage(pressure->makeImageSnapshot(),0,0);gpu.touch();
            if(retiring){pressure.reset();pressureLease.reset();}
        }
        target.release();
        const auto used=budget->used(),requested=hard-used+std::min<std::size_t>(64*1024,cells/2);
        require(!budget->reserve(resources::ResourceClass::kScratch,requested,true),"retirement pressure did not deny actual admission");
        const auto pending=budget->snapshot(resources::ResourceClass::kCanonicalFrame).pendingRelease;
        require((retiring&&pending==8*mib)||(!retiring&&pending==0),"retirement fixture did not distinguish live from pending frame bytes");
        nav->reclaimForExact(budget,hard,requested,frame.frame,&target,1,true);
        const auto evicted=nav->work.evictions-evictions;
        delayed.restore();
        if(retiring){
            require(evicted==0&&budget->used(resources::ResourceClass::kNavigationTile)==cells,
                "already-retiring frame caused unnecessary navigation cell eviction");
            require(!budget->reserve(resources::ResourceClass::kScratch,requested,true),"future quota was uncharged before real completion");
        }else require(evicted>0,"mandatory live pressure failed to reclaim cells");
        (void)retirementPixels(target);
        for(unsigned i=0;budget->pendingGpuEpochCount();++i){emscripten_sleep(1);retirement->service();require(i<128,"retirement pressure drain");}
        const auto admitted=budget->reserve(resources::ResourceClass::kScratch,requested,true);require(bool(admitted),"retirement quota did not resume");budget->release(*admitted);
        nav.reset();pressure.reset();pressureLease.reset();retirement->service();require(budget->used()==0,"retirement owner leaked quota");
        std::cout<<"{\"retirement_cells\":\"PASS\",\"retiring\":"<<retiring<<",\"evictions\":"<<evicted<<"}\n";
    }
}
#endif

void checkErasedInkOverShapeNavigation() {
    for(bool filled:{false,true})for(unsigned revision:{2U,4U}){
        semantic::ObjectRecord object;object.id=ObjectId::fromUint64(99001);
        object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
        object.content=semantic::ShapeContent{0,256,128};
        object.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,0,1,1}}}});
        const auto projection=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
        ReferenceTraversalEntry blue{projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
        auto erased=stroke(99002);
        auto content=std::get<CompactStrokeReferenceCommand>(erased.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",revision).package.compactConfig;
        erased.record.content=content;erased.command=CompactStrokeReferenceCommand{content};
        semantic::EraseMaskGeometry mask;
        if(filled){semantic::FilledPathMask path;path.path.commands={semantic::MoveTo{{80,48}},semantic::LineTo{{120,48}},semantic::LineTo{{120,80}},semantic::LineTo{{80,80}},semantic::ClosePath{}};mask=path;}
        else {semantic::SweptCircleMask sweep;sweep.segments.push_back({{{80,64},12},{{120,64},12},{93.333333,64},{106.666667,64}});mask=sweep;}
        erased.record.eraseMasks={{ObjectId::fromUint64(99003),mask}};
        std::vector entries{blue,erased};const auto frame=plan(99004,entries);
        TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"mixed mask target");
        SkiaRenderer renderer;RenderCacheOptions options;options.navigationMaxSteps=256;options.navigationMicroseconds=1000000;renderer.setRenderCacheOptions(options);
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=entries;return true;};
        for(const CanonicalViewportTransform camera: {CanonicalViewportTransform{1,0,0},{1,9,7},{1.25F,-18,-8}}){
            for(unsigned i=0;;++i){require(navigate(renderer,target,camera,frame.frame,query,false).code==BackendSubmissionCode::kAccepted,"mixed mask navigation");if(!renderer.navigationWork().pending)break;require(i<127,"mixed mask navigation convergence");}
            const auto actual=pixels(target);const auto x=unsigned(100*camera.scale+camera.translationX),y=unsigned(64*camera.scale+camera.translationY);const auto index=(y*256+x)*4;
            require(actual[index]<5&&actual[index+1]<5&&actual[index+2]>250,"navigation erase mask cleared the underlying blue object");
        }
        require(renderer.submissionCount()==0,"navigation issued a canonical receipt");
    }
}

namespace {
void checkRegionalWitnessAdmission() {
    const std::vector entries{stroke(99820)};RenderCacheOptions options;
    auto pool=std::make_shared<internal::SourceRetentionPool>();
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{1024,128*1024});
    auto pressure=budget->reserve(resources::ResourceClass::kCanonicalFrame,1024,true);require(bool(pressure),"regional witness pressure setup");
    resources::ResourceLease lease(budget,*pressure);
    {const auto witness=internal::NavigationSourceSnapshot::capture(entries,options,budget,pool);
        require(bool(witness),"admitted navigation pixels lost proof metadata solely at soft pressure");
        require(budget->used()>1024&&budget->used()<=128*1024,"regional witness bypassed hard accounting");}
    require(budget->used()==1024,"regional witness leaked admitted metadata/payload");
    {
        auto a=entries.front();
        semantic::SweptCircleMask sweep;
        sweep.segments.resize(256);
        a.presentationEraseMasks.push_back({{},std::move(sweep)});
        auto b=a;
        const auto first=pool->getFrame(a,budget,true);
        const auto one=budget->used();
        const auto second=pool->getFrame(b,budget,true);
        require(first && second && one > 256*sizeof(semantic::EraseCubicSegment) &&
                budget->used()==one, "shared preview mask was charged twice");
        std::get<semantic::SweptCircleMask>(b.presentationEraseMasks.front().geometry).segments.pop_back();
        const auto third=pool->getFrame(b,budget,true);
        require(third && budget->used()>one, "changed preview reused a stale lease");
    }
    require(budget->used()==1024,"preview witness leaked its reservation");
    auto full=budget->reserve(resources::ResourceClass::kCanonicalFrame,127*1024,true);require(bool(full),"regional hard-pressure setup");
    resources::ResourceLease hard(budget,*full);
    require(!internal::NavigationSourceSnapshot::capture(entries,options,budget,pool),"regional witness bypassed hard denial");
}
void checkFirstEraseDamage() {
    std::array entries{stroke(99410),stroke(99411)};
    for (auto& entry : entries) {
        entry.presentationEraseActive = true;
        entry.record.transform = {};
    }
    RenderGroupManager groups;
    const foundation::WorldRect clip{0,0,256,128};
    (void)groups.update(entries,clip,1);
    semantic::SweptCircleMask sweep;
    for (const double x : {15.,120.,172.})
        sweep.segments.push_back({{{x,60},5},{{x+4,60},5},{x+1,60},{x+3,60}});
    entries[0].presentationEraseMasks.push_back({{},std::move(sweep)});
    entries[1].presentationEraseMasks = entries[0].presentationEraseMasks;
    entries[0].presentationEraseFirstSegment = 2;
    entries[1].presentationEraseFirstSegment = 1;
    const auto damage = groups.update(entries,clip,1).erase;
    require(damage.continuous && damage.bounds && damage.bounds->left==115 &&
            damage.bounds->right==181, "shared sweep lost individual first-touch bounds");
    require(!groups.update(entries,clip,1).erase.bounds, "unchanged masks damaged an idle frame");
}
void checkRegionalMaskProof() {
    checkFirstEraseDamage();
    auto e=stroke(99800);auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;e.record.content=c;e.command=CompactStrokeReferenceCommand{c};
    const std::vector old{e};semantic::SweptCircleMask m;m.segments.push_back({{{80,50},4},{{100,50},8},{85,90},{95,10}});
    e.record.eraseMasks={{ObjectId::fromUint64(99801),m}};std::vector changed{e};
    // Shared frozen sweeps must not exhaust the hull limit per object.
    // A different pose or a detached mask still contributes independently.
    auto shared=e;
    shared.presentationEraseMasks.push_back({{},m});
    auto& sweep=std::get<semantic::SweptCircleMask>(shared.presentationEraseMasks.front().geometry);
    sweep.segments.resize(96,m.segments.front());
    std::vector repeated(128,shared);
    const auto first=internal::presentationMaskBounds(repeated);
    require(first.has_value(),"shared frozen hull was counted per object");
    repeated.back().record.transform.tx+=200;
    const auto translated=internal::presentationMaskBounds(repeated);
    require(translated && translated->right>first->right+190,"shared mask lost a second pose");
    auto& detached=std::get<semantic::SweptCircleMask>(repeated.front().presentationEraseMasks.front().geometry);
    detached.segments.resize(8193,m.segments.front());
    require(!internal::presentationMaskBounds(repeated),"distinct hull exceeded the work limit");
    const auto delta=internal::maskPixelDifference(old,changed);require(delta.compatible&&delta.damage,"regional addition proof");
    require(delta.damage->left<72&&delta.damage->right>108&&delta.damage->top<2&&delta.damage->bottom>98,"regional control hull/radius not conservative");
    require(internal::maskPixelDifference(changed,old).damage==delta.damage,"regional removal differs from addition bounds");
    auto replace=changed;std::get<semantic::SweptCircleMask>(replace[0].record.eraseMasks[0].geometry).segments[0].p0.radius=16;
    require(internal::maskPixelDifference(changed,replace).compatible,"regional replacement proof");
    for(unsigned kind=0;kind<5;++kind){auto bad=changed;
        if(kind==0)bad[0].record.transform.tx+=1;
        if(kind==1)bad[0].presentationOpacity=.5;
        if(kind==2)bad[0].record.objectId=ObjectId::fromUint64(99802);
        if(kind==3)bad[0].record.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{1,0,0,1}}}});
        if(kind==4){auto content=c;content.stroke.knots[0].x+=1;bad[0].command=CompactStrokeReferenceCommand{content};}
        require(!internal::maskPixelDifference(old,bad).compatible,"regional proof accepted a non-mask change");
    }
    auto invalid=changed;std::get<semantic::SweptCircleMask>(invalid[0].record.eraseMasks[0].geometry).segments[0].control1.x=std::numeric_limits<double>::quiet_NaN();
    require(!internal::maskPixelDifference(old,invalid).compatible,"regional nonfinite proof");
    auto affineOld=old,affineNew=changed;for(auto* v:{&affineOld,&affineNew})(*v)[0].record.transform={-2,.5,.25,1,300,-20};
    require(internal::maskPixelDifference(affineOld,affineNew).compatible,"regional affine proof rejected");
    internal::NavigationRegions r;r.reset({0,0,100,100});require(r.subtract({20,20,40,40})&&r.count==4,"regional rectangle subtraction");
    for(std::size_t i=0;i<r.count;++i)require(!r.areas[i].intersects({21,21,39,39}),"regional subtraction filled a hole");
    for(unsigned i=0;i<10&&r.count;++i)(void)r.subtract({float(45+i*3),10,float(46+i*3),90});
    require(r.count==0,"regional metadata overflow retained unknown pixels");
    require(!internal::maskSamplingDamage({0,0,1,1},0),"regional zero-density proof");
    auto filled=old;semantic::FilledPathMask path;path.path.commands={semantic::MoveTo{{10,20}},semantic::QuadTo{{-30,70},{40,25}},semantic::CubicTo{{80,-50},{90,120},{15,30}},semantic::ClosePath{}};
    filled[0].record.eraseMasks={{ObjectId::fromUint64(99803),path}};
    const auto bounds=internal::maskPixelDifference(old,filled);require(bounds.compatible&&bounds.damage&&bounds.damage->left<-30&&bounds.damage->bottom>120,"regional filled control hull");
    auto hugeOld=old,hugeNew=changed;for(auto* x:{&hugeOld,&hugeNew})(*x)[0].record.transform.tx=1e8;
    const auto huge=internal::maskPixelDifference(hugeOld,hugeNew);require(huge.compatible&&huge.damage->left<1e8+70&&huge.damage->right>1e8+110,"regional outward rounding at large origin");
    auto duplicate=changed;duplicate[0].record.eraseMasks.push_back(duplicate[0].record.eraseMasks[0]);
    require(!internal::maskPixelDifference(old,duplicate).compatible,"regional duplicate mask ID proof");
}
void checkRegionalMaskFeedback(bool mixed=false) {
    TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"regional target");
    auto e=stroke(99700);auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    c.stroke.config.size=18;c.stroke.config.opacity=mixed?.55:1;c.stroke.knots={{10,64,32768},{246,64,32768}};
    e.record.content=c;e.command=CompactStrokeReferenceCommand{c};
    semantic::ObjectRecord backdrop;backdrop.id=ObjectId::fromUint64(99740);backdrop.kind=semantic::ObjectKind::kShape;backdrop.kind_version=1;
    backdrop.content=semantic::ShapeContent{0,256,128};backdrop.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,0,1,1}}}});
    const auto projected=projectRuntimeScene({&backdrop,1},semantic::SemanticGeneration{1});
    const ReferenceTraversalEntry blue{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(backdrop.content)}};
    const auto sources=[&]{return mixed?std::vector<ReferenceTraversalEntry>{blue,e}:std::vector<ReferenceTraversalEntry>{e};};
    auto make=[&](unsigned scene,unsigned id,double zoom){
        const auto a=plan(id,{e}).frame;const FrameState f{a.viewId,a.camera,a.worldViewport,a.metrics,semantic::SemanticGeneration{scene},SceneRevision{scene},a.surfaceGeneration,a.metricsGeneration,a.frameId,a.viewportClip};
        auto list=ReferenceDrawList{f};list.viewportClip={0,0,256,128};list.entries=sources();
        list.worldToView={zoom,0,0,zoom,zoom==1?0.:-128.,zoom==1?0.:-64.};return FramePlan{f,std::move(list),{},false,mixed};
    };
    SkiaRenderer renderer;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
    renderer.setRenderCacheOptions(options);
    require(renderer.renderFrame(target,make(1,99701,1)).code==BackendSubmissionCode::kAccepted,"regional wide capture");
    require(renderer.renderFrame(target,make(1,99702,2)).code==BackendSubmissionCode::kAccepted,"regional narrow capture");
    auto mask=[](unsigned id,double x){semantic::SweptCircleMask m;m.segments.push_back({{{x,62},7},{{x,66},7},{x,63},{x,65}});return semantic::EraseMaskRecord{ObjectId::fromUint64(id),m};};
    const auto liveErase=[&](unsigned scene,unsigned id,double x){
        e.presentationEraseActive=true;e.presentationEraseMasks={mask(0,x)};
        const auto live=make(scene,id,2);EditingOverlay overlay(live.frame);
        require(renderer.renderTransientOverlay(target,live,&overlay).code==BackendSubmissionCode::kAccepted,"regional live erase");
        e.presentationEraseMasks.clear();e.presentationEraseActive=false;
    };
    // Real input produces live feedback before the canonical mask commit.
    // Optional body/mask admission must not unconditionally discard the wide
    // plane and its unchanged-region witness during that intervening frame.
    liveErase(1,99731,120);
    e.record.eraseMasks.push_back(mask(99710,120));
    require(renderer.renderFrame(target,make(2,99703,2)).code==BackendSubmissionCode::kAccepted,"regional first erase");
    liveErase(2,99732,150);
    e.record.eraseMasks.push_back(mask(99711,150));
    require(renderer.renderFrame(target,make(3,99704,2)).code==BackendSubmissionCode::kAccepted,"regional second erase");
    const auto canonical=renderer.submissionCount(),presents=target.presentCount();
    unsigned activeScene=3;
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out,NavigationSourceDiagnostics& d){out=sources();d.sceneStamped=true;d.semanticGeneration=activeScene;d.sceneRevision=activeScene;return true;};
    const auto current=make(3,99705,2);
    require(navigate(renderer,target,{1,0,0},current.frame,query,false).code==BackendSubmissionCode::kAccepted,"regional navigation request");
    require(target.presentCount()==presents+1&&renderer.navigationWork().presented,
        "local erasures discarded unchanged wide-view pixels before first navigation");
    const auto image=pixels(target);auto rgb=[&](unsigned x,unsigned y){return image[(y*256+x)*4+(mixed?2:0)];};
    require(rgb(120,64)>250&&rgb(150,64)>250,"regional reuse leaked pre-erase ink");
    require(rgb(40,64)<(mixed?240:80),"regional reuse lost surviving ink");
    require(renderer.submissionCount()==canonical,"regional feedback manufactured canonical receipt");
    // Compensating remove/re-add operations keep current Scene identity. The
    // old plane's holes may stay conservative; the new canonical plane owns
    // restored/erased pixels, never the original image's obsolete mask state.
    for(unsigned scene=4;scene<=5;++scene){
        if(scene==4)e.record.eraseMasks.pop_back();else e.record.eraseMasks.push_back(mask(99711,150));
        activeScene=scene;const auto next=make(scene,99706+scene,2);
        require(renderer.renderFrame(target,next).code==BackendSubmissionCode::kAccepted,"regional undo/redo canonical");
        const auto count=renderer.submissionCount(),before=target.presentCount();
        require(navigate(renderer,target,{1,0,0},next.frame,query,false).code==BackendSubmissionCode::kAccepted&&target.presentCount()==before+1,"regional undo/redo feedback stalled");
        const auto image=pixels(target);require((image[(64*256+150)*4+(mixed?2:0)]>250)==(scene==5),"regional undo/redo used obsolete pixels");
        require(renderer.submissionCount()==count,"regional undo/redo feedback created receipt");
    }
    require(renderer.navigationWork().regionalPlaneProofs>0,"regional navigation did not exercise its proof");
    // Missing or foreign query identities cannot qualify the original plane.
    e.record.eraseMasks.push_back(mask(99712,170));activeScene=6;const auto sixth=make(6,99730,2);
    require(renderer.renderFrame(target,sixth).code==BackendSubmissionCode::kAccepted,"regional negative canonical");
    for(bool foreign:{false,true}){
        NavigationSourceQuery bad=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out,NavigationSourceDiagnostics& d){out=sources();d.sceneStamped=foreign;d.semanticGeneration=5;d.sceneRevision=5;return true;};
        const auto before=target.presentCount();(void)navigate(renderer,target,{1,0,0},sixth.frame,bad,false);
        require(target.presentCount()==before,"regional stale/unstamped query presented unproved pixels");
    }
    const auto before=target.presentCount();require(navigate(renderer,target,{1,0,0},sixth.frame,query,false).code==BackendSubmissionCode::kAccepted&&target.presentCount()==before+1,"regional recovery from failed proof");
    const auto final=pixels(target);require(final[(64*256+170)*4+(mixed?2:0)]>250,"regional recovery leaked the third mask");
}
void checkRegionalMaskTiles() {
    TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"regional tile target");
    auto e=stroke(99760);auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    c.stroke.config.size=18;c.stroke.config.opacity=1;c.stroke.knots={{10,64,32768},{246,64,32768}};
    e.record.content=c;e.command=CompactStrokeReferenceCommand{c};
    unsigned scene=1;NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out,NavigationSourceDiagnostics& d){out={e};d.sceneStamped=true;d.semanticGeneration=scene;d.sceneRevision=scene;return true;};
    internal::SkiaNavigationTiles nav;auto budget=std::make_shared<resources::ResourceBudgetManager>();
    RenderCacheOptions options;options.navigationMicroseconds=1000000;
    const auto tick=[&](CanonicalViewportTransform camera){
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        const auto f=plan(scene,{e});require(nav.render(target,camera,f.frame,query,1,options,budget,false).code==BackendSubmissionCode::kAccepted,"regional tile render");
    };
    for(unsigned i=0;;++i){tick({1,0,0});if(!nav.work.pending)break;require(i<128,"regional tile setup stalled");}
    const auto built=nav.work.tilesBuilt;
    semantic::SweptCircleMask mask;mask.segments.push_back({{{120,62},7},{{120,66},7},{120,63},{120,65}});
    e.record.eraseMasks={{ObjectId::fromUint64(99761),mask}};scene=2;options.navigationMaxSteps=1;
    const auto before=target.presentCount();tick({4,0,-192});
    require(nav.work.regionalTileProofs>0&&target.presentCount()==before+1&&nav.work.tilesBuilt==built,"local mask change discarded unaffected navigation tile pixels");
    for(unsigned i=0;;++i){tick({1,0,0});if(!nav.work.pending)break;require(i<128,"regional damaged tile stalled");}
    const auto image=pixels(target);require(image[(64*256+120)*4]>250&&image[(64*256+40)*4]<80,"regional tile revalidation leaked obsolete mask pixels");
}
void checkMaskedNavigationGpuCoverage() {
    TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"masked GPU nav target");
    auto e=stroke(99620);auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;c.stroke.knots.clear();
    for(unsigned i=0;i<512;++i)c.stroke.knots.push_back({128.+100*std::sin(i*.07),64.+50*std::cos(i*.051),32768});
    e.record.content=c;e.command=CompactStrokeReferenceCommand{c};semantic::SweptCircleMask mask;
    mask.segments.push_back({{{80,64},5},{{160,64},5},{100,64},{140,64}});
    e.record.eraseMasks.push_back({ObjectId::fromUint64(99621),mask});
    const auto frame=plan(99620,{e});internal::SkiaNavigationTiles nav;RenderCacheOptions options;options.navigationMicroseconds=1000000;
    auto budget=std::make_shared<resources::ResourceBudgetManager>();
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={e};return true;};
    for(unsigned i=0;i<128;++i){
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        const auto before=nav.work.gpuContourPrimitives;
        require(nav.render(target,{.5,0,0},frame.frame,query,1,options,budget).code==BackendSubmissionCode::kAccepted,"masked GPU nav render");
        require(nav.work.gpuContourPrimitives-before<=1024,"masked GPU nav submission cap");
        if(!nav.work.pending)break;require(i<127,"masked GPU nav convergence");
    }
#if defined(G5_TEST_WEBGL)
    require(nav.work.coarseMaskStarts==0&&nav.work.gpuContourPrimitives>0,"masked v4 coarse navigation still rasterized on CPU");
#else
    require(nav.work.coarseMaskStarts>0,"masked nav lost its CPU fallback");
#endif
}
void checkMaskedNavigationLevelProgress() {
    TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"level-progress target");
    auto e=stroke(99610);auto content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.knots.clear();
    for(unsigned i=0;i<4096;++i)content.stroke.knots.push_back({128.+100*std::sin(i*.07),64.+50*std::cos(i*.051),32768});
    e.record.content=content;e.command=CompactStrokeReferenceCommand{content};
    semantic::SweptCircleMask mask;mask.segments.push_back({{{80,64},5},{{160,64},5},{100,64},{140,64}});
    e.record.eraseMasks.push_back({ObjectId::fromUint64(99611),mask});
    const auto frame=plan(99610,{e});internal::SkiaNavigationTiles nav;
    auto budget=std::make_shared<resources::ResourceBudgetManager>();RenderCacheOptions options;
    options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
    NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={e};return true;};
    auto tick=[&](CanonicalViewportTransform camera){
#if defined(G5_TEST_WEBGL)
        emscripten_sleep(1);
#endif
        require(nav.render(target,camera,frame.frame,query,1,options,budget).code==BackendSubmissionCode::kAccepted,"level-progress navigation");
    };
    tick({1,0,0});require(nav.work.pending&&nav.work.tilesBuilt==0,"level-progress must start unfinished");
    tick({.5,0,0});tick({.25,0,0});
    require(nav.work.cancelledJobs==0,"visible masked coverage discarded at a scale-level change");
    for(unsigned i=0;nav.work.tilesBuilt==0;++i){tick({.25,0,0});require(i<512,"retained level-progress never published");}
    require(nav.work.sourceSteps>0,"level-progress did not finish an isolated source");
    internal::SkiaNavigationTiles offscreen;
    require(offscreen.render(target,{1,0,0},frame.frame,query,1,options,budget).code==BackendSubmissionCode::kAccepted,"offscreen progress setup");
    require(offscreen.work.pending,"offscreen progress must start unfinished");
    require(offscreen.render(target,{.25,-10000,-10000},frame.frame,query,1,options,budget).code==BackendSubmissionCode::kAccepted,"offscreen progress move");
    require(offscreen.work.cancelledJobs>0,"offscreen level-progress must retire");
    nav.cancelWork();require(budget->used()<=options.sharedMaxBytes,"level-progress exceeded shared budget");
}
void checkLiveEraseSourceReuse() {
    TestSurface target,reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"live erase targets");
    SkiaRenderer cached,oracle;RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned i=0;i<3;++i) {
        auto entry=stroke(90000+i);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        content.stroke.config.size=12;content.stroke.config.thinning=.4;content.stroke.config.opacity=.65;content.stroke.knots.clear();
        for(unsigned j=0;j<1001;++j)content.stroke.knots.push_back({12.+j*.21,55.+30*std::sin(j*.04),static_cast<std::uint16_t>(18000+j%300*100)});
        entry.command=CompactStrokeReferenceCommand{content};entry.record.content=content;
        entry.record.transform.tx=i*4;entry.record.transform.ty=i*5;entry.presentationEraseActive=true;sources.push_back(entry);
    }
    // Existing canonical erasure must not disable source reuse on the next drag.
    semantic::FilledPathMask old;old.path.commands={semantic::MoveTo{{38,0}},semantic::LineTo{{43,0}},semantic::LineTo{{43,128}},semantic::LineTo{{38,128}},semantic::ClosePath{}};
    sources[0].record.eraseMasks={{ObjectId::fromUint64(91000),old}};
    const auto initial=plan(900,sources);EditingOverlay overlay(initial.frame);
    require(cached.renderTransientOverlay(target,initial,&overlay).code==BackendSubmissionCode::kAccepted,"live erase warm source");
    const auto warmed=cached.renderCacheWork();require(warmed.entries==3,"translated/permanently masked sources not admitted");
    for(unsigned frame=0;frame<8;++frame) {
        for(auto& source:sources) {
            semantic::FilledPathMask mask;const double x=70+frame*7;
            mask.path.commands={semantic::MoveTo{{x,0}},semantic::LineTo{{x+25,0}},semantic::LineTo{{x+25,128}},semantic::LineTo{{x,128}},semantic::ClosePath{}};
            source.presentationEraseMasks={{ObjectId{},mask}};
        }
        auto direct=sources;
        for(auto& source:direct){source.record.eraseMasks.insert(source.record.eraseMasks.end(),source.presentationEraseMasks.begin(),source.presentationEraseMasks.end());source.presentationEraseMasks.clear();}
        const auto framePlan=plan(901+frame,sources),expected=plan(901+frame,direct);
        require(cached.renderTransientOverlay(target,framePlan,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,expected,&overlay).code==BackendSubmissionCode::kAccepted,"live erase frame");
        const auto actual=pixels(target),wanted=pixels(reference);
        for(std::size_t k=0;k<actual.size();++k)require(std::abs(int(actual[k])-int(wanted[k]))<=2,"live erase cached pixels differ from canonical oracle");
        require(cached.renderCacheWork().rasterizedGroups==warmed.rasterizedGroups,"growing erase trace rerasterized canonical stroke bodies");
        require(cached.renderCacheWork().coverageBuilds==warmed.coverageBuilds,"growing erase trace rebuilt canonical contour coverage");
    }
    for(auto& source:sources)source.presentationEraseMasks.clear();
    require(cached.renderTransientOverlay(target,plan(910,sources),&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,plan(910,sources),&overlay).code==BackendSubmissionCode::kAccepted&&pixels(target)==pixels(reference),"cancel failed to restore canonical cached ink");
    // A canonical content edit still invalidates that source.
    auto changed=std::get<CompactStrokeReferenceCommand>(sources[1].command).content.get();changed.stroke.config.color={1,0,0,1};sources[1].command=CompactStrokeReferenceCommand{changed};sources[1].record.content=changed;
    require(cached.renderTransientOverlay(target,plan(911,sources),&overlay).code==BackendSubmissionCode::kAccepted&&cached.renderCacheWork().rasterizedGroups==warmed.rasterizedGroups+1,"canonical edit failed to invalidate erased source");
    semantic::SweptCircleMask bad;bad.segments.push_back({{{10,10},-1},{{20,20},-1},{13,13},{17,17}});sources[0].presentationEraseMasks={{ObjectId{},bad}};auto invalid=plan(912,sources);
    const auto presents=target.presentCount();require(cached.renderTransientOverlay(target,invalid,&overlay).code==BackendSubmissionCode::kRejected&&target.presentCount()==presents,"invalid transient mask presented");
}
}

namespace {
void checkAffineErasedNavigation() {
    // Public duplication yields translated compact ink; authoring transforms can
    // also rotate/shear/scale it. Masks remain local and clip this source only.
    const semantic::Transform2D transforms[]={{1,0,0,1,24,12},{.94,.342,-.342,.94,20,-8},{1.1,.13,.2,.7,2,10}};
    const std::pair<std::string_view,unsigned> brushes[]={{"round-handdrawn",2},{"round-handdrawn",3},{"round-handdrawn",4},{"marker-compact-v1",2},{"marker-compact-v1",3},{"marker-compact-v1",4},{"crayon-wax-v1",3},{"chalk-compact-v1",3},{"watercolor-lite-v1",3}};
    for(const auto& [profile,revision]:brushes)for(bool filled:{false,true})for(const auto& transform:transforms) {
        semantic::ObjectRecord background;background.id=ObjectId::fromUint64(92000);background.kind=semantic::ObjectKind::kShape;background.kind_version=1;background.content=semantic::ShapeContent{0,256,128};
        background.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,0,1,1}}}});
        const auto projected=projectRuntimeScene({&background,1},semantic::SemanticGeneration{1});
        ReferenceTraversalEntry blue{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(background.content)}};
        auto erased=stroke(92001);auto content=std::get<CompactStrokeReferenceCommand>(erased.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault(profile,revision).package.compactConfig;
        content.stroke.config.size=24;if(content.stroke.config.algorithmVersion==3||content.stroke.config.algorithmVersion==4)content.stroke.config.thinning=0;content.stroke.config.opacity=1;content.stroke.config.color={0,0,0,1};content.stroke.knots={{30,64,32768},{200,64,32768}};
        erased.command=CompactStrokeReferenceCommand{content};erased.record.content=content;erased.record.transform=transform;erased.record.worldBounds={0,0,256,128};
        for(unsigned i=0;i<5;++i) {
            const double x=65+i*25;semantic::EraseMaskGeometry mask;
            if(filled){semantic::FilledPathMask path;path.path.commands={semantic::MoveTo{{x-6,34}},semantic::LineTo{{x+6,34}},semantic::LineTo{{x+6,94}},semantic::LineTo{{x-6,94}},semantic::ClosePath{}};mask=path;}
            else {semantic::SweptCircleMask sweep;sweep.segments.push_back({{{x,34},6},{{x,94},6},{x,54},{x,74}});mask=sweep;}
            erased.record.eraseMasks.push_back({ObjectId::fromUint64(92100+i),mask});
        }
        const std::vector sources{blue,erased};const auto frame=plan(92002,sources);
        const auto validation=internal::validateReferencePlan(frame);if(validation.code!=BackendSubmissionCode::kAccepted)std::cerr<<"affine erased source validation: "<<validation.message<<'\n';require(validation.code==BackendSubmissionCode::kAccepted,"invalid affine erased fixture");
        TestSurface target;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"affine erased target");SkiaRenderer renderer;
        RenderCacheOptions options;options.navigationMaxSteps=32;options.navigationMicroseconds=1000000;renderer.setRenderCacheOptions(options);
        NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out=sources;return true;};
        std::uint64_t geometryBuilds=0;
        for(const CanonicalViewportTransform camera:{CanonicalViewportTransform{1,0,0},{1,9,7},{1.25F,-18,-8}}) {
            for(unsigned step=0;;++step) {
                const auto result=navigate(renderer,target,camera,frame.frame,query,false);
                if(result.code!=BackendSubmissionCode::kAccepted)std::cerr<<"affine erased profile="<<profile<<" revision="<<revision<<" filled="<<filled<<" a="<<transform.a<<" tx="<<transform.tx<<" scale="<<camera.scale<<" step="<<step<<" reason="<<result.message<<'\n';
                require(result.code==BackendSubmissionCode::kAccepted,"affine erased ink rejected navigation and forced exact fallback");
                if(!renderer.navigationWork().pending)break;require(step<256,"affine erased navigation failed to converge");
            }
            const auto actual=pixels(target);
            const auto at=[&](double x,double y){const double wx=transform.a*x+transform.c*y+transform.tx,wy=transform.b*x+transform.d*y+transform.ty;return (unsigned(wy*camera.scale+camera.translationY)*256+unsigned(wx*camera.scale+camera.translationX))*4;};
            for(unsigned cut=0;cut<5;++cut){const auto index=at(65+cut*25,64);require(actual[index]<5&&actual[index+1]<5&&actual[index+2]>250,"affine erase mask exposed white or failed to erase local ink");}
            const auto ink=at(50,64);require(actual[ink+2]<245,"affine erased navigation omitted surviving ink");
            if(geometryBuilds)require(renderer.navigationWork().preparedGeometryBuilds==geometryBuilds,"camera change rebuilt erased contour geometry");
            geometryBuilds=renderer.navigationWork().preparedGeometryBuilds;
            require(renderer.submissionCount()==0,"affine erased navigation created canonical receipt");
        }
    }
}
}

namespace {
// Explicitly qualifies retained pixels for the existing partial-update capability.
// The independent oracle delegates the same target but disables that capability.
class PartialUpdateTestSurface final : public SkiaSurfaceProvider {
    TestSurface target_;
  public:
    bool partial=true,failPresent=false;
    void hostClip(bool enabled){const auto acquired=target_.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"host clip acquire");auto* canvas=acquired.frame.surface->getCanvas();if(enabled){canvas->save();canvas->clipRect(SkRect::MakeLTRB(0,0,230,128));}else canvas->restore();target_.release();}
    std::shared_ptr<GpuCompletionService> gpuCompletionService()const noexcept override{return target_.gpuCompletionService();}
    RenderTargetInfo describe()const noexcept override{auto value=target_.describe();value.capabilities.supportsPartialUpdate=partial;return value;}
    SkiaSurfaceAcquireResult acquire()noexcept override{return target_.acquire();}
    void release()noexcept override{target_.release();}
    BackendSubmissionResult present()noexcept override{if(failPresent){failPresent=false;return BackendSubmissionResult::retry("injected present failure");}return target_.present();}
    BackendSubmissionResult resize(std::uint32_t w,std::uint32_t h)noexcept override{return target_.resize(w,h);}
    BackendSubmissionResult lose()noexcept override{return target_.lose();}
    BackendSubmissionResult advanceGeneration()noexcept override{return target_.advanceGeneration();}
    BackendSubmissionResult readbackRgba(std::span<std::uint8_t> bytes)noexcept override{return target_.readbackRgba(bytes);}
    std::uint64_t generation()const noexcept override{return target_.generation();}
    std::uint64_t readbackCount()const noexcept override{return target_.readbackCount();}
    std::uint64_t cpuCopyCount()const noexcept override{return target_.cpuCopyCount();}
    std::uint64_t presentCount()const noexcept override{return target_.presentCount();}
};
void checkEraseBudget(bool onlyV3, bool affine, bool smallEntry) {
  const std::pair<std::string_view,unsigned> brushes[]={{"round-handdrawn",2},{"round-handdrawn",3},{"round-handdrawn",4},{"marker-compact-v1",2},{"marker-compact-v1",3},{"marker-compact-v1",4},{"crayon-wax-v1",3},{"chalk-compact-v1",3},{"watercolor-lite-v1",3}};
  for(const auto& [profile,revision]:brushes) {
    if(onlyV3&&(profile!="round-handdrawn"||revision!=3))continue;
    PartialUpdateTestSurface target,reference;reference.partial=false;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"erase damage targets");
    SkiaRenderer renderer,oracle;RenderCacheOptions bounded;bounded.maxBytes=smallEntry?160*1024:512*1024;bounded.maxEntryBytes=smallEntry?4096:128*1024;bounded.maxEntries=16;renderer.setRenderCacheOptions(bounded);
    RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    semantic::ObjectRecord background;background.id=ObjectId::fromUint64(93000);background.kind=semantic::ObjectKind::kShape;background.kind_version=1;background.content=semantic::ShapeContent{0,256,128};background.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{.1,.3,.8,1}}}});
    const auto projected=projectRuntimeScene({&background,1},semantic::SemanticGeneration{1});std::vector<ReferenceTraversalEntry> sources{{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(background.content)}}};
    for(unsigned i=0;i<16;++i){auto source=stroke(93001+i);auto content=std::get<CompactStrokeReferenceCommand>(source.command).content.get();content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault(profile,revision).package.compactConfig;content.stroke.config.size=12;if(content.stroke.config.algorithmVersion>=3)content.stroke.config.thinning=0;content.stroke.config.opacity=.65;content.stroke.knots.clear();for(unsigned k=0;k<129;++k)content.stroke.knots.push_back({12.+k*210./128,55.+30*std::sin(k*40./128),32768});source.command=CompactStrokeReferenceCommand{content};source.record.content=content;source.record.transform.tx=(i%4)*2;source.record.transform.ty=(i/4)*2;
        if(affine){source.record.transform.a=1.05;source.record.transform.b=.1;source.record.transform.c=.15;source.record.transform.d=.85;}
        semantic::SweptCircleMask permanent;permanent.segments.push_back({{{100,15},5},{{100,100},5},{100,40},{100,80}});
        source.record.eraseMasks.push_back({ObjectId::fromUint64(93500+i),permanent});source.presentationEraseActive=true;sources.push_back(source);}
    WorldToViewAffine viewTransform;
    auto demand=[&](unsigned id){FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,256,128},{256,128,256,128,1,1},semantic::SemanticGeneration{930},SceneRevision{930},SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{id}};ReferenceDrawList list{frame};list.viewportClip={0,0,256,128};list.worldToView=viewTransform;list.entries=sources;return FramePlan{frame,std::move(list)};};
    auto append=[&](unsigned step){for(std::size_t i=1;i<sources.size();++i){auto& source=sources[i];const auto& t=source.record.transform;const double determinant=t.a*t.d-t.b*t.c;
        auto local=[&](double wx,double wy){return semantic::Vec2{(t.d*(wx-t.tx)-t.c*(wy-t.ty))/determinant,(-t.b*(wx-t.tx)+t.a*(wy-t.ty))/determinant};};
        const auto position=local(75+step*3,50);const auto [x,y]=position;
        semantic::EraseCubicSegment segment{{local(72+step*3,50),8},{position,8},local(73+step*3,50),local(74+step*3,50)};if(step==0){segment={{{x,y},8},{{x,y},8},{x,y},{x,y}};source.presentationEraseMasks={{ObjectId{},semantic::SweptCircleMask{{segment}}}};}else {auto& sweep=std::get<semantic::SweptCircleMask>(source.presentationEraseMasks[0].geometry);if(step==1)sweep.segments.clear();sweep.segments.push_back(segment);}}};
    auto compare=[&](unsigned id){const auto frame=demand(id);EditingOverlay overlay(frame.frame);require(renderer.renderTransientOverlay(target,frame,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,frame,&overlay).code==BackendSubmissionCode::kAccepted,"erase damage presentation");const auto actual=pixels(target),expected=pixels(reference);unsigned differences=0,maximum=0;std::size_t first=0;for(std::size_t k=0;k<actual.size();++k){const auto delta=unsigned(std::abs(int(actual[k])-int(expected[k])));if(delta>2){if(!differences)first=k;++differences;maximum=std::max(maximum,delta);}}if(differences)std::cerr<<"erase damage id="<<id<<" small="<<smallEntry<<" first="<<(first/4)%256<<","<<(first/4)/256<<" channel="<<first%4<<" actual="<<int(actual[first])<<" expected="<<int(expected[first])<<" count="<<differences<<" max="<<maximum<<'\n';require(differences==0,"incremental erase differs from full replacement");require(renderer.renderCacheWork().retainedBytes<=bounded.maxBytes,"erase damage exceeded raster cache budget");};
    append(0);compare(940);const auto warm=renderer.renderCacheWork();
    for(unsigned step=1;step<=12;++step){append(step);compare(940+step);const auto work=renderer.renderCacheWork();require(work.eraseFullFrames==warm.eraseFullFrames&&work.eraseDamageFrames==warm.eraseDamageFrames+step&&work.eraseDamagePixels<=std::uint64_t(step)*1024,"cache pressure rerasterized full ink outside new erase damage");}
    const auto beforeIdle=renderer.renderCacheWork();compare(953);require(renderer.renderCacheWork().directGroups==beforeIdle.directGroups&&renderer.renderCacheWork().eraseDamagePixels==beforeIdle.eraseDamagePixels,"unchanged erase feedback repainted sources");
    // Cancel/reset must repaint the complete source; no previous clip may hide ink.
    for(auto& source:sources){source.presentationEraseMasks.clear();source.presentationEraseActive=false;}compare(954);
    append(0);for(std::size_t i=1;i<sources.size();++i)sources[i].presentationEraseActive=true;compare(955);append(1);compare(956);
    const auto acquired=target.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"external paint acquire");acquired.frame.surface->getCanvas()->clear(SK_ColorRED);target.release();require(target.present().code==BackendSubmissionCode::kAccepted,"external paint present");append(2);compare(957);
    target.partial=false;append(3);compare(958);target.partial=true;
    // Non-prefix, source/order/resource/camera and failed-presentation changes
    // must revoke retained-pixel validity even when the next region is tiny.
    auto mustReplace=[&](unsigned id){const auto before=renderer.renderCacheWork().eraseFullFrames;compare(id);if(renderer.renderCacheWork().eraseFullFrames<=before)std::cerr<<"erase invalidation id="<<id<<" profile="<<profile<<" revision="<<revision<<" full_before="<<before<<" full_after="<<renderer.renderCacheWork().eraseFullFrames<<" damage_after="<<renderer.renderCacheWork().eraseDamageFrames<<'\n';require(renderer.renderCacheWork().eraseFullFrames>before,"stale erase target was partially reused");};
    append(4);compare(959);
    for(std::size_t i=1;i<sources.size();++i)std::get<semantic::SweptCircleMask>(sources[i].presentationEraseMasks[0].geometry).segments.pop_back();mustReplace(960);
    std::swap(sources[1],sources[2]);mustReplace(961);
    auto changed=std::get<CompactStrokeReferenceCommand>(sources[1].command).content.get();changed.stroke.config.color={.6,.1,.2,1};sources[1].command=CompactStrokeReferenceCommand{changed};sources[1].record.content=changed;mustReplace(962);
    renderer.setImageResolver(nullptr);mustReplace(963);
    append(5);compare(964);append(6);target.failPresent=true;
    {const auto failed=demand(965);EditingOverlay overlay(failed.frame);require(renderer.renderTransientOverlay(target,failed,&overlay).code==BackendSubmissionCode::kRetry,"failed erase present was accepted");}
    append(7);mustReplace(966);
    for(std::size_t i=1;i<sources.size();++i){semantic::FilledPathMask filled;filled.path.commands={semantic::MoveTo{{65,30}},semantic::LineTo{{120,30}},semantic::LineTo{{120,70}},semantic::LineTo{{65,70}},semantic::ClosePath{}};sources[i].presentationEraseMasks[0].geometry=filled;}mustReplace(967);
    const auto beforeFilled = renderer.renderCacheWork();
    for (std::size_t i=1; i<sources.size(); ++i) {
        auto& commands = std::get<semantic::FilledPathMask>(sources[i].presentationEraseMasks[0].geometry).path.commands;
        commands = {semantic::MoveTo{{114,35}},semantic::CubicTo{{160,15},{168,85},{110,70}},semantic::ClosePath{}};
    }
    compare(9671);
    const auto afterFilled = renderer.renderCacheWork();
    require(afterFilled.eraseDamageFrames == beforeFilled.eraseDamageFrames+1 &&
            afterFilled.eraseFullFrames == beforeFilled.eraseFullFrames &&
            afterFilled.eraseDamagePixels < beforeFilled.eraseDamagePixels+256*128,
            "bounded filled eraser should preserve pixels outside both affine hulls");
    if(profile=="round-handdrawn"&&revision==4&&!affine&&smallEntry){
        append(0);compare(968);append(1);compare(969);
        viewTransform.tx=9;mustReplace(970);append(2);compare(971);
        require(target.advanceGeneration().code==BackendSubmissionCode::kAccepted&&reference.advanceGeneration().code==BackendSubmissionCode::kAccepted,"advance erase targets");mustReplace(972);
        append(3);compare(973);
        // Same-size resize is a no-op by contract. Force a real replacement.
        require(target.resize(128,128).code==BackendSubmissionCode::kAccepted&&reference.resize(128,128).code==BackendSubmissionCode::kAccepted&&target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"replace erase targets");mustReplace(974);
        // A host clip changes no SkSurface content generation. Qualify only
        // the full unmodified device clip, then reject any stale partial frame.
        target.hostClip(true);reference.hostClip(true);append(4);mustReplace(975);
        target.hostClip(false);reference.hostClip(false);mustReplace(976);
    }
    for(auto& source:sources){source.presentationEraseMasks.clear();source.presentationEraseActive=false;}
    const auto canonical=demand(977);RenderPreparationBudget slice;slice.maxGroups=4;slice.maxMicroseconds=1000000;
    for(unsigned attempt=0;;++attempt){const auto result=renderer.renderFrame(target,canonical,nullptr,&slice);if(result.code==BackendSubmissionCode::kAccepted)break;require(result.code==BackendSubmissionCode::kRetry&&attempt<512,"canonical preparation after partial clip stalled");}
    require(oracle.renderFrame(reference,canonical).code==BackendSubmissionCode::kAccepted,"canonical full oracle");const auto actual=pixels(target),expected=pixels(reference);for(std::size_t k=0;k<actual.size();++k)require(std::abs(int(actual[k])-int(expected[k]))<=2,"canonical preparation reused incomplete clipped source");
  }
}

void checkCapacityBoundedEraseDamage(bool onlyV3=false) {
    // Each transform/budget pair owns both raster surfaces, both renderers and
    // its entire sequence of damage, invalidation, failure and recovery frames.
    // Never split a sequence or share an oracle across workers.
#if defined(__APPLE__) && !defined(G5_TEST_WEBGL)
    std::vector<std::future<void>> runs;
    for (bool affine : {false, true})
        for (bool small : {true, false})
            runs.push_back(std::async(std::launch::async, checkEraseBudget, onlyV3, affine, small));
    for (auto& run : runs) run.get();  // propagate assertion failures
#else
    for (bool affine : {false, true})
        for (bool small : {true, false})
            checkEraseBudget(onlyV3, affine, small);
#endif
}
}


namespace {
// Geometric AA oracle, independent of the GPU coverage evaluator. Stroke
// each pinned primitive boundary in device space: dense self-crossings can
// contain partial AA pixels even when all neighboring CPU pixels are dark.
// A channel-neighborhood range would incorrectly reject those boundary values.
std::vector<std::uint8_t> contourEdgeBand(const ReferenceTraversalEntry& entry,int width=256,int height=128) {
    auto surface=SkSurfaces::Raster(SkImageInfo::MakeA8(width,height));
    require(bool(surface),"AA boundary oracle allocation");
    auto* canvas=surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
    const auto& t=entry.record.transform;
    const auto matrix=SkMatrix::MakeAll(t.a,t.c,t.tx,t.b,t.d,t.ty,0,0,1);
    SkPaint edge;edge.setColor(SK_ColorWHITE);edge.setStyle(SkPaint::kStroke_Style);
    edge.setStrokeWidth(2);edge.setAntiAlias(true);
    const auto draw=[&](const SkPath& path){canvas->drawPath(path.makeTransform(matrix),edge);};
    const auto& stroke=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
    const auto contour=ink::compileCompactContour(stroke.config,stroke.knots);
    for(std::size_t i=0;i+1<contour.patches.size();++i)
        draw(internal::compactContourRibbon(std::span(contour.patches).subspan(i,2)));
    for(const auto& cap:contour.caps){SkPathBuilder b;b.addCircle(0,0,float(cap.radius));
        SkMatrix nib;nib.setTranslate(float(cap.x),float(cap.y));
        if(stroke.config.family==foundation::InkFamily::kMarker){nib.preRotate(float(stroke.config.markerAngle*57.29577951308232));nib.preScale(1,float(stroke.config.markerFlatness));}
        draw(b.detach().makeTransform(nib));}
    for(const auto& mask:entry.record.eraseMasks){
        if(const auto* f=std::get_if<semantic::FilledPathMask>(&mask.geometry))draw(internal::semanticPath(f->path));
        else if(const auto* swept=std::get_if<semantic::SweptCircleMask>(&mask.geometry))
            for(const auto& part:swept->segments){SkPathBuilder b;
                b.moveTo(part.p0.position.x,part.p0.position.y);b.cubicTo(part.control1.x,part.control1.y,part.control2.x,part.control2.y,part.p1.position.x,part.p1.position.y);
                SkPaint p;p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(2*std::max(part.p0.radius,part.p1.radius));p.setStrokeCap(SkPaint::kRound_Cap);
                draw(skpathutils::FillPathWithPaint(b.detach(),p));}
    }
    std::vector<std::uint8_t> band(width*height);
    require(surface->readPixels(SkImageInfo::MakeA8(width,height),band.data(),width,0,0),"AA boundary oracle readback");
    return band;
}
bool aaEquivalent(const std::vector<std::uint8_t>& actual,const std::vector<std::uint8_t>& expected,
                  const std::vector<std::uint8_t>& edges,bool report=true) {
    if(actual.size()!=expected.size()||actual.size()!=edges.size()*4)return false;
    for(std::size_t i=0;i<actual.size();++i)if(!edges[i/4]&&std::abs(int(actual[i])-int(expected[i]))>2){
        if(report)std::cerr<<"non-AA mismatch pixel="<<i/4<<" channel="<<i%4<<" actual="<<int(actual[i])<<" expected="<<int(expected[i])<<'\n';return false;}
    return true;
}
void checkV1EraseCrops() {
    TestSurface target,reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"V1 crop targets");
    SkiaRenderer cached;
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned row=0;row<2;++row){
        auto entry=stroke(99940+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        const double y=12+36*row;
        content.stroke.config.size=5;
        content.stroke.knots={{10,y,32768},{115,y+2,32768}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,128,64};
        sources.push_back(std::move(entry));
    }
    unsigned frame=99950;
    auto compare=[&](SkiaRenderer& renderer,WorldToViewAffine view=WorldToViewAffine{}){
        const auto demand=plan(++frame,sources,target.generation(),view,{0,0,128,64},{},false,2);
        RenderPreparationBudget slice;
        slice.maxCoverageSteps=1;
        slice.maxMicroseconds=1000000;
        auto render=[&](SkiaRenderer& engine,TestSurface& surface){
            unsigned attempts=0;
            BackendSubmissionResult result;
            do{
                result=engine.renderFrame(surface,demand,nullptr,&slice);
                require(++attempts<64,"V1 crop preparation did not converge");
            }while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted,"V1 crop preparation failed");
            return pixels(surface);
        };
        // A cold frame takes the pre-existing Direct path for masked V1 and
        // regular preparation for unmasked V1. This preserves both AA routes.
        SkiaRenderer cold;
        const auto actual=render(renderer,target);
        const auto expected=render(cold,reference);
        require(actual==expected,"V1 mask replay differs from a cold render");
        return renderer.renderCacheWork();
    };
    const auto mask=[](unsigned id,double x){
        semantic::SweptCircleMask sweep;
        for(unsigned j=0;j<52;++j){
            const double y=12+j;
            sweep.segments.push_back({{{x,y},4},{{x,y+1},4},{x,y+.3},{x,y+.7}});
        }
        return semantic::EraseMaskRecord{ObjectId::fromUint64(id),std::move(sweep)};
    };
    const auto warm=compare(cached);
    require(warm.entries==2&&warm.retainedBytes,"V1 sources not resident");
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99970,32));
    const auto erased=compare(cached);
#if defined(G5_TEST_WEBGL)
    require(erased.entries==2&&erased.retainedBytes==2*warm.retainedBytes&&
            erased.cpuCoverageTiles==warm.cpuCoverageTiles,"V1 clean crops not reused or charged");
#else
    require(!erased.entries,"legacy raster fallback retained a stale V1 crop");
#endif
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99971,64));
    compare(cached);
    for(auto& entry:sources)entry.record.eraseMasks.pop_back();
    compare(cached);
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99972,90));
    const auto branched=compare(cached);
    require(branched.retainedBytes==erased.retainedBytes,"replacement history accumulated clean crops");
#if defined(G5_TEST_WEBGL)
    require(branched.cpuCoverageTiles==warm.cpuCoverageTiles,"replacement history rebuilt coverage");
#endif
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    require(compare(cached).retainedBytes==warm.retainedBytes,"undo retained redundant clean crops");
    auto altered=std::get<CompactStrokeReferenceCommand>(sources[0].command).content.get();
    altered.stroke.config.color={.75,.1,.4,1};
    sources[0].command=CompactStrokeReferenceCommand{altered};
    sources[0].record.content=altered;
    sources[0].record.eraseMasks.push_back(mask(99973,45));
    compare(cached);
    compare(cached,{1.1,0,0,1.1,-2,0});

    // There is room for the final images, but not for two clean copies too.
    SkiaRenderer limited;
    RenderCacheOptions small;small.maxBytes=warm.retainedBytes;
    require(limited.setRenderCacheOptions(small),"V1 budget");
    sources[0].record.eraseMasks.clear();
    compare(limited);
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99974,50));
    require(compare(limited).retainedBytes<=small.maxBytes,"V1 base exceeded the raster cap");
}

#if defined(G5_TEST_WEBGL)
void checkWashMaskHistory() {
    TestSurface target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"wash mask surface");
    const auto preset=ink::BrushPackageCatalog{}.loadDefault("watercolor-lite-v1",4);
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned row=0;row<6;++row){
        auto entry=stroke(99200+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*preset.package.compactConfig;
        const double y=24+13*row;
        content.stroke.knots={{8,y,32768},{100,y+8,40000},{246,y,41000}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,256,128};
        sources.push_back(std::move(entry));
    }
    unsigned frame=99210;
    auto render=[&](SkiaRenderer& engine){
        const auto demand=plan(++frame,sources,target.generation());
        RenderPreparationBudget slice;
        slice.maxCoverageSteps=8;
        slice.maxMicroseconds=1000000;
        for(unsigned attempt=0;attempt<128;++attempt){
            const auto result=engine.renderFrame(target,demand,nullptr,&slice);
            if(result.code==BackendSubmissionCode::kRetry)continue;
            require(result.code==BackendSubmissionCode::kAccepted,"wash mask rejected");
            return pixels(target);
        }
        throw std::runtime_error("wash mask did not converge");
    };
    SkiaRenderer cached,cold;
    const auto before=render(cached);
    const auto warm=cached.renderCacheWork();
    require(warm.entries>=sources.size(),"wash fixture needs clean crops");
    semantic::SweptCircleMask sweep;
    sweep.segments.push_back({{{96,2},5},{{96,126},5},{96,40},{96,80}});
    for(auto& entry:sources)entry.record.eraseMasks.push_back({ObjectId::fromUint64(99290),sweep});
    const auto cut=render(cached);
    require(before!=cut,"wash mask missed ink");
    const auto masked=cached.renderCacheWork();
    require(masked.preparationDirectEntries==warm.preparationDirectEntries &&
            masked.executionGpuTiles==warm.executionGpuTiles,"wash rerasterized clean crops");
    for(std::size_t i=0;i<before.size();++i){
        const auto x=i/4%256;
        if(x<90||x>102)require(before[i]==cut[i],"wash changed outside mask");
    }
    require(render(cold)==cut,"cold wash differs from warm mask");
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    require(render(cached)==before,"wash undo changed pixels");
    for(auto& entry:sources)entry.record.eraseMasks.push_back({ObjectId::fromUint64(99290),sweep});
    require(render(cached)==cut,"wash redo changed pixels");
}
void checkWholeStrokeHistory() {
    TestSurface target;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"whole stroke surface");
    RenderCacheOptions options;
    options.maxBytes=256*1024;
    options.maxEntries=64;
    SkiaRenderer renderer;
    require(renderer.setRenderCacheOptions(options),"whole stroke options");
    std::vector<ReferenceTraversalEntry> entries;
    const auto preset=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",7);
    for(unsigned i=0;i<18;++i){
        auto entry=stroke(99600+i);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*preset.package.compactConfig;
        content.stroke.config.opacity=.65;
        const double y=12.+5*i;
        content.stroke.knots={{8,y,32768},{112,y+15,40000},{246,y,41000}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,256,128};
        entries.push_back(std::move(entry));
    }
    unsigned frame=99650;
    auto render=[&]{
        const auto demand=plan(++frame,entries,target.generation());
        RenderPreparationBudget slice;
        slice.maxGroups=4;
        slice.maxMicroseconds=1000000;
        for(unsigned i=0;i<128;++i){
            const auto submission=renderer.renderFrame(target,demand,nullptr,&slice);
            if(submission.code==BackendSubmissionCode::kRetry)continue;
            require(submission.code==BackendSubmissionCode::kAccepted,"whole stroke rejected");
            return pixels(target);
        }
        throw std::runtime_error("whole stroke history pending");
    };
    const auto original=entries;
    const auto before=render();
    entries.erase(entries.begin()+2,entries.end()-2);
    const auto cut=render();
    require(cut!=before,"whole stroke cut missing");
    const auto cold=renderer.renderCacheWork();
    entries=original;
    require(render()==before,"whole stroke undo changed pixels");
    const auto restored=renderer.renderCacheWork();
    require(restored.gpuCoverageTiles==cold.gpuCoverageTiles &&
            restored.cpuCoverageTiles==cold.cpuCoverageTiles,"whole stroke undo rebuilt removed contours");
    entries.erase(entries.begin()+2,entries.end()-2);
    require(render()==cut,"whole stroke redo changed pixels");
    entries=original;
    entries.front().record.transform.tx=6;
    require(render()!=before,"whole stroke history ignored a transform");
}
void checkStagedMaskHistory(bool resident = false) {
    // Keep the entry count below quota. Wide contours exhaust optional
    // material space first, as on a high-DPR display.
    TestSurface target;
    require(target.resize(768,384).code==BackendSubmissionCode::kAccepted,"staged mask surface");
    RenderCacheOptions options;
    options.sharedMaxBytes=(resident?96:10)*1024*1024;
    options.maxBytes=options.sharedMaxBytes;
    options.maxEntries=resident?512:64;
    SkiaRenderer renderer;
    require(renderer.setRenderCacheOptions(options),"staged mask options");
    std::vector<ReferenceTraversalEntry> sources;
    unsigned frame=99300;
    auto render=[&]{
        ++frame;
        FrameState state{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},
            {0,0,256,128},{256,128,768,384,3,3},semantic::SemanticGeneration{frame},
            SceneRevision{frame},SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{frame}};
        ReferenceDrawList list{state};
        list.viewportClip={0,0,256,128};
        list.entries=sources;
        const FramePlan demand{state,std::move(list)};
        RenderPreparationBudget slice;
        slice.maxCoverageSteps=16;
        slice.maxMicroseconds=1000000;
        for(unsigned i=0;i<512;++i){
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(2);
#endif
            const auto result=renderer.renderFrame(target,demand,nullptr,&slice);
            if(result.code==BackendSubmissionCode::kRetry)continue;
            require(result.code==BackendSubmissionCode::kAccepted,"staged mask rejected");
            const auto acquired=target.acquire();
            require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"staged readback acquire");
            std::vector<std::uint8_t> rgba(768*384*4);
            const auto info=SkImageInfo::Make(768,384,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
            const auto ok=acquired.frame.surface->readPixels(info,rgba.data(),768*4,0,0);
            target.release();
            require(ok,"staged mask readback");
            return rgba;
        }
        throw std::runtime_error("staged mask did not converge "+std::to_string(frame));
    };
    const auto preset=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",7);
    for(unsigned row=0;row<(resident?3u:24u);++row){
        auto entry=stroke(99400+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*preset.package.compactConfig;
        content.stroke.knots={{8,8.+row,32768},{128,116.-row,40000},{246,10.+row,41000}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,256,128};
        sources.push_back(std::move(entry));
        if(row%4==2)render();
    }
    const auto before=render();
    const auto warm=renderer.renderCacheWork();
    semantic::SweptCircleMask sweep;
    sweep.segments.push_back({{{128,2},5},{{128,126},5},{128,40},{128,80}});
    const auto addMask=[&]{
        for(auto& entry:sources)entry.record.eraseMasks.push_back({ObjectId::fromUint64(99500),sweep});
    };
    addMask();
    const auto cut=render();
    require(cut!=before,"staged cut missing");
    const auto work=renderer.renderCacheWork();
    if(resident){
        require(warm.entries>=sources.size(),"expected resident contours");
    }else{
        require(warm.entries==0,"staged fixture still has resident material");
        require(work.gpuCoverageTiles>warm.gpuCoverageTiles &&
            work.gpuCoverageTiles-warm.gpuCoverageTiles<=sources.size()*2 &&
            work.cpuCoverageTiles==warm.cpuCoverageTiles,"staged mask rebuilt distant tiles");
    }
    for(std::size_t i=0;i<before.size();++i){
        const auto x=i/4%768;
        if(x<364||x>404)require(before[i]==cut[i],"staged mask changed distant pixels");
    }
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    require(render()==before,"staged undo changed pixels");
    addMask();
    require(render()==cut,"staged redo changed pixels");
    sources.front().record.transform.tx=5;
    require(render()!=cut,"staged replay hid a transform");
}
void checkStreamedMaskHistory() {
    TestSurface target, reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"streamed mask surfaces");
    RenderCacheOptions options;
    options.maxBytes=256*1024;
    options.maxEntries=64;
    SkiaRenderer cached;
    require(cached.setRenderCacheOptions(options),"streamed mask options");
    std::vector<ReferenceTraversalEntry> sources;
    const auto preset=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",7);
    for(unsigned row=0;row<24;++row){
        auto entry=stroke(99000+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*preset.package.compactConfig;
        content.stroke.config.opacity=.65;
        const double y=12+4*row;
        content.stroke.knots={{8,y,32768},{100,y+8,40000},{246,y,41000}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,256,128};
        sources.push_back(std::move(entry));
    }
    unsigned frame=99100;
    auto compare=[&]{
        const auto demand=plan(++frame,sources,target.generation());
        RenderPreparationBudget slice;
        slice.maxCoverageSteps=4;
        slice.maxMicroseconds=1000000;
        auto render=[&](SkiaRenderer& engine, TestSurface& surface){
            for(unsigned attempt=0;attempt<256;++attempt){
                const auto result=engine.renderFrame(surface,demand,nullptr,&slice);
                if(result.code==BackendSubmissionCode::kRetry)continue;
                require(result.code==BackendSubmissionCode::kAccepted,"streamed mask rejected");
                return pixels(surface);
            }
            throw std::runtime_error("streamed mask did not converge");
        };
        SkiaRenderer cold;
        require(cold.setRenderCacheOptions(options),"cold mask options");
        const auto actual=render(cached,target);
        require(actual==render(cold,reference),"streamed mask differs from cold coverage");
        const auto work=cached.renderCacheWork();
        require(work.retainedBytes<=options.maxBytes,"streamed mask exceeded budget");
        return work;
    };
    const auto warm=compare();
    require(warm.entries>4 && warm.entries<sources.size(),"stream fixture needs partial residency");
    semantic::SweptCircleMask sweep;
    sweep.segments.push_back({{{96,2},5},{{96,126},5},{96,40},{96,80}});
    for(auto& entry:sources)entry.record.eraseMasks.push_back({ObjectId::fromUint64(99190),sweep});
    const auto cut=compare();
    // Only the non-resident suffix needs new material after undo. A cold
    // oracle above checks the complete overlap, including mask AA edges.
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    const auto undo=compare();
    require(undo.rasterizedGroups-cut.rasterizedGroups<=sources.size()-warm.entries,
            "mask undo rebuilt retained clean strokes");
    for(auto& entry:sources)entry.record.eraseMasks.push_back({ObjectId::fromUint64(99190),sweep});
    compare();
    sources.front().record.transform.tx=3;
    compare();
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    compare();
}
void checkV4MaterialPatches() {
    TestSurface target,reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"V4 patch targets");
    // Retain coverage images but keep the larger guarded tile route out of budget.
    RenderCacheOptions options;
    options.maxEntries=8;
    options.maxBytes=1024*1024;
    SkiaRenderer cached;
    require(cached.setRenderCacheOptions(options),"V4 patch options");
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned row=0;row<2;++row){
        auto entry=stroke(99980+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        content.stroke.config.size=6;
        content.stroke.config.opacity=.6;
        const double y=26+3*row;
        content.stroke.knots={{8,y,32768},{48,y+3,40000},{118,y-2,41000}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        entry.record.worldBounds={0,0,128,64};
        sources.push_back(std::move(entry));
    }
    const auto mask=[](unsigned id,double x){
        semantic::SweptCircleMask m;
        for(unsigned j=0;j<44;++j){
            const double y=8+j;
            m.segments.push_back({{{x,y},4},{{x,y+1},4},{x,y+.3},{x,y+.7}});
        }
        return semantic::EraseMaskRecord{ObjectId::fromUint64(id),std::move(m)};
    };
    unsigned frame=100010;
    auto compare=[&](WorldToViewAffine view=WorldToViewAffine{}){
        const auto demand=plan(++frame,sources,target.generation(),view,{0,0,128,64},{},false,2);
        RenderPreparationBudget slice;
        slice.maxCoverageSteps=1;
        slice.maxMicroseconds=1000000;
        const auto render=[&](SkiaRenderer& engine,TestSurface& surface){
            for(unsigned attempt=0;attempt<256;++attempt){
                const auto result=engine.renderFrame(surface,demand,nullptr,&slice);
                if(result.code==BackendSubmissionCode::kRetry)continue;
                require(result.code==BackendSubmissionCode::kAccepted,"V4 patch rejected");
                return pixels(surface);
            }
            throw std::runtime_error("V4 patch failed to converge");
        };
        SkiaRenderer cold;
        require(cold.setRenderCacheOptions(options),"V4 cold options");
        const auto actual=render(cached,target);
        require(actual==render(cold,reference),"V4 patch differs from cold coverage");
        return cached.renderCacheWork();
    };
    const auto warm=compare();
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99992,44));
    const auto first=compare();
    require(first.materialPatches-warm.materialPatches==2&&first.materialPatchPixels>0&&
            first.materialPatchPixels<first.materialCropPixels/2,"small V4 edit rebuilt the full material");
    // Insert a disjoint clear, then replace it with a touching one. A
    // complete disjoint sweep can be skipped, a touching sweep must not split.
    for(auto& entry:sources)entry.record.eraseMasks={mask(99991,86),mask(99992,44)};
    compare();
    for(auto& entry:sources)entry.record.eraseMasks={mask(99992,44)};
    compare();
    for(auto& entry:sources)entry.record.eraseMasks={mask(99991,40),mask(99992,44)};
    compare();
    for(auto& entry:sources)entry.record.eraseMasks={mask(99992,44)};
    compare();
    for(auto& entry:sources)entry.record.eraseMasks.clear();
    const auto undo=compare();
    require(undo.materialPatches-first.materialPatches==10,"V4 insert and undo failed to reuse coverage");
    for(auto& entry:sources)entry.record.eraseMasks.push_back(mask(99993,70));
    const auto zoom=compare({1.05,0,0,1.05,-1,-1});
    require(zoom.materialPatches==undo.materialPatches,"view change reused unqualified material");
    // A duplicate has the same body, crop and mask. A different clear with
    // the same mask count must fail the exact material check.
    auto alias=sources.front();
    alias.record.objectId=ObjectId::fromUint64(99984);
    sources.push_back(alias);
    const auto shared=compare();
    require(shared.entries==3&&shared.retainedBytes==warm.retainedBytes,"duplicate V4 crop did not share one material");
    sources.back().record.eraseMasks={mask(99994,85)};
    require(compare().retainedBytes>shared.retainedBytes,"different masks incorrectly shared a V4 crop");
}
#endif

void checkCrowdedInkDamage(bool contour) {
    PartialUpdateTestSurface target, reference;
    reference.partial=false;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"crowded ink targets");
    SkiaRenderer renderer, oracle;
    RenderCacheOptions limits;
    limits.maxEntries=4;
    require(renderer.setRenderCacheOptions(limits)&&oracle.setRenderCacheOptions(limits),"crowded ink limits");
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned row=0;row<8;++row){
        auto entry=stroke(80200+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        if(contour)content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        const double y=8+16*row;
        content.stroke.config.size=4;
        content.stroke.knots={{15,y,32768},{195,y,32768}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        // A coarse scene bound does not prove a miss. Use the raster geometry.
        entry.record.worldBounds={0,0,256,128};
        sources.push_back(std::move(entry));
    }
    const auto demand=[&](unsigned id){
        FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,256,128},
            {256,128,256,128,1,1},semantic::SemanticGeneration{1},SceneRevision{1},
            SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{id}};
        ReferenceDrawList list{frame};list.viewportClip={0,0,256,128};list.entries=sources;
        return FramePlan{frame,std::move(list)};
    };
    const auto warm=demand(80220);
    RenderPreparationBudget slice;
    slice.maxMicroseconds=1000000;
    slice.maxGroups=1;
    const auto complete=[&](SkiaRenderer& engine,SkiaSurfaceProvider& surface,const FramePlan& frame){
        for(unsigned attempts=0;attempts<64;++attempts){
            const auto result=engine.renderFrame(surface,frame,nullptr,&slice);
            if(result.code==BackendSubmissionCode::kAccepted)return;
            require(result.code==BackendSubmissionCode::kRetry,"crowded ink frame rejected");
        }
        throw std::runtime_error("crowded ink preparation stalled");
    };
    complete(renderer,target,warm);
    complete(oracle,reference,warm);
    require(pixels(target)==pixels(reference),"crowded ink initial reference");
    auto prior=pixels(target);
    for(unsigned step=0;step<3;++step){
        const double x=35+step*10;
        auto& active=sources.back();
        active.presentationEraseActive=true;
        if(!step)active.presentationEraseMasks={{{},semantic::SweptCircleMask{}}};
        auto& sweep=std::get<semantic::SweptCircleMask>(active.presentationEraseMasks.front().geometry);
        sweep.segments.push_back({{{x,120},4},{{x+10,120},4},{x+3,120},{x+7,120}});
        const auto before=renderer.renderCacheWork();
        const auto f=demand(80221+step);
        EditingOverlay overlay(f.frame);
        if(contour&&step==2){
            target.failPresent=true;
            require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kRetry,
                    "crowded erase accepted failed publication");
        }
        require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kAccepted,
                "crowded moving erase made no progress");
        const auto current=pixels(target);
        require(prior!=current,"crowded moving erase published unchanged pixels");
        require(oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,
                "crowded erase reference did not present");
        const auto expected=pixels(reference);
        if(current!=expected){
            const auto offset=std::size_t(std::mismatch(current.begin(),current.end(),expected.begin()).first-current.begin());
            throw std::runtime_error("crowded V"+std::to_string(contour?4:1)+" erase at step "+
                std::to_string(step)+" differs from full replacement at "+std::to_string((offset/4)%256)+","+
                std::to_string(offset/(4*256))+" actual "+std::to_string(current[offset])+" expected "+std::to_string(expected[offset]));
        }
        if(step)require(renderer.renderCacheWork().eraseCulledSources>=before.eraseCulledSources+7,
                        "uncached off-clip ink reached the erase scratch surface");
        if(contour&&step==1){
            const auto after=renderer.renderCacheWork();
            require(after.eraseDamageFrames==before.eraseDamageFrames+1&&
                    after.eraseDamagePixels-before.eraseDamagePixels<256*128,
                    "crowded erase replaced an entire valid display");
        }
        if(contour&&step==2)require(renderer.renderCacheWork().eraseFullFrames>before.eraseFullFrames,
                                    "failed publication did not restore the complete display");
        prior=current;
    }
    if(!contour)return;
    // Compare a finished frame with a fresh renderer. The first mark goes
    // below an existing stroke, the next above it. A one-group allowance
    // exercises resumption without publishing half of a repaired region.
    sources.back().presentationEraseActive=false;
    sources.back().presentationEraseMasks.clear();
    const auto compare=[&](unsigned id,std::size_t maximum){
        const auto changed=plan(id,sources,target.generation());
        const auto start=renderer.renderCacheWork().rasterizedGroups;
        complete(renderer,target,changed);
        SkiaRenderer cold;
        require(cold.setRenderCacheOptions(limits),"crowded ink cold limits");
        complete(cold,reference,changed);
        require(pixels(target)==pixels(reference),"incremental ink differs from cold composition");
        require(renderer.renderCacheWork().rasterizedGroups-start<=maximum,
                "incremental ink replayed unrelated strokes");
    };
    for(unsigned i=0;i<2;++i){
        auto mark=stroke(80300+i);
        auto content=std::get<CompactStrokeReferenceCommand>(sources.front().command).content.get();
        const double x=60+40*i;
        content.stroke.knots={{x,32,32768},{x+10,48,32768}};
        content.stroke.config.color={1,0,0,1};
        mark.command=CompactStrokeReferenceCommand{content};
        mark.record.content=content;
        mark.record.worldBounds={float(x-4),28,float(x+14),52};
        sources.insert(i?sources.end():sources.begin()+1,std::move(mark));
        compare(80310+i,i?1:4);
    }
    const auto unmasked=pixels(target);
    semantic::SweptCircleMask cut;
    cut.segments.push_back({{{60,120},4},{{70,120},4},{63,120},{67,120}});
    auto& history=sources[sources.size()-2].record.eraseMasks;
    history.push_back({ObjectId::fromUint64(80312),std::move(cut)});
    compare(80313,2);
    require(pixels(target)!=unmasked,"crowded committed erase did not remove ink");
    history.clear();
    compare(80314,2);
    require(pixels(target)==unmasked,"crowded erase undo did not restore ink");
}
void checkEraseScratchDamage() {
    checkCrowdedInkDamage(false);
#if defined(G5_TEST_WEBGL)
    checkCrowdedInkDamage(true);
#endif
    checkV1EraseCrops();
#if defined(G5_TEST_WEBGL)
    checkV4MaterialPatches();
    checkWholeStrokeHistory();
    checkStagedMaskHistory();
    checkStagedMaskHistory(true);
    checkStreamedMaskHistory();
    checkWashMaskHistory();
#endif
    PartialUpdateTestSurface target,reference;
    reference.partial=false;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"erase scratch targets");
    SkiaRenderer renderer,oracle;
    std::vector<ReferenceTraversalEntry> sources;
    for(unsigned row=0;row<2;++row){
        auto entry=stroke(99930+row);
        auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",3).package.compactConfig;
        content.stroke.config.size=6;
        content.stroke.config.opacity=.55;
        const double y=12+36*row;
        content.stroke.knots={{10,y,32768},{115,y,32768}};
        entry.command=CompactStrokeReferenceCommand{content};
        entry.record.content=content;
        sources.push_back(std::move(entry));
    }
    auto demand=[&](unsigned id){
        FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,128,64},
            {128,64,256,128,2,2},semantic::SemanticGeneration{1},SceneRevision{1},
            SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{id}};
        ReferenceDrawList list{frame};
        list.viewportClip={0,0,128,64};
        list.entries=sources;
        return FramePlan{frame,std::move(list)};
    };
    const auto initial=demand(99931);
    require(renderer.renderFrame(target,initial).code==BackendSubmissionCode::kAccepted&&
            oracle.renderFrame(reference,initial).code==BackendSubmissionCode::kAccepted&&
            renderer.renderCacheWork().entries==2,"warm both erase source crops");
    const auto compare=[&](unsigned id){
        const auto f=demand(id);
        EditingOverlay overlay(f.frame);
        require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kAccepted&&
                oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,
                "erase scratch frame");
        require(pixels(target)==pixels(reference),"damage scratch differs from full repaint");
    };
    // Both sources remain masked. Move between disjoint rows and revisit the
    // first row so stale scratch pixels would show through translucent ink.
    for(unsigned row=0;row<2;++row){
        auto& source=sources[row];
        source.presentationEraseActive=true;
        const double y=12+36*row;
        source.presentationEraseMasks={{{},semantic::SweptCircleMask{{{{{32,y},4},{{35,y},4},{33,y},{34,y}}}}}};
    }
    compare(99932);
    unsigned id=99933;
    for(unsigned row:{0U,1U,0U}){
        auto& sweep=std::get<semantic::SweptCircleMask>(sources[row].presentationEraseMasks.front().geometry);
        const auto start=sweep.segments.back().p1;
        const auto [x,y]=start.position;
        sweep.segments.push_back({start,{{x+5,y},4},{x+1,y},{x+4,y}});
        const auto before=renderer.renderCacheWork();
        compare(id++);
        const auto after=renderer.renderCacheWork();
        const auto damage=after.eraseDamagePixels-before.eraseDamagePixels;
        require(after.eraseDamageFrames==before.eraseDamageFrames+1&&damage>0&&damage<256*128/4,
                "small erase lost its device clip");
        require(after.eraseCulledSources==before.eraseCulledSources+1&&
                after.eraseScratchClears==before.eraseScratchClears+1&&
                after.eraseScratchClearPixels==before.eraseScratchClearPixels+damage,
                "disjoint masked source or full-size scratch clear escaped damage clip");
    }
    for(auto& source:sources){source.presentationEraseMasks.clear();source.presentationEraseActive=false;}
    compare(id);
}
void checkLiveEraseDpr() {
    for(float dpr:{2.F,1.F,4.F})for(float opacity:{.55F,1.F}) {
        PartialUpdateTestSurface target,reference;
        require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"DPR live targets");
        auto e=stroke(99940);auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
        c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
        c.stroke.config.size=12/dpr;c.stroke.config.thinning=0;c.stroke.config.opacity=opacity;
        c.stroke.knots={{20/dpr,64/dpr,32768},{236/dpr,64/dpr,32768}};e.command=CompactStrokeReferenceCommand{c};e.record.content=c;
        e.presentationEraseActive=true;
        SkiaRenderer renderer,oracle;RenderCacheOptions limits;
        // Force the full-device scratch/resident-miss path rather than the
        // separate128px layers. The small ordinary per-object raster fits.
        limits.maxBytes=128*1024;limits.maxEntryBytes=64*1024;renderer.setRenderCacheOptions(limits);
        RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
        const auto demand=[&](unsigned id){
            const auto a=plan(id,{e},target.generation(),{}, {0,0,256/dpr,128/dpr},{},false,dpr);
            const FrameState f{a.frame.viewId,a.frame.camera,a.frame.worldViewport,a.frame.metrics,
                semantic::SemanticGeneration{1},SceneRevision{1},a.frame.surfaceGeneration,a.frame.metricsGeneration,a.frame.frameId};
            ReferenceDrawList list{f};list.viewportClip={0,0,256/dpr,128/dpr};list.entries={e};return FramePlan{f,std::move(list)};
        };
        const auto mask=[&](double x){return semantic::EraseMaskRecord{{},semantic::SweptCircleMask{{{{{x/dpr,35/dpr},4/dpr},{{x/dpr,93/dpr},4/dpr},{x/dpr,50/dpr},{x/dpr,75/dpr}}}}};};
        const auto compare=[&](unsigned id){const auto f=demand(id);EditingOverlay overlay(f.frame);
            require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,"DPR live frame");
            auto edge=e;edge.record.transform={dpr,0,0,dpr,0,0};edge.record.eraseMasks=e.presentationEraseMasks;
            const auto actual=pixels(target),expected=pixels(reference);
            if(!aaEquivalent(actual,expected,contourEdgeBand(edge))){std::cerr<<"live DPR="<<dpr<<" opacity="<<opacity<<" frame="<<id<<'\n';require(false,"live resident-miss changed device geometry or opacity");}
        };
        compare(99941);
        e.presentationEraseMasks={mask(80)};compare(99942);
        e.presentationEraseMasks.push_back(mask(130));compare(99943);
        e.presentationEraseMasks.clear();compare(99944);
    }
}
void checkTranslatedV4Drag() {
    for(float dpr:{1.F,2.F,4.F}) {
        PartialUpdateTestSurface target,reference;reference.partial=false;
        require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"copy drag targets");
        std::vector<ReferenceTraversalEntry> sources;
        for(unsigned n=0;n<9;++n){
            auto entry=stroke(99960+n);auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
            c.stroke.config.size=12/dpr;c.stroke.config.opacity=.41;c.stroke.config.thinning=.4;c.stroke.knots.clear();
            for(unsigned i=0;i<64;++i)c.stroke.knots.push_back({(100+68*std::sin(i*.19))/dpr,(60+28*std::cos(i*.27))/dpr,static_cast<std::uint16_t>(10000+(i*677)%50000)});
            entry.command=CompactStrokeReferenceCommand{c};entry.record.content=c;
            entry.record.transform.tx=(n+1)/dpr;entry.record.transform.ty=(n+1)/dpr;
            sources.push_back(std::move(entry));
        }
        SkiaRenderer renderer,oracle;RenderCacheOptions limits;limits.maxBytes=8*1024*1024;renderer.setRenderCacheOptions(limits);
        RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
        const auto demand=[&](unsigned id){return plan(id,sources,target.generation(),{}, {0,0,256/dpr,128/dpr},{},false,dpr);};
        const auto compare=[&](const FramePlan& f,EditingOverlay& overlay){
            require(oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,"copy drag oracle");
            std::vector<std::uint8_t> edges(256*128);
            for(auto source:sources){auto& t=source.record.transform;t.a*=dpr;t.b*=dpr;t.c*=dpr;t.d*=dpr;t.tx*=dpr;t.ty*=dpr;
                const auto edge=contourEdgeBand(source);for(std::size_t i=0;i<edges.size();++i)edges[i]|=edge[i];}
            require(aaEquivalent(pixels(target),pixels(reference),edges),"translated copy changed opacity, self-crossing or non-AA pixels");
        };
        auto initial=demand(99970);EditingOverlay overlay(initial.frame);
        EditingOverlayInput selection;selection.selectedObject=sources.back().record.objectId;
        selection.selected=true;selection.worldBounds=sources.back().record.worldBounds;
        require(overlay.update(selection),"copy drag selection");
        RenderPreparationBudget slice;slice.maxGroups=64;slice.maxCoverageSteps=4096;slice.maxMicroseconds=1000000;
        for(unsigned attempt=0;;++attempt){const auto result=renderer.renderFrame(target,initial,&overlay,&slice);
            if(result.code==BackendSubmissionCode::kAccepted)break;
            require(result.code==BackendSubmissionCode::kRetry&&attempt<128,"copy drag warmup");
#if defined(G5_TEST_WEBGL)
            emscripten_sleep(1);
#endif
        }
        compare(initial,overlay);
        for(unsigned n=0;n<3;++n){
            sources.back().record.transform.tx+=3/dpr;
            const auto frame=demand(99971+n);const auto before=renderer.renderCacheWork();
            require(renderer.renderTransientOverlay(target,frame,&overlay).code==BackendSubmissionCode::kAccepted,"copy drag feedback");
            compare(frame,overlay);const auto after=renderer.renderCacheWork();
#if defined(G5_TEST_WEBGL)
            require(after.hits>=before.hits+8&&after.rasterizedGroups==before.rasterizedGroups+1&&after.directGroups==before.directGroups,
                    "translated drag bypassed unchanged caches or rerasterized more than its moved source");
            require(after.cpuCoverageTiles==before.cpuCoverageTiles&&after.gpuCoverageTiles>before.gpuCoverageTiles,"translated v4 drag escaped to CPU coverage");
#else
            require(after.directGroups==before.directGroups+9,"GPU retention changed the strict CPU Direct path");
#endif
        }
        // A permanent kClear on a transformed standalone entry remains
        // destination-dependent. This optimization cannot isolate that mask.
        sources.resize(2);sources.back().record.eraseMasks={{{},semantic::SweptCircleMask{{{{{90/dpr,25/dpr},8/dpr},{{90/dpr,100/dpr},8/dpr},{90/dpr,45/dpr},{90/dpr,80/dpr}}}}}};
        for(unsigned version:{4U,3U}){auto c=std::get<CompactStrokeReferenceCommand>(sources.back().command).content.get();
            if(version==3U){c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",3).package.compactConfig;c.stroke.config.size=12/dpr;c.stroke.config.opacity=.41;}
            sources.back().command=CompactStrokeReferenceCommand{c};sources.back().record.content=c;
            auto f=demand(99978+version);const auto result=renderer.renderTransientOverlay(target,f,&overlay);
            if(result.code!=BackendSubmissionCode::kAccepted)std::cerr<<"masked version="<<version<<" result="<<result.message<<'\n';
            require(result.code==BackendSubmissionCode::kAccepted,"masked legacy copy");compare(f,overlay);}
    }
}
#if !defined(G5_TEST_WEBGL)
void checkTranslatedV4CpuParity() {
    TestSurface target,reference;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"copy CPU oracle targets");
    checkAffineStrokes(target,reference);
}
#endif
void checkBodyMaskReuse() {
    PartialUpdateTestSurface target,reference;reference.partial=false;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"body/mask targets");
    SkiaRenderer renderer,oracle;RenderCacheOptions opts;opts.maxBytes=4*1024*1024;renderer.setRenderCacheOptions(opts);
    RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    auto e=stroke(99801);auto content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.config.size=18;content.stroke.config.thinning=0;content.stroke.config.opacity=.65;
    content.stroke.knots={{10,64,32768},{246,64,32768}};e.record.content=content;e.command=CompactStrokeReferenceCommand{content};e.presentationEraseActive=true;
    const auto mask=[](double x){return semantic::SweptCircleMask{{{{{x,20},7},{{x,108},7},{x,40},{x,80}}}};};
    auto compare=[&](unsigned id){const auto f=plan(id,{e});EditingOverlay overlay(f.frame);
        require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,"body/mask presentation");
        auto boundary=e;boundary.record.eraseMasks.insert(boundary.record.eraseMasks.end(),boundary.presentationEraseMasks.begin(),boundary.presentationEraseMasks.end());
#if defined(G5_TEST_WEBGL)
        require(aaEquivalent(pixels(target),pixels(reference),contourEdgeBand(boundary)),"body/mask reuse changed non-AA pixels");
#else
        require(pixels(target)==pixels(reference),"body/mask reuse changed CPU pixels");
#endif
    };
    compare(99802);const auto warm=renderer.renderCacheWork();
    for(unsigned i=0;i<4;++i){e.record.eraseMasks.push_back({ObjectId::fromUint64(99810+i),mask(70+i*30)});compare(99803+i);}
    const auto after=renderer.renderCacheWork();
#if defined(G5_TEST_WEBGL)
    require(after.gpuCoverageTiles+after.cpuCoverageTiles==warm.gpuCoverageTiles+warm.cpuCoverageTiles,"mask append rebuilt unchanged body coverage");
    require(after.maskPrimitiveDraws-warm.maskPrimitiveDraws==5,"mask append replayed the historical prefix");
#else
    require(after.bodyTileBuilds==0,"GPU layer policy changed the explicit CPU path");
#endif
    e.presentationEraseMasks={{{},mask(210)}};compare(99820);
    auto& live=std::get<semantic::SweptCircleMask>(e.presentationEraseMasks[0].geometry);
    const auto beforeAppend=renderer.renderCacheWork().maskPrimitiveDraws;
    live.segments.push_back({{{210,108},7},{{225,108},7},{215,108},{220,108}});compare(99824);
#if defined(G5_TEST_WEBGL)
    require(renderer.renderCacheWork().maskPrimitiveDraws==beforeAppend+1,"live prefix append replayed old mask segments");
#else
    (void)beforeAppend;
#endif
    e.presentationEraseMasks.clear();compare(99821); // cancel restores body under transient mask
    e.record.eraseMasks.pop_back();compare(99822); // undo cannot keep an appended clear
    e.record.eraseMasks.push_back({ObjectId::fromUint64(99823),mask(160)});compare(99823);
#if defined(G5_TEST_WEBGL)
    require(renderer.renderCacheWork().gpuCoverageTiles+renderer.renderCacheWork().cpuCoverageTiles==warm.gpuCoverageTiles+warm.cpuCoverageTiles,"mask reset discarded reusable body");
#else
    (void)warm;
#endif
}
void checkBodyMaskTileSeams() {
    constexpr int width=768,height=256;
    PartialUpdateTestSurface target,reference;reference.partial=false;
    require(target.resize(width,height).code==BackendSubmissionCode::kAccepted&&reference.resize(width,height).code==BackendSubmissionCode::kAccepted,"layer seam targets");
    auto source=stroke(99840);auto c=std::get<CompactStrokeReferenceCommand>(source.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;c.stroke.config.opacity=.61;c.stroke.knots.clear();
    for(unsigned k=0;k<700;++k)c.stroke.knots.push_back({15.+k,126.+40*std::sin(k*.067),static_cast<std::uint16_t>(10000+(k*177)%50000)});
    source.command=CompactStrokeReferenceCommand{c};source.record.content=c;source.presentationEraseActive=true;
    source.record.transform={1,.02,.04,.91,3,2};source.record.worldBounds={0,0,width,height};
    SkiaRenderer renderer,oracle;RenderCacheOptions opts;opts.maxBytes=4*1024*1024;renderer.setRenderCacheOptions(opts);
    RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    const auto read=[](SkiaSurfaceProvider& p){auto a=p.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"seam read acquire");
        const auto info=a.frame.surface->imageInfo().makeColorType(kRGBA_8888_SkColorType);std::vector<std::uint8_t> out(width*height*4);
        const bool ok=a.frame.surface->readPixels(info,out.data(),width*4,0,0);p.release();require(ok,"seam read");return out;};
    const auto demand=[&](unsigned id){FrameState f{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,width,height},{width,height,width,height,1,1},semantic::SemanticGeneration{id},SceneRevision{id},SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{id}};
        ReferenceDrawList list{f};list.viewportClip={0,0,width,height};list.entries={source};return FramePlan{f,std::move(list)};};
    auto compare=[&](unsigned id){const auto f=demand(id);EditingOverlay overlay(f.frame);
        require(renderer.renderTransientOverlay(target,f,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,f,&overlay).code==BackendSubmissionCode::kAccepted,"seam draw");
        auto edge=source;edge.record.eraseMasks.insert(edge.record.eraseMasks.end(),edge.presentationEraseMasks.begin(),edge.presentationEraseMasks.end());
#if defined(G5_TEST_WEBGL)
        require(aaEquivalent(read(target),read(reference),contourEdgeBand(edge,width,height)),"layer tile seam changed interior pixels");
#else
        require(read(target)==read(reference),"CPU layer tile seam changed pixels");
#endif
    };
    compare(99841);const auto warm=renderer.renderCacheWork();
    semantic::SweptCircleMask sweep;sweep.segments.push_back({{{250,40},12},{{520,200},12},{300,50},{460,190}});
    source.presentationEraseMasks={{{},sweep}};compare(99842);
    source.record.eraseMasks=source.presentationEraseMasks;source.presentationEraseMasks.clear();compare(99843);
    require(renderer.renderCacheWork().bodyTileBuilds==warm.bodyTileBuilds,"seam masks invalidated body tiles");
    source.record.eraseMasks.clear();compare(99844);
    require(target.advanceGeneration().code==BackendSubmissionCode::kAccepted&&reference.advanceGeneration().code==BackendSubmissionCode::kAccepted,"layer generation");compare(99845);
#if defined(G5_TEST_WEBGL)
    require(renderer.renderCacheWork().bodyTileBuilds>warm.bodyTileBuilds,"surface generation reused stale body tiles");
#endif
}
#if defined(G5_TEST_WEBGL)
void checkBodyMaskBudgetFailure(){
    PartialUpdateTestSurface target;require(target.resize(512,128).code==BackendSubmissionCode::kAccepted,"budget target");
    auto source=stroke(99870);auto c=std::get<CompactStrokeReferenceCommand>(source.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    c.stroke.knots={{10,64,32768},{500,64,32768}};source.command=CompactStrokeReferenceCommand{c};source.record.content=c;source.presentationEraseActive=true;
    const auto demand=[&](unsigned id){FrameState f{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,512,128},{512,128,512,128,1,1},semantic::SemanticGeneration{id},SceneRevision{id},SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{id}};
        ReferenceDrawList list{f};list.viewportClip={0,0,512,128};list.entries={source};return FramePlan{f,std::move(list)};};
    SkiaRenderer renderer;RenderCacheOptions limits;limits.maxBytes=4*1024*1024;limits.sharedMaxBytes=800*1024;renderer.setRenderCacheOptions(limits);
    auto frame=demand(99871);EditingOverlay overlay(frame.frame);
    const auto failed=renderer.renderTransientOverlay(target,frame,&overlay);
    require(failed.code==BackendSubmissionCode::kRetry&&target.presentCount()==0,"partial layer admission escaped retry or presented incomplete ink");
    // Failed cache admission is normal control flow. It must end the GPU scope
    // even in the ordinary Render library (which has no Emscripten EH catches).
    emscripten_sleep(2);source.presentationEraseActive=false;const auto before=renderer.renderCacheWork().gpuCoverageTiles;
    require(renderer.renderFrame(target,demand(99872)).code==BackendSubmissionCode::kAccepted,"budget recovery frame");
    require(renderer.renderCacheWork().gpuCoverageTiles>before,"failed layer admission orphaned the GPU epoch and forced CPU recovery");

    // A real live miss must ask its owner to reclaim optional navigation quota.
    // Keeping all old navigation indefinitely starves body tiles just as surely
    // as clearing every navigation witness on every input destroys reentry.
    internal::SkiaRenderCache cache;limits.sharedMaxBytes=1280*1024;
    cache.options=limits;cache.budget=std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{limits.maxBytes,limits.sharedMaxBytes});
    cache.sourcePool=std::make_shared<internal::SourceRetentionPool>();
    const auto held=cache.budget->reserve(resources::ResourceClass::kNavigationTile,512*1024,true);
    require(bool(held),"live navigation quota setup");resources::ResourceLease navigation(cache.budget,*held);
    unsigned reclaims=0;cache.reclaimPreparation=[&](std::size_t bytes){
        require(bytes>0&&bytes<=limits.sharedMaxBytes,"live reclaim request");++reclaims;navigation.reset();
    };
    source.presentationEraseActive=true;const auto live=demand(99873);auto acquired=target.acquire();
    require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"live quota target");
    const internal::CompactDeviceGrid grid{0,0,512,128};
    internal::GpuResourceRetirement retirement;
    const auto draw=[&]{
        bool accepted=false;
        {internal::SkiaGpuLifetime gpu(retirement,cache.budget,target,GrAsDirectContext(acquired.frame.surface->recordingContext()),
            internal::GpuResourceRetirement::canonicalAllocations,internal::GpuResourceRetirement::canonicalReads);
            require(gpu.ready(),"live quota GPU scope");gpu.touch();
            cache.begin(live,&target,*acquired.frame.surface,1);
            accepted=cache.drawTransientScene(*acquired.frame.surface->getCanvas(),live,nullptr,nullptr,true,false,&grid);
        }
        for(unsigned i=0;cache.budget->pendingGpuEpochCount();++i){emscripten_sleep(1);retirement.service();require(i<128,"live quota GPU retirement");}
        return accepted;
    };
    const auto first=draw();
    require(!first&&reclaims>0,"live resource denial did not request navigation reclamation");
    require(draw(),"live quota failed to recover after navigation reclamation");
    const auto count=reclaims;
    require(draw()&&reclaims==count,"live cache hit unnecessarily reclaimed navigation");
    target.release();
}
#endif
void checkLiveEraseGpuMiss() {
 for(bool gpu:{true,false}) {
    PartialUpdateTestSurface target,reference;reference.partial=false;
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"live GPU miss targets");
    SkiaRenderer renderer,oracle;RenderCacheOptions opts;opts.maxBytes=160*1024;opts.maxEntryBytes=4096;opts.gpuCoverageCandidate=gpu;renderer.setRenderCacheOptions(opts);
    RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    semantic::ObjectRecord background;background.id=ObjectId::fromUint64(99900);background.kind=semantic::ObjectKind::kShape;background.kind_version=1;background.content=semantic::ShapeContent{0,256,128};background.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{0,0,1,1}}}});
    const auto projected=projectRuntimeScene({&background,1},semantic::SemanticGeneration{1});
    const ReferenceTraversalEntry blue{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(background.content)}};
    auto e=stroke(99901);auto content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    content.stroke.config.size=18;content.stroke.config.thinning=0;content.stroke.config.opacity=.65;content.stroke.knots={{10,64,32768},{246,64,32768}};e.record.content=content;e.command=CompactStrokeReferenceCommand{content};e.presentationEraseActive=true;
    semantic::SweptCircleMask old;old.segments.push_back({{{150,62},7},{{150,66},7},{150,63},{150,65}});e.record.eraseMasks={{ObjectId::fromUint64(99902),old}};
    semantic::SweptCircleMask live;live.segments.push_back({{{120,64},8},{{120,64},8},{120,64},{120,64}});e.presentationEraseMasks={{{},live}};
    const auto frame=[&](unsigned id){const auto a=plan(id,{blue,e}).frame;const FrameState f{a.viewId,a.camera,a.worldViewport,a.metrics,semantic::SemanticGeneration{999},SceneRevision{999},a.surfaceGeneration,a.metricsGeneration,a.frameId,a.viewportClip};ReferenceDrawList list{f};list.viewportClip={0,0,256,128};list.entries={blue,e};return FramePlan{f,std::move(list)};};
    auto warm=frame(99903);EditingOverlay overlay(warm.frame);require(renderer.renderTransientOverlay(target,warm,&overlay).code==BackendSubmissionCode::kAccepted,"live GPU miss warm frame");
    const auto before=renderer.renderCacheWork();
    for(unsigned i=1;i<=3;++i){auto& trace=std::get<semantic::SweptCircleMask>(e.presentationEraseMasks[0].geometry);if(i==1)trace.segments.clear();trace.segments.push_back({{{119.+i,64},8},{{120.+i,64},8},{119.3+i,64},{119.7+i,64}});
        auto next=frame(99903+i);require(renderer.renderTransientOverlay(target,next,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,next,&overlay).code==BackendSubmissionCode::kAccepted,"live GPU miss damage frame");
        const auto work=renderer.renderCacheWork();require(work.eraseDamageFrames==before.eraseDamageFrames+i&&work.eraseFullFrames==before.eraseFullFrames,"GPU miss lost damage gating");
#if defined(G5_TEST_WEBGL)
        if(gpu){require(work.gpuCoverageTiles>before.gpuCoverageTiles&&work.cpuCoverageTiles==before.cpuCoverageTiles,"v4 live erase cache miss silently used CPU coverage");auto boundary=e;boundary.record.eraseMasks.insert(boundary.record.eraseMasks.end(),boundary.presentationEraseMasks.begin(),boundary.presentationEraseMasks.end());require(aaEquivalent(pixels(target),pixels(reference),contourEdgeBand(boundary)),"live GPU miss changed pixels outside geometricAA boundary");}
        else
#endif
        {require(work.cpuCoverageTiles>before.cpuCoverageTiles,"explicit CPU live miss lost actual coverage accounting");require(pixels(target)==pixels(reference),"CPU live miss changed full replacement pixels");}
        const auto image=pixels(target);require(image[(64*256+121)*4]<5&&image[(64*256+121)*4+2]>250&&image[(64*256+150)*4+2]>250,"live GPU miss erased backdrop or leaked mask ink");
        require(image[(64*256+40)*4+2]<240,"live GPU miss omitted surviving ink");
    }
 }
}
#if defined(G5_TEST_WEBGL)
void checkWhiteCoverageBlend() {
    class Recorder final:public SkNoDrawCanvas {
      public:
        Recorder():SkNoDrawCanvas(256,128){}
        unsigned fixed=0,destinationRead=0;
        void inspect(const SkPaint& p){
            if(p.asBlendMode()==SkBlendMode::kSrcOver)++fixed;
            else ++destinationRead;
        }
        void onDrawPath(const SkPath&,const SkPaint& p)override{inspect(p);}
        void onDrawOval(const SkRect&,const SkPaint& p)override{inspect(p);}
    } canvas;
    const auto config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    const std::vector<foundation::InkKnot> knots{{20,64,12000},{120,30,45000},{230,64,30000}};
    internal::drawCompactContourCoverageToSkCanvas(canvas,config,ink::compileCompactContour(config,knots),true);
    require(canvas.fixed>0&&canvas.destinationRead==0,"white v4 coverage retained destination-read Lighten blending");
    std::cout<<"white v4 coverage uses fixed-function SrcOver PASS\n";
}
#endif
void checkLayerBounds() {
    using semantic::ObjectKind;
    using semantic::ObjectRecord;
    using semantic::SolidStroke;
    class Counter final : public SkNoDrawCanvas {
    public:
        Counter() : SkNoDrawCanvas(256, 128) {}
        std::vector<SkRect> layers;
        SaveLayerStrategy getSaveLayerStrategy(const SaveLayerRec& rec) override {
            require(rec.fBounds && rec.fBounds->isFinite() && !rec.fBounds->isEmpty(), "layer needs finite bounds");
            layers.push_back(getTotalMatrix().mapRect(*rec.fBounds));
            return SkNoDrawCanvas::getSaveLayerStrategy(rec);
        }
    };
    SkiaTextResources text;
    const auto draw = [&](SkCanvas& canvas, const FramePlan& frame) {
        const int before = canvas.getSaveCount();
        internal::drawValidatedReferenceRangeToSkCanvas(canvas, frame, 0, frame.referenceDrawList.entries.size(),
                                                       nullptr, &text);
        require(canvas.getSaveCount() == before, "unbalanced object isolation");
    };
    const auto render = [&](const FramePlan& frame, SkColor backdrop = SK_ColorTRANSPARENT) {
        SkBitmap bitmap;
        bitmap.allocN32Pixels(256, 128);
        SkCanvas canvas(bitmap);
        canvas.clear(backdrop);
        draw(canvas, frame);
        return bitmap;
    };
    const auto count = [&](const FramePlan& frame, unsigned expected) {
        Counter counter;
        draw(counter, frame);
        require(counter.layers.size() == expected, "wrong number of isolated sources");
        for (const auto& layer : counter.layers)
            require(layer.width() < 224 && layer.height() < 128, "small object isolated the viewport");
        return counter.layers;
    };
    const auto object = [](ObjectKind kind, float opacity, bool sketch) {
        ObjectRecord source;
        source.id = ObjectId::fromUint64(42);
        source.kind = kind;
        source.kind_version = 1;
        source.transform.tx = 38;
        source.transform.ty = 21;
        source.properties.entries = {
            {3U, opacity},
            {0x100U, semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}},
            {0x101U, semantic::StrokeStyleValue{SolidStroke{{0, 0, 1, 1}, 8, semantic::StrokeCap::kRound,
                                                           semantic::RoundJoin{}}}}
        };
        if (sketch) source.properties.entries.push_back({0x102U, semantic::SketchStyleV1{1, 789, 2, true}});
        ReferenceTraversalEntry entry;
        if (kind == ObjectKind::kSticky) {
            semantic::StickyContent note{48, 30};
            source.content = note;
            entry.command = StickyReferenceCommand{note};
        } else if (kind == ObjectKind::kSection) {
            semantic::SectionContent section{{0, 0, 48, 30}, "Caption", 4, 14};
            source.content = section;
            auto title = std::make_shared<text::TextLayoutSnapshot>();
            title->overflow = true;
            title->localBounds = {0, 0, 30, 10};
            entry.command = SectionReferenceCommand{section, title};
        } else if (kind == ObjectKind::kConnector) {
            semantic::ConnectorContent line{{semantic::FreePointEndpoint{{0, 4}}},
                                             {semantic::FreePointEndpoint{{48, 26}}}};
            source.content = line;
            source.properties.entries.erase(source.properties.entries.begin() + 1);
            source.properties.entries.push_back({0x201U, semantic::ConnectorDecorationValue::kArrow});
            entry.command = ConnectorReferenceCommand{line};
        } else {
            semantic::ShapeContent shape{1, 48, 30};
            source.content = shape;
            entry.command = ShapeReferenceCommand{shape};
        }
        entry.record = projectRuntimeScene({&source, 1}, semantic::SemanticGeneration{1}).records.front();
        return entry;
    };
    for (auto kind : {ObjectKind::kShape, ObjectKind::kSticky, ObjectKind::kSection, ObjectKind::kConnector}) {
        for (bool sketch : {false, true}) {
            count(plan(1, {object(kind, 1, sketch)}), kind == ObjectKind::kSticky ? 1 : 0);
            auto entry = object(kind, .5F, sketch);
            const auto frame = plan(2, {entry});
            count(frame, 1);
            const auto bitmap = render(frame);
            int maximum = 0;
            for (int y = 0; y < bitmap.height(); ++y)
                for (int x = 0; x < bitmap.width(); ++x)
                    maximum = std::max(maximum, int(SkColorGetA(bitmap.getColor(x, y))));
            require(maximum == 128, "overlapping strokes or child elements applied group opacity twice");
            if (kind == ObjectKind::kSection)
                require(SkColorGetA(bitmap.getColor(55, 12)) == 128, "section caption escaped its opacity group");
            if (kind != ObjectKind::kConnector)
                require(SkColorGetA(bitmap.getColor(55, 35)) == 128, "missing translucent fill");

            // The oversized reference forces the same painter to use the full
            // viewport. Every one of its covered pixels must fit the real layer.
            entry.record.transform = {.94, .28, -.24, .88, 40.25, 16.25};
            const auto transformed = [&](const ReferenceTraversalEntry& value) {
                return plan(3, {value}, 1, {1, 0, 0, 1, -2.25, 1.25}, {0, 0, 128, 64}, {}, true, 2);
            };
            const auto bounded = transformed(entry);
            const auto bounds = count(bounded, 1).front();
            const auto actual = render(bounded);
            entry.record.visualBounds = {-512, -512, 512, 512};
            const auto full = render(transformed(entry));
            int solid = 0;
            for (int y = 0; y < full.height(); ++y) for (int x = 0; x < full.width(); ++x) {
                const auto alpha = SkColorGetA(full.getColor(x, y));
                if (!alpha) continue;
                require(bounds.contains(x + .5F, y + .5F), "layer bounds clipped a rotated antialiased edge");
                if (alpha > 100) {
                    ++solid;
                    require(SkColorGetA(actual.getColor(x, y)) > 80, "rotated object lost a solid edge");
                }
            }
            require(solid > 100, "missing transformed geometry");
        }
    }
    // A standalone preview can replace the projected stroke. Its double
    // coordinates and support radius must survive the conversion to SkRect.
    auto replacement = stroke(73);
    auto previewStroke = std::get<CompactStrokeReferenceCommand>(replacement.command).content.get();
    previewStroke.stroke.config.size = 6.125;
    previewStroke.stroke.knots = {{34.375, 85.625, 32768}, {112.875, 97.75, 48000}};
    replacement.command = CompactStrokeReferenceCommand{previewStroke};
    replacement.presentationOpacity = .5F;
    const auto support = count(plan(4, {replacement}), 1).front();
    require(support == SkRect::MakeLTRB(26.25F, 77.5F, 121.F, 105.875F),
            "fractional replacement support or two-pixel AA margin lost");

    auto note = object(ObjectKind::kSticky, 1, false);
    note.record.properties.entries.pop_back(); // no border obscuring the cutout
    const auto paper = render(plan(4, {note}), SK_ColorGREEN);
    require(paper.getColor(85, 50) == SK_ColorGREEN && paper.getColor(70, 40) == SK_ColorRED,
            "sticky Clear crossed the isolated paper");

    const auto ink = [](int id, semantic::ColorValue color) {
        semantic::StrokeRecord stroke;
        stroke.brush.nominal_size = 10;
        stroke.brush.color = color;
        stroke.brush.opacity = 1;
        stroke.data = semantic::VectorStrokeData{{{{12, 32}, .5, {}}, {{112, 32}, .5, {}}}};
        semantic::VectorStrokeContent content{stroke};
        ObjectRecord o;
        o.id = ObjectId::fromUint64(id);
        o.kind = ObjectKind::kVectorStroke;
        o.kind_version = 1;
        o.content = content;
        return ReferenceTraversalEntry{projectRuntimeScene({&o, 1}, semantic::SemanticGeneration{1}).records.front(),
                                       true, VectorStrokeReferenceCommand{content}};
    };
    const auto lower = ink(1, {1, 0, 0, 1});
    auto upper = ink(2, {0, 0, 1, .5F});
    const auto mask = [](double x) {
        semantic::SweptCircleMask sweep{{{{{x, 8}, 5}, {{x, 56}, 5}, {x, 24}, {x, 40}}}};
        return semantic::EraseMaskRecord{ObjectId::fromUint64(5), sweep};
    };
    count(plan(5, {lower, upper}, 1, {}, {0, 0, 256, 128}, {}, true), 0);
    upper.record.eraseMasks.push_back(mask(42));
    count(plan(6, {lower, upper}), 1);
    const auto committed = render(plan(6, {lower, upper}), SK_ColorGREEN);
    require(committed.getColor(42, 32) == SK_ColorRED && committed.getColor(42, 20) == SK_ColorGREEN,
            "permanent erase punched through lower ink or backdrop");
    upper.presentationEraseActive = true;
    upper.presentationEraseMasks.push_back(mask(81));
    upper.presentationOpacity = .5F;
    const auto preview = plan(7, {lower, upper});
    count(preview, 1);
    const auto erased = render(preview, SK_ColorGREEN);
    require(erased.getColor(42, 32) == SK_ColorRED && erased.getColor(81, 32) == SK_ColorRED &&
            erased.getColor(81, 20) == SK_ColorGREEN && std::abs(int(SkColorGetB(erased.getColor(60, 32))) - 64) <= 1,
            "combined feedback opacity and erase masks changed the backdrop");

    auto ghost = object(ObjectKind::kShape, 1, true);
    ObjectRecord a;
    a.kind = ghost.record.kind;
    a.properties = ghost.record.properties;
    a.content = ghost.record.content.get();
    a.transform = ghost.record.transform;
    auto b = a;
    b.transform.tx += 32;
    EditingOverlay overlay(preview.frame);
    overlay.setCreationHover({a, b, std::nullopt});
    Counter hover;
    internal::drawTransientChrome(hover, preview, overlay);
    require(hover.layers.size() == 1 && hover.layers.front().width() < 120 &&
            hover.layers.front().contains(40, 30) && hover.layers.front().contains(115, 30),
            "creation hover must use a single bounded sibling group");
}

void checkOpaqueObjectLayers() {
    class LayerCounter final : public SkNoDrawCanvas {
    public:
        LayerCounter() : SkNoDrawCanvas(256, 128) {}
        unsigned layers = 0;

    protected:
        SaveLayerStrategy getSaveLayerStrategy(const SaveLayerRec& rec) override {
            ++layers;
            return SkNoDrawCanvas::getSaveLayerStrategy(rec);
        }
    };

    ReferenceTraversalEntry entry;
    entry.contributesPixels = true;
    entry.record.kind = semantic::ObjectKind::kShape;
    entry.record.properties.entries = {
        {0x100U, semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}},
        {0x101U, semantic::StrokeStyleValue{semantic::SolidStroke{{0, 0, 1, 1}, 8}}},
    };
    entry.record.transform.tx = 8;
    entry.record.transform.ty = 8;
    const auto countLayers = [](const ReferenceTraversalEntry& object, unsigned expected) {
        LayerCounter canvas;
        const auto frame = plan(1, {object});
        internal::drawValidatedReferenceRangeToSkCanvas(canvas, frame, 0, 1, nullptr, nullptr);
        require(canvas.layers == expected, "unexpected object opacity layers");
    };
    const auto opaque = entry.record.properties.entries;
    for (const auto kind : {1U, 2U, 3U}) {
        const semantic::ShapeContent shape{kind, 56, 44};
        entry.record.content = shape;
        entry.command = ShapeReferenceCommand{shape};
        entry.record.properties.entries = opaque;
        countLayers(entry, 0);
        entry.record.properties.entries.push_back({3U, .5F});
        countLayers(entry, 1);
        if (kind == 1U) {
            auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256, 128));
            auto* canvas = surface->getCanvas();
            canvas->clear(SK_ColorWHITE);
            const auto frame = plan(1, {entry});
            internal::drawValidatedReferenceRangeToSkCanvas(*canvas, frame, 0, 1, nullptr, nullptr);
            SkPixmap pixels;
            require(surface->peekPixels(&pixels), "shape opacity pixel readback");
            // The outline replaces the fill inside the group. Its opacity
            // must affect the filled side and the outside equally.
            const auto outside = pixels.getColor(6, 26);
            const auto overlap = pixels.getColor(9, 26);
            require(overlap == outside &&
                    std::abs(int(SkColorGetR(outside)) - 127) <= 2 &&
                    std::abs(int(SkColorGetG(outside)) - 127) <= 2 &&
                    SkColorGetB(outside) == 255 && SkColorGetA(outside) == 255,
                    "shape fill and stroke lost group opacity");
        }
    }

    semantic::TableContent table;
    table.rows = {{ObjectId::fromUint64(11), 32}};
    table.columns = {{ObjectId::fromUint64(12), 40}};
    table.cells.resize(1);
    entry.record.kind = semantic::ObjectKind::kTable;
    entry.record.content = table;
    entry.command = TableReferenceCommand{table};
    entry.record.properties.entries.clear();
    countLayers(entry, 0);
    entry.record.properties.entries.push_back({3U, .5F});
    countLayers(entry, 1);
}

void checkCpuCoverageStillExact() {
    const auto config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    std::vector<foundation::InkKnot> knots;
    for(unsigned i=0;i<513;++i)knots.push_back({128.+94*std::sin(i*.075),64.+39*std::cos(i*.11),static_cast<std::uint16_t>(2000+(i*173)%62000)});
    const auto contour=ink::compileCompactContour(config,knots);
    for(unsigned affine=0;affine<4;++affine){
        std::vector<std::uint8_t> expected;
        for(const auto blend:{SkBlendMode::kLighten,SkBlendMode::kSrcOver}){
            auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,128));auto* canvas=surface->getCanvas();canvas->clear(SK_ColorBLACK);
            if(affine==1)canvas->translate(8.3,-3.7);
            if(affine==2)canvas->concat(SkMatrix::MakeAll(.91,-.17,17,.22,.96,-13,0,0,1));
            if(affine==3)canvas->concat(SkMatrix::MakeAll(-1,.23,240,.11,.83,2,0,0,1));
            SkPaint p;p.setAntiAlias(true);p.setColor(SK_ColorWHITE);p.setBlendMode(blend);
            if(blend==SkBlendMode::kLighten){
                for(std::size_t i=0;i+1<contour.patches.size();++i)canvas->drawPath(internal::compactContourRibbon(std::span(contour.patches).subspan(i,2)),p);
                for(const auto& cap:contour.caps){canvas->save();canvas->translate(float(cap.x),float(cap.y));canvas->drawCircle(0,0,float(cap.radius),p);canvas->restore();}
            }else internal::drawCompactContourCoverageToSkCanvas(*canvas,config,contour);
            std::vector<std::uint8_t> bytes(256*128*4);require(surface->readPixels(SkImageInfo::MakeN32Premul(256,128),bytes.data(),256*4,0,0),"white coverage equation readback");
            if(blend==SkBlendMode::kLighten)expected=bytes;else require(bytes==expected,"CPU default coverage changed from pinned Lighten");
        }
    }
    std::cout<<"CPU default coverage retains pinned Lighten bytes PASS\n";
}
void checkV4RasterFallback() {
    checkCpuCoverageStillExact();
    auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,128));
    require(bool(surface),"v4 raster fallback target");
    auto config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    const std::vector<foundation::InkKnot> knots{{20,64,12000},{120,30,45000},{230,64,30000}};
    internal::CompactCoverageTargets targets;internal::CompactRasterWork work;
    internal::CompactStrokeRasterJob job(*surface->getCanvas(),config,knots,nullptr,true);
    for(unsigned i=0;!job.step(*surface->getCanvas(),config,knots,0,targets,true,&work);++i)
        require(i<64,"v4 raster fallback stalled");
    const std::vector<std::uint8_t> expected(16,128),edges(4,0);
    auto corrupted=expected;corrupted[0]=0;
    require(aaEquivalent(expected,expected,edges,false)&&!aaEquivalent(corrupted,expected,edges,false),"AA oracle accepted an interior mutation");
    require(work.gpuTiles==0&&work.cpuTiles>0&&work.scalarCoverageTiles==work.cpuTiles,
        "GPU policy changed raster fallback away from CPU A8");
    std::cout<<"v4 raster fallback remains CPU A8 PASS\n";
}
#if defined(G5_TEST_WEBGL)
void checkV4GpuTileSeam() {
    TestSurface target,reference;target.resize(256,128);reference.resize(256,128);
    auto entry=stroke(95500);auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
    c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
    c.stroke.config.size=24;c.stroke.config.opacity=.55;c.stroke.knots.clear();
    for(unsigned i=0;i<129;++i)c.stroke.knots.push_back({20.+i*1.6,64.+20*std::sin(i*.05),static_cast<std::uint16_t>(15000+i*300)});
    entry.command=CompactStrokeReferenceCommand{c};entry.record.content=c;
    const internal::CompactDeviceGrid grid{-128,0,384,128};
    for(bool gpu:{true,false}){
        auto& provider=gpu?target:reference;auto acquired=provider.acquire();
        require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"v4 seam acquire");
        auto* canvas=acquired.frame.surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
        internal::CompactCoverageTargets tiles;internal::CompactRasterWork work;
        internal::CompactStrokeRasterJob job(*canvas,c.stroke.config,c.stroke.knots,&grid,gpu);
        for(unsigned i=0;!job.step(*canvas,c.stroke.config,c.stroke.knots,0,tiles,gpu,&work);++i)
            require(i<256,"v4 seam job stalled");
        if(gpu)require(work.gpuTiles>=2&&work.cpuTiles==0,"v4 seam test did not execute two GPU tiles");
        else require(work.cpuTiles>=2&&work.gpuTiles==0,"v4 seam CPU oracle not independent");
        provider.release();require(provider.present().code==BackendSubmissionCode::kAccepted,"v4 seam present");
    }
    require(aaEquivalent(pixels(target),pixels(reference),contourEdgeBand(entry)),"GPU v4 tile seam changed interior");
    std::cout<<"v4 offset-grid GPU tile seam and CPU silhouette PASS\n";
}
#endif
void checkMaskedCanonicalPreparation(bool gpuV4=false) {
    std::uint64_t gpuTiles=0,cpuTiles=0,edgePixels=0;
    for(const std::string_view profile:{"round-handdrawn","round-regular","marker-compact-v1"})
    for(unsigned affine=0;affine<4;++affine)for(unsigned backdrop=0;backdrop<3;++backdrop)
    for(bool smallCache:{false,true}) {
        TestSurface target,reference;
        require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"masked preparation targets");
        SkiaRenderer renderer,oracle;RenderCacheOptions options;
        if(smallCache){options.maxBytes=160*1024;options.maxEntryBytes=4096;}
        options.gpuCoverageCandidate=gpuV4;
        renderer.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
        auto source=stroke(95000);auto content=std::get<CompactStrokeReferenceCommand>(source.command).content.get();
        content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault(profile,4).package.compactConfig;
        content.stroke.config.size=13;content.stroke.config.opacity=.67;content.stroke.knots.clear();
        for(unsigned i=0;i<513;++i)content.stroke.knots.push_back({128.+94*std::sin(i*.075),64.+39*std::cos(i*.11),static_cast<std::uint16_t>(2000+(i*173)%62000)});
        source.command=CompactStrokeReferenceCommand{content};source.record.content=content;
        if(affine==1)source.record.transform={1,0,0,1,8.3,-3.7};
        if(affine==2)source.record.transform={.91,.22,-.17,.96,17,-13};
        if(affine==3)source.record.transform={-1,.11,.23,.83,240,2};
        semantic::FilledPathMask cut;cut.path.commands={semantic::MoveTo{{105,0}},semantic::LineTo{{135,0}},semantic::LineTo{{135,128}},semantic::LineTo{{105,128}},semantic::ClosePath{}};
        source.record.eraseMasks={{ObjectId::fromUint64(95001),cut}};
        // Re-project the mutated fixture. A stale two-knot world's bounds
        // would silently crop most of this long contour in both renderers.
        semantic::ObjectRecord object;object.id=source.record.objectId;object.kind=semantic::ObjectKind::kVectorStroke;object.kind_version=3;
        object.content=content;object.transform=source.record.transform;object.erase_masks=source.record.eraseMasks;
        source.record=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1}).records.front();
        std::vector<ReferenceTraversalEntry> entries;
        if(backdrop==1){
            semantic::ObjectRecord shape;shape.id=ObjectId::fromUint64(95002);shape.kind=semantic::ObjectKind::kShape;shape.kind_version=1;shape.content=semantic::ShapeContent{0,256,128};shape.properties.entries.push_back({0x100U,semantic::FillStyleValue{semantic::SolidFill{{.1,.3,.8,1}}}});
            const auto projection=projectRuntimeScene({&shape,1},semantic::SemanticGeneration{1});entries.push_back({projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(shape.content)}});
        }
        entries.push_back(source);
        const auto demand=[&](unsigned frame){const auto p=plan(frame,entries,target.generation());return FramePlan{p.frame,p.referenceDrawList,p.background,backdrop==2,backdrop==2};};
        RenderPreparationBudget slice;slice.maxGroups=1;slice.maxCoverageSteps=1;
        const auto first=demand(98000);const auto before=target.presentCount();
        require(renderer.renderFrame(target,first,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                "masked v4 bypassed cooperative coverage and synchronously presented");
        require(target.presentCount()==before,"partial masked coverage presented");
        const auto finish=[&](const FramePlan& frame){
            for(unsigned i=0;;++i){
#if defined(G5_TEST_WEBGL)
                emscripten_sleep(1);
#endif
                const auto result=renderer.renderFrame(target,frame,nullptr,&slice);
                if(result.code==BackendSubmissionCode::kAccepted)break;
                require(result.code==BackendSubmissionCode::kRetry&&i<2048,"masked preparation failed to converge");
            }
            require(oracle.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted,"masked Direct oracle");
            const auto actual=pixels(target),expected=pixels(reference);
            if(gpuV4&&!aaEquivalent(actual,expected,contourEdgeBand(entries.back()))){
#if defined(G5_TEST_WEBGL)
                EM_ASM({window.result.failedPixels=Object();window.result.failedPixels.actual=Array.from(HEAPU8.subarray($0,$0+$2));window.result.failedPixels.expected=Array.from(HEAPU8.subarray($1,$1+$2));},actual.data(),expected.data(),actual.size());
#endif
                std::cerr<<"GPU case profile="<<profile<<" affine="<<affine<<" backdrop="<<backdrop<<" small="<<smallCache<<'\n';
                require(false,"GPU v4 changed interior/geometry/mask beyond AA boundary");}
            else if(!gpuV4) for(std::size_t k=0;k<actual.size();++k)
                require(std::abs(int(actual[k])-int(expected[k]))<=2,"cooperative masked coverage differs from Direct");
            if(gpuV4&&backdrop==2){
                const auto& config=std::get<CompactStrokeReferenceCommand>(entries.back().command).content.get().stroke.config;
                for(std::size_t i=0;i<actual.size();i+=4){
                    require(actual[i+3]<=std::ceil(255*config.opacity*config.color[3])+2,"GPU self-crossing accumulated paint opacity");
                    for(unsigned c=0;c<3;++c)require(std::abs(actual[i+c]-config.color[c]*actual[i+3])<=2,"GPU material changed premultiplied color/alpha");
                }
            }
            require(renderer.renderCacheWork().retainedBytes<=options.maxBytes,"masked coverage exceeded cache budget");
        };
        finish(first);
#if defined(G5_TEST_WEBGL)
        if(gpuV4){const auto w=renderer.renderCacheWork();
            require(w.gpuCoverageTiles>0,"v4 canonical never executed GPU coverage");
            require(w.cpuCoverageTiles==0&&w.cpuEdgePixels==0,"v4 GPU coverage used CPU tiles or edge correction");}
#else
        (void)gpuV4;
#endif
        require(renderer.renderCacheWork().preparationDirectEntries==(backdrop==1?1U:0U),"masked compact source still prepared Direct");
        // A changed mask revokes both cached pixels and an incomplete demand.
        semantic::SweptCircleMask second;second.segments.push_back({{{40,54},7},{{210,78},7},{95,62},{155,70}});
        entries.back().record.eraseMasks.push_back({ObjectId::fromUint64(95003),second});
        const auto changed=demand(98001);const auto presents=target.presentCount();
        require(renderer.renderFrame(target,changed,nullptr,&slice).code==BackendSubmissionCode::kRetry&&target.presentCount()==presents,"mask change reused or presented incomplete source");
        entries.back().record.eraseMasks.push_back({ObjectId::fromUint64(95004),cut});
        finish(demand(98002));
        require(renderer.renderFrame(target,plan(98003,entries,target.generation()+1),nullptr,&slice).code==BackendSubmissionCode::kRejected,"stale masked surface accepted");
        const auto work=renderer.renderCacheWork();gpuTiles+=work.gpuCoverageTiles;cpuTiles+=work.cpuCoverageTiles;edgePixels+=work.cpuEdgePixels;
    }
    std::cout<<"masked v4 cooperative yield,"<<(gpuV4?"geometric AA-boundary parity":"strict Direct parity")<<",mask invalidation and bounded source admission PASS\n";
    if(gpuV4)std::cout<<"v4 GPU coverage tiles="<<gpuTiles<<" CPU tiles="<<cpuTiles<<" CPU edge pixels="<<edgePixels<<'\n';
}
}

int main(int argc,char** argv) {
    const bool gpuCandidate=argc>1&&std::string_view(argv[1])=="--gpu-candidate";
    try {
        checkBodyDemandAdmission();
        if (argc==1 || (argc>1 && std::string_view(argv[1])=="--frozen-composite")) {
            checkStagedGroupRetry();
            checkFrozenComposite();
            if (argc>1) return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--background-batching") {
            checkBackgroundBatching();
            return finishNative(0);
        }
        if (argc>1 && std::string_view(argv[1])=="--local-edit-presentation") {
            checkLocalEditPresentation();
            checkDenseLocalEditCoverage(0);
            checkDenseLocalEditCoverage(3);
            checkDenseTransientOrder();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--navigation-parent-probe") {
            checkParentProbeDoesNotBlockNavigation();
            return finishNative(0);
        }
        if (argc > 1 && (std::string_view(argv[1]) == "--zoom-in-after-ink" ||
                         std::string_view(argv[1]) == "--zoom-in-after-shape")) {
            checkZoomInAfterEdit(std::string_view(argv[1]) == "--zoom-in-after-shape");
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--drag-preview-zoom-handoff") {
            checkDragPreviewZoomHandoff(DragRelease::kMatching);
            checkDragPreviewZoomHandoff(DragRelease::kNewEndpoint);
            checkDragPreviewZoomHandoff(DragRelease::kNewRoute);
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--confirmed-ink-navigation") {
            for (const char* profile : {"round-handdrawn", "chalk-compact-v1", "crayon-wax-v1"})
                checkAppendedStrokeNavigation(profile);
            checkAppendedStrokeNavigation("round-handdrawn", true);
            checkNavigationPaperHoles(false);
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--appended-stroke-navigation") {
            checkBoundCoverageDenial();
            checkMaterialEraseFootprint();
            checkCohortSweepReuse();
            checkTextureEraseHandoff();
            checkTextureEraseHandoff(true);
            checkPendingPencilReplay();
            checkTextureEraseHandoff(false, "pencil-compact-v1", 4);
            checkDenseTextureMaskBudget();
            checkGrowingInkStream();
            checkAppendedStrokeNavigation();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--translated-edge-queries") {
            checkNavigationPaperHoles(true);
            checkTranslatedEdgeQueries();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--moving-regional-preparation") {
            checkMovingRegionalPreparation();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--foreground-over-restored-navigation") {
            checkForegroundOverRestoredNavigation();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--foreground-over-restored-source") {
            checkForegroundOverRestoredNavigation(true);
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--moving-pan-masked-ink") {
            checkMovingPanOverMaskedInk();
            checkPanDuringFrozenErase();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--large-frozen-erase-navigation") {
            checkLargeFrozenEraseNavigation();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--idle-navigation-query") {
            checkIdleQueryDoesNotBlockFrontier();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--retained-viewport-edge") {
            checkRetainedViewportEdge();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--layer-bounds") {
            checkLayerBounds();
            return finishNative(0);
        }
        if (argc > 1 && std::string_view(argv[1]) == "--opaque-object-layers") {
            checkOpaqueObjectLayers();
            return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--marquee-scene-only"){
            checkMarqueeSceneReuse();
            return finishNative(0);
        }
#if defined(G5_TEST_WEBGL)
        if(argc>1&&std::string_view(argv[1])=="--v4-blend-only"){checkWhiteCoverageBlend();return finishNative(0);}
#endif
        if(argc>1&&std::string_view(argv[1])=="--v4-fallback-only"){checkV4RasterFallback();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--v4-gpu-only"){
            checkV4RasterFallback();
#if defined(G5_TEST_WEBGL)
            checkWhiteCoverageBlend();checkV4GpuTileSeam();
#endif
            checkMaskedCanonicalPreparation(true);return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--masked-canonical-only")){checkMaskedCanonicalPreparation();if(argc>1)return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--erase-damage-v3-only"){checkCapacityBoundedEraseDamage(true);return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--erase-damage-only")){checkCapacityBoundedEraseDamage();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--affine-erased-only")){checkAffineErasedNavigation();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--live-erase-gpu-miss-only")){checkLiveEraseGpuMiss();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--translated-v4-only")){checkTranslatedV4Drag();
#if !defined(G5_TEST_WEBGL)
            checkTranslatedV4CpuParity();
#endif
            if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--live-dpr-only")){checkLiveEraseDpr();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--erase-scratch-only")){checkEraseScratchDamage();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--body-mask-only")){checkBodyMaskReuse();checkBodyMaskTileSeams();
#if defined(G5_TEST_WEBGL)
            checkBodyMaskBudgetFailure();
#endif
            if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--regional-mask-only")){checkCommittedEraseHandoff();checkRegionalWitnessAdmission();checkRegionalMaskProof();checkRegionalMaskFeedback();checkRegionalMaskFeedback(true);checkRegionalMaskTiles();if(argc>1){TestSurface unused;checkSharedCanonicalNavigation(unused);return finishNative(0);}}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--masked-progress-only")){checkMaskedNavigationLevelProgress();checkMaskedNavigationGpuCoverage();if(argc>1)return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--live-erase-only")){checkLiveEraseSourceReuse();if(argc>1)return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--masked-mixed-only"){checkErasedInkOverShapeNavigation();return finishNative(0);}
        if(argc==1)checkErasedInkOverShapeNavigation();
#if defined(G5_TEST_WEBGL)
        if(argc>1&&std::string_view(argv[1])=="--stream-only"){testing::requireReferenceDrawStream();return finishNative(0);}
#endif
#if defined(G5_TEST_WEBGL)
        if(argc>1&&std::string_view(argv[1])=="--retirement-frame-only"){checkRetirementFrame();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--retirement-cells-only"){checkRetirementCells();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--retirement-only"){checkRetirementFrame();checkRetirementCells();return finishNative(0);}
#endif
        if(argc>1&&std::string_view(argv[1])=="--mixed-reentry-only"){checkMixedNavigationReentry();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--reentry-only"){checkRetainedZoomReentry();checkMixedNavigationReentry();return finishNative(0);}
        if(argc==1){checkRetainedZoomReentry();checkMixedNavigationReentry();}
        TestSurface provider;
        require(provider.resize(256,128).code==BackendSubmissionCode::kAccepted,"surface");
#if defined(G5_TEST_WEBGL)
        if(gpuCandidate || (argc>1&&std::string_view(argv[1])=="--staged-append-only")){
            checkBoundCoverageDenial();
            checkResidentTextureReuse();
            checkResidentInkAppend(provider);
            checkStagedInkAppend(provider);
            if(!gpuCandidate)return finishNative(0);
        }
#endif
        if(argc>1&&std::string_view(argv[1])=="--exact-pressure-only"){
            TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"pressure reference");
            checkExactCachePressure(provider,reference);return finishNative(0);
        }
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--critical-replay-only")){
            checkCriticalNavigationPressure(provider);if(argc>1)return finishNative(0);
        }
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--detail-only")){
            checkResidentNavigationDensity();checkObsoleteExactNavigation();checkSharedCanonicalNavigation(provider);checkSharedFrameAccounting(provider);checkCanonicalReplayHeadroom(provider);if(argc>1)return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--detail-obsolete-only"){checkObsoleteExactNavigation();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--detail-residency-only"){checkResidentNavigationDensity();return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--detail-share-only"){checkSharedCanonicalNavigation(provider);checkSharedFrameAccounting(provider);return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--detail-replay-only"){checkCanonicalReplayHeadroom(provider);return finishNative(0);}
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--oversized-only")){
            checkOversizedCanonical(provider);if(argc>1)return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--coverage-reuse-only"){checkCoverageReclaimFeasibility(provider);return finishNative(0);}
        const bool denseOnly=argc>1&&std::string_view(argv[1])=="--dense-frontier-only";
        if(argc==1||denseOnly||(argc>1&&std::string_view(argv[1])=="--frontier-only")){
            if(!denseOnly){checkCoarseCameraStability();checkCoverageReclaimFeasibility(provider);}
            checkFrontierRegionCompaction(provider);
            for(bool singleStep : {true,false}) for(bool offscreen : {false,true})
                checkDenseFrontier(provider,offscreen,singleStep);
            if(argc>1)return finishNative(0);
        }
#if defined(G5_TEST_WEBGL)
        if(argc>1&&std::string_view(argv[1])=="--exact-replay-only"){
            const auto acquired=provider.acquire();require(acquired.code==SkiaSurfaceAcquireCode::kAcquired,"exact replay acquire");
            testing::requireExactContourLocality(*acquired.frame.surface);testing::requireExactContourReplay(*acquired.frame.surface);provider.release();return finishNative(0);
        }
#endif
        if(argc==1||(argc>1&&std::string_view(argv[1])=="--replay-only")){
            const auto repaired=checkLargeReplayNavigation(provider);
            require(repaired==checkLargeReplayNavigation(provider,true),"local replay changed complete navigation feedback pixels");
            if(argc>1)return finishNative(0);
        }
        SkiaRenderer renderer;
        if(argc>1&&std::string_view(argv[1])=="--background-only"){
            TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"background reference");
            checkRetainedBackground(provider,reference);return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--cold-quality-only"){
            TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"cold quality reference");
            checkNavigationColdFrontier(provider,reference);return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--qc-outer-proof"){TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"qcreference");checkRetainedBackground(provider,reference);return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--pc-quality-only"){TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"pcqualityreference");checkNavigationSharpOverlap(provider,reference);checkNavigationColdFrontier(provider,reference);checkNavigationRefinementProgress(provider);return finishNative(0);}
        if(argc>1&&std::string_view(argv[1])=="--quality-only"){
            TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"quality reference");
            checkNavigationSharpOverlap(provider,reference);checkNavigationColdFrontier(provider,reference);
            checkNavigationRefinementProgress(provider);checkExactCachePressure(provider,reference);return finishNative(0);
        }
        if(argc>1&&std::string_view(argv[1])=="--affine-only"){
            TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"affine reference surface");
            checkRetainedBackground(provider,reference);
            checkExactCachePressure(provider,reference);
            checkAffineStrokes(provider,reference);return finishNative(0);
        }
#if defined(G5_TEST_WEBGL)
        if(argc>1&&std::string_view(argv[1])=="--contour-only"){
            const auto a=provider.acquire();require(a.code==SkiaSurfaceAcquireCode::kAcquired,"alpha oracle acquire");
            testing::requirePreparedAlphaMaskParity(*a.frame.surface);provider.release();checkGpuContours(provider);return finishNative(0);}
        {
            SkiaRenderer nav;RenderCacheOptions options;
            options.navigationMaxSteps=4096;options.navigationMicroseconds=1000000;
            options.navigationMaxGpuContourPrimitives=64;nav.setRenderCacheOptions(options);
            auto entry=stroke(884);auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            c.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
            c.stroke.config.smoothing=0;c.stroke.knots.clear();
            for(unsigned i=0;i<1024;++i)c.stroke.knots.push_back({30.+i*.17,64.+std::sin(i*.2)*20,32768});
            std::get<CompactStrokeReferenceCommand>(entry.command).content=c;entry.record.content=c;entry.record.worldBounds={0,0,256,128};const auto frame=plan(584,{entry});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
            for(unsigned i=0;;++i){
                const auto before=nav.navigationWork().gpuContourPrimitives;
                require(navigate(nav,provider,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"GPU contour admission");
                require(nav.navigationWork().gpuContourPrimitives-before<=options.navigationMaxGpuContourPrimitives,
                        "CPU allowance admitted excessive GPU contour work");
                if(!nav.navigationWork().pending)break;require(i<127,"GPU contour admission stalled");
            }
            require(nav.navigationWork().gpuContourPrimitives>options.navigationMaxGpuContourPrimitives&&nav.navigationWork().coverageComplete,
                    "GPU admission oracle did not exercise multi-opportunity path work");
        }
        if(argc>1&&std::string_view(argv[1])=="--continuity-only"){
            testing::requireReferenceDrawStream();checkGpuContours(provider);return finishNative(0);
        }
#endif

        TestSurface reference;require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"oracle surface");
        checkRetainedBackground(provider,reference);
        checkNavigationSharpOverlap(provider,reference);checkNavigationColdFrontier(provider,reference);
        checkNavigationRefinementProgress(provider);
        checkExactCachePressure(provider,reference);
        checkAffineStrokes(provider,reference);
        SkiaRenderer direct;RenderCacheOptions disabled;disabled.enabled=false;direct.setRenderCacheOptions(disabled);
        auto compare=[&](const FramePlan& frame){
            const auto rendered=renderer.renderFrame(provider,frame);
            if(rendered.code!=BackendSubmissionCode::kAccepted)std::cerr<<"rejected frame="<<frame.frame.frameId.value()<<" reason="<<rendered.message<<'\n';
            require(rendered.code==BackendSubmissionCode::kAccepted,"cached frame");
            require(direct.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted,"direct frame");
            const auto actual=pixels(provider),expected=pixels(reference);
            if(actual!=expected){unsigned differences=0,maxError=0;for(std::size_t i=0;i<actual.size();++i){differences+=actual[i]!=expected[i];maxError=std::max(maxError,unsigned(std::abs(int(actual[i])-int(expected[i]))));}
                std::cerr<<"frame="<<frame.frame.frameId.value()<<" different channels="<<differences<<" max="<<maxError<<'\n';}
            require(actual==expected,"cached/direct pixels differ");
        };
        {
            // Capacity, not object count, must not force unchanged coverage to
            // rerasterize on every transform. Exact preparation is the warmup.
            SkiaRenderer retained,oracle;oracle.setRenderCacheOptions(disabled);
            RenderCacheOptions bounded;bounded.maxEntries=2;retained.setRenderCacheOptions(bounded);
            std::vector<ReferenceTraversalEntry> sources;
            for(unsigned i=0;i<1000;++i)sources.push_back(stroke(20000+i,20+(i%6)*12));
            semantic::ObjectRecord object;object.id=ObjectId::fromUint64(30000);
            object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
            object.content=semantic::ShapeContent{1,60,40};object.transform.tx=50;object.transform.ty=30;
            const auto projected=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
            sources.push_back({projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}});
            RenderPreparationBudget slice;slice.maxGroups=64;slice.maxCoverageSteps=4096;slice.maxMicroseconds=1000000;
            const auto initial=plan(560,sources);BackendSubmissionResult result;
            unsigned attempts=0;
            do{result=retained.renderFrame(provider,initial,nullptr,&slice);require(++attempts<100,"1000 source warmup stalled");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted,"1000 source warmup");
            const auto rasterized=retained.renderCacheWork().rasterizedGroups;

            EditingOverlay overlay(initial.frame);
            EditingOverlayInput selected;selected.selectedObject=object.id;selected.selected=true;selected.worldBounds=sources.back().record.worldBounds;
            require(overlay.update(selected),"1000 source shape selection");
            for(unsigned i=0;i<4;++i){
                sources.back().record.transform.tx+=7;
                const auto moved=plan(561+i,sources);
                require(retained.renderTransientOverlay(provider,moved,&overlay).code==BackendSubmissionCode::kAccepted,"1000 source live frame");
                require(oracle.renderTransientOverlay(reference,moved,&overlay).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),"retained opaque prefix pixels differ");
                require(retained.renderCacheWork().rasterizedGroups==rasterized+i+1,"1000 source drag rerasterized unchanged background");
                require(retained.renderCacheWork().entries<=bounded.maxEntries,"interaction bypassed object capacity");
            }
        }
        {
            // The active stroke can be in the middle of accumulated ink. Its
            // transform must not invalidate both unchanged traversal segments.
            SkiaRenderer retained,oracle;oracle.setRenderCacheOptions(disabled);
            RenderCacheOptions bounded;bounded.maxEntries=2;retained.setRenderCacheOptions(bounded);
            std::vector<ReferenceTraversalEntry> sources;
            for(unsigned i=0;i<24;++i)sources.push_back(stroke(32000+i,20+(i%6)*12));
            const auto initial=plan(558,sources);EditingOverlay overlay(initial.frame);
            EditingOverlayInput selection;selection.selectedObject=sources[12].record.objectId;
            selection.selected=true;selection.worldBounds=sources[12].record.worldBounds;
            require(overlay.update(selection),"middle stroke selection");
            RenderPreparationBudget slice;slice.maxGroups=64;slice.maxCoverageSteps=4096;slice.maxMicroseconds=1000000;
            BackendSubmissionResult result;unsigned attempts=0;
            do{result=retained.renderFrame(provider,initial,&overlay,&slice);require(++attempts<64,"selected stroke preparation stalled");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted,"selected stroke preparation");
            const auto rasterized=retained.renderCacheWork().rasterizedGroups;
            for(unsigned i=0;i<3;++i){
                sources[12].record.transform.tx+=5;
                const auto moved=plan(559+i,sources);
                require(retained.renderTransientOverlay(provider,moved,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,moved,&overlay).code==BackendSubmissionCode::kAccepted,"middle stroke drag");
                require(retained.renderCacheWork().rasterizedGroups<=rasterized+i+1,"active stroke invalidated unchanged front/back coverage");
                const auto actual=pixels(provider),expected=pixels(reference);unsigned maximum=0;
                for(std::size_t n=0;n<actual.size();++n)maximum=std::max(maximum,unsigned(std::abs(int(actual[n])-int(expected[n]))));
                require(maximum<=3,"middle stroke reordered retained content");
            }
        }
        {
            // Retaining all static content under the active object changes
            // occlusion. Runs on both sides must stay at their traversal slot.
            SkiaRenderer retained,oracle;oracle.setRenderCacheOptions(disabled);
            RenderCacheOptions bounded;bounded.maxEntries=2;retained.setRenderCacheOptions(bounded);
            semantic::ObjectRecord object;object.id=ObjectId::fromUint64(31000);
            object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
            object.content=semantic::ShapeContent{1,80,70};object.transform.tx=60;object.transform.ty=25;
            const auto projected=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
            ReferenceTraversalEntry shape{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
            auto erased=stroke(31001);semantic::FilledPathMask mask;
            mask.path.commands={semantic::MoveTo{{80,0}},semantic::LineTo{{105,0}},semantic::LineTo{{105,128}},semantic::LineTo{{80,128}},semantic::ClosePath{}};
            std::vector sources{erased,stroke(31003,45),shape,stroke(31004,50),stroke(31005,55)};
            RenderPreparationBudget slice;slice.maxGroups=2;
            const auto warm=[&](const FramePlan& demand){
                BackendSubmissionResult r;unsigned attempts=0;
                do{r=retained.renderFrame(provider,demand,nullptr,&slice);require(++attempts<64,"ordered runs never warm");}
                while(r.code==BackendSubmissionCode::kRetry);
                require(r.code==BackendSubmissionCode::kAccepted&&oracle.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),"canonical used approximate run pixels");
            };
            warm(plan(565,sources));const auto builds=retained.renderCacheWork().retainedRunBuilds;
            const auto overlayPlan=plan(565,sources);EditingOverlay overlay(overlayPlan.frame);
            for(unsigned i=0;i<3;++i){
                sources[2].record.transform.tx+=13;
                const auto moved=plan(566+i,sources);
                require(retained.renderTransientOverlay(provider,moved,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,moved,&overlay).code==BackendSubmissionCode::kAccepted,"ordered live frame");
                const auto actual=pixels(provider),expected=pixels(reference);unsigned maximum=0;
                for(std::size_t n=0;n<actual.size();++n)maximum=std::max(maximum,unsigned(std::abs(int(actual[n])-int(expected[n]))));
                require(maximum<=2,"ordered run changes occlusion/erase or excessive quantization");
            }
            require(retained.renderCacheWork().retainedRunBuilds==builds&&retained.renderCacheWork().retainedRunHits>=6,"transform rebuilt static front/back runs");
            const auto beforeFeedback=pixels(provider);
            sources[0].presentationOpacity=.2F;
            const auto dimmed=plan(569,sources);
            require(retained.renderTransientOverlay(provider,dimmed,&overlay).code==BackendSubmissionCode::kAccepted&&
                oracle.renderTransientOverlay(reference,dimmed,&overlay).code==BackendSubmissionCode::kAccepted,"feedback opacity presentation");
            const auto feedbackPixels=pixels(provider),directPixels=pixels(reference);
            require(feedbackPixels!=beforeFeedback,"cached run ignored candidate opacity");
            for(std::size_t n=0;n<feedbackPixels.size();++n)
                require(std::abs(int(feedbackPixels[n])-int(directPixels[n]))<=2,"cached feedback differs from Direct");
            sources[0].presentationOpacity=1;
            // A retained run must not conceal frame-only clipping metadata.
            sources[0].presentationEraseMasks={{ObjectId{},mask}};
            auto clippedOracle=sources;clippedOracle[0].record.eraseMasks.push_back({ObjectId::fromUint64(31003),mask});clippedOracle[0].presentationEraseMasks.clear();
            require(retained.renderTransientOverlay(provider,plan(569,sources),&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,plan(569,clippedOracle),&overlay).code==BackendSubmissionCode::kAccepted,"retained run transient erase");
            const auto clippedPixels=pixels(provider),clippedExpected=pixels(reference);
            for(std::size_t n=0;n<clippedPixels.size();++n)require(std::abs(int(clippedPixels[n])-int(clippedExpected[n]))<=2,"retained run ignored transient erase");
            sources[0].presentationEraseMasks.clear();
            // Content, order, camera, target and resource changes must never
            // reuse old pixels, including remove/readd with a repeated ID.
            auto content=std::get<CompactStrokeReferenceCommand>(sources[0].command).content.get();
            sources[0].record.eraseMasks={{ObjectId::fromUint64(31002),mask}};
            content.stroke.knots[1].y=95;sources[0].command=CompactStrokeReferenceCommand{content};sources[0].record.content=content;
            warm(plan(570,sources));std::swap(sources[0],sources[4]);warm(plan(571,sources));
            warm(plan(572,sources,1,{1.25,0,0,1.25,-4,-8}));
            retained.setImageResolver(nullptr);warm(plan(573,sources));
            // Creation replays transparent ink runs, never the opaque prefix
            // snapshot (which would erase the newly authored object).
            overlay.setCreationPreview(object,{});const auto creation=plan(574,sources);
            require(retained.renderTransientOverlay(provider,creation,&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,creation,&overlay).code==BackendSubmissionCode::kAccepted,"retained creation");
            const auto actual=pixels(provider),expected=pixels(reference);unsigned maximum=0;
            for(std::size_t n=0;n<actual.size();++n)maximum=std::max(maximum,unsigned(std::abs(int(actual[n])-int(expected[n]))));
            require(maximum<=3,"creation retained opaque backdrop or changed ink ordering");
            const auto presents=provider.presentCount();const auto generation=provider.generation();
            require(retained.renderTransientOverlay(provider,plan(575,sources,generation+1),&overlay).code==BackendSubmissionCode::kRejected&&provider.presentCount()==presents,"stale retained run presented");
            TestSurface other;require(other.resize(256,128).code==BackendSubmissionCode::kAccepted,"other target");
            require(retained.renderTransientOverlay(other,plan(576,sources),&overlay).code==BackendSubmissionCode::kAccepted&&oracle.renderTransientOverlay(reference,plan(576,sources),&overlay).code==BackendSubmissionCode::kAccepted&&pixels(other)==pixels(reference),"retained pixels crossed provider target");
        }
        {
            // One unsupported source must not force all background ink to
            // raster synchronously or publish the partially prepared target.
            semantic::ObjectRecord object;object.id=ObjectId::fromUint64(9701);
            object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
            object.content=semantic::ShapeContent{1,70,45};object.transform.tx=70;object.transform.ty=50;
            const auto projected=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
            ReferenceTraversalEntry shape{projected.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
            auto a=stroke(9702),b=stroke(9703,70),unsupported=stroke(9704,90);
            unsupported.record.transform.tx=3;
            for(bool chrome:{false,true}){
                SkiaRenderer mixed,oracle;oracle.setRenderCacheOptions(disabled);
                const auto demand=plan(570,{a,shape,b,unsupported});
                EditingOverlay overlay(demand.frame);RenderPreparationBudget slice;slice.maxGroups=1;slice.maxCoverageSteps=1;
                const auto before=pixels(provider);const auto presents=provider.presentCount();
                require(mixed.renderFrame(provider,demand,chrome?&overlay:nullptr,&slice).code==BackendSubmissionCode::kRetry,
                        "mixed scene bypassed cooperative ink preparation");
                require(pixels(provider)==before&&provider.presentCount()==presents,"mixed preparation published partial pixels");
                unsigned attempts=0;BackendSubmissionResult result;
                do{result=mixed.renderFrame(provider,demand,chrome?&overlay:nullptr,&slice);require(++attempts<32,"mixed preparation never converges");}
                while(result.code==BackendSubmissionCode::kRetry);
                require(result.code==BackendSubmissionCode::kAccepted&&mixed.renderCacheWork().preparationSlices>1,
                        "mixed preparation did not resume");
                require(oracle.renderFrame(reference,demand,chrome?&overlay:nullptr).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                        "mixed prepared pixels differ from Direct");
                const auto misses=mixed.renderCacheWork().misses;
                require(mixed.renderFrame(provider,demand,chrome?&overlay:nullptr,&slice).code==BackendSubmissionCode::kAccepted&&
                        mixed.renderCacheWork().misses==misses,"mixed scene discarded reusable ink");
            }
            // Capacity denial is local too, including an otherwise valid
            // source larger than the retained budget. Keep order and masks.
            for(bool oversized:{false,true}){
                SkiaRenderer limited,oracle;oracle.setRenderCacheOptions(disabled);
                RenderCacheOptions options;options.maxEntries=1;
                if(oversized)options.maxEntryBytes=6000;
                limited.setRenderCacheOptions(options);
                auto large=stroke(9710);auto content=std::get<CompactStrokeReferenceCommand>(large.command).content.get();
                content.stroke.config.size=100;large.command=CompactStrokeReferenceCommand{content};large.record.content=content;
                auto small=stroke(9711);content=std::get<CompactStrokeReferenceCommand>(small.command).content;
                content.stroke.knots={{20,95,32768},{35,95,32768}};small.command=CompactStrokeReferenceCommand{content};small.record.content=content;
                const auto demand=plan(571,oversized?std::vector{large,shape,small}:std::vector{a,shape,b});
                RenderPreparationBudget slice;slice.maxCoverageSteps=1;
                BackendSubmissionResult result;unsigned attempts=0;
                const auto directBefore=limited.renderCacheWork().directGroups;
                do{result=limited.renderFrame(provider,demand,nullptr,&slice);require(++attempts<32,"capacity-limited prepare loops");}
                while(result.code==BackendSubmissionCode::kRetry);
                require(result.code==BackendSubmissionCode::kAccepted&&limited.renderCacheWork().preparationBudgetEntries>0&&
                        limited.renderCacheWork().entries==1,"capacity denial disabled all local preparation");
                require(oracle.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                        "local capacity fallback changed pixels");
                require(limited.renderCacheWork().directGroups<=directBefore+1,
                        "budget fallback accumulated compact raster work in final submission");
                // Superseding a partial streamed frame must discard its prefix,
                // including order/background/resource decisions, before submit.
                auto pending=plan(572,{a,shape,b},1,{1.2,0,0,1.2,-5,-2});
                require(limited.renderFrame(provider,pending,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                        "stream supersession setup");
                limited.setImageResolver(nullptr);
                auto erased=a;erased.record.objectId=ObjectId::fromUint64(9713);semantic::FilledPathMask erase;
                erase.path.commands={semantic::MoveTo{{40,0}},semantic::LineTo{{60,0}},semantic::LineTo{{60,128}},semantic::LineTo{{40,128}},semantic::ClosePath{}};
                erased.record.eraseMasks={{ObjectId::fromUint64(9712),erase}};erased.record.transform.tx=3;
                auto changed=b;auto material=std::get<CompactStrokeReferenceCommand>(changed.command).content.get();
                material.stroke.config.opacity=.3;changed.command=CompactStrokeReferenceCommand{material};changed.record.content=material;
                foundation::DocumentBackground backdrop;backdrop.color={.2F,.4F,.6F,1.F};
                auto replacement=plan(573,{changed,shape,erased,a},1,{1.1,0,0,1.1,-2,-1},{0,0,256,128},backdrop,true);
                attempts=0;
                do{result=limited.renderFrame(provider,replacement,nullptr,&slice);require(++attempts<32,"superseded stream loops");}
                while(result.code==BackendSubmissionCode::kRetry);
                require(result.code==BackendSubmissionCode::kAccepted&&oracle.renderFrame(reference,replacement).code==BackendSubmissionCode::kAccepted&&
                        pixels(provider)==pixels(reference),"superseded stream kept stale order/material/background");
                const auto retainedMisses=limited.renderCacheWork().misses;
                require(limited.renderFrame(provider,replacement,nullptr,&slice).code==BackendSubmissionCode::kAccepted&&
                        limited.renderCacheWork().misses==retainedMisses,
                        "identical streamed demand restarted after completion");
            }
        }
        {
            semantic::ObjectRecord object;object.id=ObjectId::fromUint64(880);
            object.kind=semantic::ObjectKind::kShape;object.kind_version=1;
            object.content=semantic::ShapeContent{1,80,50};object.transform.tx=80;object.transform.ty=65;
            const auto projection=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1});
            ReferenceTraversalEntry shape{projection.records.front(),true,ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)}};
            SkiaRenderer cached,oracle;oracle.setRenderCacheOptions(disabled);
            auto ink=stroke(879);auto initial=plan(580,{ink,shape});
            require(cached.renderFrame(provider,initial).code==BackendSubmissionCode::kAccepted,"warm canonical editing source");
            const auto canonicalMisses=cached.renderCacheWork().misses;
            EditingOverlay overlay(initial.frame);require(overlay.update({.selectedObject=object.id,.worldBounds=shape.record.worldBounds,.objectTransform=object.transform,.selected=true,.active=true}),"drag chrome");
            const auto compareOverlay=[&](const FramePlan& frame){
                require(cached.renderTransientOverlay(provider,frame,&overlay).code==BackendSubmissionCode::kAccepted&&
                        oracle.renderTransientOverlay(reference,frame,&overlay).code==BackendSubmissionCode::kAccepted&&
                        pixels(provider)==pixels(reference),"cached transient differs from Direct");
            };
            compareOverlay(initial);
            require(cached.renderCacheWork().misses==canonicalMisses&&cached.renderCacheWork().hits>0,
                    "first transient frame discarded canonical ink raster");
            require(cached.renderCacheWork().misses>0,"transient editing bypasses shared ink cache");
            const auto built=cached.renderCacheWork().misses;
            shape.record.transform.tx+=20;compareOverlay(plan(581,{ink,shape}));
            require(cached.renderCacheWork().misses==built&&cached.renderCacheWork().hits>0,"moving shape rerasterized unchanged ink");
            overlay.setCreationPreview(object,{});compareOverlay(plan(582,{ink}));
            const auto afterCreation=cached.renderCacheWork().misses;
            object.transform.tx+=10;overlay.setCreationPreview(object,{});compareOverlay(plan(583,{ink}));
            require(cached.renderCacheWork().misses==afterCreation,"creation replays unchanged ink Direct");
            compareOverlay(plan(584,{ink},1,{1.25,0,0,1.25,-5,-6}));
            auto masked=ink;semantic::FilledPathMask mask;
            mask.path.commands={semantic::MoveTo{{40,0}},semantic::LineTo{{60,0}},semantic::LineTo{{60,128}},semantic::LineTo{{40,128}},semantic::ClosePath{}};
            masked.record.eraseMasks={{ObjectId::fromUint64(881),mask}};
            compareOverlay(plan(585,{masked,shape}));
            cached.setImageResolver(nullptr);compareOverlay(plan(586,{masked,shape}));
        }
        {
            // Integration oracle for new brush evaluators through G5's
            // bounded canonical path, including material seed and AA contours.
            for(const auto profile:{"round-handdrawn","marker-compact-v1","crayon-wax-v1","chalk-compact-v1","watercolor-lite-v1"}){
                const auto revision=(std::string_view(profile)=="round-handdrawn"||std::string_view(profile)=="marker-compact-v1")?4:3;
                auto entry=stroke(885);
                auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
                content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault(profile,revision).package.compactConfig;
                content.stroke.config.size=18;content.stroke.config.opacity=.55;content.stroke.seed=19377;
                content.stroke.knots.clear();
                for(unsigned k=0;k<100;++k)content.stroke.knots.push_back({15.+k*2.1,64.+std::sin(k*.16)*23,static_cast<std::uint16_t>(18000+k*300)});
                entry.command=CompactStrokeReferenceCommand{content};std::get<CompactStrokeReferenceCommand>(entry.command).content=content;entry.record.content=content;
                SkiaRenderer cached,oracle;oracle.setRenderCacheOptions(disabled);
                auto frame=plan(590,{entry});RenderPreparationBudget budget;budget.maxCoverageSteps=1;
                BackendSubmissionResult result;unsigned slices=0;
                do{result=cached.renderFrame(provider,frame,nullptr,&budget);require(++slices<128,"new evaluator preparation does not converge");}
                while(result.code==BackendSubmissionCode::kRetry);
                require(result.code==BackendSubmissionCode::kAccepted&&slices>1,"new evaluator bypassed bounded coverage");
                require(oracle.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                        "new evaluator resumed/cache pixels differ from Direct");
                const auto misses=cached.renderCacheWork().misses;
                const auto warm=plan(591,{entry});
                require(cached.renderFrame(provider,warm).code==BackendSubmissionCode::kAccepted&&
                        cached.renderCacheWork().misses==misses&&pixels(provider)==pixels(reference),"new evaluator warm cache invalid");
                SkiaRenderer navigation;RenderCacheOptions options;
                options.navigationMaxSteps=256;options.navigationMicroseconds=1000000;
                navigation.setRenderCacheOptions(options);
                NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& entries){entries={entry};return true;};
                for(unsigned n=0;n<128;++n){
                    require(navigate(navigation,provider,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,
                            "new evaluator navigation rejected");
                    if(!navigation.navigationWork().pending)break;
                    require(n<127,"new evaluator navigation does not converge");
                }
                const auto feedback=pixels(provider);
                require(navigation.navigationWork().coverageComplete&&navigation.navigationWork().sourceSteps>0&&
                        navigation.submissionCount()==0&&std::any_of(feedback.begin(),feedback.end(),[](auto channel){return channel<240;}),
                        "new evaluator navigation missing coverage or manufactured canonical work");
                if(content.stroke.config.algorithmVersion==4){
                    const auto work=navigation.navigationWork();
                    require(work.preparedGeometryBuilds==1&&work.preparedGeometryHits>0&&
                            work.preparedGeometryBytes>0&&work.contourPrimitivesDrawn>0,
                            "v4 navigation did not use shared budgeted contour geometry");
                }
            }
        }
        {
            // A partial erase changes only the masked stroke payload. The
            // navigation feedback lane must still be able to retain and
            // reproject that stroke instead of rejecting the whole source
            // set and falling back to an exact full-scene render.
            auto masked = stroke(886);
            semantic::SweptCircleMask erase;
            erase.segments.push_back({{{80.0, 64.0}, 12.0},
                                      {{120.0, 64.0}, 12.0},
                                      {93.333333, 64.0}, {106.666667, 64.0}});
            masked.record.eraseMasks = {{ObjectId::fromUint64(887), erase}};
            SkiaRenderer navigation;
            RenderCacheOptions options;
            options.navigationMaxSteps = 256;
            options.navigationMicroseconds = 1000000;
            navigation.setRenderCacheOptions(options);
            const auto frame = plan(592, {masked});
            NavigationSourceQuery query = [&](const foundation::WorldRect&,
                                               std::vector<ReferenceTraversalEntry>& entries) {
                entries = {masked};
                return true;
            };
            for (unsigned n = 0; n < 128; ++n) {
                require(navigate(navigation, provider, {1, 0, 0}, frame.frame, query).code ==
                            BackendSubmissionCode::kAccepted,
                        "masked stroke navigation rejected");
                if (!navigation.navigationWork().pending) break;
                require(n < 127, "masked stroke navigation does not converge");
            }
            require(navigation.navigationWork().coverageComplete &&
                        navigation.navigationWork().sourceSteps > 0 &&
                        navigation.submissionCount() == 0,
                    "masked stroke fell back to canonical rendering during navigation");
        }
#if defined(G5_TEST_WEBGL)
        // Multiple device-grid boundaries, partial edge extents, transparent
        // material and resource denial are exercised on the actual GL context.
        {
            const auto acquired=provider.acquire();auto* canvas=acquired.frame.surface->getCanvas();
            const auto info=SkImageInfo::MakeN32Premul(600,300);
            for(const auto family:{foundation::InkFamily::kRound,foundation::InkFamily::kMarker})
            for(unsigned transform=0;transform<3;++transform){
                auto gpu=canvas->makeSurface(info),oracle=canvas->makeSurface(info);
                foundation::InkBrushConfig config;config.version=2;config.algorithmVersion=3;config.signalVersion=2;
                config.family=family;config.size=80;config.opacity=.37;config.startTaper=35;config.endTaper=60;
                std::vector<foundation::InkKnot> knots;
                for(unsigned k=0;k<70;++k)knots.push_back({-40.+k*10,145.+std::sin(k*.27)*65,static_cast<std::uint16_t>(10000+k*700)});
                for(auto* surface:{gpu.get(),oracle.get()}){
                    auto* target=surface->getCanvas();target->clear(SK_ColorTRANSPARENT);
                    target->translate(transform==0?0.F:17.3F,-5.2F);target->scale(transform==1?.8F:1.2F,transform==2?.9F:1.2F);
                    target->clipRect(SkRect::MakeLTRB(4,3,550,270));
                }
                internal::CompactCoverageTargets targets;internal::CompactRasterWork work;
                auto denied=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{1,1});
                internal::CompactStrokeRasterJob job(*gpu->getCanvas(),config,knots,nullptr,true,transform==2?denied:nullptr);
                while(!job.step(*gpu->getCanvas(),config,knots,77,targets,true,&work)){}
                internal::drawCompactStrokeToSkCanvas(*oracle->getCanvas(),config,knots,77);
                std::vector<std::uint8_t> a(600*300*4),b(a.size());
                require(gpu->readPixels(info,a.data(),2400,0,0)&&oracle->readPixels(info,b.data(),2400,0,0),"seam readback");
                require(a==b,"hybrid device tile seam differs from Direct");
                if(transform==2)require(work.gpuTiles==0,"denied region budget still admitted hybrid work");
            }
            provider.release();
            checkGpuContours(provider);
        }
#endif
        RenderCacheOptions tiled;tiled.tileCandidate=true;tiled.tileWorldSize=64;
        renderer.setRenderCacheOptions(tiled);
        const auto tileStroke=stroke(8);
        compare(plan(500,{tileStroke}));
        const auto tileRasters=renderer.renderCacheWork().tileRasters;
        compare(plan(501,{tileStroke}));
        require(tileRasters>1&&renderer.renderCacheWork().tileRasters==tileRasters,"clean tiles rerasterized");
        require(renderer.renderCacheWork().tileHits>0,"tile source not used");
        compare(plan(502,{tileStroke},1,{1.2,0,0,1.2,-6.3,-2.8}));
        for(const unsigned material:{1U,2U})for(const auto family:{foundation::InkFamily::kRound,foundation::InkFamily::kMarker,foundation::InkFamily::kChalk,foundation::InkFamily::kCrayon,foundation::InkFamily::kWatercolor}){
            auto entry=tileStroke;auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            content.stroke.config.family=family;content.stroke.config.materialVersion=material;
            content.stroke.config.materialResourceId=material==1?foundation::kInkMaterialResourceId:foundation::kInkMaterialV2ResourceId;
            content.stroke.config.materialResourceSha256=material==1?foundation::kInkMaterialResourceSha256:foundation::kInkMaterialV2ResourceSha256;
            entry.command=CompactStrokeReferenceCommand{content};std::get<CompactStrokeReferenceCommand>(entry.command).content=content;entry.record.content=content;
            compare(plan(510,{entry}));compare(plan(511,{entry}));
        }
        compare(plan(512,{tileStroke,stroke(9,55)}));compare(plan(513,{stroke(9,55)}));
        renderer.clearRenderCache();compare(plan(514,{tileStroke}));
        foundation::DocumentBackground tileBackground;tileBackground.color={.2F,.4F,.7F,1.F};
        compare(plan(515,{tileStroke},1,{}, {0,0,256,128},tileBackground));
        compare(plan(516,{tileStroke},1,{}, {24,8,232,112},tileBackground));
        compare(plan(517,{tileStroke},1,{}, {0,0,256,128},tileBackground));
        compare(plan(518,{tileStroke},1,{}, {0,0,256,128},{},true));
        {RenderCacheOptions options;options.gpuCoverageCandidate=gpuCandidate;renderer.setRenderCacheOptions(options);}
        const auto a=stroke(1);
#if defined(G5_TEST_WEBGL)
        if(gpuCandidate){
            auto tuned=a;auto c=std::get<CompactStrokeReferenceCommand>(tuned.command).content.get();
            c.stroke.config.version=2;c.stroke.config.algorithmVersion=3;c.stroke.config.signalVersion=2;
            std::get<CompactStrokeReferenceCommand>(tuned.command).content=c;tuned.record.content=c;
            compare(plan(590,{tuned}));
            require(renderer.renderCacheWork().gpuCoverageTiles>0,"candidate did not execute GPU coverage");
            std::cout<<"candidate GPU coverage tiles="<<renderer.renderCacheWork().gpuCoverageTiles<<'\n';
        }
#endif
        // Cheap checkpoints should consume the available owner time instead
        // of imposing an extra display frame after only 2048 input knots.
        // An explicit single-step budget below still protects cancellation.
        {
            auto longContour=stroke(887);
            auto content=std::get<CompactStrokeReferenceCommand>(longContour.command).content.get();
            content.stroke.config.version=2;content.stroke.config.algorithmVersion=4;content.stroke.config.signalVersion=3;
            content.stroke.knots.clear();
            for(unsigned i=0;i<4096;++i)
                content.stroke.knots.push_back({20.+i*.05,45.+std::sin(i*.02)*12,32768});
            std::get<CompactStrokeReferenceCommand>(longContour.command).content=content;longContour.record.content=content;
            renderer.clearRenderCache();
            RenderPreparationBudget available;available.maxMicroseconds=1000000;
            const auto demand=plan(588,{longContour});
            const auto steps=renderer.renderCacheWork().preparationCoverageSteps;
            const auto progress=renderer.renderFrame(provider,demand,nullptr,&available);
            require(progress.code!=BackendSubmissionCode::kRejected,"progress fixture is invalid");
            require(progress.code==BackendSubmissionCode::kAccepted,
                    "cheap exact checkpoints yielded with owner time still available");
            require(renderer.renderCacheWork().preparationCoverageSteps>steps+64,
                    "progress guard did not exercise the former 64-step ceiling");
            require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"larger checkpoint allowance changed exact contour pixels");
        }
        {
            // A long smoothed contour fits the unchanged per-entry budget;
            // knot-count-only worst-case path admission used to deny it and
            // replay all knots for every world tile instead of sharing paths.
            auto longEntry=stroke(889);auto content=std::get<CompactStrokeReferenceCommand>(longEntry.command).content.get();
            content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
            content.stroke.knots.clear();
            for(unsigned i=0;i<16384;++i)content.stroke.knots.push_back({40.+i*.035,64.+std::sin(i*.035)*42,32768});
            std::get<CompactStrokeReferenceCommand>(longEntry.command).content=content;longEntry.record.content=content;longEntry.record.worldBounds={0,0,660,128};
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=8;options.navigationMicroseconds=1000000;
            nav.setRenderCacheOptions(options);const auto frame=plan(589,{longEntry});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={longEntry};return true;};
            require(navigate(nav,provider,{1,-16,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"long contour acquisition");
            require(nav.navigationWork().preparedGeometryBuilds==1&&nav.navigationWork().preparedGeometryBytes>0&&
                    nav.navigationWork().preparedGeometryBytes<=options.maxEntryBytes,
                    "long contour denied despite bounded materialized path storage");
        }
        // Denied prepared geometry must resume the pinned scalar evaluator,
        // including the full-stroke distance/taper phase after each checkpoint.
        {
            auto entry=stroke(886);auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            content.stroke.config=*ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig;
            content.stroke.config.smoothing=0;content.stroke.knots.clear();
            for(unsigned i=0;i<512;++i)content.stroke.knots.push_back({20.+i*.4,64.+std::sin(i*.15)*20,32768});
            std::get<CompactStrokeReferenceCommand>(entry.command).content=content;entry.record.content=content;entry.record.worldBounds={0,0,256,128};
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
            nav.setRenderCacheOptions(options);const auto frame=plan(586,{entry});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={entry};return true;};
            require(navigate(nav,provider,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"contour checkpoint setup");
            const auto before=nav.navigationWork();
            require(navigate(nav,provider,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"contour checkpoint progress");
            const auto after=nav.navigationWork();
            require(after.contourPrimitivesTested>before.contourPrimitivesTested&&
                    after.contourPrimitivesTested-before.contourPrimitivesTested<=32&&after.knotSteps==before.knotSteps,
                    "prepared contour bypassed bounded primitive checkpoints");
        }
        {
            auto denied=stroke(888);auto sBuilder=std::get<CompactStrokeReferenceCommand>(denied.command).content.get();auto& s=sBuilder.stroke;
            s.config.version=2;s.config.algorithmVersion=3;s.config.signalVersion=2;
            s.config.startTaper=80;s.config.endTaper=90;s.knots.clear();
            for(unsigned i=0;i<20000;++i)s.knots.push_back({-20.+i*.05,64.+std::sin(i*.001)*12,32768});
            std::get<CompactStrokeReferenceCommand>(denied.command).content=sBuilder;denied.record.content=std::get<CompactStrokeReferenceCommand>(denied.command).content;
            SkiaRenderer navigation;RenderCacheOptions options;options.maxEntryBytes=260*260*4*3;
            options.navigationMaxSteps=4096;options.navigationMicroseconds=1000000;
            navigation.setRenderCacheOptions(options);const auto frame=plan(587,{denied});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out={denied};return true;};
            for(unsigned i=0;;++i){
                require(navigate(navigation,provider,{1,0,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"denied geometry feedback");
                if(!navigation.navigationWork().pending)break;
                require(i<128,"denied geometry fallback stalled");
            }
            require(navigation.navigationWork().preparedGeometryDenied>0,"denial fixture did not deny geometry");
            require(direct.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"denied geometry lost full-stroke distance phase");
        }
        // One long source must yield within the stroke; no intermediate target
        // pixels or receipt may escape, including on camera supersession.
        {
            // Conservative Scene visibility can include geometry wholly outside
            // the acquired clip. It must not abandon cooperative preparation
            // and synchronously draw every other source.
            auto invisible=stroke(890,-200);invisible.record.worldBounds={0,-250,256,128};
            auto visible=stroke(891),other=stroke(892,70);
            renderer.clearRenderCache();RenderPreparationBudget one;one.maxGroups=1;
            one.maxMicroseconds=1000000;one.maxCoverageSteps=1;
            const auto demand=plan(589,{invisible,visible,other});
            const auto presents=provider.presentCount();
            require(renderer.renderFrame(provider,demand,nullptr,&one).code==BackendSubmissionCode::kRetry&&
                    provider.presentCount()==presents,"offscreen candidate forced synchronous exact fallback");
            unsigned tries=0;BackendSubmissionResult result;
            do{result=renderer.renderFrame(provider,demand,nullptr,&one);require(++tries<100,"offscreen preparation did not converge");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted&&direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"offscreen preparation changed exact pixels");
            const auto moved=plan(590,{invisible,visible,other},1,{1,0,0,1,0,240});
            do{result=renderer.renderFrame(provider,moved,nullptr,&one);require(++tries<200,"offscreen admission camera update");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted&&direct.renderFrame(reference,moved).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"offscreen admission survived camera change");
        }
        {
            auto longStroke=stroke(91);
            auto content=std::get<CompactStrokeReferenceCommand>(longStroke.command).content.get();
            content.stroke.config.version=2;content.stroke.config.algorithmVersion=3;content.stroke.config.signalVersion=2;
            content.stroke.config.startTaper=25;content.stroke.config.endTaper=35;
            content.stroke.knots.clear();
            for(unsigned i=0;i<240;++i)content.stroke.knots.push_back({20.+i*.85,40.+std::sin(i*.06)*15,static_cast<std::uint16_t>(12000+i*170)});
            std::get<CompactStrokeReferenceCommand>(longStroke.command).content=content;longStroke.record.content=content;
            renderer.clearRenderCache();
            const auto previous=pixels(provider);const auto presents=provider.presentCount();
            const auto stepsBefore=renderer.renderCacheWork().preparationCoverageSteps;
            const auto allocationsBefore=renderer.renderCacheWork().coverageTargetAllocations;
            RenderPreparationBudget bounded;bounded.maxGroups=1;bounded.maxMicroseconds=1000000;bounded.maxCoverageSteps=1;
            const auto demand=plan(595,{longStroke},1,{1.2,0,0,1.2,-6.3,-2.8});
            require(renderer.renderFrame(provider,demand,nullptr,&bounded).code==BackendSubmissionCode::kRetry,
                    "single long stroke monopolizes an exact preparation opportunity");
            require(provider.presentCount()==presents&&pixels(provider)==previous,"partial stroke escaped preparation");
            require(renderer.renderCacheWork().preparationCoverageSteps==stepsBefore+1,"single-step admission exceeded");
            require(renderer.renderCacheWork().coverageTargetAllocations<=allocationsBefore+4,"temporary coverage residency unbounded");
            auto replacement=plan(596,{longStroke},1,{.9,0,0,.9,8.7,4.3});
            unsigned retries=0;BackendSubmissionResult result;
            do{result=renderer.renderFrame(provider,replacement,nullptr,&bounded);++retries;require(retries<200,"resumed stroke never converges");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted&&retries>1,"replacement stroke was not cooperative");
            require(direct.renderFrame(reference,replacement).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                    "resumed tapered coverage differs from full-history Direct");
            // Same source identity, changed canonical payload: discard partial
            // coverage even when the camera and target generation did not move.
            renderer.clearRenderCache();
            require(renderer.renderFrame(provider,demand,nullptr,&bounded).code==BackendSubmissionCode::kRetry,"content replacement setup");
            auto edited=longStroke;
            auto editedContent=std::get<CompactStrokeReferenceCommand>(edited.command).content.get();
            editedContent.stroke.knots[100].y+=35;std::get<CompactStrokeReferenceCommand>(edited.command).content=editedContent;edited.record.content=editedContent;
            const auto editedDemand=plan(596,{edited},1,{1.2,0,0,1.2,-6.3,-2.8});
            retries=0;
            do{result=renderer.renderFrame(provider,editedDemand,nullptr,&bounded);require(++retries<200,"changed source never converges");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted&&direct.renderFrame(reference,editedDemand).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"partial coverage survived content replacement");
            const auto allocations=renderer.renderCacheWork().coverageTargetAllocations;
            compare(plan(597,{longStroke},1,{1.1,0,0,1.1,-3.1,2.7}));
            require(renderer.renderCacheWork().coverageTargetAllocations==allocations,
                    "camera rebuild allocates another compatible coverage target");
            require(renderer.renderCacheWork().coverageTargetReuses>0,"coverage target never reused");
#if defined(G5_TEST_WEBGL)
            if(gpuCandidate){
                const auto work=renderer.renderCacheWork();
                require(work.gpuInteriorPixels>0&&work.cpuEdgePixels>0,"hybrid did not separate exact edges from saturated interior");
                std::cout<<"hybrid interior="<<work.gpuInteriorPixels<<" exact-edge="<<work.cpuEdgePixels<<'\n';
            }
#endif
        }
        // Exact preparation is cooperative and offscreen: no partial pixels,
        // present or canonical submission is published between bounded slices.
        compare(plan(600,{a}));
        const auto beforePrepare=pixels(provider);
        const auto preparePresents=provider.presentCount();
        const auto prepareSubmissions=renderer.submissionCount();
        renderer.clearRenderCache();
        RenderPreparationBudget slice; slice.maxGroups=1; slice.maxMicroseconds=1000000;
        const std::vector sources{a,stroke(11,45),stroke(12,60),stroke(13,75)};
        const auto preparePlan=plan(601,sources,1,{1.2,0,0,1.2,-6.3,-2.8});
        for(unsigned i=0;i<3;++i){
            const auto builds=renderer.renderCacheWork().rasterizedGroups;
            require(renderer.renderFrame(provider,preparePlan,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                    "exact rebuild was not split into bounded opportunities");
            require(renderer.renderCacheWork().rasterizedGroups==builds+1,"preparation exceeded group budget");
            require(provider.presentCount()==preparePresents&&renderer.submissionCount()==prepareSubmissions,
                    "partial preparation published canonical work");
            require(pixels(provider)==beforePrepare,"preparation changed presented target");
        }
        require(renderer.renderFrame(provider,preparePlan,nullptr,&slice).code==BackendSubmissionCode::kAccepted,
                "exact preparation did not converge");
        require(direct.renderFrame(reference,preparePlan).code==BackendSubmissionCode::kAccepted,
                "prepared oracle frame");
        require(pixels(provider)==pixels(reference),"prepared frame differs from Direct");
        require(renderer.renderCacheWork().preparationSlices>=4,"preparation work not observed");
        // A newer camera supersedes pending exact pixels. Prepared rasters at
        // the previous transform must not qualify the replacement frame.
        renderer.clearRenderCache();
        require(renderer.renderFrame(provider,preparePlan,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                "supersession setup did not yield");
        const auto replacement=plan(602,sources,1,{.9,0,0,.9,8.7,4.3});
        for(unsigned i=0;i<4;++i){
            const auto result=renderer.renderFrame(provider,replacement,nullptr,&slice);
            require(result.code==(i==3?BackendSubmissionCode::kAccepted:BackendSubmissionCode::kRetry),
                    "camera change reused obsolete preparation");
        }
        require(direct.renderFrame(reference,replacement).code==BackendSubmissionCode::kAccepted&&
                pixels(provider)==pixels(reference),"replacement camera differs from Direct");
        // Capacity-denied sources stream in order without requiring residency for all objects.
        RenderCacheOptions tooSmall;tooSmall.maxEntries=1;renderer.setRenderCacheOptions(tooSmall);
        {
            BackendSubmissionResult result;unsigned attempts=0;
            do{result=renderer.renderFrame(provider,preparePlan,nullptr,&slice);
                require(++attempts<32,"insufficient cache capacity did not converge");
            }while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted,"capacity stream rejected");
        }
        require(direct.renderFrame(reference,preparePlan).code==BackendSubmissionCode::kAccepted&&
                pixels(provider)==pixels(reference),"capacity fallback differs from Direct");
        {RenderCacheOptions options;options.gpuCoverageCandidate=gpuCandidate;renderer.setRenderCacheOptions(options);}
        auto malformed=sources;std::get<CompactStrokeReferenceCommand>(malformed[1].command).content.update([](auto& c){c.stroke.config.size=-1;});
        const auto invalidBefore=pixels(provider);const auto invalidPresents=provider.presentCount();
        require(renderer.renderFrame(provider,plan(603,malformed),nullptr,&slice).code==BackendSubmissionCode::kRejected,
                "invalid geometry admitted by preparation");
        require(pixels(provider)==invalidBefore&&provider.presentCount()==invalidPresents,
                "invalid preparation changed presented target");
        for(unsigned material:{1U,2U})for(auto family:{foundation::InkFamily::kRound,foundation::InkFamily::kMarker,foundation::InkFamily::kChalk,foundation::InkFamily::kCrayon,foundation::InkFamily::kWatercolor}){
            renderer.clearRenderCache();auto varied=sources;
            for(auto& entry:varied){auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
                content.stroke.config.family=family;content.stroke.config.materialVersion=material;
                content.stroke.config.materialResourceId=material==1?foundation::kInkMaterialResourceId:foundation::kInkMaterialV2ResourceId;
                content.stroke.config.materialResourceSha256=material==1?foundation::kInkMaterialResourceSha256:foundation::kInkMaterialV2ResourceSha256;
                entry.command=CompactStrokeReferenceCommand{content};std::get<CompactStrokeReferenceCommand>(entry.command).content=content;entry.record.content=content;
            }
            const auto frame=plan(604,varied,1,{1.2,0,0,1.2,-6.3,-2.8});
            for(unsigned i=0;i<4;++i)
                require(renderer.renderFrame(provider,frame,nullptr,&slice).code==
                    (i==3?BackendSubmissionCode::kAccepted:BackendSubmissionCode::kRetry),"material preparation did not converge");
            require(direct.renderFrame(reference,frame).code==BackendSubmissionCode::kAccepted&&
                    pixels(provider)==pixels(reference),"prepared material differs from Direct");
        }
        renderer.clearRenderCache();
        TestSurface lifecycleProvider;
        require(lifecycleProvider.resize(256,128).code==BackendSubmissionCode::kAccepted,"lifecycle target");
        require(renderer.renderFrame(lifecycleProvider,preparePlan,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                "loss preparation setup");
        require(lifecycleProvider.lose().code==BackendSubmissionCode::kAccepted,"pending preparation loss");
        const auto lostPresents=lifecycleProvider.presentCount();
        require(renderer.renderFrame(lifecycleProvider,preparePlan,nullptr,&slice).code!=BackendSubmissionCode::kAccepted&&
                lifecycleProvider.presentCount()==lostPresents,"lost preparation presented");
        require(lifecycleProvider.resize(256,128).code==BackendSubmissionCode::kAccepted,"pending preparation restore");
        require(renderer.renderFrame(lifecycleProvider,preparePlan,nullptr,&slice).code==BackendSubmissionCode::kRejected,
                "old preparation generation accepted");
        renderer.clearRenderCache();
        // World sources cover newly exposed content after zooming out. The
        // old view deliberately does not contain this stroke's full extent.
        {
            SkiaRenderer worldRenderer;
            auto wide=stroke(901);auto wideStrokeBuilder=std::get<CompactStrokeReferenceCommand>(wide.command).content.get();auto& wideStroke=wideStrokeBuilder.stroke;
            wideStroke.knots={{-240,50,32768},{500,50,32768}};std::get<CompactStrokeReferenceCommand>(wide.command).content=wideStrokeBuilder;wide.record.content=std::get<CompactStrokeReferenceCommand>(wide.command).content;
            wide.record.worldBounds={-260,30,520,70};
            auto exactFrame=plan(700,{wide});
            require(worldRenderer.renderFrame(provider,exactFrame).code==BackendSubmissionCode::kAccepted,"world exact setup");
            const auto presents=provider.presentCount(),submissions=worldRenderer.submissionCount();
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& entries){entries={wide};return true;};
            for(unsigned n=0;n<128;++n){
                require(navigate(worldRenderer,provider,{.5F,64,32},exactFrame.frame,query).code==BackendSubmissionCode::kAccepted,
                        "world navigation rejected");
                if(!worldRenderer.navigationWork().pending)break;
                require(n<127,"world navigation never completes");
            }
            const auto image=pixels(provider);
            // world x=-80 -> view x=24; outside the old [0,256] screenshot.
            require(image[(57*256+24)*4]<180,"zoom out lost content outside old viewport");
            require(worldRenderer.submissionCount()==submissions&&provider.presentCount()>presents,
                    "world navigation manufactured canonical submission");
            require(worldRenderer.navigationWork().tilesBuilt>0,"world tiles not built");
            const auto cleanPresents=provider.presentCount();
            require(navigate(worldRenderer,provider,{.5F,64,32},exactFrame.frame,query).code==BackendSubmissionCode::kAccepted&&
                    provider.presentCount()==cleanPresents,"clean navigation presented twice");
        }
        {
            // A supported long stroke must keep sharing the navigation tile
            // lane when a normal shape is present in the same viewport. The
            // shape is authored in local coordinates and carries the same
            // placement transform that canonical rendering applies.
            SkiaRenderer mixedRenderer;
            auto longEntry = stroke(902);
            auto longStrokeBuilder=std::get<CompactStrokeReferenceCommand>(longEntry.command).content.get();auto& longStroke=longStrokeBuilder.stroke;
            longStroke.knots = {{-120, 58, 32768}, {420, 58, 32768}};
            std::get<CompactStrokeReferenceCommand>(longEntry.command).content=longStrokeBuilder;longEntry.record.content = std::get<CompactStrokeReferenceCommand>(longEntry.command).content;
            longEntry.record.worldBounds = {-140, 38, 440, 78};
            semantic::ObjectRecord shapeObject;
            shapeObject.id = ObjectId::fromUint64(903);
            shapeObject.kind = semantic::ObjectKind::kShape;
            shapeObject.kind_version = 1;
            shapeObject.content = semantic::ShapeContent{1, 90, 54};
            shapeObject.transform.tx = 64;
            shapeObject.transform.ty = 32;
            const auto shapeProjection = projectRuntimeScene({&shapeObject, 1}, semantic::SemanticGeneration{1});
            ReferenceTraversalEntry shapeEntry{
                shapeProjection.records.front(), true,
                ShapeReferenceCommand{std::get<semantic::ShapeContent>(shapeObject.content)}};
            const auto mixedFrame = plan(701, {longEntry, shapeEntry});
            NavigationSourceQuery mixedQuery = [&](const foundation::WorldRect&,
                                                   std::vector<ReferenceTraversalEntry>& entries) {
                entries = {longEntry, shapeEntry};
                return true;
            };
            for (unsigned n = 0; n < 128; ++n) {
                require(navigate(mixedRenderer, provider, {1.2F, -12.0F, -8.0F},
                                 mixedFrame.frame, mixedQuery).code == BackendSubmissionCode::kAccepted,
                        "mixed stroke and shape navigation rejected");
                if (!mixedRenderer.navigationWork().pending) break;
                require(n < 127, "mixed stroke and shape navigation never converged");
            }
            require(mixedRenderer.navigationWork().coverageComplete &&
                        mixedRenderer.navigationWork().tilesBuilt > 0 &&
                        mixedRenderer.navigationWork().sourceSteps > 0,
                    "mixed stroke and shape bypassed navigation tiles");
        }
        {
            // Retina pinch crosses a scale bucket immediately. The feedback
            // plane must reduce resolution to fit its budget, not abandon
            // navigation for an unbounded synchronous exact render.
            RasterSkiaSurfaceProvider retina;
            require(retina.resize(1600,1000).code==BackendSubmissionCode::kAccepted,"retina target");
            SkiaRenderer nav;
            const FrameState current{ViewId{1},{},{0,0,800,500},{800,500,1600,1000,2,1},
                semantic::SemanticGeneration{705},SceneRevision{705},SurfaceGeneration{1},MetricsGeneration{1},FrameId{705}};
            NavigationSourceQuery empty=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e.clear();return true;};
            const auto submissions=nav.submissionCount();
            for(unsigned n=0;n<128;++n){
                require(navigate(nav,retina,{1.02F,-8,-5},current,empty).code==BackendSubmissionCode::kAccepted,
                        "retina pinch fell back to synchronous exact drawing");
                if(!nav.navigationWork().pending)break;
                require(n<127,"budget-adapted navigation never converged");
            }
            require(nav.navigationWork().coverageComplete&&retina.presentCount()>0&&nav.submissionCount()==submissions,
                    "budget-adapted feedback missing or qualified canonical");
            require(nav.navigationWork().retainedBytes<=RenderCacheOptions{}.maxBytes,"retina navigation exceeded budget");
        }
        {
            // A cold viewport needs a complete coarse cover before fine
            // refinement, even when an individual owner quantum is small.
            // This is a work-count oracle, independent of machine timing.
            RasterSkiaSurfaceProvider target;
            require(target.resize(1600,1000).code==BackendSubmissionCode::kAccepted,"coarse target");
            SkiaRenderer nav;RenderCacheOptions options;
            options.navigationMaxSteps=8;options.navigationMaxQueries=4;options.navigationMicroseconds=1000000;
            nav.setRenderCacheOptions(options);
            FrameState frame{ViewId{1},{},{0,0,800,500},{800,500,1600,1000,2,1},
                semantic::SemanticGeneration{706},SceneRevision{706},SurfaceGeneration{1},MetricsGeneration{1},FrameId{706}};
            NavigationSourceQuery empty=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& entries){entries.clear();return true;};
            require(navigate(nav,target,{1,-16,-8},frame,empty).code==BackendSubmissionCode::kAccepted,"coarse opportunity");
            require(nav.navigationWork().coverageComplete&&nav.navigationWork().presented&&target.presentCount()==1,
                    "cold viewport waited for fine cells before coarse feedback");
            require(nav.navigationWork().pending&&nav.submissionCount()==0,
                    "coarse feedback skipped refinement or manufactured canonical work");
            require(navigate(nav,target,{1,-160,-80},frame,empty).code==BackendSubmissionCode::kAccepted&&
                    nav.navigationWork().presented&&target.presentCount()==2,
                    "nearby pan lost the complete coarse cover");
        }
        {
            FailingPresent failed;require(failed.resize(256,128).code==BackendSubmissionCode::kAccepted,"feedback failure target");
            failed.fail=false;SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=1;
            nav.setRenderCacheOptions(options);const auto exact=plan(708,{stroke(907)});
            require(nav.renderFrame(failed,exact).code==BackendSubmissionCode::kAccepted,"feedback failure exact");
            failed.fail=true;
            NavigationSourceQuery query=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e={stroke(907)};return true;};
            require(navigate(nav,failed,{1.2F,-25.6F,-12.8F},exact.frame,query).code!=BackendSubmissionCode::kAccepted,
                    "failed retained feedback present reported accepted");
        }
        {
            TestSurface feedback;require(feedback.resize(256,128).code==BackendSubmissionCode::kAccepted,"cold feedback target");
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;nav.setRenderCacheOptions(options);
            auto entry=stroke(908);auto exact=plan(709,{entry});
            require(nav.renderFrame(feedback,exact).code==BackendSubmissionCode::kAccepted,"cold feedback exact");
            const auto before=pixels(feedback);
            const auto presents=feedback.presentCount(),submissions=nav.submissionCount();
            bool sawQuery=false;
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){
                require(feedback.presentCount()>presents,"cold source query ran before latest-camera feedback");
                sawQuery=true;e={entry};return true;};
            require(navigate(nav,feedback,{1.2F,-25.6F,-12.8F},exact.frame,query).code==BackendSubmissionCode::kAccepted,
                    "cold pinch feedback rejected");
            require(!sawQuery && nav.navigationWork().coverageComplete && nav.navigationWork().presented &&
                    feedback.presentCount()==presents+1,
                    "cold pinch froze while world tiles were preparing");
            require(pixels(feedback)!=before&&nav.submissionCount()==submissions,"cold feedback did not move pixels or qualified canonical");
            // A viewport screenshot may supply feedback only inside its known
            // coverage. Zoom-out must keep the complete display until world
            // coverage exists, never bring back the rectangular crop.
            const auto prior=feedback.presentCount();
            require(navigate(nav,feedback,{.5F,64,32},exact.frame,query).code==BackendSubmissionCode::kAccepted,
                    "cold zoom-out rejected");
            require(sawQuery && nav.navigationWork().pending &&
                    !nav.navigationWork().coverageComplete&&feedback.presentCount()==prior,
                    "partial screenshot was stretched over newly exposed content");
        }
        {
            TestSurface longSurface;require(longSurface.resize(256,128).code==BackendSubmissionCode::kAccepted,"long target");
            SkiaRenderer nav;RenderCacheOptions bounded;bounded.navigationMaxSteps=8;nav.setRenderCacheOptions(bounded);
            auto longEntry=stroke(910);auto content=std::get<CompactStrokeReferenceCommand>(longEntry.command).content.get();
            content.stroke.knots.clear();
            for(unsigned k=0;k<4096;++k)content.stroke.knots.push_back({-100.+k*.1,64,32768});
            std::get<CompactStrokeReferenceCommand>(longEntry.command).content=content;longEntry.record.content=content;longEntry.record.worldBounds={-130,35,340,93};
            auto current=plan(710,{longEntry});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e={longEntry};return true;};
            require(navigate(nav,longSurface,{1,0,0},current.frame,query).code==BackendSubmissionCode::kAccepted,"long navigation");
            require(nav.navigationWork().pending&&nav.navigationWork().knotSteps<=256,
                    "long stroke did not yield inside coverage");
            require(nav.navigationWork().prefixScanKnots <= 4096,
                    "long stroke prefix work was not bounded");
            const auto beforeKnot=nav.navigationWork().knotSteps;
            // Slight camera motion does not obsolete a world-addressed job.
            require(navigate(nav,longSurface,{1,-.1F,0},current.frame,query).code==BackendSubmissionCode::kAccepted,
                    "world job camera update");
            require(nav.navigationWork().knotSteps>beforeKnot,"camera update starved world job");
            const auto cancelled=nav.navigationWork().cancelledJobs;
            const auto discarded=nav.navigationWork().discardedKnotSteps;
            require(navigate(nav,longSurface,{1,-10000,0},current.frame,query).code==BackendSubmissionCode::kAccepted,"obsolete world demand");
            require(nav.navigationWork().cancelledJobs>cancelled&&nav.navigationWork().discardedKnotSteps>discarded,
                    "obsolete world job was retained or discarded work unaccounted");
            // Old work must not publish after target loss or resource change.
            require(longSurface.lose().code==BackendSubmissionCode::kAccepted,"nav lost");
            require(navigate(nav,longSurface,{.5F,0,0},current.frame,query).code!=BackendSubmissionCode::kAccepted,
                    "lost navigation accepted");
            require(longSurface.resize(256,128).code==BackendSubmissionCode::kAccepted,"nav restore");
            require(navigate(nav,longSurface,{1,0,0},current.frame,query).code==BackendSubmissionCode::kRejected,
                    "old nav generation accepted");
        }
        {
            SkiaRenderer nav;auto solid=stroke(930);semantic::BrushStrokeContent vector;
            vector.stroke.snapshot.paint={0,0,0,1,.5,1,1};
            vector.stroke.vector_output.outline={{-200,30},{600,30},{600,90},{-200,90}};
            solid.command=BrushStrokeReferenceCommand{vector};solid.record.content=vector;
            solid.record.kindVersion=2;solid.record.worldBounds={-200,30,600,90};
            auto current=plan(720,{solid});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e={solid};return true;};
            for(unsigned n=0;n<128;++n){
                require(navigate(nav,provider,{1,0,0},current.frame,query).code==BackendSubmissionCode::kAccepted,"vector navigation");
                if(!nav.navigationWork().pending)break;require(n<127,"vector nav loop");
            }
            const auto image=pixels(provider);
            for(unsigned x:{1U,63U,127U,128U,129U,254U})
                require(image[(60*256+x)*4]>=126&&image[(60*256+x)*4]<=129,"gutter or fallback double-blended vector ink");
            const auto built=nav.navigationWork().tilesBuilt;
            // Pan exposes at most one new column; interior world rasters stay reusable.
            require(navigate(nav,provider,{1,-1,0},current.frame,query).code==BackendSubmissionCode::kAccepted,"world reuse pan");
            require(nav.navigationWork().tilesBuilt<=built+2,"camera pan rebuilt all world rasters");
            nav.setImageResolver(nullptr);
            require(navigate(nav,provider,{1,-1,0},current.frame,query).code==BackendSubmissionCode::kAccepted&&
                    nav.navigationWork().tilesBuilt<=(built+8),"resource reset unusable");
        }
        {
            SkiaRenderer nav;auto entry=stroke(950);auto frame=plan(730,{entry});
            NavigationSourceQuery query=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e={entry};return true;};
            for(unsigned n=0;n<128;++n){
                require(navigate(nav,provider,{1,-10,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"parent setup");
                if(!nav.navigationWork().pending)break;require(n<127,"parent setup loop");
            }
            RenderCacheOptions singleStep;singleStep.navigationMaxSteps=1;nav.setRenderCacheOptions(singleStep);
            // Rebuild the base plane with deterministic one-quantum admission.
            for(unsigned n=0;n<256;++n){
                require(navigate(nav,provider,{1,-10,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,"fallback base");
                if(!nav.navigationWork().pending)break;require(n<255,"fallback base loop");
            }
            const auto fallbackBefore=nav.navigationWork().fallbackUses;
            require(navigate(nav,provider,{1.5F,-12,0},frame.frame,query).code==BackendSubmissionCode::kAccepted,
                    "parent scale switch");
            require(nav.navigationWork().fallbackUses>fallbackBefore,"ready parent coverage not selected");
            // Changed sources in the same world cells invalidate retained pixels.
            auto configBuilder=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();auto& config=configBuilder.stroke.config;
            config.color={1,0,0,1};std::get<CompactStrokeReferenceCommand>(entry.command).content=configBuilder;entry.record.content=std::get<CompactStrokeReferenceCommand>(entry.command).content;
            auto next=plan(731,{entry});
            for(unsigned n=0;n<128;++n){
                require(navigate(nav,provider,{1,0,0},next.frame,query).code==BackendSubmissionCode::kAccepted,"new content nav");
                if(!nav.navigationWork().pending)break;require(n<127,"new content loop");
            }
            const auto red=pixels(provider);require(red[(50*256+80)*4]>red[(50*256+80)*4+2],"stale world content survived scene change");
            RenderCacheOptions tiny;tiny.maxEntries=1;nav.setRenderCacheOptions(tiny);
            const auto presents=provider.presentCount();
            require(navigate(nav,provider,{1,0,0},next.frame,query).code!=BackendSubmissionCode::kAccepted&&
                    provider.presentCount()==presents,"nonconvergent residency published navigation");
        }
        {
            SkiaRenderer nav;
            auto entry=stroke(960);auto invalid=plan(740,{entry});
            NavigationSourceQuery malformed=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){
                e={entry,entry};return true;
            };
            const auto presents=provider.presentCount();
            require(navigate(nav,provider,{1,0,0},invalid.frame,malformed).code!=BackendSubmissionCode::kAccepted&&
                    provider.presentCount()==presents,"duplicate world source double-painted");
        }
        {
            // With no complete feedback, a generous time/query grant can
            // prepare multiple cheap cells; one-cell admission freezes cold views.
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMicroseconds=1000000;
            options.navigationMaxQueries=8;nav.setRenderCacheOptions(options);
            const auto frame=plan(749,{stroke(969)});
            NavigationSourceQuery empty=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e.clear();return true;};
            // Cross both world-grid axes so the first view really needs four cells.
            require(navigate(nav,provider,{1,128,64},frame.frame,empty).code==BackendSubmissionCode::kAccepted,"cold grant");
            require(nav.navigationWork().coverageComplete&&nav.navigationWork().initializations>1,"cold setup ignored available time/query grant");
        }
        {
            // Work policy includes new Scene queries and cold target setup.
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMicroseconds=1000000;
            options.navigationMaxQueries=1;options.navigationPrewarmTiles=2;nav.setRenderCacheOptions(options);
            auto frame=plan(750,{stroke(970)});unsigned calls=0;
            NavigationSourceQuery empty=[&](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){++calls;e.clear();return true;};
            for(unsigned i=0;i<128;++i){
                const auto old=calls;
                const auto initializations=nav.navigationWork().initializations;
                require(navigate(nav,provider,{1,0,0},frame.frame,empty).code==BackendSubmissionCode::kAccepted,"query-bound navigation");
                require(calls<=old+1&&nav.navigationWork().initializations<=initializations+1,"one opportunity exceeded query/initialization admission");
                if(!nav.navigationWork().pending)break;require(i<127,"query-bounded navigation never converges");
            }
            const auto levelChanges=nav.navigationWork().levelChanges;
            for(float scale:{1.01F,.99F,1.02F,.98F})
                require(navigate(nav,provider,{scale,0,0},frame.frame,empty).code==BackendSubmissionCode::kAccepted,"scale boundary navigation");
            require(nav.navigationWork().levelChanges==levelChanges,"scale boundary jitter rebuilds adjacent levels");
            // Finish current visible work, then explicitly grant idle work.
            for(unsigned i=0;i<128;++i){
                require(navigate(nav,provider,{1,0,0},frame.frame,empty).code==BackendSubmissionCode::kAccepted,"settled navigation");
                if(!nav.navigationWork().pending)break;require(i<127,"visible work never completes");
            }
            const auto presents=provider.presentCount(),submissions=nav.submissionCount();
            for(unsigned i=0;i<16;++i)require(navigate(nav,provider,{1,0,0},frame.frame,empty,true).code==BackendSubmissionCode::kAccepted,"idle prewarm");
            require(nav.navigationWork().prewarmTiles>0&&nav.navigationWork().prewarmTiles<=2,"idle prewarm is absent or unbounded");
            require(nav.navigationWork().retainedBytes<=options.maxBytes&&nav.submissionCount()==submissions,"prewarm exceeded residency or created canonical work");
            require(provider.presentCount()<=presents+2,"idle prewarm repeatedly presented unchanged pixels");
            const auto oldCalls=calls;
            for(unsigned i=0;i<4;++i)require(navigate(nav,provider,{1,0,0},frame.frame,empty,true).code==BackendSubmissionCode::kAccepted,"clean idle");
            require(calls==oldCalls,"bounded prewarm continued admitting cold work");
        }
#if defined(G5_TEST_WEBGL)
        {
            // GPU is allowed to lag: zero-timeout completion polls may refuse
            // further refinement; latest-camera composition must still present.
            TestSurface surface;require(surface.resize(256,128).code==BackendSubmissionCode::kAccepted,"capacity target");
            SkiaRenderer nav;RenderCacheOptions options;options.navigationMaxSteps=1;options.navigationMicroseconds=1000000;
            nav.setRenderCacheOptions(options);const auto frame=plan(760,{stroke(980)});
            require(nav.renderFrame(surface,frame).code==BackendSubmissionCode::kAccepted,"capacity exact");
            NavigationSourceQuery empty=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& e){e.clear();return true;};
            EM_ASM({const p=WebGL2RenderingContext.prototype;window.g5OriginalPoll=p.clientWaitSync;
                p.clientWaitSync=function(...args){window.g5MaximumWait=Math.max(window.g5MaximumWait||0,args[2]);const result=window.g5OriginalPoll.apply(this,args);return result===this.WAIT_FAILED?result:this.TIMEOUT_EXPIRED;};});
            const auto presents=surface.presentCount();
            for(unsigned i=0;i<12;++i)require(navigate(nav,surface,{1.1F+float(i)*.002F,-14,-7},frame.frame,empty).code==BackendSubmissionCode::kAccepted,"capacity feedback");
            EM_ASM({WebGL2RenderingContext.prototype.clientWaitSync=window.g5OriginalPoll;});
            require(nav.navigationWork().gpuThrottles>0&&surface.presentCount()>presents+5,"GPU backlog blocks camera feedback or refinement is unbounded");
            require(EM_ASM_INT({return window.g5MaximumWait||0;})==0,"navigation waits on GPU completion");
            require(nav.submissionCount()==1,"capacity feedback created canonical submission");
        }
#endif
        // Navigation feedback is a separate submit and cannot manufacture a
        // canonical frame identity. Exact rendering after it must match Direct.
        compare(plan(90,{a}));
        const auto exactRaster=renderer.rasterizationCount();
        const auto oldPresent=provider.presentCount();
        const auto beforeNavigation=pixels(provider);
        require(navigate(renderer,provider,{1.1F,4.F,-3.F},
            plan(90,{a}).frame).code==BackendSubmissionCode::kAccepted,
            "navigation reprojection unavailable");
        require(provider.presentCount()==oldPresent+1 && renderer.rasterizationCount()==exactRaster,
            "navigation rebuilt canonical stroke geometry");
        require(pixels(provider)!=beforeNavigation,"navigation present did not move visible pixels");
        auto stale=plan(91,{a});
        require(navigate(renderer,provider,{1.1F,4.F,-3.F},stale.frame).code!=BackendSubmissionCode::kAccepted,
            "navigation reused another scene revision");
        compare(plan(92,{a},1,{1.1,0,0,1.1,4,-3}));
        renderer.clearRenderCache();

        {
            // Retaining a selected frame must cache content before chrome.
            // Reprojection then draws current-camera handles once, at their
            // logical size, rather than scaling stale handles from the image.
            const auto base=plan(93,{});
            EditingOverlay oldChrome(base.frame);
            EditingOverlayInput selected;
            selected.selectedObject=ObjectId::fromUint64(7601);
            selected.selected=true;selected.worldBounds={80,45,140,85};
            require(oldChrome.update(selected),"selected feedback chrome setup");
            SkiaRenderer selectedRenderer;
            require(selectedRenderer.renderFrame(provider,base,&oldChrome).code==BackendSubmissionCode::kAccepted,"selected feedback exact");
            auto zoomed=plan(93,{},1,{1.5,0,0,1.5,0,0});
            const FrameState overlayFrame{ViewId{1},CameraState{{256.F/3,128.F/3},1.5F,0,CameraGeneration{2}},
                {0,0,256,128},{256,128,256,128,1,1},semantic::SemanticGeneration{93},
                SceneRevision{93},SurfaceGeneration{1},MetricsGeneration{1},FrameId{93}};
            EditingOverlay currentChrome(overlayFrame);
            require(currentChrome.update(selected),"selected feedback zoomed chrome setup");
            require(navigate(selectedRenderer,provider,{1.5F,0,0},base.frame,&currentChrome).code==BackendSubmissionCode::kAccepted,
                    "selected feedback discarded content snapshot");
            require(direct.renderFrame(reference,zoomed,&currentChrome).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                    "selected feedback scales stale chrome or draws handles twice");
            NavigationSourceQuery empty=[](const foundation::WorldRect&,std::vector<ReferenceTraversalEntry>& out){out.clear();return true;};
            unsigned steps=0;
            do{
                require(navigate(selectedRenderer,provider,{1.5F,0,0},base.frame,empty,false,&currentChrome).code==BackendSubmissionCode::kAccepted,"selected tile feedback");
                require(++steps<128,"selected tile feedback stalled");
            }while(selectedRenderer.navigationWork().pending);
            require(pixels(provider)==pixels(reference),"selected tile feedback omitted current selection chrome");
            require(selectedRenderer.submissionCount()==1,"selected navigation created canonical submission");
        }

        compare(plan(1,{a}));
        const auto first=renderer.rasterizationCount();
        const auto original=pixels(provider);
        compare(plan(2,{a}));
        require(renderer.rasterizationCount()==first,"unchanged canonical stroke rasterized again");
        require(pixels(provider)==original,"cache changed pixels");
        // Camera changes must reuse local coverage commands, while the
        // final device-space raster remains exact to the permanent Direct path.
        const auto recorded=renderer.renderCacheWork().coverageBuilds;
        for(unsigned i=0;i<8;++i)
            compare(plan(100+i,{a},1,{1.+(i+1)*.025,0,0,1.+(i+1)*.025,3.2*(i+1),-1.7*(i+1)}));
        require(recorded>0 && renderer.renderCacheWork().coverageBuilds==recorded,
                "camera change rebuilt compact coverage commands");
        require(renderer.renderCacheWork().coverageHits>=8,
                "camera-independent source was not reused");
        compare(plan(2,{a}));
        // Device raster work above is expected; append reuses this exact frame.
        const auto afterCamera=renderer.rasterizationCount();
        const auto scratchCount=renderer.renderCacheWork().scratchAllocations;
        const auto b=stroke(2,50);
        compare(plan(3,{a,b}));
        require(renderer.rasterizationCount()==afterCamera+1,"append rerasterized unchanged content");
        require(renderer.renderCacheWork().scratchAllocations==scratchCount,
                "each cache miss allocated another viewport scratch");
        compare(plan(4,{b,a}));
        require(renderer.rasterizationCount()==afterCamera+1,"external order invalidates raster unnecessarily");
        compare(plan(5,{b}));
        auto moved=b;moved.record.transform.tx=5;compare(plan(6,{moved}));
        auto masked=moved;semantic::FilledPathMask mask;
        mask.path.commands={semantic::MoveTo{{100,0}},semantic::LineTo{{140,0}},semantic::LineTo{{140,128}},semantic::LineTo{{100,128}},semantic::ClosePath{}};
        masked.record.eraseMasks={{ObjectId::fromUint64(99),mask}};compare(plan(7,{masked}));
        compare(plan(8,{masked},1,{}, {50,10,200,100}));
        compare(plan(81,{a,b},1,{}, {0,0,256,128}));
        compare(plan(9,{a,b},1,{1.25,0,0,1.25,-12.3,-6.7}));
        foundation::DocumentBackground background;background.color={.3F,.2F,.8F,1};
        compare(plan(10,{a,b},1,{}, {0,0,256,128},background));
        compare(plan(11,{a,b},1,{}, {0,0,256,128},{},true));
        renderer.clearRenderCache();compare(plan(12,{a,b}));
        RenderCacheOptions tiny;tiny.maxBytes=1;tiny.maxEntryBytes=1;renderer.setRenderCacheOptions(tiny);
        compare(plan(13,{a,b}));require(renderer.renderCacheWork().retainedBytes==0,"budget exceeded");
        {RenderCacheOptions options;options.gpuCoverageCandidate=gpuCandidate;renderer.setRenderCacheOptions(options);}
        for(unsigned material:{1U,2U})for(auto family:{foundation::InkFamily::kRound,foundation::InkFamily::kMarker,foundation::InkFamily::kChalk,foundation::InkFamily::kCrayon,foundation::InkFamily::kWatercolor}){
            auto entry=a;auto content=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            content.stroke.config.family=family;content.stroke.config.materialVersion=material;
            content.stroke.config.materialResourceId=material==1?foundation::kInkMaterialResourceId:foundation::kInkMaterialV2ResourceId;
            content.stroke.config.materialResourceSha256=material==1?foundation::kInkMaterialResourceSha256:foundation::kInkMaterialV2ResourceSha256;
            entry.command=CompactStrokeReferenceCommand{content};std::get<CompactStrokeReferenceCommand>(entry.command).content=content;entry.record.content=content;
            for(const auto& transform:std::vector<WorldToViewAffine>{{},{.8,.3,-.2,.9,40,10},{-1,0,0,1,256,0},{2,0,0,2,-100,-40}}){
                compare(plan(20,{entry},1,transform));compare(plan(21,{entry},1,transform));
            }
        }
        // Tuned algorithms, caps/tapers and DPR must use the same exact
        // coverage in synchronous and resumable paths. In particular V3 AA
        // depends on the acquired matrix, not a picture recorded at identity.
        for(const auto family:{foundation::InkFamily::kRound,foundation::InkFamily::kMarker})
        for(const bool caps:{false,true}){
            auto entry=stroke(101);
            auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            c.stroke.config.version=2;c.stroke.config.algorithmVersion=3;c.stroke.config.signalVersion=2;
            c.stroke.config.family=family;c.stroke.config.startCap=caps;c.stroke.config.endCap=caps;
            c.stroke.config.startTaper=caps?40:0;c.stroke.config.endTaper=caps?70:0;
            c.stroke.knots.clear();
            for(unsigned i=0;i<40;++i)c.stroke.knots.push_back({18.+i*5,55.+std::sin(i*.7)*14,static_cast<std::uint16_t>(7000+i*1300)});
            std::get<CompactStrokeReferenceCommand>(entry.command).content=c;entry.record.content=c;
            for(const auto transform:std::vector<WorldToViewAffine>{{1.2,0,0,1.2,-6.3,-2.8},{.8,.3,-.2,.9,40,10}}){
                compare(plan(211,{entry},1,transform));
                compare(plan(212,{entry},1,transform,{0,0,128,64},{},false,2));
            }
            renderer.clearRenderCache();RenderPreparationBudget bounded;bounded.maxCoverageSteps=1;bounded.maxMicroseconds=1000000;
            const auto demand=plan(213,{entry},1,{1.17,0,0,1.17,-20.3,-4.8});
            unsigned tries=0;BackendSubmissionResult result;
            do{result=renderer.renderFrame(provider,demand,nullptr,&bounded);require(++tries<300,"tuned preparation did not converge");}
            while(result.code==BackendSubmissionCode::kRetry);
            require(result.code==BackendSubmissionCode::kAccepted,"tuned preparation rejected");
            require(direct.renderFrame(reference,demand).code==BackendSubmissionCode::kAccepted&&pixels(provider)==pixels(reference),
                    "resumed cap/taper differs from Direct");
        }
        // Deterministic adversarial tuned corpus: crossing segments, changing
        // radius, fractional device origins, nib rotation and alpha. Candidate
        // must stay exactly equal; legacy and tiny/thin paths may fall back.
        for(unsigned sample=0;sample<48;++sample){
            auto entry=stroke(121);
            auto c=std::get<CompactStrokeReferenceCommand>(entry.command).content.get();
            c.stroke.config.version=2;c.stroke.config.algorithmVersion=3;c.stroke.config.signalVersion=2;
            c.stroke.config.family=sample%2?foundation::InkFamily::kMarker:foundation::InkFamily::kRound;
            c.stroke.config.materialVersion=2;c.stroke.config.materialResourceId=foundation::kInkMaterialV2ResourceId;
            c.stroke.config.materialResourceSha256=foundation::kInkMaterialV2ResourceSha256;
            c.stroke.config.size=sample%4==0?1:sample%4==1?16:sample%4==2?64:4096;
            c.stroke.config.startCap=sample%3!=0;c.stroke.config.endCap=sample%3!=1;
            c.stroke.config.startTaper=sample%3==0?0:20;c.stroke.config.endTaper=sample%3==1?0:55;
            c.stroke.config.thinning=sample%3==0?1:sample%3==1?-.7:0;
            c.stroke.config.markerAngle=std::fmod(sample*.23,6.283185307179586);c.stroke.config.markerFlatness=sample%3==0?.08:.4;
            c.stroke.knots.clear();
            for(unsigned k=0;k<45;++k)c.stroke.knots.push_back({128.+90*std::sin(k*.42),64.+45*std::cos(k*.57),static_cast<std::uint16_t>((sample*421+k*1621)%65536)});
            std::get<CompactStrokeReferenceCommand>(entry.command).content=c;entry.record.content=c;
            const auto transform=sample%3==0?WorldToViewAffine{1.31,.2,-.17,.81,-4.73,8.42}:
                sample%3==1?WorldToViewAffine{-1.1,0,0,.8,260.3,12.7}:WorldToViewAffine{.7,0,0,1.3,11.73,-4.28};
            compare(plan(230+sample,{entry},1,transform,{0,0,256,128},{},sample%2==0));
            if(sample%6==0){
                semantic::FilledPathMask mask;
                mask.path.commands={semantic::MoveTo{{95,0}},semantic::LineTo{{145,0}},semantic::LineTo{{145,128}},semantic::LineTo{{95,128}},semantic::ClosePath{}};
                entry.record.eraseMasks={{ObjectId::fromUint64(999),mask}};
                compare(plan(300+sample,{entry},1,transform,{4,3,250,125}));
            }
        }
        auto changed=a;auto& command=std::get<CompactStrokeReferenceCommand>(changed.command);
        command.content.update([](auto& c){c.stroke.knots[1].y+=15;});changed.record.content=command.content;
        compare(plan(22,{changed}));
        renderer.clearRenderCache();require(renderer.renderCacheWork().retainedBytes==0,"clear retained bytes");
        require(provider.lose().code==BackendSubmissionCode::kAccepted,"lost");
        require(renderer.renderFrame(provider,plan(23,{a})).code!=BackendSubmissionCode::kAccepted,"lost target accepted");
        require(provider.resize(256,128).code==BackendSubmissionCode::kAccepted,"restore");
        require(reference.lose().code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"reference restore");
        require(renderer.renderFrame(provider,plan(24,{a},1)).code==BackendSubmissionCode::kRejected,"stale generation presented");
        compare(plan(25,{a},provider.generation()));
        const auto beforeResource=renderer.renderCacheWork().rasterizedGroups;
        renderer.setImageResolver(nullptr);compare(plan(26,{a},provider.generation()));
        require(renderer.renderCacheWork().rasterizedGroups==beforeResource+1,"resource reset reused stale cache");
        auto huge=a;auto& hugeCommand=std::get<CompactStrokeReferenceCommand>(huge.command);
        hugeCommand.content.update([](auto& c){c.stroke.knots={{-1e7,40,32768},{1e7,40,32768}};});huge.record.content=hugeCommand.content;
        RenderCacheOptions small;small.maxEntryBytes=16;renderer.setRenderCacheOptions(small);
        compare(plan(27,{huge},provider.generation()));require(renderer.renderCacheWork().retainedBytes==0,"huge group requires giant texture");
        FailingPresent failed;require(failed.resize(256,128).code==BackendSubmissionCode::kAccepted,"failing target");
        {RenderCacheOptions options;options.gpuCoverageCandidate=gpuCandidate;renderer.setRenderCacheOptions(options);}
        require(renderer.renderFrame(failed,plan(28,{a})).code==BackendSubmissionCode::kRetry,"failed present reported accepted");
        require(renderer.renderCacheWork().retainedBytes==0,"failed present retained accepted raster state");
        failed.fail=false;require(renderer.renderFrame(failed,plan(29,{a})).code==BackendSubmissionCode::kAccepted,"present retry");
        RenderCacheOptions single;single.maxEntries=1;renderer.setRenderCacheOptions(single);
        compare(plan(30,{a,b},provider.generation()));compare(plan(31,{a,b},provider.generation()));
        require(renderer.renderCacheWork().entries==1&&renderer.renderCacheWork().evictions>0,"LRU entry limit ignored");
        const auto presents=provider.presentCount();
        auto alias=b;alias.record.objectId=a.record.objectId;
        require(renderer.renderFrame(provider,plan(32,{a,alias},provider.generation())).code==BackendSubmissionCode::kRejected,"duplicate source identity aliases cache pixels");
        require(provider.presentCount()==presents,"invalid identity presented");
        std::cout<<"unchanged canonical group reused across scene revisions\n";
        return finishNative(0);
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return finishNative(1);}
}
