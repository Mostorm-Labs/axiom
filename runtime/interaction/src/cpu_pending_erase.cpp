#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "cpu_pending_erase_state.hpp"
#include <array>
#include "partial_erase_geometry.hpp"
#include "erase_sweep_projection.hpp"
#include "pending_scene_preparation.hpp"
#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/foundation/internal/worker_status_metrics.hpp"
#include "canvas/render/cpu_candidate_executor.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
namespace canvas::interaction {
#if (defined(__EMSCRIPTEN_PTHREADS__) || defined(__APPLE__)) && defined(CANVAS_RENDER_HAS_SKIA)
#define AXIOM_THREADED_ERASE_CANDIDATES
struct ThreadedEraseBatch {
 struct Target {
  std::size_t index;
  RuntimeSceneRecord basis;
  std::shared_ptr<semantic::EraseMaskGeometry> geometry;
  std::shared_ptr<render::internal::CpuCandidateDecision> decision;
  bool lastInQuery;
 };
 std::shared_ptr<render::internal::CpuCandidateExecutor> executor;
 std::deque<Target> pending;
 std::size_t queries = 0;
 std::size_t next = 0;
};
#endif
namespace {
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
#if defined(__EMSCRIPTEN_PTHREADS__)
constexpr bool usePthreadCandidates = true;
#else
constexpr bool usePthreadCandidates = false;
#endif
#endif
constexpr std::size_t traceLimit=8193,traceCharge=traceLimit*sizeof(foundation::WorldPoint)+65536U;
constexpr std::size_t candidateBytes=sizeof(RuntimeSceneRecord)+sizeof(foundation::ObjectId)+sizeof(semantic::EraseMaskAddItem)+256U;
bool eligible(const RuntimeSceneRecord& record){
 if(record.kind!=semantic::ObjectKind::kVectorStroke&&record.kind!=semantic::ObjectKind::kDabStroke)return true;
 const auto* compact=std::get_if<semantic::CompactStrokeContent>(&record.content.get());
 if(!compact||record.kind!=semantic::ObjectKind::kVectorStroke||compact->stroke.config.algorithmVersion!=4||
    (compact->stroke.config.family!=foundation::InkFamily::kRound&&compact->stroke.config.family!=foundation::InkFamily::kMarker))return false;
 return partialEraseSimilarityScale(record.transform).has_value();
}
// The overall sweep box can contain most of a large board. Reject only
// separated, axis-aligned V4 sources whose scene bounds enclose their entire
// brush support. Keep the order, full trace and exact test for every survivor.
void pruneDistantContours(const RuntimeScene& scene, std::span<const foundation::WorldPoint> trace,
                          double radius, std::vector<foundation::ObjectId>& candidates) {
 if(trace.size()<3 || candidates.size()<64 || candidates.size()>4096)return;
 std::array<foundation::WorldRect,128> hulls;
 const auto stride=(trace.size()-1+hulls.size()-1)/hulls.size();
 std::size_t count=0;
 for(std::size_t i=0;i+1<trace.size();i+=stride){
  const auto hull=partialEraseWorldHull(trace.subspan(i,std::min(stride+1,trace.size()-i)),radius);
  if(!hull)return;
  hulls[count++]=*hull;
 }
 std::erase_if(candidates,[&](foundation::ObjectId id){
  const auto* record=scene.find(id);
  if(!record || record->kind!=semantic::ObjectKind::kVectorStroke ||
     record->transform!=semantic::Transform2D{} || !eligible(*record))return false;
  const auto& b=record->worldBounds;
  if(!b.isFiniteAndOrdered())return false;
  for(std::size_t i=0;i<count;++i){
   const auto& a=hulls[i];
   if(!(b.right<a.left || b.left>a.right || b.bottom<a.top || b.top>a.bottom))return false;
  }
  return true;
 });
}
bool sameEraseBasis(const RuntimeSceneRecord& current, const RuntimeSceneRecord& basis) {
 return current.objectId == basis.objectId && current.kind == basis.kind &&
        current.kindVersion == basis.kindVersion && current.content.shared() == basis.content.shared() &&
        current.transform == basis.transform && current.eraseMasks.storage() == basis.eraseMasks.storage();
}

#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
// Workers own only frozen geometry. The editing owner consumes each verdict at
// its original candidate index and routes unresolved candidates through Preparing.
const char* advanceThreadedErase(CpuPendingEraseState& state, CpuPendingEraseState::Intent& intent,
                                const RuntimeScene& scene, const auto& writable,
                                std::chrono::steady_clock::time_point deadline) {
 using Status = render::internal::LocalExactStatus;
 auto& batch = *intent.threaded;
 while (!batch.pending.empty() && std::chrono::steady_clock::now() < deadline) {
  auto& target = batch.pending.front();
  const auto status = target.decision->status();
  if (status == Status::kPending) break;
  const auto* current = scene.find(target.basis.objectId);
  if (!current || !sameEraseBasis(*current, target.basis) || !writable(current->objectId))
   return "PENDING_TARGET_BASIS_STALE";
  if (status == Status::kInvalid) return "CPU_PENDING_LOCAL_EXACT_INVALID";
  if (status == Status::kHit || status == Status::kMiss) {
   if (status == Status::kHit) {
    ++state.pthreadExactHits;
    intent.proofs.push_back(*current);
    intent.hitOrder.push_back(target.index);
    auto mask = target.geometry.use_count() == 1 ? std::move(*target.geometry) : *target.geometry;
    intent.hits.push_back(singleEraseHit(current->objectId,std::move(mask)));
   } else if (state.native) intent.nativeMisses.push_back(current->objectId);
   ++state.exactCalls;
   ++state.pthreadExactCandidates;
   intent.processed[target.index] = 1;
  }
  if (target.lastInQuery) --batch.queries;
  batch.pending.pop_front();
 }

 // A bounded window keeps the two lanes supplied across animation frames
 // without materializing the whole board's local queries on the input thread.
 while (batch.next < intent.candidates.size() &&
        batch.queries < render::internal::CpuCandidateExecutor::maxOutstanding &&
        std::chrono::steady_clock::now() < deadline) {
  const auto index = batch.next++;
  const auto* current = scene.find(intent.candidates[index]);
  if (!current) return "PENDING_TARGET_REMOVED";
  const bool ink = current->kind == semantic::ObjectKind::kVectorStroke ||
                   current->kind == semantic::ObjectKind::kDabStroke;
  const bool local = eligible(*current) && current->kind == semantic::ObjectKind::kVectorStroke;
  if (!ink || (!state.native && !local) || !writable(current->objectId)) continue;
  // The executor freezes its own input. Within the bounded outstanding
  // window, retain one conversion per pose until a hit needs its payload.
  std::shared_ptr<semantic::EraseMaskGeometry> geometry;
  for (const auto& pending : batch.pending) {
   if (pending.basis.transform == current->transform) { geometry = pending.geometry; break; }
  }
  if (!geometry) {
   auto localMask = partialEraseGeometry(intent.trace, current->transform, intent.radius);
   if (!localMask) return "PENDING_LOCAL_GEOMETRY_INVALID";
   geometry = std::make_shared<semantic::EraseMaskGeometry>(std::move(*localMask));
  }
  using Evaluation = render::internal::CpuCandidateExecutor::Evaluation;
  const auto evaluation = !state.native ? Evaluation::kLocal :
      local ? Evaluation::kLocalWithFullFallback : Evaluation::kFull;
  // Adjacent records in the same pose use exactly the same frozen local
  // query. Feed a bounded range per task instead of pacing each group of
  // sixteen *objects* on a separate display tick. Keep Web's local-only
  // scheduling and fallback path unchanged.
  using Executor = render::internal::CpuCandidateExecutor;
  std::array<Executor::Candidate, Executor::maxTargetsPerQuery> range{};
  range[0] = {current, evaluation, {}};
  std::size_t count = 1;
  while (state.native && count < range.size() && index + count < intent.candidates.size() &&
         std::chrono::steady_clock::now() < deadline) {
   const auto* next = scene.find(intent.candidates[index + count]);
   if (!next || next->transform != current->transform ||
       (next->kind != semantic::ObjectKind::kVectorStroke &&
        next->kind != semantic::ObjectKind::kDabStroke) || !writable(next->objectId)) break;
   const bool exact = next->kind == semantic::ObjectKind::kVectorStroke && eligible(*next);
   range[count++] = {next, exact ? Evaluation::kLocalWithFullFallback : Evaluation::kFull, {}};
  }
  if (batch.executor->submitQuery(std::span(range).first(count), *geometry)) {
   for (std::size_t i = 0; i < count; ++i) {
    if (geometry.use_count() > 1) ++state.geometryReuse;
    batch.pending.push_back({index + i, *range[i].record, geometry,
                             std::move(range[i].decision), i + 1 == count});
   }
   ++batch.queries;
   batch.next = index + count;
  } else if (!batch.pending.empty()) {
   // A large query can fill the byte quota before the task-count limit.
   // Retry once space returns before sending this target down the serial path.
   batch.next = index;
   break;
  }
 }
 if (batch.next == intent.candidates.size() && batch.pending.empty()) intent.threaded.reset();
 return nullptr;
}
#endif
bool hasLegacyStroke(const RuntimeScene& scene, std::uint64_t revision, CpuPendingEraseState& state) {
 // A denied grant can be retried on successive frames at the same scene revision.
 if (state.legacyStrokeRevision != revision) {
  const auto records = scene.records();
  state.hasLegacyStroke = !std::all_of(records.begin(), records.end(), eligible);
  state.legacyStrokeRevision = revision;
 }
 return state.hasLegacyStroke;
}
const char* phaseName(CpuPendingEraseState::Phase p){switch(p){
 case CpuPendingEraseState::Phase::Active:return "ActiveContact";
 case CpuPendingEraseState::Phase::Frozen:return "FrozenAwaitingPreparation";
 case CpuPendingEraseState::Phase::Preparing:return "PreparingLocalQuery";
 case CpuPendingEraseState::Phase::Waiting:return "WaitingWorker";
 case CpuPendingEraseState::Phase::Confirming:return "OwnerExactConfirmation";
 case CpuPendingEraseState::Phase::ExactReady:return "OwnerExactReady";
 case CpuPendingEraseState::Phase::Ready:return "ReadyToApply";
 case CpuPendingEraseState::Phase::CommitPreparing:return "PreparingAtomicCommit";
 }return "Invalid";}
}
bool CanvasEditingRuntime::bindCpuPendingExecutor(std::array<std::uint64_t,4> basis,std::uint64_t executor)noexcept{
#if defined(AXIOM_CPU_PENDING_ERASE)
 if(cpuPending_&&cpuPending_->native)return false;
 return bindPendingErase(basis, executor);
#else
 (void)basis;(void)executor;return false;
#endif
}
void CanvasEditingRuntime::enableNativePendingErase(std::array<std::uint64_t,4> basis) noexcept {
#if defined(__APPLE__) && defined(CANVAS_RENDER_HAS_SKIA)
 const auto* provider = activeSurfaceProvider();
 if (!cpuPending_ && provider && provider->describe().backend == render::RenderTargetBackend::kMetal &&
     bindPendingErase(basis, 1))
  cpuPending_->native = true;
#else
 (void)basis;
#endif
}
bool CanvasEditingRuntime::bindPendingErase(std::array<std::uint64_t,4> basis,std::uint64_t executor)noexcept{
 if(closed_||publicationCallbackActive_||std::this_thread::get_id()!=ownerThread_||!executor||!basis[0]||!basis[1]||(!basis[2]&&!basis[3]))return false;
 std::array<std::uint64_t,2> doc{};for(unsigned i=0;i<16;++i)doc[i/8]|=std::uint64_t(documentId_.value().bytes[i])<<((i%8)*8);
 if(doc[0]!=basis[2]||doc[1]!=basis[3]||displayOwner_!=basis[0])return false;
 if(cpuPending_){
  if(basis!=cpuPending_->basis||executor<=cpuPending_->executor)return false;
  // An ended executor can be rebound only between owner requests; accepted
  // queued intents retain their own original trace/payload lease identities.
  if(cpuPending_->requestOwner())return false;
  if(const auto* head=cpuPending_->head();head&&head->phase==CpuPendingEraseState::Phase::Confirming)return false;
 }
 try{
  if(!cpuPending_){
   auto metadata=skiaRenderer_.reserveCpuPendingMetadata(65536);
   if(!metadata)return false;
   auto state=std::make_shared<CpuPendingEraseState>();
   state->limit=skiaRenderer_.renderCacheOptions().pendingLimit();
   state->metadata=std::move(*metadata);
   state->terminals.reserve(64);
   state->jobLedger.reserve(128);
   cpuPending_=std::move(state);
  }
  cpuPending_->basis=basis;cpuPending_->executor=executor;cpuPending_->enabled=true;
  cpuPending_->executorSuspended=false;skiaRenderer_.setCpuPendingPreparation(true);return true;
 }catch(...){return false;}
}
bool CanvasEditingRuntime::cpuPendingBusy()const noexcept{return cpuPending_&&cpuPending_->head();}
bool CanvasEditingRuntime::competingCanonicalAdmission()const noexcept{return canonicalWriteAdmission()&&(!cpuPendingBusy()||(cpuPending_&&cpuPending_->headApplying));}
CpuPendingEraseFacts CanvasEditingRuntime::cpuPendingFacts()const noexcept{
 AXIOM_WORKER_STATUS_ADD(facts,1);
 CpuPendingEraseFacts f;
#if defined(AXIOM_CPU_PENDING_ERASE)
 f.capability=true;
#endif
 if(!cpuPending_)return f;
 f.capability=true;
 AXIOM_WORKER_STATUS_ADD(terminalRows,cpuPending_->terminals.size());
 AXIOM_WORKER_STATUS_ADD(jobRows,cpuPending_->jobLedger.size());
 const auto& s=*cpuPending_;f.enabled=s.enabled;f.suspended=s.executorSuspended;const auto work=skiaRenderer_.renderCacheWork().maskHistory;f.newQueryUnions=work.queryUnionOps;f.historyUnions=work.historyUnionOps;f.retainedPathBytes=work.retainedBytes;f.finishedImports=work.finishedImports;f.finishedHits=work.finishedHits;f.admitted=s.admitted;f.committed=s.committed;f.failed=s.failed;f.noops=s.noops;f.error=s.error;f.targetPrepareNs=s.targetPrepareNs;f.sceneStampPrepareNs=s.sceneStampPrepareNs;f.historyPrepareNs=s.historyPrepareNs;f.publicationPrepareNs=s.publicationPrepareNs;f.publishNs=s.publishNs;f.maximumCommitStageNs=s.maximumCommitStageNs;f.allUnionSteps=s.allUnionSteps;f.preparedBeforeUp=s.preparedBeforeUp;f.suffixAfterUp=s.suffixAfterUp;f.checkpointBytes=s.checkpointBytes;f.jobs=s.jobs;f.geometryReuse=s.geometryReuse;f.exactCalls=s.exactCalls;f.opportunities=s.opportunities;f.maxOwnerNs=s.maxOwnerNs;f.maxExactNs=s.maxExactNs;f.prepareNs=s.prepareNs;f.importNs=s.importNs;f.exactNs=s.exactNs;f.commitNs=s.commitNs;f.workerWaitNs=s.workerWaitNs;f.terminals=s.terminals;f.jobLedger=s.jobLedger;
 for(const auto& p:s.slots)if(p){++f.reserved;if(p->serial)++f.pending;}
 f.pthreadExactCandidates=s.pthreadExactCandidates;f.pthreadExactHits=s.pthreadExactHits;
 if(const auto* p=s.requestOwner()?s.requestOwner():s.head()){f.head=p->serial;f.historyJob=p->historyJob;f.job=p->identity[5];f.token=p->identity;f.state=phaseName(p->phase);f.requestReady=p->phase==CpuPendingEraseState::Phase::Waiting&&!p->requestTaken;}
 return f;
}
CpuPendingEraseStatus CanvasEditingRuntime::cpuPendingStatus()const noexcept{
 AXIOM_WORKER_STATUS_ADD(status,1);
 CpuPendingEraseStatus value;
#if defined(AXIOM_CPU_PENDING_ERASE)
 value.capability=true;
#endif
 if(!cpuPending_)return value;
 value.capability=true;
 const auto& s=*cpuPending_;value.enabled=s.enabled;value.suspended=s.executorSuspended;value.failed=s.failed;value.error=s.error;
 for(const auto& slot:s.slots)if(slot){++value.reserved;if(slot->serial)++value.pending;}
 const auto* p=s.requestOwner();if(!p)p=s.head();
 if(p){value.head=p->serial;value.token=p->identity;value.state=phaseName(p->phase);value.requestReady=p->phase==CpuPendingEraseState::Phase::Waiting&&!p->requestTaken;}
 return value;
}
std::optional<CpuPendingEraseTerminal> CanvasEditingRuntime::cpuPendingTerminal(std::uint64_t serial)const noexcept{
 AXIOM_WORKER_STATUS_ADD(terminalQueries,1);
 if(cpuPending_)for(const auto& terminal:cpuPending_->terminals)if(terminal.serial==serial){
  AXIOM_WORKER_STATUS_ADD(terminalCopies,1);return terminal;}
 return std::nullopt;
}
void CanvasEditingRuntime::suspendCpuPendingExecutor()noexcept{if(cpuPending_)cpuPending_->executorSuspended=true;}
void CanvasEditingRuntime::failCpuPendingExecutor()noexcept{
 if(cpuPending_){cpuPending_->unavailable=true;cpuPending_->executorSuspended=false;cpuPending_->error="CPU_PENDING_EXECUTOR_UNAVAILABLE";}
}
bool CanvasEditingRuntime::reserveCpuPendingContact(std::uint64_t session,double radius,
 const std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash>* allowed,bool objectErase)noexcept{
 if(!cpuPending_||!cpuPending_->enabled||(toolMode_!=ToolMode::kPartialEraser&&!allowed))return true;
 if(allowed&&allowed->size()>4096)return false;
 if(pendingHistoryBarrier())return false;
 if(cpuPending_->unavailable)return false;
 cpuPending_->error.clear();
 if(!sceneCoordinator_)return false;
 if(cpuPending_->nextActive==UINT64_MAX||cpuPending_->nextSerial>=(std::uint64_t{1}<<63)-1)return false;
 auto slot=cpuPending_->vacantSlot();
 if(slot==cpuPending_->slots.end())return false;
 // A contact using the original immediate path must not be overtaken by
 // another erase that seals before it. This is only needed on overlapping contacts.
 for (const auto& [otherSession, trace] : eraserTraces_) {
  if (otherSession == session) continue;
  if (std::none_of(cpuPending_->slots.begin(), cpuPending_->slots.end(),
                   [&](const auto& p) { return p && p->session == otherSession; }))
   return !cpuPendingBusy();
 }
 const auto candidateCapacity=std::min<std::size_t>(4096,sceneCoordinator_->runtimeScene().records().size()+8);
 const auto metadata=candidateCapacity*candidateBytes;
 const auto transport = cpuPending_->native ? 0U : 3U*1048576U;
 const auto grant=reserveCpuWorkerGrant(cpuPending_->executor,traceCharge+metadata+transport+(allowed?allowed->size()*sizeof(foundation::ObjectId):0));if (!grant) {
  if(cpuPending_->native)return false;
  return std::none_of(cpuPending_->slots.begin(), cpuPending_->slots.end(), [](const auto& p) { return bool(p); }) &&
         hasLegacyStroke(sceneCoordinator_->runtimeScene(), sceneRevision(), *cpuPending_);
 }
 try{
  auto p=std::make_unique<CpuPendingEraseState::Intent>();p->activeSerial=++cpuPending_->nextActive;p->session=session;p->key=displayInputKey_;p->radius=radius>0?radius:eraserDiameterLogicalPx_*.5;p->traceGrant=grant;p->grantExecutor=cpuPending_->executor;p->candidateCapacity=candidateCapacity;
  p->objectErase=objectErase;
  if(allowed){p->restrictTargets=true;p->permissionRevision=multiSelectionPermissionRevision_;p->allowedTargets.assign(allowed->begin(),allowed->end());}
  eraserTraces_.at(session).reserve(traceLimit);*slot=std::move(p);return true;
 }catch(...){(void)releaseCpuWorkerGrant(cpuPending_->executor,grant);return false;}
}
void CanvasEditingRuntime::cancelCpuPendingContact(std::uint64_t session)noexcept{
 if(!cpuPending_)return;
 for(auto& p:cpuPending_->slots)if(p&&p->session==session&&!p->serial){
  if(p->activeJob){p->activeCancelled=true;return;}
  const auto token=p->traceGrant,executor=p->grantExecutor;p.reset();(void)releaseCpuWorkerGrant(executor,token);return;
 }
}
// Camera feedback can already be on the canvas while its exact replacement
// is still pending. Never pair a pen preview with an unsubmitted camera.
bool CanvasEditingRuntime::eraseAtSubmittedViewport() const noexcept {
  if (!navigationExactPreparation_ || viewportGestureClaimed() || !previewProvider_ ||
      previewProvider_->describe().backend != render::RenderTargetBackend::kWebGL2 ||
      navigationCameraGeneration_ != cameraGeneration() || !viewportController_) return false;
  const auto& camera = viewportController_->state();
  const render::WorldToViewAffine current{camera.scale, 0, 0, camera.scale,
                                         camera.translationX, camera.translationY};
  return submittedViewport_ == current && (!presentedBrushViewport_ || *presentedBrushViewport_ == current);
}

render::TransientDisplayIdentity CanvasEditingRuntime::eraseDisplayIdentity()const noexcept{
 render::TransientDisplayIdentity out;if(!cpuPending_)return out;
 // Every occupied slot can contribute a distinct sweep to the same frame.
 // Never publish a partial identity when the pending storage changes.
 static_assert(std::tuple_size_v<decltype(cpuPending_->slots)> ==
               std::tuple_size_v<decltype(out.contributions)>);
 out.owner=cpuPending_;out.revision=cpuPending_->revision;
 out.submittedNavigation=eraseAtSubmittedViewport();
 std::array<const CpuPendingEraseState::Intent*,
            std::tuple_size_v<decltype(out.contributions)>> brushes{};
 std::size_t brushCount=0;
 std::uint64_t lastErase=0;
 bool live=false;
 for(const auto& p:cpuPending_->slots)if(p){
  if(p->kind==CpuPendingEraseState::Kind::Brush){
   // A suffix of sealed root strokes can stay above the erase surface.
   // Slots are recycled, so slot position does not establish paint order.
   if(!p->serial || p->platformPresentedInk || p->creates.size()!=1 ||
      p->creates.front().placement.parent_id)return {};
   brushes[brushCount++]=p.get();
   continue;
  }
  if(p->kind!=CpuPendingEraseState::Kind::Erase)return {};
  live|=!p->serial;
  lastErase=std::max(lastErase,p->serial);
  const auto active=eraserTraces_.find(p->session);
  const auto samples=p->serial?p->trace.size():active!=eraserTraces_.end()?active->second.size():0;
  if(samples){
   if(out.contributionCount>=out.contributions.size())return {};
   out.contributions[out.contributionCount++]={p->activeSerial,samples};
  }
 }
 if(brushCount){
  if(live || !lastErase || !platformPresentationDeferred_ ||
     (navigationActive_ && !out.submittedNavigation))return {};
  std::sort(brushes.begin(),brushes.begin()+brushCount,
            [](const auto* a,const auto* b){return a->serial<b->serial;});
  std::lock_guard lock(previewStateMutex_);
  if(!previewActive() || !previewProvider_ || previewDisplayDirty_ ||
     previewProvider_->describe().backend!=render::RenderTargetBackend::kWebGL2)return {};
  const auto& state=previewController_->state();
  if(state.dirty || !state.contentRevision || state.platformQualifiedRevision!=state.contentRevision ||
     state.generation!=previewProvider_->generation())return {};
  const auto& contours=previewController_->geometry().contours;
  auto next=contours.begin();
  auto previous=lastErase;
  for(std::size_t i=0;i<brushCount;++i){
   const auto& brush=*brushes[i];
   if(brush.serial<=previous)return {};
   previous=brush.serial;
   // Match every stroke in order on the same qualified preview revision.
   // A missing contour or a later eraser requires the regular composite.
   next=std::find_if(next,contours.end(),[&](const auto& c){return c.session==brush.session;});
   if(next==contours.end() || (next->outline.empty() && next->dabs.empty() &&
      !next->compactChunks && (!next->roundStroke || next->roundStroke->points.empty())))return {};
   ++next;
  }
 }
 std::sort(out.contributions.begin(),out.contributions.begin()+out.contributionCount,[](const auto& a,const auto& b){return a.session<b.session;});
 return out;
}
bool CanvasEditingRuntime::freezeCpuPendingContact(std::uint64_t session)noexcept{
 if(!cpuPending_)return false;
 for(auto& p:cpuPending_->slots)if(p&&p->session==session&&!p->serial){
  const auto it=eraserTraces_.find(session);if(it==eraserTraces_.end()||it->second.empty()||cpuPending_->nextSerial==UINT64_MAX)return false;
  p->trace=std::move(it->second);
  p->frozenWorldHull = partialEraseWorldHull(p->trace, p->radius);
  p->serial=++cpuPending_->nextSerial;++cpuPending_->revision;cpuPending_->lastAdmitted=p->serial;if(!p->activeJob)p->phase=CpuPendingEraseState::Phase::Frozen;++cpuPending_->admitted;
  eraserTraces_.erase(it);eraserPreviewRevisions_.erase(session);transientOverlayDirty_=true;canonicalPresentationDirty_=true;return true;
 }
 return false;
}
std::vector<std::uint8_t> CanvasEditingRuntime::takeCpuPendingRequest()noexcept{
 if(!cpuPending_||closed_||std::this_thread::get_id()!=ownerThread_||publicationCallbackActive_)return {};
 auto* p=cpuPending_->requestOwner();if(!p||p->phase!=CpuPendingEraseState::Phase::Waiting||p->requestTaken)return {};
 p->requestTaken=true;p->requestedAt=std::chrono::steady_clock::now();return std::move(p->request);
}
bool CanvasEditingRuntime::queueCpuPendingCompletion(std::array<std::uint64_t,8> token,
    std::span<const std::uint8_t> bytes,bool success,std::uint32_t continuationUs)noexcept{
 if(!cpuPending_||closed_||std::this_thread::get_id()!=ownerThread_||publicationCallbackActive_)return false;
 auto* p=cpuPending_->requestOwner();if(!p||p->phase!=CpuPendingEraseState::Phase::Waiting||!p->requestTaken||p->completion||p->identity!=token||bytes.size()>1048576)return false;
 try{p->response.assign(bytes.begin(),bytes.end());p->success=success;p->completion=true;
  for(auto& j:cpuPending_->jobLedger)if(j.token==token){j.returnedNs=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();j.outputBytes=bytes.size();j.status=success?"Returned":"Failed";cpuPending_->workerWaitNs+=j.returnedNs-j.issuedNs;break;}
 }catch(...){p->success=false;p->completion=true;return false;}
 // A Web completion can unlock the next piece of the same frozen erase.
 // Defer publication, unrelated intents and all presentation to the owner pump.
 if(continuationUs&&success&&p->serial&&!p->activeJob&&p==cpuPending_->head()&&
    !cpuPending_->native&&!cpuPending_->executorSuspended&&cpuPending_->enabled){
  const auto began=std::chrono::steady_clock::now();
  advanceCpuPendingErases(began,std::chrono::microseconds(std::min(continuationUs,2000U)),p->serial);
  const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began);
  cpuPending_->maxOwnerNs=std::max(cpuPending_->maxOwnerNs,std::uint64_t(ns.count()));
 }
 return true;
}
void CanvasEditingRuntime::serviceCpuActivePrefixes(std::chrono::steady_clock::time_point began)noexcept{
 // Active input is retained, never eagerly expanded to sixteen complete union
 // paths. The frozen decision job validates and requests only relevant ranges.
 // Preserve the legacy completion drain below for an already issued job.
 if(cpuPending_&&!cpuPending_->requestOwner()){
  // Prepare only the immutable input/index while contact is active. No global
  // union job is launched ahead of a target decision.
  return;
 }
 if(!cpuPending_||!cpuPending_->enabled||!canonicalWriteAdmission()||!sceneCoordinator_)return;
 auto& state=*cpuPending_;
 try{
  for(auto& slot:state.slots)if(slot&&slot->activeJob){
   auto& p=*slot;
   if(!p.completion&&p.requestTaken&&std::chrono::steady_clock::now()-p.requestedAt>std::chrono::seconds(30)){p.completion=true;p.success=false;}
   if(!p.completion)return;
   if(p.activeCancelled){const auto trace=p.traceGrant,transport=p.transportGrant,executor=p.grantExecutor,transportExecutor=p.transportExecutor;slot.reset();(void)releaseCpuWorkerGrant(executor,trace);if(transport)(void)releaseCpuWorkerGrant(transportExecutor,transport);continue;}
   const auto pin=p.success?skiaRenderer_.importCpuPendingPath(p.jobGeometry,p.response,p.identity):render::SkiaRenderer::CpuPathPin{};
   for(auto& j:state.jobLedger)if(j.token==p.identity){j.status=pin?"Ready":"Rejected";break;}
   if(pin&&p.activeTarget<p.prefixes.size()){
    auto& prefix=p.prefixes[p.activeTarget];prefix.geometry=std::move(p.jobGeometry);prefix.pin=pin;
    const auto count=std::get<semantic::SweptCircleMask>(prefix.geometry).segments.size();
    if(!p.serial)state.preparedBeforeUp+=count-p.jobPrefix;
   }
   std::vector<std::uint8_t>{}.swap(p.response);p.completion=false;p.activeJob=false;p.phase=p.serial?CpuPendingEraseState::Phase::Frozen:CpuPendingEraseState::Phase::Active;
   (void)releaseCpuWorkerGrant(p.transportExecutor,p.transportGrant);p.transportGrant=0;
   if(!pin){state.error="ACTIVE_PREFIX_FAILED";return;}
   return;
  }
  if(state.unavailable||state.executorSuspended||state.requestOwner()||state.head()||std::chrono::steady_clock::now()-began>=std::chrono::microseconds(8000))return;
  for(auto& slot:state.slots)if(slot&&!slot->serial&&!slot->activeJob&&slot->kind==CpuPendingEraseState::Kind::Erase){
   auto& p=*slot;const auto trace=eraserTraces_.find(p.session);if(trace==eraserTraces_.end()||trace->second.size()<2)continue;
   if(!p.prefixMetadata){auto lease=skiaRenderer_.reserveCpuPendingMetadata(16U*(2U*8192U*sizeof(semantic::EraseCubicSegment)+65536U));if(!lease)return;p.prefixMetadata=std::move(*lease);p.prefixes.reserve(16);}
   if(p.prefixes.empty()){
    // Query only the active trace envelope; newly exposed candidates join later.
    double l=trace->second.front().x,r=l,t=trace->second.front().y,b=t;
    for(const auto& v:trace->second){l=std::min(l,double(v.x));r=std::max(r,double(v.x));t=std::min(t,double(v.y));b=std::max(b,double(v.y));}
    auto found=runtimeSceneHost_->query(canvas::SceneQuery{{float(l-p.radius),float(t-p.radius),float(r+p.radius),float(b+p.radius)}});if(!found)return;
    for(auto id:found.value().backToFront){const auto* record=sceneCoordinator_->runtimeScene().find(id);if(!p.admits(id)||!record||!eligible(*record)||!std::holds_alternative<semantic::CompactStrokeContent>(record->content.get()))continue;if(p.prefixes.size()==16)break;CpuPendingEraseState::Intent::Prefix prefix;prefix.object=id;prefix.transform=record->transform;p.prefixes.push_back(std::move(prefix));}
   }
   for(std::size_t n=0;n<p.prefixes.size();++n){
    if(std::chrono::steady_clock::now()-began>=std::chrono::microseconds(8000))return;
    const auto index=p.nextPrefix++%p.prefixes.size();auto& prefix=p.prefixes[index];const auto* record=sceneCoordinator_->runtimeScene().find(prefix.object);if(!record||record->transform!=prefix.transform)continue;
    auto& segments=prefix.input.segments;
    for(unsigned steps=0;segments.size()+1<trace->second.size()&&steps<4096;++steps){
     if(std::chrono::steady_clock::now()-began>=std::chrono::microseconds(8000))return;
     const auto at=segments.size();auto segment=partialEraseSimilaritySegment(trace->second[at],trace->second[at+1],prefix.transform,p.radius);if(!segment)return;segments.push_back(*segment);
    }
    semantic::EraseMaskGeometry geometry=prefix.input;
    if(prefix.pin&&prefix.geometry==geometry)continue;
    if(auto ready=skiaRenderer_.lookupCpuPendingPath(geometry)){prefix.geometry=std::move(geometry);prefix.pin=std::move(ready);continue;}
    if(state.nextJob==UINT64_MAX)return;
    p.identity={state.basis[0],state.basis[1],state.basis[2],state.basis[3],state.executor,++state.nextJob,1,p.session};
    p.transportExecutor=state.executor; // Native envelope is already reserved at Down.
    p.jobGeometry=std::move(geometry);p.request=skiaRenderer_.encodeCpuPendingContinuation(p.jobGeometry,p.identity,prefix.geometry,prefix.pin,&p.jobPrefix);
    if(p.request.empty()){(void)releaseCpuWorkerGrant(p.transportExecutor,p.transportGrant);p.transportGrant=0;return;}
    state.checkpointBytes+=p.request.size();state.allUnionSteps+=std::get<semantic::SweptCircleMask>(p.jobGeometry).segments.size()-p.jobPrefix;p.activeTarget=index;p.activeJob=true;p.requestTaken=false;p.historyJob=false;p.phase=CpuPendingEraseState::Phase::Waiting;
    if(state.jobLedger.size()==128)state.jobLedger.erase(state.jobLedger.begin());state.jobLedger.push_back({p.identity,false,p.request.size(),0,std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()),0,0,"ActivePrefix"});++state.jobs;++p.jobCount;return;
   }
  }
 }catch(...){state.error="ACTIVE_PREFIX_PREPARATION_FAILED";}
}
bool CanvasEditingRuntime::offerQueuedBrushPreview() noexcept {
  if (!cpuPending_ || !platformPresentationDeferred_ || !previewActive() ||
      !previewRenderState().dirty || !previewProvider_ ||
      previewProvider_->describe().backend != render::RenderTargetBackend::kWebGL2 ||
      (navigationActive_ && !eraseAtSubmittedViewport()) ||
      !brushSessions_.empty() || !eraserTraces_.empty()) return false;

  using Kind = CpuPendingEraseState::Kind;
  auto* head = cpuPending_->head();
  if (!head || head->kind != Kind::Erase || head->previewOffered ||
      head->phase != CpuPendingEraseState::Phase::Frozen) return false;
  std::uint64_t lastErase = 0, firstBrush = UINT64_MAX;
  for (const auto& intent : cpuPending_->slots) {
    if (!intent) continue;
    if (!intent->serial) return false;
    if (intent->kind == Kind::Erase && !intent->objectErase && !intent->restrictTargets)
      lastErase = std::max(lastErase, intent->serial);
    else if (intent->kind == Kind::Brush && !intent->platformPresentedInk &&
             intent->creates.size() == 1 && !intent->creates.front().placement.parent_id)
      firstBrush = std::min(firstBrush, intent->serial);
    else return false;
  }
  // The entire suffix is above the erased scene. Give the existing overlay
  // one opportunity before a potentially synchronous capacity fallback.
  // A failed preview or a second input cannot starve this FIFO head.
  if (firstBrush == UINT64_MAX || firstBrush <= lastErase) return false;
  head->previewOffered = true;
  return true;
}

