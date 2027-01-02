#define main temporarySafetyPriorFixtureMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "../src/gpu_resource_retirement.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
using nlohmann::json;
#if defined(__APPLE__)
namespace canvas::render::internal {
struct TemporaryRetirementWaitProbe {
 static bool acquire(SkiaRenderCache& c,SkCanvas& canvas,sk_sp<SkSurface>& surface,resources::ResourceLease& lease,bool mandatory=true){return c.acquireWorkSurface(canvas,surface,lease,mandatory);}
 static auto failure(const SkiaRenderCache& c){return c.allocationFailure_;}
 static auto state(const SkiaRenderCache& c){return std::tuple(c.preparationCursor_,c.admissions_.size(),c.bodyDependencies_.size(),c.stagedBodies_);}
};
}
#endif
namespace {
struct Completion final:GpuCompletionService{std::shared_ptr<GpuCompletionState> flags=std::make_shared<GpuCompletionState>();void service()noexcept override{}std::shared_ptr<const GpuCompletionState> state()const noexcept override{return flags;}};
#if defined(__APPLE__)
FramePlan safetyPlan(bool forcedStaged=false){auto e=source();auto c=std::get<CompactStrokeReferenceCommand>(e.command).content.get();c.stroke.knots.resize(64);e.record.content=c;e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(e.record.content)};auto p=renderPlan(e,1,1);auto draw=p.referenceDrawList;for(unsigned i=1;i<4;++i){auto next=e;next.record.objectId=ObjectId::fromUint64(i+1);draw.entries.push_back(next);}return {p.frame,std::move(draw),{},false,true};}
void streamedHistory(const std::shared_ptr<NativeMetalCompletion>& metal) {
 NativeMetalTarget target(metal);
 require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"streamed history target");
 auto entry=source();
 entry.record.content.update([](auto& content){
  auto& stroke=std::get<semantic::CompactStrokeContent>(content).stroke;
  stroke.knots={{12,64,32768},{220,64,32768}};
 });
 entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
 // This first stroke consumes the entire canonical group allowance if all
 // off-ink history is mistaken for queued GPU draw commands.
 semantic::SweptCircleMask sweep;
 for(unsigned i=0;i<640;++i) {
  const double x=12+i/4.;
  sweep.segments.push_back({{{x,18},2},{{x+1,18},2},{x,18},{x+1,18}});
 }
 sweep.segments.push_back({{{96,56},9},{{96,72},9},{96,60},{96,68}});
 entry.record.eraseMasks={{ObjectId::fromUint64(100),std::move(sweep)}};
 auto base=renderPlan(entry,1,1);
 auto list=base.referenceDrawList;
 auto second=entry;
 second.record.objectId=ObjectId::fromUint64(2);
 second.record.transform.ty=28;
 second.record.eraseMasks={};
 list.entries.push_back(second);
 const FramePlan plan{base.frame,std::move(list),base.background,false,true};
 SkiaRenderCache cache;
 cache.options.maxEntries=1; // Require ordered streaming.
 cache.budget=std::make_shared<resources::ResourceBudgetManager>();
 cache.sourcePool=std::make_shared<SourceRetentionPool>();
 cache.preparedGeometry=std::make_shared<PreparedGeometryCache>();
 cache.preparedGeometry->setRetentionPool(cache.sourcePool);
 auto* surface=target.acquire().frame.surface;
 cache.begin(plan,&target,*surface,0);
 RenderPreparationBudget slice{64,500000,4096};
 PreparationAllowance allowance(slice);
 require(cache.prepare(*surface->getCanvas(),plan,slice,nullptr,nullptr,&allowance)==SkiaRenderCache::Preparation::kReady,
         "off-ink history exhausted the exact Metal slice");
 require(cache.compositePreparedFrame(*surface->getCanvas()),"streamed history composite");
 require(target.present().code==BackendSubmissionCode::kAccepted,"streamed history present");
 std::vector<std::uint8_t> pixels(256*128*4);
 require(target.readbackRgba(pixels).code==BackendSubmissionCode::kAccepted,"streamed history readback");
 const auto blue=[&](unsigned x,unsigned y){return pixels[(y*256+x)*4+2];};
 require(blue(96,64)>240 && blue(124,64)<60 && blue(96,92)<60,"streamed history changed the cut or adjacent ink");
 target.release();
}
void canonicalTilePressure(const std::shared_ptr<NativeMetalCompletion>& metal) {
 NativeMetalTarget target(metal);
 require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"tile pressure target");
 auto entry=source();
 entry.record.content.update([](auto& content){
  std::get<semantic::CompactStrokeContent>(content).stroke.knots={{12,64,32768},{220,64,32768}};
 });
 entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
 const auto plan=renderPlan(entry,1,1);
 SkiaRenderCache cache;
 cache.budget=std::make_shared<resources::ResourceBudgetManager>();
 cache.sourcePool=std::make_shared<SourceRetentionPool>();
 cache.preparedGeometry=std::make_shared<PreparedGeometryCache>();
 cache.preparedGeometry->setRetentionPool(cache.sourcePool);
 auto* surface=target.acquire().frame.surface;
 cache.begin(plan,&target,*surface,0);
 // Resident navigation leaves room for the shared body and one tile, but
 // not both device layers. Retiring an epoch must advance the same plan.
 constexpr std::size_t freeBytes=400U*1024;
 const auto token=cache.budget->reserve(resources::ResourceClass::kNavigation,
     cache.options.sharedMaxBytes-cache.budget->used()-freeBytes,true);
 require(bool(token),"tile pressure reservation");
 resources::ResourceLease held(cache.budget,*token);
 for(unsigned i=0;;++i) {
  const auto epoch=cache.budget->beginGpuEpoch();
  require(bool(epoch),"tile pressure epoch");
  RenderPreparationBudget slice{64,500000,4096};
  PreparationAllowance allowance(slice);
  const auto status=cache.prepare(*surface->getCanvas(),plan,slice,nullptr,nullptr,&allowance);
  metal->context->flushAndSubmit(GrSyncCpu::kYes);
  require(cache.budget->endGpuEpoch(*epoch)&&cache.budget->completeGpuEpoch(*epoch),"tile pressure retirement");
  if(status==SkiaRenderCache::Preparation::kReady)break;
  require(status==SkiaRenderCache::Preparation::kPending&&i<8,"canonical tile prefix rebuilt after GPU completion");
 }
 require(cache.work.bodyTileBuilds>0,"tile pressure did not exercise device layers");
 surface->getCanvas()->clear(SK_ColorWHITE);
 require(cache.compositePreparedFrame(*surface->getCanvas())||
         cache.draw(*surface->getCanvas(),plan,entry,true,true,false),"tile pressure draw");
 require(target.present().code==BackendSubmissionCode::kAccepted,"tile pressure present");
 std::vector<std::uint8_t> pixels(256*128*4);
 require(target.readbackRgba(pixels).code==BackendSubmissionCode::kAccepted,"tile pressure readback");
 const auto blue=[&](unsigned x,unsigned y){return pixels[(y*256+x)*4+2];};
 require(blue(60,64)<60&&blue(192,64)<60&&blue(60,16)>240,"incomplete tile pressure stroke");
 target.release();
}
void bodyAdmissionPressure(const std::shared_ptr<NativeMetalCompletion>& metal) {
 using Class=resources::ResourceClass;
 using Status=SkiaInkLayers::BodyPreparation;
 NativeMetalTarget target(metal);
 require(target.resize(512,128).code==BackendSubmissionCode::kAccepted,"body pressure target");
 auto* canvas=target.acquire().frame.surface->getCanvas();
 auto entry=source();
 entry.record.content.update([](auto& c){std::get<semantic::CompactStrokeContent>(c).stroke.knots.resize(1800);});
 entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
 RenderCacheOptions options;
 auto budget=std::make_shared<resources::ResourceBudgetManager>();
 PreparedGeometryCache geometry;
 const auto body=geometry.request(entry,options,budget);
 require(bool(body),"body pressure geometry");
 for(unsigned i=0;!body->ready();++i){
  PreparationAllowance allowance;
  geometry.advance(body,allowance);
  require(i<1024,"body pressure geometry progress");
 }
 auto bounds=body->support();bounds.outset(4,4);
 SkIRect crop;bounds.roundOut(&crop);
 const auto pixels=std::size_t(crop.width())*crop.height()*4;
 require(pixels>16384,"body pressure crop too small");
 const auto temporaryEpoch=budget->beginGpuEpoch(resources::resourceClassMask(Class::kNavigation),0);
 require(bool(temporaryEpoch),"body pressure retirement epoch");
 const auto token=budget->reserve(Class::kNavigation,options.sharedMaxBytes-budget->used()-pixels*3/2,true);
 require(token&&budget->endGpuEpoch(*temporaryEpoch),"body pressure resident quota");
 resources::ResourceLease held(budget,*token);
 SkiaInkLayers layers;
 CompactCoverageTargets coverage;coverage.budget=budget;
 RenderCacheWork work;
 sk_sp<SkImage> result;
 SkMatrix basis;
 const auto prepare=[&]{
  PreparationAllowance allowance;
  return layers.prepareNavigationBody(entry,body,SkMatrix::I(),*canvas,options,budget,coverage,work,allowance,result,basis);
 };
 const auto active=budget->beginGpuEpoch();
 require(bool(active),"body pressure active epoch");
 require(prepare()==Status::kUnavailable&&budget->used(Class::kRaster)==0&&budget->used(Class::kScratch)==0,
     "resident pressure retried or half-admitted an optional Metal body");
 require(budget->endGpuEpoch(*active)&&budget->completeGpuEpoch(*active),"body pressure active completion");
 held.reset();
 require(prepare()==Status::kPending&&budget->used(Class::kRaster)==0&&budget->used(Class::kScratch)==0,
     "provable retirement lost the optional Metal body or charged half of it");
 require(budget->completeGpuEpoch(*temporaryEpoch),"body pressure real retirement");
 for(unsigned i=0;!result;++i){
  require(prepare()!=Status::kUnavailable&&i<1024,"body did not resume after retirement");
 }
 require(result->width()==crop.width()&&result->height()==crop.height(),"body pressure crop changed");
 target.release();
}
json cachePressure(std::shared_ptr<NativeMetalCompletion> metal,const std::string& mode){
 NativeMetalTarget target(metal);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"safety target");auto surface=target.acquire().frame.surface;auto plan=safetyPlan();SkiaRenderCache c;c.budget=std::make_shared<resources::ResourceBudgetManager>();c.preparedGeometry=std::make_shared<PreparedGeometryCache>();c.sourcePool=std::make_shared<SourceRetentionPool>();c.preparedGeometry->setRetentionPool(c.sourcePool);c.begin(plan,&target,*surface,0);
 for(unsigned i=0;;++i){PreparationAllowance a;auto s=c.prepareBodies(*surface->getCanvas(),plan,a);if(s==SkiaRenderCache::Preparation::kReady)break;require(s==SkiaRenderCache::Preparation::kPending&&i<1024,"safety bodies");}
 const auto before=TemporaryRetirementWaitProbe::state(c);const std::size_t plane=256*128*4,hard=96U*1024U*1024U;
 std::optional<std::uint64_t> epoch;if(mode=="reclaim_pending")epoch=c.budget->beginGpuEpoch(resources::resourceClassMask(resources::ResourceClass::kNavigation),0);
 const auto token=c.budget->reserve(resources::ResourceClass::kNavigation,hard-c.budget->used()-plane/2,true);require(bool(token),"safety live pressure");resources::ResourceLease held(c.budget,*token);if(epoch)require(c.budget->endGpuEpoch(*epoch),"safety endepoch");
 unsigned reclaimCalls=0;if(epoch)c.reclaimPreparation=[&](std::size_t n){require(n==plane,"reclaim request changed");++reclaimCalls;held.reset();};
 sk_sp<SkSurface> work;resources::ResourceLease lease;const bool ok=TemporaryRetirementWaitProbe::acquire(c,*surface->getCanvas(),work,lease);require(!ok&&!work,"pressure overcommit");
 if(epoch){require(reclaimCalls==1&&c.budget->snapshot(resources::ResourceClass::kNavigation).pendingRelease>0&&!c.stagedBodies()&&TemporaryRetirementWaitProbe::state(c)==before,"reclaim-created pending destroyed dependencies");require(c.budget->completeGpuEpoch(*epoch),"reclaim true completion");}
 else {require(c.budget->pendingGpuEpochCount()==0&&c.budget->snapshot(resources::ResourceClass::kNavigation).pendingRelease==0&&c.stagedBodies(),"resident shortage did not retain staged fallback");held.reset();}
 require(TemporaryRetirementWaitProbe::acquire(c,*surface->getCanvas(),work,lease)&&work,"release recovery real allocation");work.reset();lease.reset();
 for(unsigned i=0;;++i){RenderPreparationBudget slice;PreparationAllowance a(slice);auto s=c.prepare(*surface->getCanvas(),plan,slice,nullptr,nullptr,&a);if(s==SkiaRenderCache::Preparation::kReady)break;require(s!=SkiaRenderCache::Preparation::kRejected&&i<8192,"resident staging/reclaim did not converge after pressure release");}
 c.clear();c.preparedGeometry->clear();require(c.budget->used()==0,"safety last lease leak");target.release();return {{"mode",mode},{"actual_denial",true},{"reclaim_calls",reclaimCalls},{"after_release_converged",true}};
}
json streamedTransientWait(std::shared_ptr<NativeMetalCompletion> metal,bool staged){
 NativeMetalTarget target(metal);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"streamed transient target");auto* surface=target.acquire().frame.surface;auto plan=safetyPlan();
 SkiaRenderCache c;c.budget=std::make_shared<resources::ResourceBudgetManager>();c.preparedGeometry=std::make_shared<PreparedGeometryCache>();c.sourcePool=std::make_shared<SourceRetentionPool>();c.preparedGeometry->setRetentionPool(c.sourcePool);c.begin(plan,&target,*surface,0);
 for(unsigned i=0;;++i){PreparationAllowance a;auto status=c.prepareBodies(*surface->getCanvas(),plan,a);if(status==SkiaRenderCache::Preparation::kReady)break;require(status==SkiaRenderCache::Preparation::kPending&&i<1024,"streamed body progress");}
 if(staged)c.options.maxEntries=1;else c.options.maxBytes=1024;
 const auto epoch=c.budget->beginGpuEpoch(resources::resourceClassMask(resources::ResourceClass::kNavigation),0);require(bool(epoch),"stream epoch");
 const auto token=c.budget->reserve(resources::ResourceClass::kNavigation,96U*1024U*1024U-c.budget->used()-256*128*2,true);require(bool(token),"stream pressure");resources::ResourceLease held(c.budget,*token);require(c.budget->endGpuEpoch(*epoch),"stream epoch end");held.reset();
 for(unsigned i=0;i<3;++i){PreparationAllowance a;auto r=staged?c.prepare(*surface->getCanvas(),plan,a.limits,nullptr,nullptr,&a):c.prepareTransientMaterial(*surface->getCanvas(),plan,a,nullptr,nullptr);require(r==SkiaRenderCache::Preparation::kResourcePending&&c.stagedBodies()==staged,"streamed temporary pending converted to permanent staging");}
 require(c.budget->completeGpuEpoch(*epoch),"stream complete");
 for(unsigned i=0;;++i){PreparationAllowance a;auto r=c.prepare(*surface->getCanvas(),plan,a.limits,nullptr,nullptr,&a);if(r==SkiaRenderCache::Preparation::kReady)break;require(r!=SkiaRenderCache::Preparation::kRejected&&i<4096,"stream wait failed recovery");}
 c.clear();c.preparedGeometry->clear();require(c.budget->used()==0,"stream last lease");target.release();return {{"staged",staged},{"resource_pending_preserved",true},{"resume_after_actual_completion",true}};
}
json completionBetweenDenialAndQuery(std::shared_ptr<NativeMetalCompletion> metal){
 NativeMetalTarget target(metal);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"race target");auto* surface=target.acquire().frame.surface;auto plan=safetyPlan();SkiaRenderCache c;c.budget=std::make_shared<resources::ResourceBudgetManager>();c.preparedGeometry=std::make_shared<PreparedGeometryCache>();c.begin(plan,&target,*surface,0);
 for(unsigned n=0;;++n){PreparationAllowance a;auto r=c.prepareBodies(*surface->getCanvas(),plan,a);if(r==SkiaRenderCache::Preparation::kReady)break;require(r==SkiaRenderCache::Preparation::kPending&&n<1024,"race body");}
 RenderPreparationBudget prefix;prefix.maxGroups=1;
 for(unsigned n=0;!c.hasPixels(plan.referenceDrawList.entries[1]);++n){PreparationAllowance a(prefix);auto r=c.prepare(*surface->getCanvas(),plan,prefix,nullptr,nullptr,&a);require(r!=SkiaRenderCache::Preparation::kRejected&&n<4096,"race completed material prefix");}
 auto before=TemporaryRetirementWaitProbe::state(c);auto epoch=c.budget->beginGpuEpoch(resources::resourceClassMask(resources::ResourceClass::kNavigation),0);require(bool(epoch),"race epoch");auto t=c.budget->reserve(resources::ResourceClass::kNavigation,96U*1024U*1024U-c.budget->used()-65536,true);require(t&&c.budget->endGpuEpoch(*epoch),"race held quota");c.budget->release(*t);
 unsigned denied=0;temporaryRetirementReserveDenied=[&]{++denied;require(c.budget->completeGpuEpoch(*epoch),"completion between denial and query");};sk_sp<SkSurface> output;resources::ResourceLease lease;
 bool ok=TemporaryRetirementWaitProbe::acquire(c,*surface->getCanvas(),output,lease);temporaryRetirementReserveDenied={};
 require(ok&&denied==1&&TemporaryRetirementWaitProbe::state(c)==before&&!c.stagedBodies()&&c.hasPixels(plan.referenceDrawList.entries[1]),"COMPLETION_BETWEEN_DENIAL_AND_QUERY_DESTROYED_PREPARATION");output.reset();lease.reset();c.clear();c.preparedGeometry->clear();require(c.budget->used()==0,"race cleanup");return {{"actual_first_reserve_failed",true},{"completion_before_query",true},{"bounded_actual_retry_success",true},{"state_preserved",true}};
}
#endif
json querySafety(){
 using resources::ResourceClass;using resources::ResourceBudgetManager;auto b=std::make_shared<ResourceBudgetManager>(resources::BudgetLimits{4096,8192});
 auto first=b->beginGpuEpoch(resources::resourceClassMask(ResourceClass::kScratch),0);auto one=b->reserve(ResourceClass::kScratch,4096,true);require(first&&one&&b->endGpuEpoch(*first),"first real epoch");
 auto second=b->beginGpuEpoch(resources::resourceClassMask(ResourceClass::kNavigation),0);auto two=b->reserve(ResourceClass::kNavigation,4096,true);require(second&&two&&b->endGpuEpoch(*second),"second real epoch");
 require(!b->reserve(ResourceClass::kScratch,4096,true)&&!(b->reserveAvailability(ResourceClass::kScratch,4096,true)==ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease),"live epochs mistaken for pending bytes");
 b->release(*one);b->release(*two);require((b->reserveAvailability(ResourceClass::kScratch,4096,true)==ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease),"released quota unavailable");
 require(b->completeGpuEpoch(*second)&&b->used()==8192&&!b->reserve(ResourceClass::kScratch,4096,true),"later completion released unordered prefix");
 require(b->completeGpuEpoch(*first)&&b->used()==0,"ordered completion did not release");auto ready=b->reserve(ResourceClass::kScratch,4096,true);require(bool(ready),"actual allocation after completion");b->release(*ready);
 require(!(b->reserveAvailability(ResourceClass::kScratch,8193,true)==ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease)&&!(b->reserveAvailability(ResourceClass::kCount,1,true)==ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease),"invalid request admitted for wait");
 auto closed=std::make_shared<ResourceBudgetManager>(resources::BudgetLimits{4096,8192});auto e=closed->beginGpuEpoch();auto t=closed->reserve(ResourceClass::kScratch,8192,true);require(e&&t&&closed->endGpuEpoch(*e),"closed setup");closed->release(*t);closed->close();require(!closed->reserve(ResourceClass::kScratch,1,true)&&!(closed->reserveAvailability(ResourceClass::kScratch,1,true)==ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease),"closed budget hid failure as wait");
 return {{"live_epochs_not_pending_bytes",true},{"out_of_order_no_early_quota",true},{"actual_reserve_after_ordered_completion",true},{"closed_invalid_oversize_not_wait",true}};
}
json completionSafety(){json rows=json::array();for(std::string mode:{"failed_submit","unknown_abandon","physical_loss"}){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{4096,8192});GpuResourceRetirement queue;auto service=std::make_shared<Completion>();auto ticket=queue.begin(b,service);require(bool(ticket),"ticket safety setup");ticket->expectSubmission();auto id=b->reserve(resources::ResourceClass::kScratch,4096,true);require(bool(id),"ticket lease");resources::ResourceLease lease(b,*id);ticket->end();lease.reset();
 if(mode=="failed_submit")ticket->submitted(false);else{ticket->submitted(true);service->flags->abandoned=true;if(mode=="physical_loss")service->flags->physicalLost=true;}
 ticket->finish();queue.service();
 if(mode=="physical_loss")require(b->gpuEpochRetired(ticket->epoch)&&!queue.blocked(),"physical loss did not recover quota");
 else require(!b->gpuEpochRetired(ticket->epoch)&&queue.blocked()&&!queue.pending()&&b->snapshot(resources::ResourceClass::kScratch).pendingRelease==4096,"terminal completion mistaken for qualified wait");
 rows.push_back({{"mode",mode},{"blocked",queue.blocked()},{"needs_service",queue.pending()},{"retired",b->gpuEpochRetired(ticket->epoch)}});b->close();queue.service();ticket.reset();require(b->used()==0,"terminal cleanup leaked");
 }return rows;}
}
int main(int argc,char**argv){try{
 if(argc==2&&std::string_view(argv[1])=="--raster"){
  // These two contracts use the real budget and retirement queue. Only the
  // completion service is synthetic, just as in the full Metal suite below.
  std::cout<<json{{"actual_Metal",false},{"query",querySafety()},{"completion",completionSafety()}}.dump()<<'\n';
  return 0;
 }
#if defined(__APPLE__)
 auto autorelease=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");auto d=MTLCreateSystemDefaultDevice(),q=message(d,"newCommandQueue");auto metal=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(d),sk_cfp<GrMTLHandle>(q)};metal->context=GrDirectContexts::MakeMetal(backend);require(bool(metal->context),"REQUIRED_ACTUAL_METAL_CONTEXT_UNAVAILABLE");
 canonicalTilePressure(metal);
 streamedHistory(metal);
 bodyAdmissionPressure(metal);
 json report={{"actual_Metal",true},{"resident",cachePressure(metal,"resident")},{"after_reclaim",cachePressure(metal,"reclaim_pending")},{"transient_stream",streamedTransientWait(metal,false)},{"canonical_staged",streamedTransientWait(metal,true)},{"completion_race",completionBetweenDenialAndQuery(metal)},{"query",querySafety()},{"completion",completionSafety()}};if(argc>1)std::ofstream(argv[1])<<report.dump(2)<<'\n';std::cout<<report.dump()<<'\n';metal.reset();message(autorelease,"drain");return 0;
#else
 return 2;
#endif
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
