#define main temporaryWaitPriorFixtureMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "../src/gpu_resource_retirement.hpp"
#include "../src/resource_reclaim.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
using nlohmann::json;
namespace canvas::render::internal {
struct TemporaryRetirementWaitProbe {
    enum class Change { Missing, Dependency, Target, Sequence };
    static void invalidate(SkiaRenderCache& cache, const ReferenceDrawList& initial, Change change) {
        if (change == Change::Target) {
            cache.target_ = nullptr;
        } else if (change == Change::Sequence) {
            ++cache.tick_;
        } else {
            auto entries = initial.entries;
            if (change == Change::Missing) entries.pop_back();
            else entries.back().record.directDependencies.push_back(foundation::ObjectId::fromUint64(2));
            (void)cache.groups_.update(entries, initial.viewportClip, cache.resourceEpoch_);
        }
    }
    static bool hasSourceLeases(const SkiaRenderCache& cache) {
        return !cache.groupSourceLeases_.empty();
    }

 static auto state(const SkiaRenderCache& c){return std::tuple(c.preparationCursor_,c.admissions_.size(),c.bodyDependencies_.size(),c.stagedDemand_,c.stagedBodies_,c.streamFrame_,c.admissionReady_,c.composite_.get(),c.pending_.get());}
 static bool acquire(SkiaRenderCache& c,SkCanvas& canvas,sk_sp<SkSurface>& surface,resources::ResourceLease& lease,bool mandatory=true){return c.acquireWorkSurface(canvas,surface,lease,mandatory);}
};
}
#include "../src/navigation_pixel_validity.hpp"
#if defined(__APPLE__)
namespace canvas::render {
struct HidpiPreviewQualification {
    static auto budget(SkiaRenderer& renderer) {
        (void)renderer.validationService();
        return renderer.resourceBudget_;
    }
    static auto& cache(SkiaRenderer& renderer) { return *renderer.renderCache_; }

    static bool refresh(SkiaRenderer& renderer, const FrameState& frame) {
        renderer.refreshImageAndFontResources(&frame);
        return bool(renderer.eraseInkSource_);
    }
    static bool contact(SkiaRenderer& renderer, SkiaSurfaceProvider& target, const FramePlan& plan) {
        EditingOverlay overlay(plan.frame);
        TransientDisplayIdentity identity;
        identity.directPartialContact = true;
        const auto sequence = renderer.renderCache_->frameSequence();
        const auto result = renderer.prepareTransientFrame(target, plan, &overlay, identity);
        return result.code == BackendSubmissionCode::kAccepted &&
               renderer.renderCache_->frameSequence() == sequence;
    }
};
}

