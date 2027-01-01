#pragma once
#include "canvas/interaction/internal/cpu_pending_erase.hpp"
#include "canvas/foundation/world_geometry.hpp"
#include "canvas/scene/scene_types.hpp"
#include "canvas/semantic/operation.hpp"
#include "canvas/render/render_cache.hpp"
#include <algorithm>
#include <array>
#include <span>
#include <tuple>
#include "pending_scene_preparation.hpp"
namespace canvas::interaction {
struct ThreadedEraseBatch;
struct CpuPendingEraseState final {
 enum class Kind { Erase,Create,Transform,Brush,Undo,Redo,Image };
 enum class Phase { Active,Frozen,Preparing,Waiting,Confirming,ExactReady,Ready,CommitPreparing };
 static constexpr std::size_t localIntentGrantBytes = 65536;
 struct Intent {
  Kind kind=Kind::Erase;
  std::uint64_t activeSerial=0;
  std::optional<resources::ResourceLease> prefixMetadata;
  std::vector<semantic::ObjectRecord> creates;
  semantic::SetTransformsOp transforms;
  std::optional<foundation::WorldPoint> sectionDropPoint;
  std::optional<foundation::ObjectId> dropScope;
  std::vector<std::pair<foundation::ObjectId,semantic::Transform2D>> initialPoses;
  std::vector<RuntimeSceneRecord> transformBasis;
  std::shared_ptr<semantic::PreparedEraseOperation> preparedErase;
  std::optional<EditorHistory::PreparedEntry> preparedHistory;
  semantic::Operation preparedInverse;
  bool publicationPrepared=false;
  PendingSceneStampPreparation sceneStamp;
  // The brush envelope is sealed at Up. Only its ID may change at dequeue.
  std::optional<semantic::Operation> brush;
  bool navigationOffered = false;
  bool previewOffered = false;
  // Keep a short verified packet within the slot's existing grant. Long
  // strokes re-encode at publication without pinning budget behind an erase.
  std::array<std::uint8_t, 1024> brushWire;
  std::size_t brushWireSize = 0;
  std::span<const std::uint8_t> verifiedBrushBytes() const noexcept {
   return std::span(brushWire).first(brushWireSize);
  }
  std::optional<semantic::Operation> brushInverse;
  std::optional<runtime::ImageImportRequest> image;
  std::vector<std::uint64_t> dependencies;
  foundation::ObjectId focusObject{};
  std::uint64_t focusRevision=0;
  bool editText=false;
  std::vector<std::pair<foundation::ObjectId,semantic::Transform2D>> erasePoses;
  struct Prefix {
   foundation::ObjectId object{};semantic::Transform2D transform{};
   semantic::EraseMaskGeometry geometry;render::SkiaRenderer::CpuPathPin pin;
   semantic::SweptCircleMask input;
  };
  std::vector<Prefix> prefixes;
  std::size_t nextPrefix=0,activeTarget=0,jobPrefix=0;
  bool activeJob=false,activeCancelled=false;
  // Constant-size facts from the actual owners, never a synthetic iteration
  // counter or full payload comparison. Current stamp primitive resets are
  // disambiguated by target/mask and job identity.
  auto preparationProgress() const noexcept {
   const auto* job=sceneStamp.target<sceneStamp.jobs.size()?sceneStamp.jobs[sceneStamp.target].get():nullptr;
   return std::tuple{bool(threaded),preparedErase.get(),preparedErase?preparedErase->progress():semantic::PreparedEraseOperation::Progress{},
       sceneStamp.operation.get(),sceneStamp.target,sceneStamp.jobs.size(),job,
       job?job->mask:0U,job?job->primitive:0U,job&&job->ready,
       sceneStamp.failed,preparedHistory.has_value(),publicationPrepared};
  }
  Phase phase=Phase::Active;
  bool platformPresentedInk=false;
  std::uint64_t session=0,serial=0,traceGrant=0,payloadGrant=0,grantExecutor=0,payloadExecutor=0;
  std::size_t payloadBytes=0,candidateCapacity=0;
  std::optional<resources::ResourceLease> candidateMetadata;
  // No geometry survives an owner turn on the oversized synchronous
  // fallback. Only the original ordered hits and their local identities do.
  struct LocalHits {
   resources::ResourceLease lease;
   std::vector<std::pair<foundation::ObjectId,foundation::ObjectId>> identities;
   bool protectedHit = false;
  };
  std::optional<LocalHits> localHits;
  input::PointerKey key{};double radius=0;
  std::vector<foundation::WorldPoint> trace;
  std::optional<foundation::WorldRect> frozenWorldHull;
  struct PresentationMask {
   semantic::Transform2D pose;
   scene::SharedVector<semantic::EraseMaskRecord> masks;
   resources::ResourceLease lease;
  };
  mutable std::vector<PresentationMask> presentationMasks;
  mutable std::uint64_t presentationBuilds=0,presentationHits=0;
  mutable std::size_t presentationBytes=0;