void CanvasEditingRuntime::serviceCpuPendingErases()noexcept{
 if(!editingAllowed())return;
 if(cpuPending_&&cpuPending_->enabled){
  // A queued brush commits through servicePendingLocalHead and returns
  // before erase preparation. Charging that commit and frame setup to
  // coverage can leave just one tile per retry during continuous input.
  // Keep sharing the slice with selection, active jobs and other intents.
  const auto* head=cpuPending_->head();
  skiaRenderer_.beginCpuPendingOpportunity(pendingRegionSelection_.has_value() ||
      (head && head->kind!=CpuPendingEraseState::Kind::Brush) || cpuPending_->requestOwner());
 }
 const auto began=std::chrono::steady_clock::now();
 struct OwnerTurn {std::shared_ptr<CpuPendingEraseState> state;std::chrono::steady_clock::time_point began;
 ~OwnerTurn(){if(state)state->maxOwnerNs=std::max(state->maxOwnerNs,std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began).count()));}} turn{cpuPending_,began};
 servicePendingRegionSelection();
 serviceCpuActivePrefixes(began);
 if(cpuPending_&&cpuPending_->requestOwner()&&cpuPending_->requestOwner()->activeJob)return;
 if(servicePendingLocalHead())return;
 advanceCpuPendingErases(began,std::chrono::microseconds(8000),0);
}
void CanvasEditingRuntime::advanceCpuPendingErases(std::chrono::steady_clock::time_point began,
    std::chrono::microseconds allowance,std::uint64_t continuationSerial)noexcept{
 using Phase=CpuPendingEraseState::Phase;
 for(unsigned step=0;step<4096&&cpuPendingBusy();++step){
  if(std::chrono::steady_clock::now()-began>=allowance)break;
  auto* before=cpuPending_->head();const auto serial=before->serial,job=before->identity[5];
  if(continuationSerial&&(serial!=continuationSerial||before->kind!=CpuPendingEraseState::Kind::Erase||
      before->fullFallback||(before->phase!=Phase::Waiting&&before->phase!=Phase::Confirming&&
      before->phase!=Phase::ExactReady&&before->phase!=Phase::Preparing)))break;
  AXIOM_FRAME_TIMING_SET(pending_serial,serial);
  AXIOM_FRAME_TIMING_SET(pending_phase,static_cast<unsigned>(before->phase));
  const auto phase=before->phase;const auto next=before->next,reuse=before->reuseScan;
  const auto preparation=before->preparationProgress();
  if(!continuationSerial&&servicePendingLocalHead())return;
  serviceCpuPendingEraseStep(began,allowance,continuationSerial!=0);
  const auto* after=cpuPending_->head();
  if(after&&after->serial==serial&&after->identity[5]==job&&after->phase==phase&&after->next==next&&after->reuseScan==reuse&&after->preparationProgress()==preparation)break;
  if(after&&after->phase==CpuPendingEraseState::Phase::Waiting&&!after->completion)break;
 }
}
void CanvasEditingRuntime::serviceCpuPendingEraseStep(std::chrono::steady_clock::time_point began,
    std::chrono::microseconds allowance,bool continuation)noexcept{
 if(!cpuPending_||!cpuPendingBusy()||!canonicalWriteAdmission()||!recoverHistoryScene())return;
 auto& state=*cpuPending_;auto* p=state.head();
 ++state.opportunities;
 struct Timed {CpuPendingEraseState& s;CpuPendingEraseState::Phase phase;std::chrono::steady_clock::time_point start;
 ~Timed(){const auto ns=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count());if(phase==CpuPendingEraseState::Phase::Frozen||phase==CpuPendingEraseState::Phase::Preparing)s.prepareNs+=ns;else if(phase==CpuPendingEraseState::Phase::CommitPreparing)s.commitNs+=ns;}} timing{state,p->phase,std::chrono::steady_clock::now()};
 const auto exact=[&](const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& geometry){
  const auto at=std::chrono::steady_clock::now();++state.exactCalls;
  const auto hit=skiaRenderer_.confirmCpuPendingErase(record,geometry,p->currentPath);
  const auto ns=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-at).count());state.exactNs+=ns;state.maxExactNs=std::max(state.maxExactNs,ns);return hit;
 };
 const auto retire=[&](bool failure, bool committed = false){
  if(state.native) skiaRenderer_.discardEraseOverview();
  if(p->publicationPrepared&&localOperationSink_)localOperationSink_->abortPreparedPublication();
  if(failure){failPendingDependents(p->serial);++state.failed;cancelDisplay(p->session,DisplayKind::kErase);}
  if(state.terminals.size()==64)state.terminals.erase(state.terminals.begin());
  const auto stamp=canonicalCommitFence();
  ++state.revision;
  state.terminals.push_back({p->serial,p->session,p->jobCount,
      committed?stamp.ordinal.value():0,p->identity,
      failure?"Failed":committed?"Committed":"NoOp",semanticGeneration_.current().value()});
  const auto traceToken=p->traceGrant,payloadToken=p->payloadGrant,transportToken=p->transportGrant;
  const auto traceExecutor=p->grantExecutor,payloadExecutor=p->payloadExecutor,transportExecutor=p->transportExecutor;
  // Destroy every task-local allocation/pin before returning its grant.
  if(p->kind==CpuPendingEraseState::Kind::Erase)liveErasePreview_.reset();
  for(auto& slot:state.slots)if(slot.get()==p){slot.reset();break;}
  (void)releaseCpuWorkerGrant(traceExecutor,traceToken);
  if(payloadToken)(void)releaseCpuWorkerGrant(payloadExecutor,payloadToken);
  if(transportToken)(void)releaseCpuWorkerGrant(transportExecutor,transportToken);
  transientOverlayDirty_=true;canonicalPresentationDirty_=true;
 };
 try{
  if(p->restrictTargets && (!multiSelectionPermissionAllowed_ || p->permissionRevision!=multiSelectionPermissionRevision_)) {
    state.error="PENDING_PERMISSION_CHANGED";retire(true);return;
  }
  if(state.unavailable){state.error="CPU_PENDING_EXECUTOR_UNAVAILABLE";retire(true);return;}
  const auto projectionForHead = [&] {
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
   constexpr std::size_t candidates = 0; // Thread batches retain the complete query.
#else
   const auto candidates = state.native ? 0 : p->candidates.size();
#endif
   return EraseSweepProjection(p->trace, p->radius, candidates);
  };
  if(p->phase==CpuPendingEraseState::Phase::Frozen){
   double l=p->trace.front().x,r=l,t=p->trace.front().y,b=t;
   for(const auto& v:p->trace){l=std::min(l,double(v.x));r=std::max(r,double(v.x));t=std::min(t,double(v.y));b=std::max(b,double(v.y));}
   // Bounded broad-phase/result/proof metadata is charged before query can
   // allocate. The larger canonical operation payload is separately reserved
   // once the exact candidate cardinality is known, before geometry building.
   // Query metadata was admitted at Down. If the worker's structural limits
   // or quota exclude a previously supported erase, use the established
   // exact commit path at the queue head with the radius frozen at Down.
   const auto fallbackForCapacity = [&] {
    if (!state.native && !hasLegacyStroke(sceneCoordinator_->runtimeScene(), sceneRevision(), state)) return false;
    bool protectedHit = false;
    auto items = partialEraseTargets(p->trace, p->radius, true, false, &protectedHit, nullptr, p->objectErase);
    if (items && p->restrictTargets) std::erase_if(*items,[&](const auto& item){return !p->admits(item.object_id);});
    const bool hasHits = items && !items->empty();
    if (hasHits && !protectedHit && !p->restrictTargets && !p->objectErase && platformPresentationDeferred_)
     if (auto* display = findDisplay(p->session, DisplayKind::kErase))
      display->sweepTargets = items->size();
    state.headApplying = true;
    const bool ok = items && commitEraseItems(p->session, std::move(*items), p->objectErase);
    state.headApplying = false;
    if (!ok) state.error = "PENDING_CAPACITY_FALLBACK_FAILED";
    else if (hasHits) ++state.committed;
    else ++state.noops;
    retire(!ok, ok && hasHits);
    return true;
   };
   if(p->candidates.empty()){
    const auto required=std::min<std::size_t>(4096,sceneCoordinator_->runtimeScene().records().size());
    if(required>p->candidateCapacity){auto extra=skiaRenderer_.reserveCpuPendingMetadata((required-p->candidateCapacity)*candidateBytes);if(!extra){fallbackForCapacity();return;}p->candidateMetadata=std::move(*extra);p->candidateCapacity=required;}
    const auto found=runtimeSceneHost_->query(canvas::SceneQuery{{float(l-p->radius),float(t-p->radius),float(r+p->radius),float(b+p->radius)}});
    if(!found){state.error="PENDING_SCENE_QUERY_FAILED";retire(true);return;}
    p->candidates=found.value().backToFront;
    if(p->restrictTargets)std::erase_if(p->candidates,[&](const auto id){return !p->admits(id);});
    // Native navigation proves every original candidate as a hit or miss.
    if(!state.native)
     pruneDistantContours(sceneCoordinator_->runtimeScene(),p->trace,p->radius,p->candidates);
    p->candidateSceneRevision=sceneRevision();
   }
   if (p->candidates.size() > 4096) {
    // The worker cannot carry this many targets. During a following
    // contact bound the synchronous fallback's exact tests and identity
    // allocation by the existing owner deadline. Never keep a full
    // oversized operation across turns or change the worker protocol.
    const auto count = p->candidates.size();
    // Only time-slice across a later contact on a settled camera.
    // Otherwise the exact commit can land in the middle of a projected
    // gesture while the renderer cannot yet show any new cuts. A query
    // already in progress keeps its frozen basis through a later pan.
    const auto* shown = lastPresentedCanonicalFrameState_.get();
    const bool sameView = !navigationActive_ && !navigationExactPreparation_ &&
        (!platformPresentationDeferred_ ||
         (shown && shown->camera.generation.value() == cameraGeneration() &&
          shown->surfaceGeneration.value() == surface_.generation &&
          shown->metricsGeneration.value() == surface_.metricsGeneration));
    if (!p->localHits && sameView && !state.native && !p->objectErase && !p->restrictTargets &&
        count <= render::RenderCacheOptions::maxWorkerGrantBytes / candidateBytes &&
        std::any_of(state.slots.begin(), state.slots.end(), [](const auto& contact) {
          return contact && !contact->serial && !contact->activeCancelled;
        }) && hasLegacyStroke(sceneCoordinator_->runtimeScene(), sceneRevision(), state)) {
     if (auto lease = skiaRenderer_.reserveCpuPendingMetadata((count - p->candidateCapacity) * candidateBytes)) {
      auto& hits = p->localHits.emplace();
      hits.lease = std::move(*lease);
      hits.identities.reserve(count);
      p->permissionRevision = multiSelectionPermissionRevision_;
     }
    }
    if (!p->localHits) {
     if (fallbackForCapacity()) return;
     state.error = "PENDING_TARGET_CAPACITY"; retire(true); return;
    }
    if (p->candidateSceneRevision != sceneRevision() ||
        p->permissionRevision != multiSelectionPermissionRevision_) {
     state.error = "PENDING_COMMIT_BASIS_STALE"; retire(true); return;
    }
    auto& local = *p->localHits;
    while (p->next < count) {
     if (std::chrono::steady_clock::now() - began >= allowance) return;
     const auto chunk = std::span(p->candidates).subspan(p->next, std::min<std::size_t>(8, count - p->next));
     const auto hits = partialEraseTargets(p->trace, p->radius, true, false,
                                           &local.protectedHit, nullptr, false, chunk);
     if (!hits) { state.error = "PENDING_CAPACITY_FALLBACK_FAILED"; retire(true); return; }
     for (const auto& item : *hits) {
      const auto id = allocateTextIdentity();
      if (id.isZero()) { state.error = "PENDING_CAPACITY_FALLBACK_FAILED"; retire(true); return; }
      local.identities.emplace_back(item.object_id, id);
     }
     p->next += chunk.size();
    }
    // Use the full candidate count for the existing per-body projection.
    // Build and apply the complete operation only once at the FIFO head.
    if (std::chrono::steady_clock::now() - began >= allowance) return;
    const EraseSweepProjection projection(p->trace, p->radius, count);
    std::vector<semantic::EraseMaskAddItem> items;
    items.reserve(local.identities.size());
    for (const auto& [object, id] : local.identities) {
     const auto* record = sceneCoordinator_->runtimeScene().find(object);
     if (!record || !textWritable(object)) { state.error = "PENDING_COMMIT_BASIS_STALE"; retire(true); return; }
     auto mask = partialEraseGeometry(p->trace, record->transform, p->radius);
     if (!mask) { state.error = "PENDING_CAPACITY_FALLBACK_FAILED"; retire(true); return; }
     items.push_back(projection.enabled() ? projection.hit(*record, *mask) :
         singleEraseHit(record->objectId, std::move(*mask)));
     items.back().masks.front().id = id;
    }
    const bool hasHits = !items.empty();
    if (hasHits && !local.protectedHit && platformPresentationDeferred_)
     if (auto* display = findDisplay(p->session, DisplayKind::kErase))
      display->sweepTargets = items.size();
    state.headApplying = true;
    const bool ok = commitEraseItems(p->session, std::move(items), false, true);
    state.headApplying = false;
    if (!ok) state.error = "PENDING_CAPACITY_FALLBACK_FAILED";
    else if (hasHits) ++state.committed;
    else ++state.noops;
    retire(!ok, ok && hasHits);
    return;
   }
   const auto segments=std::max<std::size_t>(1,p->trace.size()-1);
   const auto projection = projectionForHead();
   std::size_t payload = 0;
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
   bool hasThreadedCandidate = false;
#endif
   for (const auto id : p->candidates) {
    const auto* candidate = sceneCoordinator_->runtimeScene().find(id);
    if (!candidate) { state.error="PENDING_TARGET_REMOVED";retire(true);return; }
    if ((candidate->kind != semantic::ObjectKind::kVectorStroke &&
         candidate->kind != semantic::ObjectKind::kDabStroke) ||
        (state.native && !textWritable(id))) continue;
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
    if (!hasThreadedCandidate && (state.native ||
        (candidate->kind == semantic::ObjectKind::kVectorStroke && eligible(*candidate))) &&
        textWritable(id)) hasThreadedCandidate = true;
#endif
    // An inverse affine transform represents each world-space cap with six
    // path commands and each connecting rectangle with another five.
    const auto geometryBytes = partialEraseSimilarityScale(candidate->transform)
        ? projection.count(*candidate) * sizeof(semantic::EraseCubicSegment)
        : (6 * p->trace.size() + 5 * segments) * sizeof(semantic::PathCommand);
    payload += 3 * (geometryBytes + sizeof(RuntimeSceneRecord) + 4096U);
    if (payload > render::RenderCacheOptions::maxWorkerGrantBytes) {
     // A constant-radius sweep has the same union along a monotone
     // axis-aligned run. Only compact a sealed trace that would otherwise
     // enter the synchronous capacity fallback. No tolerance or resampling.
     const auto kept = compactAxisAlignedEraseTrace(p->trace);
     if (kept < p->trace.size()) {
      p->trace.resize(kept);
      p->prefixes.clear();
      ++state.revision;
      transientOverlayDirty_ = true;
      return; // Recalculate the payload before reserving or building it.
     }
     if (fallbackForCapacity()) return;
     state.error="PENDING_ATOMIC_PAYLOAD_CAPACITY";retire(true);return;
    }
   }
   if (payload && !p->payloadGrant) {
    p->payloadExecutor = state.executor;
    p->payloadGrant = reserveCpuWorkerGrant(state.executor, payload);
    if (!p->payloadGrant) {
     if (!state.native || !skiaRenderer_.retireOptionalEraseWork(payload)) fallbackForCapacity();
     return;
    }
    p->payloadBytes = payload;
   }
   // Canonical operation payloads remain canonical owner allocations; prepare
   // their existing History/publication transaction only after exact decisions.
   p->hits.reserve(p->candidates.size());p->proofs.reserve(p->candidates.size());
   p->processed.assign(p->candidates.size(),0);p->hitOrder.reserve(p->candidates.size());p->pathPins.reserve(512);
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
   // A query that spans multiple 32-segment pieces benefits from handing off
   // the entire candidate. Short contacts keep their existing warm cache path.
   if ((state.native || (usePthreadCandidates && segments > 32)) && hasThreadedCandidate &&
       !state.executorSuspended) {
    bool retry=false;
    auto executor = skiaRenderer_.startCpuCandidateExecutor(state.native,retry);
    // GPU leases may still be awaiting their completion callback. Keep this
    // frozen contact at the head while rendering retires those resources.
    if (!executor && retry) return;
    if (executor) {
     p->threaded = std::make_shared<ThreadedEraseBatch>();
     p->threaded->executor = std::move(executor);
    }
   }
#endif
   p->phase=CpuPendingEraseState::Phase::Preparing;
   return;
  }
  if(p->phase==CpuPendingEraseState::Phase::Waiting){
   if(!p->completion){
    if(p->requestTaken&&std::chrono::steady_clock::now()-p->requestedAt>std::chrono::seconds(30)){
     state.error="CPU_PENDING_WORKER_TIMEOUT";retire(true);
    }
    return;
   }
   p->phase=CpuPendingEraseState::Phase::Confirming;
  }
  if(p->phase==CpuPendingEraseState::Phase::Confirming){
   if(!p->success){state.error="CPU_PENDING_WORKER_FAILED";retire(true);return;}
   const auto importAt=std::chrono::steady_clock::now();
   if(p->decisionRequest){
    bool pending=false;const bool accepted=skiaRenderer_.importCpuLocalExact(p->decision,p->response,p->identity,&pending);
    if(pending)return;
    for(auto& j:state.jobLedger)if(j.token==p->identity){j.importNs=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-importAt).count();j.status=accepted?"ReadyPiece":"RejectedPiece";state.importNs+=j.importNs;break;}
    if(!accepted){state.error="CPU_PENDING_PIECE_IMPORT_FAILED";retire(true);return;}
    std::vector<std::uint8_t>{}.swap(p->response);p->completion=false;p->decisionRequest=false;
    p->phase=CpuPendingEraseState::Phase::ExactReady;return;
   }
   bool resourcePending=false;const auto pin=skiaRenderer_.importCpuPendingPath(p->jobGeometry,p->response,p->identity,&resourcePending);if(resourcePending)return;
   for(auto& j:state.jobLedger)if(j.token==p->identity){j.importNs=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-importAt).count();j.status=pin?"Ready":"Rejected";state.importNs+=j.importNs;break;}
   if(!pin){state.error="CPU_PENDING_IMPORT_FAILED";retire(true);return;}
   if(std::find(p->pathPins.begin(),p->pathPins.end(),pin)==p->pathPins.end()){
    if(p->pathPins.size()>=512){state.error="PENDING_PIN_CAPACITY";retire(true);return;}p->pathPins.push_back(pin);
   }
   if(!p->historyJob)p->currentPath=pin;
   std::vector<std::uint8_t>{}.swap(p->response);p->completion=false;
   if(p->transportGrant){(void)releaseCpuWorkerGrant(p->transportExecutor,p->transportGrant);p->transportGrant=0;}
   p->phase=CpuPendingEraseState::Phase::ExactReady;return;
  }
  const auto request=[&](const semantic::EraseMaskGeometry& geometry,bool historical){
   if(state.executorSuspended)return false;
   if(state.nextJob==UINT64_MAX)return false;
   p->identity={state.basis[0],state.basis[1],state.basis[2],state.basis[3],state.executor,++state.nextJob,1,p->serial};
   p->transportExecutor=state.executor; // Native request/result envelope remains in Down admission lease.
   p->jobGeometry=geometry;p->historyJob=historical;
   p->jobPrefix=0;
   if(!historical)for(const auto& prefix:p->prefixes)if(prefix.pin){p->request=skiaRenderer_.encodeCpuPendingContinuation(p->jobGeometry,p->identity,prefix.geometry,prefix.pin,&p->jobPrefix);if(p->jobPrefix)break;}
   if(p->request.empty())p->request=skiaRenderer_.encodeCpuPendingRequest(p->jobGeometry,p->identity);
   if(const auto* sweep=std::get_if<semantic::SweptCircleMask>(&p->jobGeometry)){state.allUnionSteps+=sweep->segments.size()-p->jobPrefix;if(!historical)state.suffixAfterUp+=sweep->segments.size()-p->jobPrefix;}
   if(p->request.empty())return false;
   if(state.jobLedger.size()==128)state.jobLedger.erase(state.jobLedger.begin());
   state.jobLedger.push_back({p->identity,historical,p->request.size(),0,std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()),0,0,"Issued"});
   ++state.jobs;++p->jobCount;p->requestTaken=false;p->phase=CpuPendingEraseState::Phase::Waiting;return true;
  };
  if(p->phase==CpuPendingEraseState::Phase::ExactReady){
   if(state.executorSuspended)return;
   const auto* current=p->target?sceneCoordinator_->runtimeScene().find(p->target->objectId):nullptr;
   if(!current||!sameEraseBasis(*current,*p->target)||!textWritable(current->objectId)){
    state.error="PENDING_TARGET_BASIS_STALE";retire(true);return;
   }
   if(!p->fullFallback){
    if(!p->decision)p->decision=skiaRenderer_.requestCpuLocalExact(*current,p->geometry);
    if(!p->decision)return;
    const auto at=std::chrono::steady_clock::now();const auto status=skiaRenderer_.advanceCpuLocalExact(p->decision);
    state.exactNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-at).count();
    using S=render::internal::LocalExactStatus;
    if(status==S::kPending)return;
    if(status==S::kNeedPiece){
     if(state.nextJob==UINT64_MAX){state.error="CPU_PENDING_JOB_EXHAUSTED";retire(true);return;}
     p->identity={state.basis[0],state.basis[1],state.basis[2],state.basis[3],state.executor,++state.nextJob,1,p->serial};
     p->request=skiaRenderer_.encodeCpuLocalExact(p->decision,p->identity);if(p->request.empty()){state.error="CPU_PENDING_PIECE_ENCODE_FAILED";retire(true);return;}
     const auto count=(p->request.size()-128)/80;state.allUnionSteps+=count;state.suffixAfterUp+=count;
     p->historyJob=false;p->decisionRequest=true;p->requestTaken=false;p->phase=CpuPendingEraseState::Phase::Waiting;
     if(state.jobLedger.size()==128)state.jobLedger.erase(state.jobLedger.begin());
     state.jobLedger.push_back({p->identity,false,p->request.size(),0,std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()),0,0,"IssuedPiece"});++state.jobs;++p->jobCount;return;
    }
    if(status==S::kInvalid){state.error="CPU_PENDING_LOCAL_EXACT_INVALID";retire(true);return;}
    if(status==S::kNeedFull){p->fullFallback=true;p->decision.reset();if(continuation)return;}
    else{
     ++state.exactCalls;
     if(status==S::kHit){p->proofs.push_back(*current);p->hitOrder.push_back(p->next);p->hits.push_back(projectionForHead().hit(*current, p->geometry));}
     p->processed[p->next]=1;p->target.reset();p->decision.reset();p->completion=false;
     if(!p->reuseTarget){p->retainingResult=true;p->reuseScan=p->nextSamePose[p->next];}
     p->reuseTarget=false;p->phase=CpuPendingEraseState::Phase::Preparing;return;
    }
   }
   if(!p->currentPath){
    p->currentPath=skiaRenderer_.lookupCpuPendingPath(p->geometry);
    if(!p->currentPath){if(!request(p->geometry,false)){state.error="PENDING_QUERY_PREPARATION_FAILED";retire(true);}return;}
   }
   if(std::find(p->pathPins.begin(),p->pathPins.end(),p->currentPath)==p->pathPins.end()){
    if(p->pathPins.size()>=512){state.error="PENDING_PIN_CAPACITY";retire(true);return;}p->pathPins.push_back(p->currentPath);
   }
   for(const auto& mask:current->eraseMasks){
    auto pin=skiaRenderer_.lookupCpuPendingPath(mask.geometry);
    if(!pin){if(!request(mask.geometry,true)){state.error="PENDING_HISTORY_PREPARATION_FAILED";retire(true);}return;}
    if(std::find(p->pathPins.begin(),p->pathPins.end(),pin)==p->pathPins.end()){
     if(p->pathPins.size()>=512){state.error="PENDING_PIN_CAPACITY";retire(true);return;}p->pathPins.push_back(std::move(pin));
    }
   }
   const auto hit=exact(*current,p->geometry);
   if(hit==render::SelectionGeometryHit::kInvalid||hit==render::SelectionGeometryHit::kUnsupported){state.error="CPU_PENDING_RESULT_OR_EXACT_INVALID";retire(true);return;}
   if(hit==render::SelectionGeometryHit::kHit){p->proofs.push_back(*current);p->hitOrder.push_back(p->next);p->hits.push_back(projectionForHead().hit(*current, p->geometry));}
   p->processed[p->next]=1;p->target.reset();p->completion=false;
   if(!p->reuseTarget){p->retainingResult=true;p->reuseScan=p->nextSamePose[p->next];}
   p->reuseTarget=false;p->phase=CpuPendingEraseState::Phase::Preparing;return;
  }
  if(p->phase==CpuPendingEraseState::Phase::Preparing){
   if(state.executorSuspended)return;
#if defined(AXIOM_THREADED_ERASE_CANDIDATES)
   if (p->threaded) {
    const auto* error = advanceThreadedErase(state, *p, sceneCoordinator_->runtimeScene(),
        [&](foundation::ObjectId id) { return textWritable(id); }, began + allowance);
    if (error) { state.error = error; retire(true); }
    return;
   }
#endif
   // Build the successor chain once for unhandled worker candidates. For a
   // frozen trace/radius an identical affine pose gives identical geometry.
   // This avoids converting every remaining trace after each worker result.
   if (!state.native && p->nextSamePose.empty() && !p->candidates.empty()) {
    const auto n = p->candidates.size();
    p->nextSamePose.assign(n, n);
    std::map<std::array<double,6>, std::size_t> first;
    for (auto i = n; i-- > 0;) {
     if (p->processed[i]) continue;
     const auto* record = sceneCoordinator_->runtimeScene().find(p->candidates[i]);
     if (!record || record->kind != semantic::ObjectKind::kVectorStroke || !eligible(*record)) continue;
     const auto& t = record->transform;
     const std::array key{t.a,t.b,t.c,t.d,t.tx,t.ty};
     if (!std::isfinite(t.tx) || !std::isfinite(t.ty)) continue;
     auto [it, inserted] = first.try_emplace(key, i);
     if (!inserted) p->nextSamePose[i] = std::exchange(it->second, i);
    }
   }
   if(p->retainingResult){
    while(p->reuseScan<p->candidates.size()){
     if(std::chrono::steady_clock::now()-began>=allowance)return;
     const auto index=p->reuseScan;
     p->reuseScan=p->nextSamePose[index];
     if(p->processed[index])continue;
     const auto* candidate=sceneCoordinator_->runtimeScene().find(p->candidates[index]);
     if(!candidate){state.error="PENDING_TARGET_REMOVED";retire(true);return;}
     if((candidate->kind!=semantic::ObjectKind::kVectorStroke&&candidate->kind!=semantic::ObjectKind::kDabStroke)||!textWritable(candidate->objectId)){p->processed[index]=1;continue;}
     if(!eligible(*candidate))continue; // Only worker-eligible targets share this prepared query.
     if(candidate->transform != p->queryPose)continue;
     ++state.geometryReuse;
     p->target=*candidate;p->next=index;p->reuseTarget=true;p->decision.reset();p->fullFallback=false;p->phase=CpuPendingEraseState::Phase::ExactReady;return;
    }
    p->retainingResult=false;p->currentPath.reset();std::vector<std::uint8_t>{}.swap(p->response);
    if(p->transportGrant){(void)releaseCpuWorkerGrant(p->transportExecutor,p->transportGrant);p->transportGrant=0;}
    p->next=p->resumeCandidate;
   }
   while(p->next<p->candidates.size()){
    if(p->processed[p->next]){++p->next;continue;}
    if(std::chrono::steady_clock::now()-began>=allowance)return;
    const auto* current=sceneCoordinator_->runtimeScene().find(p->candidates[p->next]);
    if(!current){state.error="PENDING_TARGET_REMOVED";retire(true);return;}
    if((current->kind!=semantic::ObjectKind::kVectorStroke&&current->kind!=semantic::ObjectKind::kDabStroke)||!textWritable(current->objectId)){++p->next;continue;}
    const bool workerEligible=eligible(*current);
    if(continuation&&!workerEligible)return; // Leave synchronous fallbacks to the normal slice.
    // The frozen intent owns one immutable trace and radius. Borrow only the
    // local query from its last hit, never that object's intersection result.
    // Hits and proofs are appended together until Ready reorders the hits.
    const bool fallback=state.native || !workerEligible;
    const auto projection = projectionForHead();
    const bool borrow=fallback && !projection.enabled() && !p->hits.empty() && p->proofs.back().transform==current->transform;
    std::optional<semantic::EraseMaskGeometry> local;
    if(!borrow) {
     local=partialEraseGeometry(p->trace,current->transform,p->radius);
     if(!local){state.error="PENDING_LOCAL_GEOMETRY_INVALID";retire(true);return;}
    }
    if (fallback) {
     const auto& query=borrow?p->hits.back().masks.front().geometry:*local;
     // Unadmitted native worker tasks use the same full query as the regular
     // eraser. Textured ink can still receive a conservative pigment clip.
     const auto at = std::chrono::steady_clock::now();
     const auto hit = skiaRenderer_.intersectEraseGeometry(*current, query);
     const auto ns = std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
         std::chrono::steady_clock::now() - at).count());
     ++state.exactCalls;
     state.exactNs += ns;
     state.maxExactNs = std::max(state.maxExactNs, ns);
     if (hit == render::SelectionGeometryHit::kInvalid) {
      state.error = "PENDING_LOCAL_GEOMETRY_INVALID";
      retire(true);
      return;
     }
     if (hit != render::SelectionGeometryHit::kMiss &&
         (!p->objectErase || hit == render::SelectionGeometryHit::kHit ||
          palmMaterialHit(*current,p->trace,p->radius))) {
      p->proofs.push_back(*current);
      p->hitOrder.push_back(p->next);
      p->hits.push_back(projection.enabled() ? projection.hit(*current, query) :
          singleEraseHit(current->objectId,borrow?query:std::move(*local)));
     } else if (state.native) p->nativeMisses.push_back(current->objectId);
     p->processed[p->next++] = 1;
     continue;
    }
    p->queryPose=current->transform;
    p->resumeCandidate=p->next+1;
    p->target=*current;p->geometry=std::move(*local);
    p->decision.reset();p->fullFallback=false;
    p->currentPath=skiaRenderer_.lookupCpuPendingPath(p->geometry);
    p->phase=CpuPendingEraseState::Phase::ExactReady;return;
   }
   p->phase=CpuPendingEraseState::Phase::Ready;return;
  }
  if(p->phase==CpuPendingEraseState::Phase::Ready){
   for(const auto& proof:p->proofs){const auto* current=sceneCoordinator_->runtimeScene().find(proof.objectId);
    if(!current||!sameEraseBasis(*current,proof)||!textWritable(proof.objectId)){state.error="PENDING_COMMIT_BASIS_STALE";retire(true);return;}}
   if(p->hits.empty()){++state.noops;cancelDisplay(p->session,DisplayKind::kErase);retire(false);return;}
   if (p->objectErase) {
    // Exact hits have passed the same eligibility and stale-basis checks as masks.
    // Use the ordinary delete transaction and its restore inverse at queue head.
    state.headApplying = true;
    const bool ok = commitEraseItems(p->session, std::move(p->hits), true);
    state.headApplying = false;
    if (ok) ++state.committed;
    else state.error = "PENDING_OBJECT_ERASE_FAILED";
    retire(!ok, ok);
    return;
   }
   // Restore canonical order before allocating mask IDs. Reuse the completed
   // candidate bitmap for dense ranks and permute only the out-of-order hits.
   if (!std::is_sorted(p->hitOrder.begin(), p->hitOrder.end())) {
    std::fill(p->processed.begin(), p->processed.end(), 0);
    for (const auto index : p->hitOrder) p->processed[index] = 1;
    std::size_t rank = 0;
    for (auto& hit : p->processed) if (hit) hit = rank++;
    for (std::size_t i=0; i<p->hits.size(); ++i) {
     while (p->processed[p->hitOrder[i]] != i) {
      const auto j = p->processed[p->hitOrder[i]];
      std::swap(p->hitOrder[i],p->hitOrder[j]);
      std::swap(p->hits[i],p->hits[j]);
      std::swap(p->proofs[i],p->proofs[j]);
     }
    }
   }
   if((!state.native||!p->pathPins.empty())&&!skiaRenderer_.retainCpuPendingHandoff(p->session,p->pathPins)){state.error="PENDING_HANDOFF_PIN_QUOTA";retire(true);return;}
   semantic::Operation operation{localOperationIdentity(localOperationOrdinal()),documentId_,1,1,semantic::AddEraseMasksOp{std::move(p->hits)}};
   semantic::RemoveEraseMasksOp remove;
   remove.items.reserve(p->proofs.size());
   for(auto& item:std::get<semantic::AddEraseMasksOp>(operation.payload).items){semantic::EraseMaskRemoveItem inverse;inverse.object_id=item.object_id;for(auto& mask:item.masks){mask.id=allocateTextIdentity();if(mask.id.isZero()){retire(true);return;}inverse.mask_ids.push_back(mask.id);}remove.items.push_back(std::move(inverse));}
   p->preparedInverse={allocateOperationId(),documentId_,1,1,std::move(remove)};
   p->preparedErase=operationEngine_.prepareErase(std::move(operation),semanticObjects_,appliedOperations_,semanticGeneration_,canonicalCommitClock_);
   if(!p->preparedErase){state.error="PENDING_ATOMIC_PREPARE_FAILED";retire(true);return;}p->phase=CpuPendingEraseState::Phase::CommitPreparing;return;
  }
  if(p->phase==CpuPendingEraseState::Phase::CommitPreparing){
   const auto commitAt=std::chrono::steady_clock::now();
   const unsigned stage=!p->preparedErase->ready()?0:p->sceneStamp.target<std::get<semantic::AddEraseMasksOp>(p->preparedErase->operation().payload).items.size()?4:!p->preparedHistory?1:!p->publicationPrepared?2:3;
   struct StageCost{CpuPendingEraseState& s;unsigned stage;std::chrono::steady_clock::time_point began;~StageCost(){const auto ns=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began).count());s.maximumCommitStageNs=std::max(s.maximumCommitStageNs,ns);if(stage==4)s.sceneStampPrepareNs+=ns;else if(stage==0)s.targetPrepareNs+=ns;else if(stage==1)s.historyPrepareNs+=ns;else if(stage==2)s.publicationPrepareNs+=ns;else s.publishNs+=ns;}} stageCost{state,stage,commitAt};
   if(!p->preparedErase->ready()){
    AXIOM_FRAME_TIMING_SCOPE(targetTiming,target_prepare);
    const auto remaining=std::chrono::duration_cast<std::chrono::microseconds>(allowance-(std::chrono::steady_clock::now()-began)).count();
    // advance checks the remaining deadline before every target. Amortize
    // owner dispatch within this one operation, never across contacts.
    constexpr std::size_t targetsPerDispatch=32;
    if(remaining>0&&!p->preparedErase->advance(targetsPerDispatch,static_cast<std::uint64_t>(remaining))){state.error="PENDING_ATOMIC_TARGET_FAILED";retire(true);}return;
   }
   if(p->sceneStamp.target<std::get<semantic::AddEraseMasksOp>(p->preparedErase->operation().payload).items.size()){
    AXIOM_FRAME_TIMING_SCOPE(stampTiming,scene_stamp);
    const auto remaining=std::chrono::duration_cast<std::chrono::microseconds>(allowance-(std::chrono::steady_clock::now()-began)).count();
    if(remaining>0)(void)preparePendingMaskStamps(*sceneCompiler_,p->proofs,{p->preparedErase,&p->preparedErase->operation()},p->sceneStamp,4096,remaining);
    if(p->sceneStamp.failed){state.error="PENDING_SCENE_STAMP_FAILED";retire(true);}return;
   }
   if(!p->preparedHistory){AXIOM_FRAME_TIMING_SCOPE(historyTiming,history_prepare);p->preparedHistory=history_.prepareRecord(p->preparedErase->operation(),{p->preparedInverse},{},{});if(!p->preparedHistory){state.error="PENDING_HISTORY_FAILED";retire(true);}return;}
   if(!p->publicationPrepared){AXIOM_FRAME_TIMING_SCOPE(publicationTiming,publication_prepare);if(localOperationSink_&&!localOperationSink_->prepareEncodedPublication(p->preparedErase->operation(),p->preparedErase->encoded())){state.error="PENDING_PUBLICATION_FAILED";retire(true);return;}p->publicationPrepared=true;return;}
   AXIOM_FRAME_TIMING_SCOPE(atomicTiming,atomic_apply);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
   AXIOM_FRAME_TIMING_SET(atomic_start_ns,canvas::foundation::internal::frame_timing::now());
