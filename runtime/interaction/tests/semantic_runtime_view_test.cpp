#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/validator.hpp"
#include "../../semantic/src/object_store_mutator.hpp"
#include "../../semantic/src/design_state_plan.hpp"
#include "../src/first_component_intent.hpp"
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include "../../semantic/src/qualification_checkpoint.hpp"
namespace canvas::qualification {
class Access final {
 public:
  static std::shared_ptr<State> bindEngine(semantic::OperationEngine& engine,
                                           const std::shared_ptr<Observer>& observer) {
    auto state = std::make_shared<State>();
    state->owner = &engine;
    state->observer = observer;
    engine.fc08Qualification_ = state;
    return state;
  }
  static std::shared_ptr<State> bind(interaction::CanvasEditingRuntime& owner,
                                     const std::shared_ptr<Observer>& observer) {
    auto state = std::make_shared<State>();
    state->owner = &owner.operationEngine_;
    state->observer = observer;
    owner.operationEngine_.fc08Qualification_ = state;
    return state;
  }
  static std::array<std::shared_ptr<State>, 3> bindGroup(interaction::CanvasEditingRuntime& owner,
      const std::shared_ptr<Observer>& observer) {
    auto engine = bind(owner, observer);
    auto history = std::make_shared<State>();
    history->owner = &owner.history_; history->observer = observer;
    owner.history_.fc08Qualification_ = history;
    auto root = std::make_shared<State>();
    root->owner = &owner; root->observer = observer; root->related = {engine, history};
    owner.fc08Qualification_ = root;
    return {root, engine, history};
  }
};
}
#endif

#include <array>
#include <cassert>
#include <limits>
#include <optional>
#include <stdexcept>
#include <thread>

namespace canvas {
class IncrementalRuntimeTestAccess final {
 public:
  static void fail(IncrementalRuntimeCoordinator& owner, RuntimeCheckpoint checkpoint) noexcept {
    owner.setCheckpointFailure(checkpoint);
  }
  static void clear(IncrementalRuntimeCoordinator& owner) noexcept { owner.clearCheckpointFailure(); }
  static bool pending(const IncrementalRuntimeCoordinator& owner) noexcept {
    return static_cast<bool>(owner.intentScene_) || owner.intentRuntime_.has_value();
  }
};
}

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static bool recover(interaction::CanvasEditingRuntime& owner) noexcept {
    return owner.recoverHistoryScene();
  }
  static bool sceneReady(const interaction::CanvasEditingRuntime& owner) noexcept {
    return owner.historySceneReady();
  }
  static bool inspectRecovery(interaction::CanvasEditingRuntime& owner, bool& called) noexcept {
    return owner.withFirstFrameRecovery(+[](void* context, const semantic::ObjectRecord*,
        const semantic::DesignStateV1&, const semantic::ResourceManifest&, semantic::DocumentId,
        semantic::SemanticGeneration, std::uint64_t, std::uint64_t) noexcept {
      *static_cast<bool*>(context) = true; return true;
    }, &called);
  }
};
}

namespace {
using namespace canvas;
class InspectRuntime final : public interaction::CanvasEditingRuntime {
 public:
  void setDesignForTest(std::optional<semantic::DesignStateV1> value) {
    semantic::internal::ObjectStoreMutator::swapDesignState(semanticObjects_, value);
  }
  bool insertForTest(semantic::ObjectRecord value) {
    return semantic::internal::ObjectStoreMutator::insertFresh(semanticObjects_, std::move(value));
  }
  bool replaceForTest(semantic::ObjectRecord value) {
    return semantic::internal::ObjectStoreMutator::replaceExisting(semanticObjects_, std::move(value));
  }
  std::uint64_t objectOrdinalForTest() const noexcept { return nextObjectIdentityOrdinal_; }
  std::uint64_t operationOrdinalForTest() const noexcept { return nextHistoryOperationOrdinal_; }
  void allowComponentsForTest() noexcept { multiSelectionPermissionAllowed_ = true; ++multiSelectionPermissionRevision_; }
  bool hasDesignForTest() const noexcept { return semanticObjects_.designState().has_value(); }
  bool acceptedAdoptionForTest() const noexcept { return acceptedAdoptionEvidence_.has_value(); }
  IncrementalRuntimeCoordinator& sceneForTest() noexcept { return *sceneCoordinator_; }
};

// These are actual operations through OperationEngine and CanvasEditingRuntime;
// no design state, history, or canonical object store is injected.
semantic::Operation firstFrame(semantic::DocumentId document) {
  using namespace semantic;
  const auto id = [](unsigned n) { return foundation::ObjectId::fromUint64(n); };
  ObjectRecord frame;
  frame.id = id(201); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
  frame.placement.order_key = OrderKey({1});
  FrameContentV1 content; content.axis = DesignAxis::kHorizontal;
  content.width = {DesignSizing::kFixed, 100}; content.height = {DesignSizing::kHug, {}};
  content.main_align = DesignAlign::kStart; content.cross_align = DesignAlign::kStart;
  frame.content = content;
  semantic::internal::IdentityRecord identity;
  identity.key = {semantic::internal::IdentityScope::kDocument, frame.id, {}, {}};
  identity.origin.creation_operation = OperationId{id(202)};
  identity.origin.initial_role = semantic::internal::IdentityRole::kObject;
  identity.role = semantic::internal::IdentityRole::kObject;
  EditDesignStateOpV1 edit;
  edit.after = DesignStateV1{};
  edit.after->document_identities.push_back(identity);
  edit.objects.push_back({frame.id, std::nullopt, frame});
  return {OperationId{id(202)}, document, 1, 1, edit};
}
}