namespace {
void checkDisplayedInkContact(const std::shared_ptr<NativeMetalCompletion>& completion, bool pressure) {
    NativeMetalTarget target(completion);
    require(target.resize(256,128).code == BackendSubmissionCode::kAccepted, "ink contact surface");
    auto ink = source();
    auto content = std::get<CompactStrokeReferenceCommand>(ink.command).content.get();
    content.stroke.knots = {{32,64,32000},{220,64,32000}};
    semantic::ObjectRecord item;
    item.id = ObjectId::fromUint64(1);
    item.kind = semantic::ObjectKind::kVectorStroke;
    item.kind_version = 3;
    item.content = content;
    semantic::SweptCircleMask history;
    history.segments = {{{{75,20},6},{{75,90},6},{75,40},{75,70}}};
    item.erase_masks = {{ObjectId::fromUint64(5000),history}};
    ink.record = projectRuntimeScene({&item,1},semantic::SemanticGeneration{1}).records.front();
    ink.command = CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(ink.record.content)};
    auto initial = renderPlan(ink,1,1).referenceDrawList;
    auto& entries = initial.entries;
    auto blue = entries.front();
    entries.assign(pressure ? 10000 : kMaxAppendWitnessEntries + 1, ink);
    for (unsigned i=0; i<entries.size(); ++i) entries[i].record.objectId = ObjectId::fromUint64(i+1);
    auto scene = std::make_shared<const FramePlan>(initial.frame,initial,foundation::DocumentBackground{},false,true);
    auto storage = std::make_unique<SkiaRenderer>();
    auto& renderer = *storage;
    const auto owner = HidpiPreviewQualification::budget(renderer);
    const auto recorded = [&] { return owner->used(resources::ResourceClass::kRecorded); };
    const auto soft = renderer.renderCacheOptions().maxBytes;
    resources::ResourceLease busy;
    if (pressure) {
        const auto token = owner->reserve(resources::ResourceClass::kRaster, soft, true);
        require(bool(token), "could not simulate pressure");
        busy = resources::ResourceLease(owner, *token);
    }
    RenderPreparationBudget budget;
    const auto show = [&] {
        for (unsigned n=0; n<2*entries.size(); ++n) {
            const auto result = renderer.renderRetainedFrame(target, scene, nullptr, &budget);
            if (result.code == BackendSubmissionCode::kAccepted) return;
            require(result.code == BackendSubmissionCode::kRetry, "dense source rejected");
        }
        require(false, "dense source failed to settle");
    };
    show();
    const auto other = renderPlan(ink,2,1);
    require(!HidpiPreviewQualification::refresh(renderer,other.frame), "accepted wrong displayed frame");
    show();
    const auto displayed = scene->frame;
    if (pressure) {
        auto& cache = HidpiPreviewQualification::cache(renderer);
        bool denied = false;
        require(!cache.pinEraseSource(*scene, &denied) && denied, "did not exercise the reservation denial");
        require(!HidpiPreviewQualification::refresh(renderer, displayed), "pinned optional groups over soft limit");
        const auto released = [&] {
            const auto& stats = cache.sourcePool->statistics();
            return !TemporaryRetirementWaitProbe::hasSourceLeases(cache) && !stats.bytes && !stats.indexBytes;
        };
        require(released(), "source charge survived pressure");
        show();
        require(!cache.pinEraseSource(*scene, &denied) && denied, "missing second reservation denial");
        busy.reset();
        using Change = TemporaryRetirementWaitProbe::Change;
        // Invalidate one fact while preserving the last receipt and all other
        // stamps. Release the test pressure first, so it cannot mask a bug.
        for (const auto change : {Change::Missing, Change::Dependency, Change::Target, Change::Sequence}) {
            TemporaryRetirementWaitProbe::invalidate(cache, initial, change);
            require(!HidpiPreviewQualification::refresh(renderer, displayed), "accepted stale groups");
            require(released(), "released groups left charges behind");
            const auto token = owner->reserve(resources::ResourceClass::kRaster, soft, true);
            require(bool(token), "pressure fixture could not reserve");
            busy = resources::ResourceLease(owner, *token);
            show();
            require(!cache.pinEraseSource(*scene, &denied) && denied, "expected metadata refusal");
            busy.reset();
        }
        // Leave exactly one byte too little for a second copy of the plan.
        const auto beforePin = recorded();
        auto separate = cache.pinEraseSource(*scene);
        require(bool(separate) && recorded() > beforePin, "absent standalone charge");
        const auto charge = recorded() - beforePin;
        separate.reset();
        require(owner->used() + charge < soft, "no capacity for boundary check");
        const auto token = owner->reserve(resources::ResourceClass::kRaster, soft-owner->used()-charge+1, false);
        require(bool(token), "could not set admission boundary");
        busy = resources::ResourceLease(owner, *token);
        require(!cache.pinEraseSource(*scene, &denied) && denied, "accepted metadata over soft limit");
        const auto weak = std::weak_ptr(scene);
        scene.reset();
        require(weak.expired(), "held the expired plan instead of its charged groups");
    }
    const auto beforeRefresh = recorded();
    require(HidpiPreviewQualification::refresh(renderer,displayed), "lost displayed ink on resource refresh");
    const auto afterRefresh = recorded();
    if (pressure) {
        require(owner->used() <= soft, "promoted the transferred lease over the soft limit");
        require(!TemporaryRetirementWaitProbe::hasSourceLeases(HidpiPreviewQualification::cache(renderer)),
                "source charge retained by two caches");
        busy.reset();
        require(afterRefresh > 0 && afterRefresh <= beforeRefresh + 1024, "group metadata charged twice");
    }
    require(HidpiPreviewQualification::refresh(renderer,displayed), "lost source on second refresh");
    require(recorded() == afterRefresh, "changed source charge on second refresh");
    auto active = other.referenceDrawList;
    auto& live = active.entries;
    live.assign(65,blue);
    for (unsigned i=0; i<live.size(); ++i) live[i].record.objectId = ObjectId::fromUint64(20000+i);
    live.insert(live.end(),entries.begin(),entries.end());
    semantic::SweptCircleMask cut;
    cut.segments = {{{{120,20},8},{{120,90},8},{120,40},{120,70}}};
    for (auto it=live.begin()+65; it!=live.end(); ++it) {
        it->presentationEraseActive = true;
        it->presentationEraseMasks.push_back({ObjectId::fromUint64(6000),cut});
    }
    const auto pixels = [&] {
        std::vector<std::uint8_t> data(256*128*4);
        require(target.readbackRgba(data).code == BackendSubmissionCode::kAccepted, "ink contact read");
        return data;
    };
    const auto before = pixels();
    const auto contact = [&] { return HidpiPreviewQualification::contact(renderer,target,FramePlan{active.frame,active,{},false,true}); };
    require(contact() || contact(), "held mask did not use displayed ink");
    const auto early = pixels();
    const auto p = 4*(64*256+120);
    require(early[p+2] > 245 && early[p] < 10 && early[p+1] < 10 && before[p+2]!=early[p+2],
            "erase failed to reveal the blue underlay");
    for (int y=0; y<128; ++y)
        for (int x=0; x<256; ++x) if (x<110 || x>130) {
            const auto i = 4*(256*y+x);
            require(std::equal(before.begin()+i,before.begin()+i+4,early.begin()+i),
                    "a pixel outside the mask changed");
        }
    const auto reject = [&](auto modify, const char* message) {
        require(contact() || contact(), "matching contact stopped using its source");
        const auto original = live;
        modify();
        require(!contact(),message);
        live = original;
    };
    reject([&]{std::swap(live.back(),live[65]);}, "reused reordered strokes");
    reject([&]{live.back().presentationEraseActive=false;}, "covered a protected stroke");
    reject([&]{live.back().record.transform.tx=1;}, "reused a moved stroke");
    reject([&]{live.back().record.eraseMasks.clear();}, "reused a removed historical mask");
    reject([&]{
        live.back().record.content = content;
        live.back().command = CompactStrokeReferenceCommand{
            scene::ImmutableValue<semantic::CompactStrokeContent>::alias(live.back().record.content)};
    }, "reused a different content owner");
    reject([&]{live.front().record.transform.tx=1;}, "reused a changed underlay");
    reject([&]{std::swap(live.back(),live.front());}, "covered a foreground object");
    reject([&]{for (auto& e:live) e.presentationEraseMasks.clear();}, "invented a miss");
    require(!HidpiPreviewQualification::refresh(renderer,other.frame), "reused a superseded image");
    const auto& stats = HidpiPreviewQualification::cache(renderer).sourcePool->statistics();
    require(!stats.bytes && !stats.indexBytes, "source payload remained after invalidation");
    storage.reset();
    require(!owner->used(), "lease survived owner destruction");
}
}
#endif