#endif
   const auto beforeScene = sceneRevision();
   state.headApplying=true;auto applied=operationEngine_.commitErase(*p->preparedErase,semantic::ApplySource::kLocalInteraction,semanticGeneration_,canonicalCommitClock_);state.headApplying=false;
   AXIOM_FRAME_TIMING_END(atomicTiming);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
   AXIOM_FRAME_TIMING_SET(atomic_end_ns,canvas::foundation::internal::frame_timing::now());
#endif
   const bool ok=applied.disposition==semantic::ApplyDisposition::kApplied&&applied.commit_record;
#if defined(AXIOM_ENABLE_FRAME_TIMING)
   if(ok)std::fprintf(stderr,"AXIOM_POSTWORKER_COMMIT {\"serial\":\"%llu\",\"session\":\"%llu\",\"ordinal\":\"%llu\",\"generation\":\"%llu\",\"at_ns\":%.0f}\n",
     static_cast<unsigned long long>(p->serial),static_cast<unsigned long long>(p->session),
     static_cast<unsigned long long>(applied.commit_record->commit_stamp.ordinal.value()),
     static_cast<unsigned long long>(semanticGeneration_.current().value()),double(canvas::foundation::internal::frame_timing::now()));
#endif
   if (ok) {
    AXIOM_FRAME_TIMING_SCOPE(observerTiming,apply_observer);
    history_.commitPrepared(std::move(*p->preparedHistory));
    if (auto* display = findDisplay(p->session,DisplayKind::kErase)) sealDisplay(*display,*applied.commit_record);
    observeApplied(p->preparedErase->operation(),std::move(applied));
    ++submittedOperationCount_;
    AXIOM_FRAME_TIMING_END(observerTiming);
    if (sceneCoordinator_ && sceneCompiler_ && lastAppliedCommit_) {
     AXIOM_FRAME_TIMING_SCOPE(sceneTiming,scene_publish);
     semantic::SemanticReadView view(semanticObjects_,semanticGeneration_.current());
     const auto& commit = *lastAppliedCommit_;
     canvas::SceneCommitInput input(commit.before_generation,commit.after_generation,view,&commit.change_set);
     try {
      const auto sync = sceneCoordinator_->apply(*sceneCompiler_,input);
      if (sync && sync.value().maskOnlyVerified) {
       // A verified mask-only update preserves connector geometry. Jobs still
       // in progress keep their normal generation check on the next pump.
       if (connectorRoutingGeneration_ == commit.before_generation.value() &&
           !connectorRoutingPending_ && !connectorRoutingJob_)
        connectorRoutingGeneration_ = commit.after_generation.value();
       const auto identity = eraseDisplayIdentity();
       // Both the Metal mask and each native candidate come from this
       // contact's append-only trace and captured radius. The native batch
       // rechecked every verdict against the inputs used to build it. Only
       // carry those verdicts across the exact Scene revision they describe.
       const auto nativeProof = state.native && p->candidateSceneRevision == beforeScene &&
           identity.contributionCount == 1 && identity.contributions.front().session == p->activeSerial &&
           identity.contributions.front().samples == p->trace.size()
           ? std::optional{std::span<const foundation::ObjectId>(p->nativeMisses)} : std::nullopt;
       skiaRenderer_.noteFrozenEraseCommit(identity,
           std::get<semantic::AddEraseMasksOp>(p->preparedErase->operation().payload),
           commit.before_generation.value(), beforeScene, commit.after_generation.value(), sceneRevision(),
           p->frozenWorldHull ? &*p->frozenWorldHull : nullptr, p->proofs, nativeProof);
      }
     } catch (const std::bad_alloc&) {
      // Canonical is committed; derived Scene recovers at the next owner opportunity.
     }
    }
   }
   (void)commitAt;

   if(!ok){skiaRenderer_.retireCpuPendingHandoff(p->session);state.error="PENDING_COMMIT_REJECTED";retire(true);return;}
   // Truecanonicalvalues have now been applied bytheoriginalowner. These
   // derivedpins remain until its qualifieddisplayroster replacement.
   ++state.committed;retire(false, true);
  }
 }catch(...){state.headApplying=false;state.error="CPU_PENDING_ALLOCATION_FAILURE";retire(true);}
}
}