  bool restrictTargets=false;
  bool objectErase=false;
  std::uint64_t permissionRevision=0;
  std::vector<foundation::ObjectId> allowedTargets;
  bool admits(foundation::ObjectId id) const noexcept {
   return !restrictTargets || std::find(allowedTargets.begin(),allowedTargets.end(),id)!=allowedTargets.end();
  }
  std::vector<foundation::ObjectId> candidates;
  std::uint64_t candidateSceneRevision=0;
  std::vector<foundation::ObjectId> nativeMisses;
  std::shared_ptr<ThreadedEraseBatch> threaded;
  std::size_t next=0;
  std::vector<semantic::EraseMaskAddItem> hits;
  std::vector<std::size_t> processed,hitOrder;
  std::vector<std::size_t> nextSamePose;
  std::size_t resumeCandidate = 0;
  semantic::Transform2D queryPose{};
  std::size_t reuseScan=0;bool retainingResult=false;
  std::vector<RuntimeSceneRecord> proofs;
  semantic::EraseMaskGeometry geometry,jobGeometry;
  bool historyJob=false,reuseTarget=false;
  render::SkiaRenderer::CpuPathPin currentPath;
  render::SkiaRenderer::CpuDecisionPin decision;
  bool decisionRequest=false,fullFallback=false;
  std::vector<render::SkiaRenderer::CpuPathPin> pathPins;
  std::optional<RuntimeSceneRecord> target;
  std::array<std::uint64_t,8> identity{};
  std::uint64_t transportGrant=0,transportExecutor=0,jobCount=0;
  std::vector<std::uint8_t> request,response;
  bool requestTaken=false,completion=false,success=false;
  std::chrono::steady_clock::time_point requestedAt{};
 };
 static_assert(sizeof(Intent) <= localIntentGrantBytes);
 static constexpr std::size_t capacity = render::RenderCacheOptions::maxPendingIntents;
 std::array<std::unique_ptr<Intent>,capacity> slots;
 std::size_t limit = 8;
 auto vacantSlot() noexcept {
  const auto end = slots.begin() + std::min(limit, slots.size());
  const auto it = std::find_if(slots.begin(),end,[](const auto& slot) { return !slot; });
  return it == end ? slots.end() : it;
 }
 std::array<std::uint64_t,4> basis{};
 std::uint64_t executor=0,nextSerial=0,nextJob=0,admitted=0,committed=0,noops=0,failed=0;
 std::uint64_t revision=1,lastAdmitted=0,nextActive=(std::uint64_t{1}<<63);
 std::string error;bool enabled=false,headApplying=false;
 std::uint64_t prepareNs=0,importNs=0,exactNs=0,commitNs=0,workerWaitNs=0;
 std::uint64_t targetPrepareNs=0,sceneStampPrepareNs=0,historyPrepareNs=0,publicationPrepareNs=0,publishNs=0,maximumCommitStageNs=0;
 std::uint64_t jobs=0,geometryReuse=0,exactCalls=0,opportunities=0,maxOwnerNs=0,maxExactNs=0;
 std::uint64_t pthreadExactCandidates=0,pthreadExactHits=0;
 std::uint64_t preparedBeforeUp=0,suffixAfterUp=0,checkpointBytes=0,allUnionSteps=0;
 std::vector<CpuPendingEraseTerminal> terminals;
 std::vector<CpuPendingJobFact> jobLedger;resources::ResourceLease metadata;
 std::optional<std::uint64_t> legacyStrokeRevision;
 bool hasLegacyStroke = false;
 bool unavailable=false,executorSuspended=false,native=false;
 Intent* head()const noexcept {
  Intent* out=nullptr;for(const auto& p:slots)if(p&&p->serial&&(!out||p->serial<out->serial))out=p.get();return out;
 }
 Intent* requestOwner()const noexcept {
  for(const auto& p:slots)if(p&&p->phase==Phase::Waiting)return p.get();return nullptr;
 }
};
}