namespace {
#if defined(__APPLE__)
FramePlan waitPlan(){
 auto e=source();auto content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();content.stroke.config.opacity=.55;
 for(std::size_t i=0;i<content.stroke.knots.size();++i){auto& k=content.stroke.knots[i];k.x=20.+200.*i/7198;k.y=64+30*std::sin(i*.023);}
 semantic::ObjectRecord object;object.id=ObjectId::fromUint64(1);object.kind=semantic::ObjectKind::kVectorStroke;object.kind_version=3;object.content=content;
 semantic::SweptCircleMask history;history.segments={{{{70,25},4},{{70,105},4},{70,45},{70,85}}};object.erase_masks={{ObjectId::fromUint64(500),history}};
 e.record=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1}).records.front();e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(e.record.content)};
 auto base=renderPlan(e,1,1);FrameState frame{ViewId{1},CameraState{{256,256},1,0,CameraGeneration{1}},{0,0,512,512},{512,512,512,512,1,1},semantic::SemanticGeneration{1},SceneRevision{1},SurfaceGeneration{1},MetricsGeneration{1},FrameId{1},{0,0,512,512}};ReferenceDrawList draw{frame};draw.viewportClip={0,0,512,512};draw.entries=base.referenceDrawList.entries;
 for(unsigned n=0;n<7;++n){auto shape=draw.entries.front();shape.record.objectId=ObjectId::fromUint64(100+n);shape.record.transform.tx=n*3;draw.entries.insert(draw.entries.begin()+n,std::move(shape));}
 for(unsigned i=1;i<40;++i){auto next=e;next.record.objectId=ObjectId::fromUint64(i+1);if(i>=13&&i<28){next.record.transform.tx=(i-12)*.75;next.record.transform.ty=(i-12)*.25;}if(i>=28)next.record.eraseMasks.clear();draw.entries.push_back(std::move(next));}
 return {frame,std::move(draw),{},false,true};
}
// Only a fully admitted immutable owner can outlive a frame. Source
// payloads and plan metadata must stay charged for exactly that lifetime.
void checkEraseSource(std::shared_ptr<NativeMetalCompletion> completion, bool retain) {
 NativeMetalTarget target(std::move(completion));
 require(target.resize(512,512).code==BackendSubmissionCode::kAccepted,"erase source target");
 auto* surface=target.acquire().frame.surface;
 auto owner=std::make_shared<const FramePlan>(waitPlan());
 SkiaRenderCache cache;
 cache.budget=std::make_shared<resources::ResourceBudgetManager>();
 cache.sourcePool=std::make_shared<SourceRetentionPool>();
 cache.preparedGeometry=std::make_shared<PreparedGeometryCache>();
 cache.preparedGeometry->setRetentionPool(cache.sourcePool);
 cache.begin(*owner,&target,*surface,0,{},false,RenderTargetBackend::kPlatform,retain?owner:nullptr);
 const auto used=cache.budget->used();
 auto pin=cache.pinEraseSource(*owner);
 require(bool(pin)==retain,"erase projection accepted the wrong plan lifetime");
 require(!pin || (pin.get()==owner.get() && cache.budget->used()>used),"unaccounted erase source");
 const auto copy=*owner;
 require(!cache.pinEraseSource(copy),"equal frame stamps accepted a different plan");
 pin.reset();
 require(cache.budget->used()==used,"source pin leaked its metadata charge");
 if(retain){
  const auto cap=cache.options.maxEntryBytes;
  cache.options.maxEntryBytes=1;
  require(!cache.pinEraseSource(*owner) && cache.budget->used()==used,"source pin ignored entry limit");
  cache.options.maxEntryBytes=cap;
  pin=cache.pinEraseSource(*owner);
  require(bool(pin),"released pressure blocked a later pin");
 }
 cache.begin(copy,&target,*surface,0);
 require(!cache.pinEraseSource(*owner),"old demand remained eligible after replacement");
 const auto weak=std::weak_ptr<const FramePlan>(owner);
 owner.reset();
 require(weak.expired()!=retain,"erase source lifetime did not follow its pin");
 pin.reset();
 require(weak.expired(),"old demand survived release of the erase plane");
 target.release();
}
// Exercise the same staged plan through both ownership paths. Borrowed plans
// must re-check all sources. Retained retries may reuse immutable facts only.
std::vector<std::uint8_t> stagedRetry(std::shared_ptr<NativeMetalCompletion> completion, bool retain) {
 NativeMetalTarget target(std::move(completion));
 require(target.resize(512,512).code==BackendSubmissionCode::kAccepted,"staged target");
 auto* surface=target.acquire().frame.surface;
 auto* canvas=surface->getCanvas();
 canvas->clear(SK_ColorMAGENTA);
 auto owner=std::make_shared<const FramePlan>(waitPlan());
 SkiaRenderCache cache;
 cache.budget=std::make_shared<resources::ResourceBudgetManager>();
 cache.sourcePool=std::make_shared<SourceRetentionPool>();
 cache.preparedGeometry=std::make_shared<PreparedGeometryCache>();
 cache.preparedGeometry->setRetentionPool(cache.sourcePool);
 cache.options.maxEntries=8;
 RenderPreparationBudget one;
 one.maxGroups=1;
 std::size_t cursor=0;
 for(unsigned n=0;;++n){
  cache.begin(*owner,&target,*surface,0,{},false,RenderTargetBackend::kPlatform,retain?owner:nullptr);
  const auto status=cache.prepare(*canvas,*owner,one,nullptr,nullptr);
  require(cache.stagedBodies(),"oversized replay unexpectedly demoted");
  const auto next=std::get<0>(TemporaryRetirementWaitProbe::state(cache));
  require(next>=cursor && next<=cursor+1,"retry dropped the prefix or exceeded the group budget");
  cursor=next;
  if(status==SkiaRenderCache::Preparation::kReady)break;
  require(status==SkiaRenderCache::Preparation::kPending && n<4096,"oversized replay stopped progressing");
 }
 require(cursor==owner->referenceDrawList.entries.size(),"incomplete staged replay");
 require(cache.drawTransientScene(*canvas,*owner,nullptr,nullptr,true),"consume staged replay");
 auto info=SkImageInfo::Make(512,512,kRGBA_8888_SkColorType,kPremul_SkAlphaType);
 std::vector<std::uint8_t> pixels(512*512*4);
 require(surface->readPixels(info,pixels.data(),info.minRowBytes(),0,0),"staged readback");
 // The smaller plan shares a frame stamp, target and source prefix. It must
 // still shed the oversized latch and admit the remaining contour normally.
 auto draw=owner->referenceDrawList;
 draw.entries.erase(draw.entries.end()-39,draw.entries.end());
 auto smaller=std::make_shared<const FramePlan>(owner->frame,std::move(draw),owner->background,false,true);
 cache.begin(*smaller,&target,*surface,0,{},false,RenderTargetBackend::kPlatform,smaller);
 PreparationAllowance allowance;
 const auto status=cache.prepareBodies(*canvas,*smaller,allowance);
 require(status==SkiaRenderCache::Preparation::kReady && !cache.stagedBodies(),"new owner inherited stale body demand");
 return pixels;
}
struct CacheFixture {
 NativeMetalTarget target;
 FramePlan plan;
 std::shared_ptr<resources::ResourceBudgetManager> budget;
 std::shared_ptr<PreparedGeometryCache> geometry=std::make_shared<PreparedGeometryCache>();
 std::shared_ptr<SourceRetentionPool> pool=std::make_shared<SourceRetentionPool>();
 SkiaRenderCache cache;
 SkSurface* surface=nullptr;
 std::shared_ptr<const PreparedNavigationGeometry> body;
 CacheFixture(std::shared_ptr<NativeMetalCompletion> completion):target(std::move(completion)),plan(waitPlan()),budget(std::make_shared<resources::ResourceBudgetManager>()){
  require(target.resize(512,512).code==BackendSubmissionCode::kAccepted,"actual Metal target");surface=target.acquire().frame.surface;surface->getCanvas()->clear(SK_ColorMAGENTA);
  cache.budget=budget;cache.sourcePool=pool;cache.preparedGeometry=geometry;geometry->setRetentionPool(pool);cache.options.maxEntries=64;
  cache.begin(plan,&target,*surface,0);
  for(unsigned n=0;;++n){PreparationAllowance a;auto status=cache.prepareBodies(*surface->getCanvas(),plan,a);if(status==SkiaRenderCache::Preparation::kReady)break;require(status==SkiaRenderCache::Preparation::kPending&&n<2048,"body shared preparation");}
  require(!cache.stagedBodies(),"baseline body demand must fit normally");
  RenderPreparationBudget one;one.maxGroups=1;
  for(unsigned n=0;!cache.hasPixels(plan.referenceDrawList.entries[8]);++n){PreparationAllowance a(one);auto status=cache.prepare(*surface->getCanvas(),plan,one,nullptr,nullptr,&a);require(status!=SkiaRenderCache::Preparation::kRejected&&n<4096,"material prefix failed");}
  body=cache.readyBody(plan.referenceDrawList.entries[8],PreparedConsumer::kCanonical);require(bool(body),"real shared ready body");
  require(std::get<2>(TemporaryRetirementWaitProbe::state(cache))==40,"actual forty body dependencies missing");
  require(geometry->statistics().builds==1&&geometry->statistics().compileInputs==7199,"body must compile once");
 }
 json finish(){
  RenderPreparationBudget slice;
  for(unsigned n=0;;++n){PreparationAllowance a(slice);auto status=cache.prepare(*surface->getCanvas(),plan,slice,nullptr,nullptr,&a);if(status==SkiaRenderCache::Preparation::kReady)break;require(status!=SkiaRenderCache::Preparation::kRejected&&n<8192,"cache failed to finish");}
  require(cache.drawTransientScene(*surface->getCanvas(),plan,nullptr,nullptr,true),"consume actual completed materials");
  auto info=SkImageInfo::Make(512,512,kRGBA_8888_SkColorType,kPremul_SkAlphaType);std::vector<std::uint8_t> bytes(512*512*4);require(surface->readPixels(info,bytes.data(),info.minRowBytes(),0,0),"actual Metal pixels");
  unsigned long long digest=1469598103934665603ULL;for(auto b:bytes)digest=(digest^b)*1099511628211ULL;
  return {{"pixel_digest",std::to_string(digest)},{"compile",geometry->statistics().compileInputs},{"builds",geometry->statistics().builds},{"coverage",cache.work.preparationCoverageSteps},{"GPU_tiles",cache.work.gpuCoverageTiles},{"rasterized",cache.work.rasterizedGroups},{"body_pixel_builds",cache.work.bodyPixelBuilds},{"body_pixel_hits",cache.work.bodyPixelHits},{"presents",target.presentCount()}};
 }
 ~CacheFixture(){body.reset();cache.clear();geometry->clear();target.release();}
};
json temporaryPressure(std::shared_ptr<NativeMetalCompletion> completion){
 CacheFixture f(completion);auto& c=f.cache;const auto before=TemporaryRetirementWaitProbe::state(c);const auto stats=f.geometry->statistics();const auto work=c.work;
 const std::size_t hard=96U*1024U*1024U,plane=512*512*4;
 {
  // A retry of the same exact frame already owns its source metadata.
  // Reserving it twice used to destroy the prefix near the end of a stroke.
  const auto token=f.budget->reserve(resources::ResourceClass::kRaster,hard-f.budget->used(),true);
  require(bool(token),"fill shared pool after partial preparation");
  resources::ResourceLease pressure(f.budget,*token);
  c.begin(f.plan,&f.target,*f.surface,0);
  require(TemporaryRetirementWaitProbe::state(c)==before && f.budget->used()==hard &&
          c.hasPixels(f.plan.referenceDrawList.entries[8]),
          "same-frame metadata readmission discarded prepared ink");
 }
 const auto epoch=f.budget->beginGpuEpoch(resources::resourceClassMask(resources::ResourceClass::kNavigation),0);require(bool(epoch),"real GPU epoch");
 const auto heldBytes=hard-f.budget->used()-plane/2;auto token=f.budget->reserve(resources::ResourceClass::kNavigation,heldBytes,true);require(bool(token),"held lease actual admission");resources::ResourceLease pressure(f.budget,*token);
 require(f.budget->endGpuEpoch(*epoch),"end pressure epoch");pressure.reset();
 const auto used=f.budget->used(),pending=f.budget->snapshot(resources::ResourceClass::kNavigation).pendingRelease;
 require(pending==heldBytes&&used>hard-plane,"actual released-but-uncompleted capacity inequality");
 sk_sp<SkSurface> extra;resources::ResourceLease lease;json attempts=json::array();bool preserved=true;
 for(unsigned n=0;n<3;++n){const bool acquired=TemporaryRetirementWaitProbe::acquire(c,*f.surface->getCanvas(),extra,lease);const bool same=TemporaryRetirementWaitProbe::state(c)==before;
  attempts.push_back({{"retry",n},{"actual_acquire",acquired},{"used",f.budget->used()},{"pending",f.budget->snapshot(resources::ResourceClass::kNavigation).pendingRelease},{"state_preserved",same},{"staged",c.stagedBodies()}});preserved&=!acquired&&!extra&&same&&c.hasPixels(f.plan.referenceDrawList.entries[8])&&c.readyBody(f.plan.referenceDrawList.entries[8],PreparedConsumer::kCanonical)==f.body;
 }
 json report={{"held_bytes",heldBytes},{"used",used},{"hard",hard},{"requested",plane},{"pending_release",pending},{"epoch",*epoch},{"retry_rows",attempts},{"progress_preserved",preserved}};std::cout<<report.dump()<<'\n';
 require(preserved,"TEMPORARY_RETIREMENT_DESTROYED_PROGRESS_OR_LATCHED_STAGED");
 require(c.work.preparationCoverageSteps==work.preparationCoverageSteps&&f.geometry->statistics().compileInputs==stats.compileInputs,"waiting performed geometry work");
 require(f.budget->completeGpuEpoch(*epoch),"qualified actual completion");
 require(TemporaryRetirementWaitProbe::acquire(c,*f.surface->getCanvas(),extra,lease)&&extra,"actual reserve failed after true completion");require(f.budget->used()<=hard,"quota overcommit");extra.reset();lease.reset();
 report["finished"]=f.finish();return report;
}
json noPressure(std::shared_ptr<NativeMetalCompletion> completion){CacheFixture f(completion);sk_sp<SkSurface> extra;resources::ResourceLease lease;require(TemporaryRetirementWaitProbe::acquire(f.cache,*f.surface->getCanvas(),extra,lease),"no-pressure work surface");extra.reset();lease.reset();return f.finish();}
#endif
}
int main(int argc,char** argv){try{
#if defined(__APPLE__)
 auto autorelease=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");
 const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"REQUIRED_ACTUAL_METAL_CONTEXT_UNAVAILABLE");
 checkDisplayedInkContact(completion,false);
 checkDisplayedInkContact(completion,true);
 checkEraseSource(completion,false);
 checkEraseSource(completion,true);
 require(stagedRetry(completion,true)==stagedRetry(completion,false),"retained retry changed staged pixels");
 auto pressure=temporaryPressure(completion);auto control=noPressure(completion);require(pressure["finished"]==control,"temporary wait increased replay or changed final pixels");json report={{"actual_Metal",true},{"temporary_pressure",pressure},{"no_pressure_control",control},{"exact_work_pixel_parity",true}};
 if(argc>1)std::ofstream(argv[1])<<report.dump(2)<<'\n';std::cout<<report.dump()<<'\n';completion.reset();message(autorelease,"drain");return 0;
#else
 std::cerr<<"actual Metal environment required\n";return 2;
#endif
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