int main() {
  using namespace canvas;
  {
    // A bound checkpoint grants read-only Scene recovery. Faults must leave
    // the same owner reusable, with no inferred ledger or History entry.
    InspectRuntime runtime;
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    const auto forward = firstFrame(runtime.documentId());
    const auto& edit = std::get<semantic::EditDesignStateOpV1>(forward.payload);
    semantic::SemanticSnapshot checkpoint;
    checkpoint.document_id = runtime.documentId();
    checkpoint.schema_version = 4;
    checkpoint.design_state = edit.after;
    checkpoint.objects = {*edit.objects.front().after};
    checkpoint.manifest_present = true;
    checkpoint.document_revision = 1;
    checkpoint.recovery_frontier = {8, 1, 16, 1, 24, 1};
    checkpoint.digest_algorithm = 1;
    assert(semantic::SnapshotCodec::populateRequirements(checkpoint));
    assert(semantic::SnapshotCodec::bindDigests(checkpoint, semantic::SnapshotCapability::kCurrent));
    const semantic::SnapshotBootstrapper::CheckpointBinding binding{checkpoint.document_id, 1,
        checkpoint.recovery_frontier, checkpoint.checkpoint_digest};
    auto& coordinator = runtime.sceneForTest();
    const auto revision = runtime.sceneRevision();
    for (auto fault : {RuntimeCheckpoint::kBeforeRuntimePrepare, RuntimeCheckpoint::kAfterRuntimePrepare,
                       RuntimeCheckpoint::kBeforeBoundsPrepare, RuntimeCheckpoint::kAfterBoundsPrepare}) {
      IncrementalRuntimeTestAccess::fail(coordinator, fault);
      assert(runtime.restoreSnapshotBeforeSurface(checkpoint, binding, manifest) ==
             interaction::SnapshotRestoreOutcome::kSceneFailed);
      assert(runtime.semanticObjectCount() == 0 && !runtime.hasDesignForTest() &&
          !IncrementalRuntimeTestAccess::pending(coordinator) && runtime.sceneRevision() == revision &&
          runtime.canonicalCommitOrdinal() == 0 && runtime.semanticGeneration().value() == 0);
    }
    IncrementalRuntimeTestAccess::clear(coordinator);
    assert(runtime.restoreSnapshotBeforeSurface(checkpoint, binding, manifest) ==
           interaction::SnapshotRestoreOutcome::kRestored);
    assert(runtime.bindSurface(256, 256) && runtime.snapshotCaptureReady() && runtime.sceneRevision() > revision &&
        !runtime.acceptedAdoptionForTest() && !runtime.canUndo() && !runtime.canRedo() &&
        coordinator.runtimeScene().records().size() == 1 &&
        coordinator.runtimeScene().records().front().objectId == edit.objects.front().object_id);
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    assert(port.acceptedOperations() && !port.acceptedOperations()->find(forward.id) &&
        !port.reserveDesignCompensationId() && !runtime.undo() && !runtime.redo());
    assert(runtime.presentCanonicalFrame(100, 0.0, false));
  }
  {
    // Real accepted ledger entries appear only after a same-owner intent
    // commits. This exercises ordinary Group behavior while design admission
    // remains closed, without injecting a store or an accepted record.
    semantic::IndexedObjectStore objects;
    semantic::AppliedOperationLedger ledger;
    semantic::SemanticGenerationState generation, foreignGeneration;
    semantic::CanonicalCommitClock clock{semantic::RuntimeEpoch{1}}, foreignClock{semantic::RuntimeEpoch{1}};
    semantic::ResourceManifest manifest;
    semantic::OperationEngine engine;
    semantic::ObjectRecord group;
    group.id = foundation::ObjectId::fromUint64(190);
    group.kind = semantic::ObjectKind::kGroup; group.kind_version = 1;
    group.placement.order_key = semantic::OrderKey({1}); group.content = semantic::GroupContent{};
    const semantic::DocumentId doc{foundation::ObjectId::fromUint64(191)};
    const semantic::Operation first{semantic::OperationId{foundation::ObjectId::fromUint64(192)}, doc, 1, 1,
        semantic::InsertObjectsOp{{group}}};
    auto otherGroup = group; otherGroup.id = foundation::ObjectId::fromUint64(193);
    const semantic::Operation other{semantic::OperationId{foundation::ObjectId::fromUint64(194)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(195)}, 1, 1,
        semantic::InsertObjectsOp{{otherGroup}}};
    const std::array mixed{first, other};
    assert(!engine.prepareIntent(mixed, semantic::ApplySource::kLocalInteraction,
        objects, manifest, ledger, generation, clock));
    const std::array one{first};
    auto intent = engine.prepareIntent(one, semantic::ApplySource::kLocalInteraction,
        objects, manifest, ledger, generation, clock);
    assert(intent && !objects.find(group.id) && !ledger.find(first.id));
    assert(!engine.commitIntent(*intent, foreignGeneration, clock));
    assert(!engine.commitIntent(*intent, generation, foreignClock));
    assert(!objects.find(group.id) && !ledger.find(first.id) && generation.current().value() == 0 &&
        foreignGeneration.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0 &&
        foreignClock.lastCommittedOrdinal().value() == 0);
    assert(engine.commitIntent(*intent, generation, clock));
    const auto accepted = ledger.find(first.id);
    assert(accepted && accepted->canonical_operation.id == first.id &&
        accepted->canonical_operation.document_id == doc &&
        std::get<semantic::InsertObjectsOp>(accepted->canonical_operation.payload).objects.front() == group);
    assert(objects.find(group.id) && generation.current().value() == 1 && clock.lastCommittedOrdinal().value() == 1);
    assert(!engine.commitIntent(*intent, generation, clock));
    auto later = other; later.document_id = doc;
    const std::array laterBatch{later};
    auto stale = engine.prepareIntent(laterBatch, semantic::ApplySource::kLocalInteraction,
        objects, manifest, ledger, generation, clock);
    assert(stale && !ledger.find(later.id));
    auto intervening = group; intervening.id = foundation::ObjectId::fromUint64(196);
    const semantic::Operation remote{semantic::OperationId{foundation::ObjectId::fromUint64(197)}, doc, 1, 1,
        semantic::InsertObjectsOp{{intervening}}};
    assert(engine.apply(remote, semantic::ApplySource::kRemoteSync, objects, manifest, ledger, generation, clock)
        .disposition == semantic::ApplyDisposition::kApplied);
    assert(!engine.commitIntent(*stale, generation, clock) && !objects.find(otherGroup.id) &&
        !ledger.find(later.id) && ledger.find(remote.id) && generation.current().value() == 2 &&
        clock.lastCommittedOrdinal().value() == 2);
  }
  {
    semantic::IndexedObjectStore objects;
    semantic::AppliedOperationLedger ledger;
    semantic::SemanticGenerationState generation;
    semantic::CanonicalCommitClock clock{semantic::RuntimeEpoch{1}};
    semantic::ResourceManifest manifest;
    const auto op = firstFrame(semantic::DocumentId{foundation::ObjectId::fromUint64(203)});
    using Block = semantic::internal::OrdinaryFrameBlockReason;
    const auto inspect = [&](const semantic::Operation& candidate, const semantic::ResourceManifest* resources) {
      return semantic::internal::rejectUnreadyOrdinaryFrameCreation(candidate,
          std::get<semantic::EditDesignStateOpV1>(candidate.payload), {objects, ledger, resources});
    };
    assert(semantic::validatePayloadStructure(op).ok());
    assert(inspect(op, &manifest) == Block::kCommitPrerequisitesUnavailable);
    assert(inspect(op, nullptr) == Block::kResourceEvidenceUnavailable);
    const auto rejected = semantic::OperationEngine{}.apply(op, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(rejected.disposition == semantic::ApplyDisposition::kRejected && !rejected.commit_record &&
        rejected.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    assert(objects.size() == 0 && !objects.designState() && !ledger.find(op.id) &&
        generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0 && manifest.entries.empty());
    const auto missingResource = semantic::OperationEngine{}.apply(op, semantic::ApplySource::kRestoreReplay,
        objects, ledger, generation, clock);
    assert(missingResource.disposition == semantic::ApplyDisposition::kRejected &&
        missingResource.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    auto forged = op;
    auto& edit = std::get<semantic::EditDesignStateOpV1>(forged.payload);
    edit.after->document_identities.front().origin.creation_operation =
        semantic::OperationId{foundation::ObjectId::fromUint64(204)};
    assert(inspect(forged, &manifest) == Block::kIdentityProvenanceUnavailable);
    const auto missingIdentity = semantic::OperationEngine{}.apply(forged, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(missingIdentity.disposition == semantic::ApplyDisposition::kRejected &&
        missingIdentity.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    auto stale = op;
    std::get<semantic::EditDesignStateOpV1>(stale.payload).before = semantic::DesignStateV1{};
    assert(inspect(stale, &manifest) == Block::kPreimageMismatch);
    const auto staleResult = semantic::OperationEngine{}.apply(stale, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(staleResult.disposition == semantic::ApplyDisposition::kRejected &&
        staleResult.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    auto dynamic = op;
    std::get<semantic::EditDesignStateOpV1>(dynamic.payload).after->variables.push_back(
        {foundation::ObjectId::fromUint64(207), semantic::VariableType::kSpacing, 4.0});
    assert(inspect(dynamic, &manifest) == Block::kUnsupportedDesignShape);
    const auto unsupported = semantic::OperationEngine{}.apply(dynamic, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(unsupported.disposition == semantic::ApplyDisposition::kRejected &&
        unsupported.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    assert(objects.size() == 0 && !objects.designState() && !ledger.find(op.id) &&
        generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0);

    semantic::ObjectRecord existing;
    existing.id = foundation::ObjectId::fromUint64(201);
    existing.kind = semantic::ObjectKind::kGroup; existing.kind_version = 1;
    existing.placement.order_key = semantic::OrderKey({1}); existing.content = semantic::GroupContent{};
    const semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(205)}, op.document_id, 1, 1,
        semantic::InsertObjectsOp{{existing}}};
    const auto accepted = semantic::OperationEngine{}.apply(insert, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(accepted.disposition == semantic::ApplyDisposition::kApplied && ledger.find(insert.id));
    auto reused = op;
    reused.id = insert.id;
    std::get<semantic::EditDesignStateOpV1>(reused.payload).after->document_identities.front().origin.creation_operation = insert.id;
    const auto reusedResult = semantic::OperationEngine{}.apply(reused, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(reusedResult.disposition == semantic::ApplyDisposition::kRejected &&
        reusedResult.error.issue == semantic::StatefulIssue::kOperationIdCollision);
    assert(inspect(op, &manifest) == Block::kObjectAlreadyExists);
    const auto collision = semantic::OperationEngine{}.apply(op, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(collision.disposition == semantic::ApplyDisposition::kRejected &&
        collision.error.issue == semantic::StatefulIssue::kInvalidApplicability && !collision.commit_record);
    auto adoption = op;
    auto& newEdit = std::get<semantic::EditDesignStateOpV1>(adoption.payload);
    const auto freshId = foundation::ObjectId::fromUint64(206);
    newEdit.objects.front().object_id = freshId;
    newEdit.objects.front().after->id = freshId;
    newEdit.after->document_identities.front().key.id = freshId;
    assert(inspect(adoption, &manifest) == Block::kIdentityProvenanceUnavailable);
    const auto unproven = semantic::OperationEngine{}.apply(adoption, semantic::ApplySource::kRemoteSync,
        objects, manifest, ledger, generation, clock);
    assert(unproven.disposition == semantic::ApplyDisposition::kRejected &&
        unproven.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    assert(objects.size() == 1 && objects.find(existing.id) && *objects.find(existing.id) == existing &&
        !objects.designState() && !ledger.find(op.id) && generation.current().value() == 1 &&
        clock.lastCommittedOrdinal().value() == 1);
  }
  {
    InspectRuntime runtime;
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    const auto initial = runtime.captureSemanticReadView();
    assert(initial);
    const auto op = firstFrame(runtime.documentId());
    {
      // Semantic preparation uses a real empty store, ledger and manifest;
      // it is not an admission or a canonical commit.
      semantic::IndexedObjectStore objects;
      semantic::AppliedOperationLedger ledger;
      semantic::SemanticGenerationState generation;
      semantic::CanonicalCommitClock clock{semantic::RuntimeEpoch{1}};
      semantic::OperationEngine engine;
      const auto candidate = engine.prepare(op, {objects, ledger, &manifest});
      assert(candidate.disposition == semantic::PrepareDisposition::kPrepared && candidate.plan &&
          candidate.plan->creates.size() == 1 && candidate.plan->design_state &&
          *candidate.plan->design_state == std::get<semantic::EditDesignStateOpV1>(op.payload).after &&
          objects.size() == 0 && !objects.designState() && !ledger.find(op.id));
      class GateProbe final : public semantic::OperationAdmission {
       public:
        bool called = false;
        bool admit(const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
                   const semantic::StagedObjectView&) override { called = true; return true; }
      } gate;
      const auto applied = engine.apply(op, semantic::ApplySource::kLocalInteraction,
          objects, manifest, ledger, generation, clock, &gate);
      assert(applied.disposition == semantic::ApplyDisposition::kRejected && !applied.commit_record &&
          !gate.called && objects.size() == 0 && !objects.designState() && !ledger.find(op.id) &&
          generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0);
      const std::array one{op};
      assert(!engine.prepareIntent(one, semantic::ApplySource::kLocalInteraction,
          objects, manifest, ledger, generation, clock));
      auto badOrigin = op;
      std::get<semantic::EditDesignStateOpV1>(badOrigin.payload).after->document_identities.front()
          .origin.creation_operation = semantic::OperationId{foundation::ObjectId::fromUint64(777)};
      assert(engine.prepare(badOrigin, {objects, ledger, &manifest}).disposition ==
          semantic::PrepareDisposition::kRejected);
      auto invalidSize = op;
      auto& invalidFrame = std::get<semantic::FrameContentV1>(
          std::get<semantic::EditDesignStateOpV1>(invalidSize.payload).objects.front().after->content);
      invalidFrame.width.fixed_value = std::numeric_limits<double>::quiet_NaN();
      assert(engine.prepare(invalidSize, {objects, ledger, &manifest}).disposition ==
          semantic::PrepareDisposition::kRejected);
      auto unboundedKey = op;
      std::get<semantic::EditDesignStateOpV1>(unboundedKey.payload).objects.front().after->placement.order_key =
          semantic::OrderKey(std::vector<std::uint8_t>(33, 1));
      assert(engine.prepare(unboundedKey, {objects, ledger, &manifest}).disposition ==
          semantic::PrepareDisposition::kRejected);
      auto extraIdentity = op;
      auto& identityList = std::get<semantic::EditDesignStateOpV1>(extraIdentity.payload).after->document_identities;
      identityList.push_back(identityList.front());
      assert(engine.prepare(extraIdentity, {objects, ledger, &manifest}).disposition ==
          semantic::PrepareDisposition::kRejected);
      auto nonemptyManifest = manifest;
      nonemptyManifest.entries.emplace_back();
      assert(engine.prepare(op, {objects, ledger, &nonemptyManifest}).disposition ==
          semantic::PrepareDisposition::kRejected);
      assert(objects.size() == 0 && !objects.designState() && !ledger.find(op.id) &&
          generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0);
    }
    // This goes through the real intent owner. Design admission is still
    // closed, so neither an accepted operation nor migration evidence can be
    // manufactured by preparation or a repeated failed request.
    const std::array designIntent{op};
    assert(runtime.beginExplicitIntent());
    assert(!runtime.prepareExplicitIntent(designIntent));
    assert(!runtime.commitExplicitIntent());
    assert(runtime.beginExplicitIntent());
    assert(!runtime.prepareExplicitIntent(designIntent));
    assert(runtime.ownsSemanticReadView(*initial) && initial->size() == 0 &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    // A mixed intent cannot reserve or consume a design history entry, even
    // when its ordinary operation would otherwise be eligible on this owner.
    semantic::ObjectRecord mixedGroup;
    mixedGroup.id = foundation::ObjectId::fromUint64(210);
    mixedGroup.kind = semantic::ObjectKind::kGroup; mixedGroup.kind_version = 1;
    mixedGroup.placement.order_key = semantic::OrderKey({1}); mixedGroup.content = semantic::GroupContent{};
    const semantic::Operation insertGroup{semantic::OperationId{foundation::ObjectId::fromUint64(211)},
        runtime.documentId(), 1, 1, semantic::InsertObjectsOp{{mixedGroup}}};
    const std::array mixedIntent{insertGroup, op};
    assert(runtime.beginExplicitIntent());
    assert(!runtime.prepareExplicitIntent(mixedIntent));
    assert(!runtime.commitExplicitIntent());
    auto foreignDesign = op;
    foreignDesign.document_id = semantic::DocumentId{foundation::ObjectId::fromUint64(999)};
    const std::array foreignIntent{foreignDesign};
    assert(runtime.beginExplicitIntent());
    assert(!runtime.prepareExplicitIntent(foreignIntent));
    assert(!runtime.commitExplicitIntent());
    assert(runtime.ownsSemanticReadView(*initial) && initial->size() == 0 &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo() && manifest.entries.empty());
    const auto rejected = runtime.applyExternalOperation(op, semantic::ApplySource::kRemoteSync);
    assert(rejected.disposition == semantic::ApplyDisposition::kRejected && !rejected.commit_record &&
        rejected.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    assert(runtime.ownsSemanticReadView(*initial) && initial->size() == 0 &&
        initial->designStateStatus() == semantic::DesignStateReadStatus::kAbsent &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo() && manifest.entries.empty());
    // The admission stub is deliberately injected; the Runtime, document,
    // object store and operation are real. A foreign document must be rejected
    // before an admission callback or canonical mutation can occur.
    class Admission final : public semantic::OperationAdmission {
     public:
      bool called = false;
      bool admit(const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
                 const semantic::StagedObjectView&) override { called = true; return true; }
    } admission;
    semantic::ObjectRecord foreignGroup;
    foreignGroup.id = foundation::ObjectId::fromUint64(208);
    foreignGroup.kind = semantic::ObjectKind::kGroup; foreignGroup.kind_version = 1;
    foreignGroup.placement.order_key = semantic::OrderKey({1}); foreignGroup.content = semantic::GroupContent{};
    const semantic::Operation foreignAdmitted{semantic::OperationId{foundation::ObjectId::fromUint64(209)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(999)}, 1, 1,
        semantic::InsertObjectsOp{{foreignGroup}}};
    auto& historyPort = static_cast<interaction::HistorySubmitPort&>(runtime);
    using DesignDisposition = interaction::HistorySubmitPort::DesignSubmitDisposition;
    bool designCommitted = false;
    const auto designCommit = +[](void* context, const semantic::CanonicalCommitRecord&,
                                  const semantic::Operation&) noexcept {
      *static_cast<bool*>(context) = true;
    };
    assert(historyPort.historyAdmissionGeneration() == runtime.semanticGeneration());
    const auto beforeOperationOrdinal = runtime.operationOrdinalForTest();
    assert(historyPort.submitDesignCompensation(op, {}, designCommit, &designCommitted) ==
        DesignDisposition::kRejected && !designCommitted && runtime.operationOrdinalForTest() == beforeOperationOrdinal &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    auto unsupportedCompensation = op;
    auto& claimedInverse = std::get<semantic::EditDesignStateOpV1>(unsupportedCompensation.payload);
    claimedInverse.before = claimedInverse.after;
    claimedInverse.inverse_of_operation_id = semantic::OperationId{foundation::ObjectId::fromUint64(212)};
    assert(historyPort.submitDesignCompensation(unsupportedCompensation, {}, designCommit, &designCommitted) ==
        DesignDisposition::kRejected && !designCommitted && runtime.operationOrdinalForTest() == beforeOperationOrdinal &&
        historyPort.acceptedOperations() && !historyPort.acceptedOperations()->find(unsupportedCompensation.id) &&
        runtime.ownsSemanticReadView(*initial) && !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()));
    struct StagingProbe {
      InspectRuntime* owner; interaction::HistorySubmitPort* port;
      bool sawPostState = false; bool rejectedReentry = false; bool rejectedId = false; bool read = false;
      bool scenePrepared = false;
    } probe{&runtime, &historyPort};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<StagingProbe*>(context);
      if (phase == 107U) {
        state.sawPostState = true; state.rejectedReentry = !state.owner->beginExplicitIntent();
        state.rejectedId = state.port->allocateOperationId().isZero();
      }
      if (phase == 130U) state.read = true;
      if (phase == 131U) state.scenePrepared = state.owner->sceneForTest().intentBasisMatches();
    }, &probe);
    assert(historyPort.submitDesignAdmitted(op, admission, designCommit, &designCommitted) ==
        DesignDisposition::kRejected);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(probe.sawPostState && probe.rejectedReentry && probe.rejectedId && probe.read && probe.scenePrepared &&
        !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) &&
        runtime.operationOrdinalForTest() == beforeOperationOrdinal && historyPort.acceptedOperations() &&
        !historyPort.acceptedOperations()->find(op.id));
    auto otherDocument = op;
    otherDocument.document_id = semantic::DocumentId{foundation::ObjectId::fromUint64(999)};
    assert(historyPort.submitDesignAdmitted(otherDocument, admission, designCommit, &designCommitted) ==
        DesignDisposition::kRejected);
    bool wrongThreadRejected = false;
    std::thread wrongOwner([&] {
      wrongThreadRejected = !historyPort.historyAdmissionGeneration() &&
          historyPort.submitDesignAdmitted(op, admission, designCommit, &designCommitted) ==
              DesignDisposition::kRejected &&
          historyPort.submitDesignCompensation(op, {}, designCommit, &designCommitted) == DesignDisposition::kRejected;
    });
    wrongOwner.join();
    assert(wrongThreadRejected && !admission.called && !designCommitted &&
        runtime.ownsSemanticReadView(*initial) && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    assert(!historyPort.submitAdmitted(foreignAdmitted, semantic::ApplySource::kLocalInteraction, admission).accepted &&
        !admission.called && runtime.ownsSemanticReadView(*initial) && initial->size() == 0 &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0);
    // An owner-allocated inverse ID cannot turn an unaccepted first operation
    // or missing retained migration evidence into a history candidate.
    const auto missingEvidenceInverse = historyPort.allocateOperationId();
    assert(!missingEvidenceInverse.isZero() &&
        !historyPort.constructDesignHistoryInverse(op, missingEvidenceInverse) &&
        historyPort.acceptedOperations() && !historyPort.acceptedOperations()->find(op.id) &&
        runtime.ownsSemanticReadView(*initial) && runtime.canonicalCommitOrdinal() == 0);
    auto foreign = op;
    foreign.document_id = semantic::DocumentId{foundation::ObjectId::fromUint64(999)};
    const auto foreignResult = runtime.applyExternalOperation(foreign, semantic::ApplySource::kRemoteSync);
    assert(foreignResult.disposition == semantic::ApplyDisposition::kRejected && !foreignResult.commit_record &&
        runtime.ownsSemanticReadView(*initial) && initial->size() == 0 && runtime.canonicalCommitOrdinal() == 0);
    const auto wrongSource = runtime.applyExternalOperation(op, semantic::ApplySource::kLocalInteraction);
    assert(wrongSource.disposition == semantic::ApplyDisposition::kRejected && !wrongSource.commit_record &&
        runtime.ownsSemanticReadView(*initial) && runtime.canonicalCommitOrdinal() == 0);
    semantic::ObjectRecord group;
    group.id = foundation::ObjectId::fromUint64(210);
    group.kind = semantic::ObjectKind::kGroup; group.kind_version = 1;
    group.placement.order_key = semantic::OrderKey({1}); group.content = semantic::GroupContent{};
    const semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(211)},
        runtime.documentId(), 1, 1, semantic::InsertObjectsOp{{group}}};
    assert(runtime.applyExternalOperation(insert, semantic::ApplySource::kRemoteSync).disposition ==
        semantic::ApplyDisposition::kApplied);
    const auto ordinaryView = runtime.captureSemanticReadView();
    assert(ordinaryView && ordinaryView->find(group.id));
    // Collision against a real accepted Group operation is not a design
    // duplicate and cannot call either admission or the history commit.
    auto collision = op;
    collision.id = insert.id;
    assert(historyPort.submitDesignAdmitted(collision, admission, designCommit, &designCommitted) ==
        DesignDisposition::kRejected && !admission.called && !designCommitted);
    const auto needsAdoption = runtime.applyExternalOperation(op, semantic::ApplySource::kRemoteSync);
    assert(needsAdoption.disposition == semantic::ApplyDisposition::kRejected && !needsAdoption.commit_record &&
        needsAdoption.error.issue == semantic::StatefulIssue::kInvalidApplicability);
    assert(runtime.ownsSemanticReadView(*ordinaryView) && ordinaryView->size() == 1 &&
        ordinaryView->find(group.id) && *ordinaryView->find(group.id) == group &&
        runtime.semanticGeneration().value() == 1 && runtime.canonicalCommitOrdinal() == 1 &&
        !runtime.canUndo() && !runtime.canRedo());
  }
  {
    // Only the resource-revision change is injected; Runtime, Engine,
    // staged plan and ledger are real. A stale owner view must discard the
    // whole reservation without invoking History or publishing a record.
    InspectRuntime runtime;
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    const auto view = runtime.captureSemanticReadView();
    assert(view);
    const auto op = firstFrame(runtime.documentId());
    class Admission final : public semantic::OperationAdmission {
     public:
      bool called = false;
      bool admit(const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
                 const semantic::StagedObjectView&) override { called = true; return true; }
    } admission;
    struct StaleProbe { semantic::ResourceManifest* manifest; bool changed = false; } probe{&manifest};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<StaleProbe*>(context);
      if (phase == 130U && !state.changed) { ++state.manifest->manifest_revision; state.changed = true; }
    }, &probe);
    bool committed = false;
    const auto callback = +[](void* context, const semantic::CanonicalCommitRecord&,
                              const semantic::Operation&) noexcept { *static_cast<bool*>(context) = true; };
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    assert(port.submitDesignAdmitted(op, admission, callback, &committed) ==
        interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    const auto current = runtime.captureSemanticReadView();
    assert(probe.changed && !runtime.ownsSemanticReadView(*view) && current && current->size() == 0 &&
        current->designStateStatus() == semantic::DesignStateReadStatus::kAbsent && !admission.called &&
        !committed && port.acceptedOperations() && !port.acceptedOperations()->find(op.id) &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
  }
  {
    // The value request uses the actual owner allocator, History entry and
    // Engine. The observer only observes the stage and attempts reentry.
    InspectRuntime runtime;
    const auto origin = foundation::ObjectId::fromUint64(901);
    assert(runtime.setInitialOperationNamespace(origin));
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    struct Sink final : interaction::LocalOperationSink {
      unsigned prepared = 0, aborted = 0, published = 0;
      bool preparePublication(std::span<const semantic::Operation>) noexcept override { ++prepared; return false; }
      void abortPreparedPublication() noexcept override { ++aborted; }
      void applied(const semantic::Operation&, const semantic::CanonicalCommitRecord&) noexcept override { ++published; }
      interaction::AxisOperationStatus status(const semantic::OperationId&,
          const semantic::CanonicalCommitStamp&) const noexcept override { return {}; }
    } sink;
    runtime.setLocalOperationSink(&sink);
    const auto before = runtime.captureSemanticReadView();
    assert(before);
    const auto objectOrdinal = runtime.objectOrdinalForTest();
    const auto operationOrdinal = runtime.operationOrdinalForTest();
    const auto sceneGeneration = runtime.qualificationSceneGeneration();
    auto operationBits = foundation::ObjectId::fromUint64(operationOrdinal);
    for (std::size_t i = 0; i < operationBits.bytes.size(); ++i) operationBits.bytes[i] ^= origin.bytes[i];
    const semantic::OperationId reservedOperation{operationBits};
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    const auto sample = firstFrame(runtime.documentId());
    const auto frame = std::get<semantic::FrameContentV1>(
        std::get<semantic::EditDesignStateOpV1>(sample.payload).objects.front().after->content);
    const semantic::OrderKey order({1});
    const semantic::Transform2D transform{};
    struct RequestProbe {
      interaction::HistorySubmitPort* port; bool staged = false; bool blocked = false;
      bool historyPrepared = false; bool outgoingPrepared = false; bool adoptionPrepared = false;
      InspectRuntime* runtime = nullptr; bool reentrantCloseBlocked = false;
    } probe{&port, false, false, false, false, false, &runtime, false};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<RequestProbe*>(context);
      if (phase == 107U) { state.staged = true; state.blocked = state.port->allocateOperationId().isZero(); }
      if (phase == 132U) state.historyPrepared = true;
      if (phase == 136U) state.adoptionPrepared = true;
      if (phase == 133U) {
        state.outgoingPrepared = true;
        state.runtime->close();
        state.reentrantCloseBlocked = state.runtime->surface().available;
      }
    }, &probe);
    assert(!runtime.createEmptyFrame(frame, order, transform));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(probe.staged && probe.blocked && probe.historyPrepared && probe.outgoingPrepared && probe.adoptionPrepared &&
        probe.reentrantCloseBlocked && !runtime.acceptedAdoptionForTest() &&
        sink.prepared == 0 && sink.aborted == 0 && sink.published == 0 && runtime.objectOrdinalForTest() == objectOrdinal &&
        runtime.operationOrdinalForTest() == operationOrdinal && runtime.ownsSemanticReadView(*before) &&
        before->size() == 0 && runtime.qualificationSceneGeneration() == sceneGeneration &&
        port.acceptedOperations() && !port.acceptedOperations()->find(reservedOperation) &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    assert(!runtime.createEmptyFrame(frame, order, transform));
    assert(runtime.objectOrdinalForTest() == objectOrdinal && runtime.operationOrdinalForTest() == operationOrdinal &&
        runtime.ownsSemanticReadView(*before) && !port.acceptedOperations()->find(reservedOperation) &&
        runtime.qualificationSceneGeneration() == sceneGeneration);
    IncrementalRuntimeTestAccess::fail(runtime.sceneForTest(), RuntimeCheckpoint::kBeforeBoundsPrepare);
    assert(!runtime.createEmptyFrame(frame, order, transform));
    IncrementalRuntimeTestAccess::clear(runtime.sceneForTest());
    assert(!IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) &&
        runtime.objectOrdinalForTest() == objectOrdinal && runtime.operationOrdinalForTest() == operationOrdinal &&
        runtime.ownsSemanticReadView(*before) && runtime.qualificationSceneGeneration() == sceneGeneration &&
        !port.acceptedOperations()->find(reservedOperation));
    auto invalid = frame;
    invalid.width.fixed_value = std::numeric_limits<double>::quiet_NaN();
    assert(!runtime.createEmptyFrame(invalid, order, transform));
    bool wrongThreadRejected = false;
    std::thread other([&] { wrongThreadRejected = !runtime.createEmptyFrame(frame, order, transform); });
    other.join();
    assert(wrongThreadRejected && runtime.objectOrdinalForTest() == objectOrdinal &&
        runtime.operationOrdinalForTest() == operationOrdinal && runtime.ownsSemanticReadView(*before));
    struct RequestStaleProbe { semantic::ResourceManifest* manifest; unsigned phase; bool changed = false; } staleProbe{&manifest, 131U};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<RequestStaleProbe*>(context);
      if (phase == state.phase && !state.changed) { ++state.manifest->manifest_revision; state.changed = true; }
    }, &staleProbe);
    assert(!runtime.createEmptyFrame(frame, order, transform));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    const auto afterStale = runtime.captureSemanticReadView();
    assert(staleProbe.changed && !runtime.ownsSemanticReadView(*before) && afterStale && afterStale->size() == 0 &&
        runtime.objectOrdinalForTest() == objectOrdinal && runtime.operationOrdinalForTest() == operationOrdinal &&
        !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) &&
        !port.acceptedOperations()->find(reservedOperation) && runtime.qualificationSceneGeneration() == sceneGeneration &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    staleProbe.phase = 132U; staleProbe.changed = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<RequestStaleProbe*>(context);
      if (phase == state.phase && !state.changed) { ++state.manifest->manifest_revision; state.changed = true; }
    }, &staleProbe);
    assert(!runtime.createEmptyFrame(frame, order, transform));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    const auto afterHistoryStale = runtime.captureSemanticReadView();
    assert(staleProbe.changed && !runtime.ownsSemanticReadView(*afterStale) && afterHistoryStale &&
        afterHistoryStale->size() == 0 && runtime.objectOrdinalForTest() == objectOrdinal &&
        runtime.operationOrdinalForTest() == operationOrdinal && !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) &&
        !port.acceptedOperations()->find(reservedOperation) && runtime.qualificationSceneGeneration() == sceneGeneration &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    staleProbe.phase = 133U; staleProbe.changed = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      auto& state = *static_cast<RequestStaleProbe*>(context);
      if (phase == state.phase && !state.changed) { ++state.manifest->manifest_revision; state.changed = true; }
    }, &staleProbe);
    assert(!runtime.createEmptyFrame(frame, order, transform));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(staleProbe.changed && !runtime.ownsSemanticReadView(*afterHistoryStale) &&
        sink.prepared == 0 && sink.aborted == 0 && sink.published == 0 &&
        runtime.objectOrdinalForTest() == objectOrdinal && runtime.operationOrdinalForTest() == operationOrdinal &&
        !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) && !port.acceptedOperations()->find(reservedOperation) &&
        runtime.qualificationSceneGeneration() == sceneGeneration && runtime.semanticGeneration().value() == 0 &&
        runtime.canonicalCommitOrdinal() == 0 && !runtime.canUndo() && !runtime.canRedo());
    runtime.setLocalOperationSink(nullptr);
    runtime.close();
    assert(!runtime.createEmptyFrame(frame, order, transform) &&
        runtime.objectOrdinalForTest() == objectOrdinal && runtime.operationOrdinalForTest() == operationOrdinal);
  }
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  {
    struct Trace final : canvas::qualification::Observer {
      bool staged = false, reserved = false, publish = false;
      std::array<canvas::qualification::Event, 32> events{};
      std::size_t count = 0;
      void observe(const canvas::qualification::Event& event) noexcept override {
        staged |= event.point == canvas::qualification::Point::kSemStaged;
        reserved |= event.point == canvas::qualification::Point::kSemReserved;
        publish |= event.point == canvas::qualification::Point::kSemPublish;
        if (count < events.size()) events[count++] = event;
      }
    };
    InspectRuntime runtime;
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    const auto before = runtime.captureSemanticReadView();
    const auto op = firstFrame(runtime.documentId());
    class Admission final : public semantic::OperationAdmission {
     public:
      bool admit(const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
                 const semantic::StagedObjectView&) override { return true; }
    } admission;
    auto trace = std::make_shared<Trace>();
    auto state = canvas::qualification::Access::bind(runtime, trace);
    canvas::qualification::Handle handle(state);
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    bool committed = false;
    const auto callback = +[](void* context, const semantic::CanonicalCommitRecord&,
                              const semantic::Operation&) noexcept { *static_cast<bool*>(context) = true; };
    for (const auto point : {canvas::qualification::Point::kSemStaged, canvas::qualification::Point::kSemReserved}) {
      trace->staged = trace->reserved = false;
      assert(handle.arm(point));
      assert(port.submitDesignAdmitted(op, admission, callback, &committed) ==
          interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected);
      assert(trace->staged && (point != canvas::qualification::Point::kSemReserved || trace->reserved) &&
          !handle.armed() && !committed && before && runtime.ownsSemanticReadView(*before) && before->size() == 0 &&
          port.acceptedOperations() && !port.acceptedOperations()->find(op.id) &&
          runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
          !runtime.canUndo() && !runtime.canRedo());
    }
    trace->staged = trace->reserved = false;
    bool read = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      if (phase == 130U) *static_cast<bool*>(context) = true;
    }, &read);
    assert(port.submitDesignAdmitted(op, admission, callback, &committed) ==
        interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(trace->staged && trace->reserved && read && !committed && runtime.ownsSemanticReadView(*before));
    // A real ordinary intent demonstrates that the publication checkpoint
    // still rejects before any ledger, object or generation write.
    semantic::IndexedObjectStore store;
    semantic::AppliedOperationLedger ledger;
    semantic::SemanticGenerationState generation;
    semantic::CanonicalCommitClock clock{semantic::RuntimeEpoch{1}};
    semantic::OperationEngine engine;
    auto engineTrace = std::make_shared<Trace>();
    auto engineState = canvas::qualification::Access::bindEngine(engine, engineTrace);
    canvas::qualification::Handle engineHandle(engineState);
    semantic::ObjectRecord group;
    group.id = foundation::ObjectId::fromUint64(701); group.kind = semantic::ObjectKind::kGroup;
    group.kind_version = 1; group.placement.order_key = semantic::OrderKey({1});
    group.content = semantic::GroupContent{};
    const semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(702)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(703)}, 1, 1, semantic::InsertObjectsOp{{group}}};
    const std::array operations{insert};
    auto intent = engine.prepareIntent(operations, semantic::ApplySource::kLocalInteraction,
        store, manifest, ledger, generation, clock);
    assert(intent && engineHandle.arm(canvas::qualification::Point::kSemPublish));
    assert(!engine.commitIntent(*intent, generation, clock) && engineTrace->publish &&
        store.size() == 0 && !ledger.find(insert.id) && generation.current().value() == 0 &&
        clock.lastCommittedOrdinal().value() == 0);
    intent.reset();
    auto secondGroup = group;
    secondGroup.id = foundation::ObjectId::fromUint64(704);
    secondGroup.placement.order_key = semantic::OrderKey({2});
    const semantic::Operation second{semantic::OperationId{foundation::ObjectId::fromUint64(705)},
        insert.document_id, 1, 1, semantic::InsertObjectsOp{{secondGroup}}};
    const std::array two{insert, second};
    engineTrace->count = 0;
    intent = engine.prepareIntent(two, semantic::ApplySource::kLocalInteraction, store, manifest, ledger, generation, clock);
    assert(intent && engineTrace->count == 4 &&
        engineTrace->events[0].point == canvas::qualification::Point::kSemStaged &&
        engineTrace->events[1].point == canvas::qualification::Point::kSemReserved &&
        engineTrace->events[2].point == canvas::qualification::Point::kSemStaged &&
        engineTrace->events[3].point == canvas::qualification::Point::kSemReserved &&
        engineTrace->events[0].semanticGeneration == 0 && engineTrace->events[0].commitOrdinal == 0 &&
        engineTrace->events[2].semanticGeneration == 1 && engineTrace->events[2].commitOrdinal == 1);
    assert(engineHandle.arm(canvas::qualification::Point::kSemPublish, second.id));
    assert(!engine.commitIntent(*intent, generation, clock) && engineTrace->count == 6 &&
        engineTrace->events[4].point == canvas::qualification::Point::kSemPublish &&
        engineTrace->events[4].operation == insert.id && engineTrace->events[4].semanticGeneration == 0 &&
        engineTrace->events[4].commitOrdinal == 0 &&
        engineTrace->events[5].point == canvas::qualification::Point::kSemPublish && engineTrace->events[5].operation == second.id &&
        engineTrace->events[5].semanticGeneration == 1 && engineTrace->events[5].commitOrdinal == 1 &&
        !engineHandle.armed() && store.size() == 0 && !ledger.find(insert.id) && !ledger.find(second.id) &&
        generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0);
    assert(engineHandle.arm(canvas::qualification::Point::kSemPublish, insert.id));
    semantic::SemanticGenerationState foreignGeneration;
    assert(!engine.commitIntent(*intent, foreignGeneration, clock) && !engineHandle.armed());
    intent.reset();
    intent = engine.prepareIntent(two, semantic::ApplySource::kLocalInteraction, store, manifest, ledger, generation, clock);
    assert(intent && engineHandle.arm(canvas::qualification::Point::kSemPublish, second.id));
    intent.reset();
    assert(!engineHandle.armed() && store.size() == 0 && !ledger.find(insert.id) && !ledger.find(second.id));
    engineTrace->count = 0;
    intent = engine.prepareIntent(two, semantic::ApplySource::kLocalInteraction, store, manifest, ledger, generation, clock);
    assert(intent && engine.commitIntent(*intent, generation, clock) && engineTrace->count == 8 &&
        engineTrace->events[4].point == canvas::qualification::Point::kSemPublish &&
        engineTrace->events[5].point == canvas::qualification::Point::kSemPublish &&
        engineTrace->events[6].point == canvas::qualification::Point::kSemDone &&
        engineTrace->events[6].semanticGeneration == 1 && engineTrace->events[6].commitOrdinal == 1 &&
        engineTrace->events[7].point == canvas::qualification::Point::kSemDone &&
        engineTrace->events[7].semanticGeneration == 2 && engineTrace->events[7].commitOrdinal == 2 &&
        store.size() == 2 && ledger.find(insert.id) && ledger.find(second.id));
    InspectRuntime early;
    semantic::ResourceManifest earlyManifest;
    early.bindResourceManifest(&earlyManifest);
    assert(early.bindSurface(256, 256));
    auto earlyTrace = std::make_shared<Trace>();
    auto groupStates = canvas::qualification::Access::bindGroup(early, earlyTrace);
    canvas::qualification::Handle historyHandle(groupStates[2]);
    assert(historyHandle.arm(canvas::qualification::Point::kHistReady));
    const semantic::FrameContentV1 emptyFrame;
    assert(!early.createEmptyFrame(emptyFrame, semantic::OrderKey({1}), semantic::Transform2D{}) &&
        !historyHandle.armed() && early.semanticGeneration().value() == 0 && early.canonicalCommitOrdinal() == 0 &&
        !early.canUndo() && !early.canRedo());
    assert(historyHandle.arm(canvas::qualification::Point::kHistReady));
    auto foreignOp = firstFrame(semantic::DocumentId{foundation::ObjectId::fromUint64(999)});
    auto& earlyPort = static_cast<interaction::HistorySubmitPort&>(early);
    assert(earlyPort.submitDesignAdmitted(foreignOp, admission, callback, &committed) ==
        interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected && !historyHandle.armed() &&
        early.semanticGeneration().value() == 0 && early.canonicalCommitOrdinal() == 0);
  }
#endif
  {
    // Actual Runtime reservation, without manufacturing an accepted design
    // operation: rejected construction and cancellation leave the owner ID.
    InspectRuntime runtime;
    const auto origin = foundation::ObjectId::fromUint64(920);
    assert(runtime.setInitialOperationNamespace(origin));
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    const auto before = runtime.operationOrdinalForTest();
    const auto scene = runtime.qualificationSceneGeneration();
    auto token = port.reserveDesignCompensationId();
    assert(token && !token->id().isZero() && runtime.operationOrdinalForTest() == before &&
        !port.reserveDesignCompensationId() && port.allocateOperationId().isZero());
    const auto id = token->id();
    bool wrongThreadRejected = false;
    std::thread foreign([&] { wrongThreadRejected = !port.reserveDesignCompensationId(); });
    foreign.join();
    assert(wrongThreadRejected && !port.constructReservedDesignHistoryInverse(firstFrame(runtime.documentId()), *token));
    bool committed = false;
    const auto callback = +[](void* value, const semantic::CanonicalCommitRecord&, const semantic::Operation&) noexcept {
      *static_cast<bool*>(value) = true;
    };
    struct CompensationProbe { bool staged = false, scene = false, queued = false; } probe;
    semantic::internal::setIntentPrepareTestObserver(+[](void* value, unsigned phase, std::size_t) noexcept {
      auto& probe = *static_cast<CompensationProbe*>(value);
      if (phase == 142U) probe.staged = true;
      if (phase == 144U) probe.scene = true;
      if (phase == 137U) probe.queued = true;
    }, &probe);
    auto missingWitness = firstFrame(runtime.documentId());
    missingWitness.id = id;
    auto& missingEdit = std::get<semantic::EditDesignStateOpV1>(missingWitness.payload);
    missingEdit.before = missingEdit.after;
    missingEdit.inverse_of_operation_id = semantic::OperationId{foundation::ObjectId::fromUint64(922)};
    assert(port.submitReservedDesignCompensation(missingWitness, {}, *token, callback, &committed) ==
        interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected);
    assert(port.submitReservedDesignCompensation(firstFrame(runtime.documentId()), {}, *token, callback, &committed) ==
        interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected && !committed &&
        !probe.staged && !probe.scene && !probe.queued && runtime.operationOrdinalForTest() == before);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    runtime.close();
    assert(runtime.surface().available && runtime.operationOrdinalForTest() == before &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        runtime.qualificationSceneGeneration() == scene && !runtime.canUndo() && !runtime.canRedo());
    ++manifest.manifest_revision;
    assert(!port.constructReservedDesignHistoryInverse(firstFrame(runtime.documentId()), *token));
    token.reset();
    auto retry = port.reserveDesignCompensationId();
    assert(retry && retry->id() == id && runtime.operationOrdinalForTest() == before);
    retry.reset();
    assert(port.allocateOperationId() == id && runtime.operationOrdinalForTest() == before + 1U);
  }
  {
    // The root is injected to exercise rejection only; there is no injected
    // accepted ledger or History. A present empty/retired root alone cannot
    // authorize a same-session recovery callback.
    InspectRuntime runtime;
    semantic::ResourceManifest manifest;
    runtime.bindResourceManifest(&manifest);
    assert(runtime.bindSurface(256, 256));
    bool called = false;
    assert(!canvas::ink_playground::InkPlaygroundHistoryTestAccess::inspectRecovery(runtime, called) && !called);
    semantic::DesignStateV1 root;
    semantic::internal::IdentityRecord retired;
    retired.key = {semantic::internal::IdentityScope::kDocument, foundation::ObjectId::fromUint64(801), {}, {}};
    retired.origin.creation_operation = semantic::OperationId{foundation::ObjectId::fromUint64(802)};
    retired.origin.initial_role = semantic::internal::IdentityRole::kObject;
    retired.role = semantic::internal::IdentityRole::kObject;
    retired.retired_by = semantic::OperationId{foundation::ObjectId::fromUint64(803)};
    root.document_identities.push_back(retired);
    runtime.setDesignForTest(root);
    const auto sceneRevision = runtime.qualificationSceneGeneration();
    bool preparedUntrusted = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
      if (phase == 135U) *static_cast<bool*>(context) = true;
    }, &preparedUntrusted);
    assert(!canvas::ink_playground::InkPlaygroundHistoryTestAccess::recover(runtime));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(!canvas::ink_playground::InkPlaygroundHistoryTestAccess::inspectRecovery(runtime, called) && !called &&
        !preparedUntrusted && !canvas::ink_playground::InkPlaygroundHistoryTestAccess::sceneReady(runtime) &&
        !IncrementalRuntimeTestAccess::pending(runtime.sceneForTest()) && runtime.qualificationSceneGeneration() == sceneRevision &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        !runtime.canUndo() && !runtime.canRedo());
    bool foreignCalled = false, foreignRejected = false;
    std::thread foreign([&] { foreignRejected = !canvas::ink_playground::InkPlaygroundHistoryTestAccess::inspectRecovery(runtime, foreignCalled); });
    foreign.join();
    assert(foreignRejected && !foreignCalled);
  }
  {
    // Permission alone is injected here to inspect the actual owner counters;
    // the Session regression separately uses the real permission path.
    InspectRuntime component;
    assert(component.setInitialOperationNamespace(foundation::ObjectId::fromUint64(921)));
    semantic::ResourceManifest manifest;
    component.bindResourceManifest(&manifest);
    assert(component.bindSurface(256, 256));
    component.allowComponentsForTest();
    interaction::internal::FirstComponentRequest request;
    request.shape = semantic::ShapeContent{1, 20, 30, {}};
    request.properties.entries = {{3, semantic::PropertyValue{0.5F}}};
    const auto beforeObject = component.objectOrdinalForTest();
    const auto beforeOperation = component.operationOrdinalForTest();
    const auto view = component.captureSemanticReadView();
    bool audited = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* value, unsigned phase, std::size_t) noexcept {
      if (phase == 139U) *static_cast<bool*>(value) = true;
    }, &audited);
    assert(!interaction::internal::FirstComponentSubmitter::submit(
        component, request, &interaction::internal::buildFirstComponentOperation));
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(audited && view && component.ownsSemanticReadView(*view) && component.objectOrdinalForTest() == beforeObject &&
        component.operationOrdinalForTest() == beforeOperation && component.semanticGeneration().value() == 0 &&
        component.canonicalCommitOrdinal() == 0 && !component.canUndo() && !component.canRedo());
  }
  InspectRuntime owner;
  semantic::ResourceManifest manifest;
  assert(!owner.captureSemanticReadView());
  owner.bindResourceManifest(&manifest);
  assert(!owner.captureSemanticReadView());
  assert(owner.bindSurface(256U, 256U));
  auto view = owner.captureSemanticReadView();
  assert(view && view->isCurrent() && owner.ownsSemanticReadView(*view));
  assert(view->documentId() == owner.documentId());
  assert(view->designStateStatus() == semantic::DesignStateReadStatus::kAbsent);
  assert(view->designState() == nullptr);
  bool current_on_wrong_thread = true;
  std::thread other([&] { current_on_wrong_thread = view->isCurrent(); });
  other.join();
  assert(!current_on_wrong_thread);

  InspectRuntime foreign;
  semantic::ResourceManifest foreign_manifest;
  assert(foreign.setInitialDocumentId(semantic::DocumentId{foundation::ObjectId::fromUint64(2)}));
  foreign.bindResourceManifest(&foreign_manifest);
  assert(foreign.bindSurface(256U, 256U));
  auto foreign_view = foreign.captureSemanticReadView();
  assert(foreign_view && foreign_view->documentId() != view->documentId());
  assert(!owner.ownsSemanticReadView(*foreign_view));
  assert(!foreign.ownsSemanticReadView(*view));

  semantic::ObjectRecord shape;
  shape.id = foundation::ObjectId::fromUint64(100);
  shape.kind = semantic::ObjectKind::kShape;
  shape.kind_version = 1U;
  shape.placement.order_key = semantic::OrderKey{{1U}};
  shape.content = semantic::ShapeContent{1U, 100.0, 80.0};
  semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(1)},
      owner.documentId(), 1U, 1U, semantic::InsertObjectsOp{{shape}}};
  auto& historyPort = static_cast<interaction::HistorySubmitPort&>(owner);
  auto& foreignHistoryPort = static_cast<interaction::HistorySubmitPort&>(foreign);
  const auto* published = historyPort.acceptedOperations();
  assert(published && !published->find(insert.id));
  bool wrongThreadHasLedger = true;
  std::thread wrongThread([&] { wrongThreadHasLedger = historyPort.acceptedOperations() != nullptr; });
  wrongThread.join();
  assert(!wrongThreadHasLedger);
  assert(owner.applyExternalOperation(insert, semantic::ApplySource::kRemoteSync).disposition ==
      semantic::ApplyDisposition::kApplied);
  const auto accepted = historyPort.acceptedOperations()->find(insert.id);
  assert(accepted && accepted->canonical_operation.id == insert.id &&
      accepted->canonical_operation.document_id == owner.documentId() &&
      foreignHistoryPort.acceptedOperations() && !foreignHistoryPort.acceptedOperations()->find(insert.id));
  // Real allocation and accepted ledger; the claimed design operation is not
  // in that ledger and must not create an inverse or mutate the document.
  semantic::ObjectRecord claimedFrame;
  claimedFrame.id = foundation::ObjectId::fromUint64(200);
  claimedFrame.kind = semantic::ObjectKind::kFrame; claimedFrame.kind_version = 1;
  claimedFrame.placement.order_key = semantic::OrderKey{{1}};
  semantic::FrameContentV1 claimedContent;
  claimedContent.axis = semantic::DesignAxis::kHorizontal;
  claimedContent.width = {semantic::DesignSizing::kFixed, 100};
  claimedContent.height = {semantic::DesignSizing::kHug, {}};
  claimedContent.main_align = semantic::DesignAlign::kStart;
  claimedContent.cross_align = semantic::DesignAlign::kStart;
  claimedFrame.content = claimedContent;
  semantic::EditDesignStateOpV1 claimedEdit;
  claimedEdit.before = semantic::DesignStateV1{};
  claimedEdit.after = semantic::DesignStateV1{};
  claimedEdit.objects.push_back({claimedFrame.id, std::nullopt, claimedFrame});
  const semantic::Operation claimed{insert.id, owner.documentId(), 1, 1, claimedEdit};
  const auto freshId = historyPort.allocateOperationId();
  assert(!freshId.isZero() && !historyPort.constructDesignHistoryInverse(claimed, freshId));
  auto foreignClaim = claimed;
  foreignClaim.document_id = foreign.documentId();
  assert(!historyPort.constructDesignHistoryInverse(foreignClaim, freshId));
  bool wrongThreadConstructed = true;
  std::thread wrongThreadInverse([&] {
    wrongThreadConstructed = historyPort.constructDesignHistoryInverse(claimed, freshId).has_value();
  });
  wrongThreadInverse.join();
  assert(!wrongThreadConstructed && !historyPort.acceptedOperations()->find(freshId) &&
      owner.semanticGeneration().value() == 1 && owner.canonicalCommitOrdinal() == 1 && !owner.canUndo());
  assert(!view->isCurrent() && !owner.ownsSemanticReadView(*view));
  auto edited = owner.captureSemanticReadView();
  assert(edited && edited->contains(shape.id));

  owner.invalidateResourceReadViews();
  assert(!edited->isCurrent() && !owner.ownsSemanticReadView(*edited));
  assert(edited->designStateStatus() == semantic::DesignStateReadStatus::kUnavailable);
  auto resource_view = owner.captureSemanticReadView();
  assert(resource_view && resource_view->isCurrent());
  ++manifest.manifest_revision;
  assert(!resource_view->isCurrent());

  // This injection checks the read branch only; it is not a design-state commit.
  owner.setDesignForTest(semantic::DesignStateV1{});
  auto present = owner.captureSemanticReadView();
  assert(present && present->designStateStatus() == semantic::DesignStateReadStatus::kPresent);
  assert(present->designState());
  assert(owner.loseSurface());
  assert(!present->isCurrent());
  assert(present->designStateStatus() == semantic::DesignStateReadStatus::kUnavailable);
  assert(!owner.captureSemanticReadView());

  // Real Runtime ownership and resource checks, with design-state injection
  // solely to exercise the candidate reader (not an Operation commit).
  InspectRuntime reader, sameDocument;
  semantic::ResourceManifest readerManifest, otherManifest;
  reader.bindResourceManifest(&readerManifest);
  sameDocument.bindResourceManifest(&otherManifest);
  assert(reader.bindSurface(256U, 256U));
  assert(sameDocument.bindSurface(256U, 256U));
  reader.setDesignForTest(semantic::DesignStateV1{});
  sameDocument.setDesignForTest(semantic::DesignStateV1{});
  auto readerView = reader.captureSemanticReadView();
  auto otherView = sameDocument.captureSemanticReadView();
  assert(readerView && otherView && readerView->documentId() == otherView->documentId() &&
      readerView->generation() == otherView->generation());
  auto size = [](const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord> objects,
                 const semantic::ResourceManifest&) { return objects.size(); };
  auto empty = reader.withAuditedDesignDocument(*readerView, size);
  assert(empty && *empty == 0);
  assert(!reader.withAuditedDesignDocument(*otherView, size));
  assert(!reader.withAuditedDesignDocument(*readerView, [&](const auto&, auto, const auto&) {
    ++readerManifest.manifest_revision;
    return 7;
  }));
  assert(!reader.withAuditedDesignDocument(*readerView, size));
  auto beforeInsert = reader.captureSemanticReadView();
  assert(beforeInsert);
  assert(!reader.withAuditedDesignDocument(*beforeInsert, [&](const auto&, auto, const auto&) {
    reader.invalidateResourceReadViews();
    return 8;
  }));
  auto beforeOperation = reader.captureSemanticReadView();
  assert(beforeOperation);
  // Reset the injected candidate before exercising the normal insertion path;
  // an active design ledger would require its own atomic identity update.
  reader.setDesignForTest(std::nullopt);
  semantic::Operation realInsert{semantic::OperationId{foundation::ObjectId::fromUint64(301)},
      reader.documentId(), 1U, 1U, semantic::InsertObjectsOp{{shape}}};
  assert(reader.applyExternalOperation(realInsert, semantic::ApplySource::kRemoteSync).disposition ==
      semantic::ApplyDisposition::kApplied);
  assert(!reader.withAuditedDesignDocument(*beforeOperation, size));
  semantic::DesignStateV1 injectedState;
  semantic::internal::IdentityRecord objectIdentity;
  objectIdentity.key = {semantic::internal::IdentityScope::kDocument, shape.id, {}, {}};
  objectIdentity.origin.creation_operation = realInsert.id;
  objectIdentity.origin.initial_role = semantic::internal::IdentityRole::kObject;
  objectIdentity.role = semantic::internal::IdentityRole::kObject;
  injectedState.document_identities.push_back(objectIdentity);
  reader.setDesignForTest(injectedState);
  auto freshReaderView = reader.captureSemanticReadView();
  assert(freshReaderView);
  auto one = reader.withAuditedDesignDocument(*freshReaderView, size);
  assert(one && *one == 1);
  assert(!reader.withAuditedDesignDocument(*freshReaderView, [](const auto&, auto, const auto&) -> int {
    throw std::runtime_error("injected failure");
  }));

  // A real Runtime owner with an injected minimal Frame and full identity
  // ledger; the graph is a read fixture, not an admitted operation.
  InspectRuntime frameReader;
  semantic::ResourceManifest frameManifest;
  frameReader.bindResourceManifest(&frameManifest);
  assert(frameReader.bindSurface(256U, 256U));
  semantic::ObjectRecord frame;
  frame.id = foundation::ObjectId::fromUint64(701);
  frame.kind = semantic::ObjectKind::kFrame; frame.kind_version = 1;
  frame.placement.order_key = semantic::OrderKey{{1}};
  semantic::FrameContentV1 frameContent;
  frameContent.axis = semantic::DesignAxis::kHorizontal;
  frameContent.width = {semantic::DesignSizing::kFixed, 20};
  frameContent.height = {semantic::DesignSizing::kHug, {}};
  frameContent.main_align = semantic::DesignAlign::kStart;
  frameContent.cross_align = semantic::DesignAlign::kStart;
  frame.content = frameContent;
  assert(frameReader.insertForTest(frame));
  semantic::DesignStateV1 frameState;
  auto frameIdentity = objectIdentity;
  frameIdentity.key.id = frame.id;
  frameState.document_identities.push_back(frameIdentity);
  frameReader.setDesignForTest(frameState);
  const auto frameView = frameReader.captureSemanticReadView();
  assert(frameView);
  const auto auditedFrame = frameReader.withAuditedDesignDocument(*frameView, [&](const auto&, auto objects, const auto&) {
    return objects.size() == 1 && objects.front() == frame;
  });
  assert(auditedFrame && *auditedFrame);
  semantic::ObjectRecord oversized;
  oversized.id = foundation::ObjectId::fromUint64(900);
  oversized.kind = semantic::ObjectKind::kSection;
  oversized.content = semantic::SectionContent{};
  std::get<semantic::SectionContent>(oversized.content).title.resize(16U * 1024U * 1024U, 'a');
  auto boundaryObject = oversized;
  std::get<semantic::SectionContent>(boundaryObject.content).title.resize(16U * 1024U * 1024U - 1024U, 'a');
  assert(reader.insertForTest(boundaryObject));
  assert(semantic::internal::readBoundedDesignDocument(*freshReaderView).issue ==
      semantic::internal::DesignDocumentReadIssue::kAudit);
  assert(reader.replaceForTest(std::move(oversized)));
  assert(semantic::internal::readBoundedDesignDocument(*freshReaderView).issue ==
      semantic::internal::DesignDocumentReadIssue::kLimit);
  bool called = false;
  assert(!reader.withAuditedDesignDocument(*freshReaderView, [&](const auto&, auto, const auto&) {
    called = true; return 1;
  }));
  assert(!called);

  // This intentionally invalid, injected manifest verifies the total bound is
  // checked before the graph audit, independently of the per-object cap.
  InspectRuntime totalReader;
  semantic::ResourceManifest largeManifest;
  largeManifest.entries.emplace_back();
  largeManifest.entries.back().metadata.reserve(128U * 1024U * 1024U - 3071U);
  largeManifest.entries.back().metadata.resize(128U * 1024U * 1024U - 3072U);
  totalReader.bindResourceManifest(&largeManifest);
  assert(totalReader.bindSurface(256U, 256U));
  totalReader.setDesignForTest(semantic::DesignStateV1{});
  const auto boundaryView = totalReader.captureSemanticReadView();
  assert(boundaryView);
  assert(semantic::internal::readBoundedDesignDocument(*boundaryView).issue ==
      semantic::internal::DesignDocumentReadIssue::kAudit);
  largeManifest.entries.back().metadata.push_back(0);
  ++largeManifest.manifest_revision;
  const auto totalView = totalReader.captureSemanticReadView();
  assert(totalView && semantic::internal::readBoundedDesignDocument(*totalView).issue ==
      semantic::internal::DesignDocumentReadIssue::kLimit);
  assert(!totalReader.withAuditedDesignDocument(*totalView, size));
}
