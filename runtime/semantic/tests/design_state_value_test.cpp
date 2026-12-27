#include "canvas/semantic/design_state.hpp"
#include "../src/design_value_validation.hpp"
#include "../src/design_state_history.hpp"
#include "../src/design_state_normalization.hpp"
#include "../src/design_state_plan.hpp"
#include "../src/design_state_resources.hpp"
#include "../src/frame_document_preflight.hpp"
#include "../src/design_target_preflight.hpp"
#include "../src/design_reference_preflight.hpp"
#include "../src/design_identity_preflight.hpp"
#include "../src/design_text_transition_preflight.hpp"
#include "../src/design_text_range_transform.hpp"
#include "../src/object_store_mutator.hpp"
#include "../src/atomic_apply.hpp"
#include "../src/change_set_builder.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/operation_specific_validation.hpp"
#include "canvas/semantic/rich_text_state.hpp"
#include "canvas/semantic/validator.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/snapshot_bootstrap.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"

#include <limits>
#include <cmath>
#include <type_traits>
#include <variant>

using namespace canvas::semantic;

template<class Store> bool rejectsUnreadyOperation() {
    Store store;
    AppliedOperationLedger ledger;
    SemanticGenerationState generation;
    CanonicalCommitClock clock{RuntimeEpoch{1}};
    Operation op{OperationId{ObjectId::fromUint64(101)},DocumentId{ObjectId::fromUint64(102)},1,1,EditDesignStateOpV1{}};
    const auto result=OperationEngine{}.apply(op,ApplySource::kLocalInteraction,store,ledger,generation,clock);
    return result.disposition==ApplyDisposition::kRejected && store.size()==0 && !store.designState() &&
        generation.current().value()==0 && clock.lastCommittedOrdinal().value()==0 && !ledger.find(op.id) &&
        !SemanticCodec::encodeProtobufOperation(op).ok() && !validatePayloadStructure(op).ok();
}

bool inverseWitnessRequiresAcceptedOriginal() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    struct AcceptedFixture final : AppliedOperationView {
        std::optional<AppliedOperationEntry> entry;
        std::optional<AppliedOperationEntry> find(const OperationId& id) const override {
            return entry && entry->canonical_operation.id == id ? entry : std::nullopt;
        }
    } accepted;
    EditDesignStateOpV1 forward;
    forward.after = DesignStateV1{};
    Operation original{OperationId{id(1101)}, DocumentId{id(1102)}, 1, 1, forward};
    const auto inverse = internal::invertDesignState(forward);
    if (!inverse) return false;
    Operation candidate{OperationId{id(1103)}, original.document_id, 1, 1, *inverse};
    using I = internal::DesignInverseIssue;
    if (internal::validateDesignInverseWitness(candidate, original.id, accepted) != I::kMissingOriginal) return false;
    accepted.entry = AppliedOperationEntry{original, std::nullopt};
    if (internal::validateDesignInverseWitness(candidate, original.id, accepted) != I::kNone) return false;
    std::get<EditDesignStateOpV1>(candidate.payload).inverse_of_operation_id = original.id;
    if (internal::validateDesignInverseWitness(candidate, original.id, accepted) != I::kNone) return false;
    std::get<EditDesignStateOpV1>(candidate.payload).inverse_of_operation_id = OperationId{id(1105)};
    if (internal::validateDesignInverseWitness(candidate, original.id, accepted) != I::kMismatch) return false;
    std::get<EditDesignStateOpV1>(candidate.payload).inverse_of_operation_id = original.id;
    auto reusedId = candidate; reusedId.id = original.id;
    if (internal::validateDesignInverseWitness(reusedId, original.id, accepted) != I::kMismatch) return false;
    auto wrongDocument = candidate;
    wrongDocument.document_id = DocumentId{id(1104)};
    if (internal::validateDesignInverseWitness(wrongDocument, original.id, accepted) != I::kWrongDocument) return false;
    auto wrongImage = candidate;
    std::get<EditDesignStateOpV1>(wrongImage.payload).after = DesignStateV1{};
    if (internal::validateDesignInverseWitness(wrongImage, original.id, accepted) != I::kMismatch) return false;
    auto anchored = original;
    std::get<EditDesignStateOpV1>(anchored.payload).after->ranges.push_back({});
    accepted.entry = AppliedOperationEntry{anchored, std::nullopt};
    if (internal::validateDesignInverseWitness(candidate, original.id, accepted) != I::kMismatch) return false;
    return true;
}

bool identityInverseRequiresExactAcceptedHistory() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } history;
    const DocumentId doc{id(2000)};
    const OperationId creation{id(2001)}, deletion{id(2002)}, undoId{id(2003)}, redoId{id(2004)};
    IdentityRecord active;
    active.key = {IdentityScope::kDocument, id(2010), {}, {}};
    active.origin.creation_operation = creation;
    active.origin.initial_role = IdentityRole::kObject; active.role = IdentityRole::kObject;
    auto retired = active; retired.retired_by = deletion;
    DesignStateV1 before, after;
    before.document_identities = {active}; after.document_identities = {retired};
    ObjectRecord object;
    object.id = active.key.id; object.kind = ObjectKind::kShape; object.kind_version = 1;
    object.content = ShapeContent{1, 10, 10}; object.placement.order_key = OrderKey({1});
    EditDesignStateOpV1 forward;
    forward.before = before; forward.after = after;
    forward.objects = {{object.id, object, std::nullopt}};
    Operation deleted{deletion, doc, 1, 1, forward};
    EditDesignStateOpV1 reverse;
    reverse.before = after; reverse.after = before;
    reverse.objects = {{object.id, std::nullopt, object}};
    reverse.inverse_of_operation_id = deletion;
    Operation undo{undoId, doc, 1, 1, reverse};
    using I = IdentityPreflightIssue;
    if (preflightIdentityTransition(undo, history).issue != I::kMissingWitness) return false;
    history.entries.push_back({deleted, std::nullopt});
    if (preflightIdentityTransition(undo, history).issue != I::kNeedsFinalValidation) return false;
    auto forged = undo;
    std::get<EditDesignStateOpV1>(forged.payload).objects[0].after->transform.tx = 1;
    if (preflightIdentityTransition(forged, history).issue != I::kMissingWitness) return false;
    forged = undo;
    std::get<EditDesignStateOpV1>(forged.payload).before->document_identities[0].retired_by = creation;
    if (preflightIdentityTransition(forged, history).issue != I::kMissingWitness) return false;
    forged = undo; forged.document_id = DocumentId{id(2020)};
    if (preflightIdentityTransition(forged, history).issue != I::kWrongDocument) return false;
    auto redoEdit = forward;
    redoEdit.before = before; redoEdit.after = after;
    redoEdit.after->document_identities[0].retired_by = redoId;
    redoEdit.inverse_of_operation_id = undoId;
    Operation redo{redoId, doc, 1, 1, redoEdit};
    history.entries = {{undo, std::nullopt}};
    if (preflightIdentityTransition(redo, history).issue != I::kMissingWitness) return false;
    history.entries.push_back({deleted, std::nullopt});
    if (preflightIdentityTransition(redo, history).issue != I::kNeedsFinalValidation) return false;
    forged = redo;
    std::get<EditDesignStateOpV1>(forged.payload).after->document_identities[0].retired_by = deletion;
    if (preflightIdentityTransition(forged, history).issue != I::kMissingWitness) return false;

    // Undoing creation retains the key as a tombstone rather than removing it.
    DesignStateV1 empty;
    EditDesignStateOpV1 add;
    add.before = empty; add.after = before;
    add.objects = {{object.id, std::nullopt, object}};
    Operation added{creation, doc, 1, 1, add};
    auto tombstone = active; tombstone.retired_by = undoId;
    auto afterUndoCreation = empty; afterUndoCreation.document_identities = {tombstone};
    EditDesignStateOpV1 undoAdd;
    undoAdd.before = before; undoAdd.after = afterUndoCreation;
    undoAdd.objects = {{object.id, object, std::nullopt}};
    undoAdd.inverse_of_operation_id = creation;
    Operation undoCreation{undoId, doc, 1, 1, undoAdd};
    history.entries = {{added, std::nullopt}};
    if (preflightIdentityTransition(undoCreation, history).issue != I::kNeedsFinalValidation) return false;
    auto redoAdd = add;
    redoAdd.before = afterUndoCreation; redoAdd.inverse_of_operation_id = undoId;
    Operation redoCreation{redoId, doc, 1, 1, redoAdd};
    history.entries.push_back({undoCreation, std::nullopt});
    if (preflightIdentityTransition(redoCreation, history).issue != I::kNeedsFinalValidation) return false;
    auto alteredOriginal = added;
    std::get<EditDesignStateOpV1>(alteredOriginal.payload).objects[0].after->transform.tx = 2;
    history.entries[0].canonical_operation = alteredOriginal;
    if (preflightIdentityTransition(redoCreation, history).issue != I::kMissingWitness) return false;
    std::get<EditDesignStateOpV1>(undoCreation.payload).after = empty;
    history.entries = {{added, std::nullopt}};
    return preflightIdentityTransition(undoCreation, history).issue == I::kMissingWitness;
}

bool constructIdentityInverseFromAcceptedImages() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } history;
    const DocumentId doc{id(2100)};
    const OperationId createId{id(2101)}, undoId{id(2102)}, redoId{id(2103)};
    IdentityRecord identity;
    identity.key = {IdentityScope::kDocument, id(2110), {}, {}};
    identity.origin.creation_operation = createId;
    identity.origin.initial_role = IdentityRole::kObject; identity.role = IdentityRole::kObject;
    DesignStateV1 empty, active;
    active.document_identities = {identity};
    ObjectRecord object;
    object.id = identity.key.id; object.kind = ObjectKind::kShape; object.kind_version = 1;
    object.content = ShapeContent{1, 10, 10}; object.placement.order_key = OrderKey({1});
    EditDesignStateOpV1 edit;
    edit.before = empty; edit.after = active;
    edit.objects = {{object.id, std::nullopt, object}};
    Operation create{createId, doc, 1, 1, edit};
    ReferenceObjectStore base;
    StagedObjectView current(base);
    current.stageDesignState(active);
    if (!current.stageCreate(object)) return false;
    if (constructAcceptedIdentityInverse(create, current, undoId, history)) return false;
    history.entries.push_back({create, std::nullopt});
    auto undo = constructAcceptedIdentityInverse(create, current, undoId, history);
    if (!undo || undo->id != undoId || undo->document_id != doc) return false;
    const auto& inverse = std::get<EditDesignStateOpV1>(undo->payload);
    if (!inverse.before || *inverse.before != active || !inverse.after ||
        inverse.after->document_identities.size() != 1 ||
        inverse.after->document_identities[0].retired_by != undoId ||
        inverse.objects.size() != 1 || inverse.objects[0].before != object || inverse.objects[0].after ||
        inverse.inverse_of_operation_id != createId) return false;
    auto forged = create;
    std::get<EditDesignStateOpV1>(forged.payload).objects[0].after->transform.tx = 1;
    if (constructAcceptedIdentityInverse(forged, current, undoId, history) ||
        constructAcceptedIdentityInverse(create, current, createId, history)) return false;
    forged = create; forged.document_id = DocumentId{id(2120)};
    if (constructAcceptedIdentityInverse(forged, current, undoId, history)) return false;
    current.stageDesignState(empty);
    if (constructAcceptedIdentityInverse(create, current, undoId, history)) return false;
    current.stageDesignState(std::nullopt);
    if (constructAcceptedIdentityInverse(create, current, undoId, history)) return false;
    current.stageDesignState(active);
    ReferenceObjectStore wrongBase;
    StagedObjectView wrongObject(wrongBase);
    wrongObject.stageDesignState(active);
    auto changed = object; changed.transform.tx = 1;
    if (!wrongObject.stageCreate(changed) || constructAcceptedIdentityInverse(create, wrongObject, undoId, history)) return false;
    auto absent = create;
    std::get<EditDesignStateOpV1>(absent.payload).before.reset();
    history.entries = {{absent, std::nullopt}};
    auto firstUndo = constructAcceptedIdentityInverse(absent, current, undoId, history);
    if (!firstUndo) return false;
    const auto& firstPayload = std::get<EditDesignStateOpV1>(firstUndo->payload);
    if (!firstPayload.after || firstPayload.after->document_identities.size() != 1 ||
        firstPayload.after->document_identities[0].retired_by != undoId) return false;
    ReferenceObjectStore firstBase;
    StagedObjectView firstUndone(firstBase);
    firstUndone.stageDesignState(firstPayload.after);
    history.entries = {{*firstUndo, std::nullopt}};
    if (constructAcceptedIdentityInverse(*firstUndo, firstUndone, redoId, history)) return false;
    history.entries.push_back({absent, std::nullopt});
    auto firstRedo = constructAcceptedIdentityInverse(*firstUndo, firstUndone, redoId, history);
    if (!firstRedo || std::get<EditDesignStateOpV1>(firstRedo->payload).after != std::optional{active}) return false;
    auto adoptedFirst = absent;
    auto& adopted = std::get<EditDesignStateOpV1>(adoptedFirst.payload).after->document_identities[0];
    adopted.origin.kind = IdentityOriginKind::kAdopted;
    adopted.origin.creation_operation.reset(); adopted.origin.adoption_basis = std::array<std::uint8_t, 32>{1};
    StagedObjectView adoptionCurrent(base);
    adoptionCurrent.stageDesignState(std::get<EditDesignStateOpV1>(adoptedFirst.payload).after);
    if (!adoptionCurrent.stageCreate(object)) return false;
    history.entries = {{adoptedFirst, std::nullopt}};
    if (constructAcceptedIdentityInverse(adoptedFirst, adoptionCurrent, undoId, history)) return false;
    auto existing = object; existing.id = id(2111);
    history.entries = {{absent, std::nullopt}};
    if (!adoptionCurrent.stageCreate(existing) || constructAcceptedIdentityInverse(absent, adoptionCurrent, undoId, history)) return false;
    history.entries = {{create, std::nullopt}, {*undo, std::nullopt}};
    ReferenceObjectStore undoneBase;
    StagedObjectView undone(undoneBase);
    undone.stageDesignState(inverse.after);
    auto redo = constructAcceptedIdentityInverse(*undo, undone, redoId, history);
    if (!redo || std::get<EditDesignStateOpV1>(redo->payload).after != std::optional{active}) return false;
    if (constructAcceptedIdentityInverse(*undo, undone, createId, history)) return false;
    history.entries.erase(history.entries.begin());
    if (constructAcceptedIdentityInverse(*undo, undone, redoId, history)) return false;
    history.entries = {{create, std::nullopt}, {*undo, std::nullopt}, {*redo, std::nullopt}};
    if (constructAcceptedIdentityInverse(*redo, current, OperationId{id(2104)}, history)) return false;
    auto duplicate = create;
    std::get<EditDesignStateOpV1>(duplicate.payload).after->document_identities.push_back(identity);
    history.entries = {{duplicate, std::nullopt}};
    StagedObjectView conflicting(base);
    conflicting.stageDesignState(std::get<EditDesignStateOpV1>(duplicate.payload).after);
    if (!conflicting.stageCreate(object) || constructAcceptedIdentityInverse(duplicate, conflicting, undoId, history)) return false;

    const OperationId deleteId{id(2130)}, restoreId{id(2131)};
    auto retired = identity; retired.retired_by = deleteId;
    auto deletedState = active; deletedState.document_identities = {retired};
    EditDesignStateOpV1 remove;
    remove.before = active; remove.after = deletedState;
    remove.objects = {{object.id, object, std::nullopt}};
    Operation deleted{deleteId, doc, 1, 1, remove};
    history.entries = {{deleted, std::nullopt}};
    ReferenceObjectStore deletedBase;
    StagedObjectView deletedCurrent(deletedBase);
    deletedCurrent.stageDesignState(deletedState);
    auto restored = constructAcceptedIdentityInverse(deleted, deletedCurrent, restoreId, history);
    if (!restored) return false;
    const auto& restoration = std::get<EditDesignStateOpV1>(restored->payload);
    if (restoration.after != std::optional{active} || restoration.objects[0].before ||
        restoration.objects[0].after != object) return false;
    return current.designState() == std::optional{active} && current.find(object.id) &&
        *current.find(object.id) == object && undone.designState() == inverse.after && !undone.find(object.id);
}

bool firstEmptyFrameHistoryGuards() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } history; // Test fixture, not Runtime acceptance.
    const DocumentId doc{id(2400)};
    const OperationId first{id(2401)}, undoId{id(2402)}, redoId{id(2403)};
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20}; frame.height = {DesignSizing::kFixed, 20};
    frame.main_align = DesignAlign::kStart; frame.cross_align = DesignAlign::kStart;
    ObjectRecord object;
    object.id = id(2410); object.kind = ObjectKind::kFrame; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = frame;
    IdentityRecord identity;
    identity.key = {IdentityScope::kDocument, object.id, {}, {}};
    identity.role = IdentityRole::kObject; identity.origin.initial_role = identity.role;
    identity.origin.creation_operation = first;
    DesignStateV1 state; state.document_identities = {identity};
    EditDesignStateOpV1 edit; edit.after = state; edit.objects = {{object.id, std::nullopt, object}};
    Operation forward{first, doc, 1, 1, edit};
    ReferenceObjectStore emptyBase;
    StagedObjectView current(emptyBase); current.stageDesignState(state);
    if (!current.stageCreate(object) || constructAcceptedIdentityInverse(forward, current, undoId, history)) return false;
    history.entries = {{forward, std::nullopt}};
    const std::span<const ObjectRecord> emptyLegacy;
    const auto inverse = constructAcceptedIdentityInverse(forward, current, undoId, history, emptyLegacy);
    if (!inverse || preflightIdentityTransition(*inverse, history, emptyLegacy).issue !=
        IdentityPreflightIssue::kNeedsFinalValidation) return false;
    const auto& undoEdit = std::get<EditDesignStateOpV1>(inverse->payload);
    if (!undoEdit.after || undoEdit.after->document_identities.size() != 1 ||
        undoEdit.after->document_identities[0].retired_by != undoId || undoEdit.after->definitions.size() != 0 ||
        undoEdit.objects.size() != 1 || undoEdit.objects[0].before != object || undoEdit.objects[0].after) return false;
    StagedObjectView undone(emptyBase); undone.stageDesignState(undoEdit.after);
    history.entries.push_back({*inverse, std::nullopt});
    const auto redo = constructAcceptedIdentityInverse(*inverse, undone, redoId, history, emptyLegacy);
    if (!redo || preflightIdentityTransition(*redo, history, emptyLegacy).issue !=
        IdentityPreflightIssue::kNeedsFinalValidation ||
        std::get<EditDesignStateOpV1>(redo->payload).after != std::optional{state}) return false;
    const auto& redoEdit = std::get<EditDesignStateOpV1>(redo->payload);
    if (inverse->id != undoId || undoEdit.inverse_of_operation_id != first || undoEdit.before != edit.after ||
        redo->id != redoId || redoEdit.inverse_of_operation_id != undoId || redoEdit.before != undoEdit.after ||
        redoEdit.objects != edit.objects) return false;
#if defined(CANVAS_SEMANTIC_PROTOBUF)
    // Exercise real checkpoint and bootstrap using the inverse constructor's
    // output. The History above is still a fixture, never a committed edit.
    SemanticSnapshot checkpoint;
    checkpoint.document_id = doc;
    checkpoint.schema_version = 4;
    checkpoint.manifest_present = true;
    checkpoint.document_revision = 2;
    checkpoint.recovery_frontier = {8, 1, 16, 1, 24, 2};
    checkpoint.digest_algorithm = 1;
    checkpoint.design_state = undoEdit.after;
    constexpr auto reader = SnapshotCapability::kCurrent;
    if (!SnapshotCodec::populateRequirements(checkpoint) || !SnapshotCodec::bindDigests(checkpoint, reader)) return false;
    const auto encoded = SnapshotCodec::encode(checkpoint, reader);
    if (!encoded.ok() || SnapshotCodec::decode(encoded.bytes, SnapshotCapability::kAllWithFlowchartV1).ok()) return false;
    const auto decoded = SnapshotCodec::decode(encoded.bytes, reader);
    if (!decoded.ok() || *decoded.snapshot != checkpoint) return false;
    auto tampered = checkpoint;
    tampered.design_state->document_identities.front().retired_by = redoId;
    if (SnapshotCodec::encode(tampered, reader).ok() || !SnapshotCodec::bindDigests(tampered, reader) ||
        tampered.document_digest == checkpoint.document_digest || tampered.checkpoint_digest == checkpoint.checkpoint_digest)
        return false;
    for (const auto bad : {OperationId{}, first}) {
        tampered.design_state->document_identities.front().retired_by = bad;
        if (SnapshotCodec::bindDigests(tampered, reader)) return false;
    }
    tampered = checkpoint;
    tampered.schema_version = 3;
    if (SnapshotCodec::bindDigests(tampered, reader)) return false;
    tampered = checkpoint;
    tampered.objects.push_back(object);
    if (SnapshotCodec::bindDigests(tampered, reader)) return false;
    tampered.design_state = redoEdit.after;
    if (!SnapshotCodec::bindDigests(tampered, reader)) return false;
    tampered.objects.front().id = id(2421);
    if (SnapshotCodec::bindDigests(tampered, reader)) return false;
    IndexedObjectStore reopened;
    ResourceManifest resources;
    SemanticGenerationState generation;
    auto loading = DocumentRuntimeState::kLoading;
    SnapshotBootstrapper::CheckpointBinding binding{doc, 2, checkpoint.recovery_frontier, checkpoint.checkpoint_digest};
    binding.checkpoint_digest.front() ^= 1;
    if (SnapshotBootstrapper::restore(checkpoint, reader, loading, reopened, resources, generation, binding).restored ||
        reopened.designState() || reopened.size()) return false;
    binding.checkpoint_digest.front() ^= 1;
    loading = DocumentRuntimeState::kLoading;
    if (!SnapshotBootstrapper::restore(*decoded.snapshot, reader, loading, reopened, resources, generation, binding).restored ||
        reopened.designState() != undoEdit.after || reopened.size()) return false;
    AppliedOperationLedger fresh;
    if (constructAcceptedIdentityInverse(*inverse, reopened, redoId, fresh, emptyLegacy) ||
        fresh.find(first) || fresh.find(undoId) || fresh.find(redoId)) return false;
#endif
    auto wrongDocument = forward; wrongDocument.document_id = DocumentId{id(2420)};
    if (constructAcceptedIdentityInverse(wrongDocument, current, redoId, history, emptyLegacy) ||
        constructAcceptedIdentityInverse(*inverse, undone, undoId, history, emptyLegacy)) return false;
    auto changedInverse = *inverse;
    std::get<EditDesignStateOpV1>(changedInverse.payload).after->document_identities[0].retired_by = redoId;
    if (constructAcceptedIdentityInverse(changedInverse, undone, redoId, history, emptyLegacy)) return false;
    history.entries[1].canonical_operation = changedInverse;
    StagedObjectView forgedAfter(emptyBase);
    forgedAfter.stageDesignState(std::get<EditDesignStateOpV1>(changedInverse.payload).after);
    if (constructAcceptedIdentityInverse(changedInverse, forgedAfter, OperationId{id(2423)}, history, emptyLegacy)) return false;
    history.entries[1].canonical_operation = *inverse;
    StagedObjectView branched(emptyBase); branched.stageDesignState(undoEdit.after);
    auto unrelated = object; unrelated.id = id(2421);
    if (!branched.stageCreate(unrelated) || constructAcceptedIdentityInverse(*inverse, branched, redoId, history) ||
        constructAcceptedIdentityInverse(*inverse, branched, redoId, history, emptyLegacy)) return false;
    auto forked = *inverse;
    std::get<EditDesignStateOpV1>(forked.payload).inverse_of_operation_id = OperationId{id(2422)};
    history.entries[1].canonical_operation = forked;
    if (constructAcceptedIdentityInverse(forked, undone, redoId, history, emptyLegacy)) return false;
    history.entries.erase(history.entries.begin());
    return !constructAcceptedIdentityInverse(*inverse, undone, redoId, history, emptyLegacy) &&
        current.size() == 1 && current.designState() == std::optional{state} && undone.size() == 0;
}

bool firstDesignFrameAndComponentIdentityInverse() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } history;
    const OperationId first{id(2208)}, undoId{id(2209)}, redoId{id(2210)};
    FrameContentV1 content;
    content.axis = DesignAxis::kHorizontal;
    content.width = {DesignSizing::kFixed, 20}; content.height = {DesignSizing::kFixed, 20};
    content.main_align = DesignAlign::kStart; content.cross_align = DesignAlign::kStart;
    ObjectRecord frame;
    frame.id = id(2200); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
    frame.content = content; frame.placement.order_key = OrderKey({1});
    auto source = frame; source.id = id(2202);
    ComponentInstanceContentV1 instanceContent;
    instanceContent.definition_id = id(2201);
    instanceContent.mappings = {{{{id(2201), source.id}}, id(2204)}};
    ObjectRecord instance;
    instance.id = id(2203); instance.kind = ObjectKind::kComponentInstance; instance.kind_version = 1;
    instance.content = instanceContent; instance.placement.order_key = OrderKey({2});
    const auto record = [&](ObjectId key, IdentityRole role) {
        IdentityRecord value;
        value.key = {IdentityScope::kDocument, key, {}, {}};
        value.origin.creation_operation = first; value.origin.initial_role = role; value.role = role;
        return value;
    };
    auto mapped = record(id(2204), IdentityRole::kMaterialized);
    mapped.origin.initial_owner = instance.id; mapped.current_owner = instance.id;
    mapped.origin.initial_path = instanceContent.mappings[0].source; mapped.current_path = mapped.origin.initial_path;
    DesignStateV1 state;
    state.definitions = {{id(2201), 1, source.id, {source}}};
    state.document_identities = {record(frame.id, IdentityRole::kObject),
        record(id(2201), IdentityRole::kDefinition), record(source.id, IdentityRole::kSourceObject),
        record(instance.id, IdentityRole::kInstance), mapped};
    EditDesignStateOpV1 edit;
    edit.after = state;
    edit.objects = {{frame.id, std::nullopt, frame}, {instance.id, std::nullopt, instance}};
    Operation original{first, DocumentId{id(2211)}, 1, 1, edit};
    ReferenceObjectStore base;
    StagedObjectView current(base);
    current.stageDesignState(state);
    if (!current.stageCreate(frame) || !current.stageCreate(instance)) return false;
    history.entries = {{original, std::nullopt}};
    auto inverse = constructAcceptedIdentityInverse(original, current, undoId, history);
    if (!inverse) return false;
    const auto& after = std::get<EditDesignStateOpV1>(inverse->payload).after;
    if (!after || !after->definitions.empty() || after->document_identities.size() != 5) return false;
    for (const auto& item : after->document_identities) if (item.retired_by != undoId) return false;
    if (after->document_identities.back().current_owner != instance.id ||
        after->document_identities.back().current_path != mapped.current_path) return false;
    ReferenceObjectStore emptyBase;
    StagedObjectView undone(emptyBase);
    undone.stageDesignState(after);
    history.entries.push_back({*inverse, std::nullopt});
    auto redo = constructAcceptedIdentityInverse(*inverse, undone, redoId, history);
    if (!redo || std::get<EditDesignStateOpV1>(redo->payload).after != std::optional{state}) return false;
    history.entries.erase(history.entries.begin());
    if (constructAcceptedIdentityInverse(*inverse, undone, redoId, history)) return false;
    auto tampered = original;
    std::get<EditDesignStateOpV1>(tampered.payload).objects[0].after->transform.tx = 1;
    history.entries = {{original, std::nullopt}};
    return !constructAcceptedIdentityInverse(tampered, current, undoId, history) &&
        current.designState() == std::optional{state} && current.size() == 2;
}

bool firstDesignLegacyIdentityInverse() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } history;
    const OperationId first{id(2301)}, undoId{id(2302)}, redoId{id(2303)};
    ObjectRecord oldShape;
    oldShape.id = id(2310); oldShape.kind = ObjectKind::kShape; oldShape.kind_version = 1;
    oldShape.placement.order_key = OrderKey({1}); oldShape.content = ShapeContent{1, 10, 10};
    RichTextContent rich;
    rich.document.paragraphs.push_back({id(2312), {}, {}});
    ObjectRecord oldText;
    oldText.id = id(2311); oldText.kind = ObjectKind::kRichText; oldText.kind_version = 1;
    oldText.placement.order_key = OrderKey({2}); oldText.content = rich;
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20}; frame.height = {DesignSizing::kFixed, 20};
    frame.main_align = DesignAlign::kStart; frame.cross_align = DesignAlign::kStart;
    ObjectRecord added;
    added.id = id(2313); added.kind = ObjectKind::kFrame; added.kind_version = 1;
    added.placement.order_key = OrderKey({3}); added.content = frame;
    const auto adopted = [&](IdentityKey key, IdentityRole role) {
        IdentityRecord r; r.key = key; r.role = role; r.origin.initial_role = role;
        r.origin.kind = IdentityOriginKind::kAdopted; r.origin.adoption_basis = std::array<std::uint8_t, 32>{1};
        return r;
    };
    IdentityRecord created;
    created.key = {IdentityScope::kDocument, added.id, {}, {}}; created.role = IdentityRole::kObject;
    created.origin.initial_role = created.role; created.origin.creation_operation = first;
    DesignStateV1 state;
    state.document_identities = {adopted({IdentityScope::kDocument, oldShape.id, {}, {}}, IdentityRole::kObject),
        adopted({IdentityScope::kDocument, oldText.id, {}, {}}, IdentityRole::kObject), created};
    state.scoped_identities = {adopted({IdentityScope::kParagraph, id(2312), oldText.id,
        TextContainer{TextContainerKind::kTextObject, {}, {}}}, IdentityRole::kParagraph)};
    EditDesignStateOpV1 edit;
    edit.after = state; edit.objects = {{added.id, std::nullopt, added}};
    Operation forward{first, DocumentId{id(2300)}, 1, 1, edit};
    ReferenceObjectStore base;
    StagedObjectView current(base);
    current.stageDesignState(state);
    if (!current.stageCreate(oldShape) || !current.stageCreate(oldText) || !current.stageCreate(added)) return false;
    const std::vector<ObjectRecord> legacy{oldShape, oldText};
    history.entries = {{forward, std::nullopt}};
    if (constructAcceptedIdentityInverse(forward, current, undoId, history)) return false;
    auto inverse = constructAcceptedIdentityInverse(forward, current, undoId, history, legacy);
    if (!inverse) return false;
    const auto& root = std::get<EditDesignStateOpV1>(inverse->payload).after;
    if (!root || root->document_identities[0].retired_by || root->document_identities[1].retired_by ||
        root->document_identities[2].retired_by != undoId || root->scoped_identities != state.scoped_identities) return false;
    history.entries.push_back({*inverse, std::nullopt});
    ReferenceObjectStore undoneBase;
    StagedObjectView undone(undoneBase);
    undone.stageDesignState(root);
    if (!undone.stageCreate(oldShape) || !undone.stageCreate(oldText)) return false;
    auto redo = constructAcceptedIdentityInverse(*inverse, undone, redoId, history, legacy);
    if (!redo || std::get<EditDesignStateOpV1>(redo->payload).after != std::optional{state}) return false;
    auto wrong = legacy;
    wrong[0].transform.tx = 1;
    if (constructAcceptedIdentityInverse(forward, current, undoId, history, wrong) ||
        constructAcceptedIdentityInverse(*inverse, undone, redoId, history, wrong)) return false;
    wrong = legacy; wrong.push_back(oldShape);
    if (constructAcceptedIdentityInverse(forward, current, undoId, history, wrong)) return false;
    wrong = legacy;
    std::get<ShapeContent>(wrong[0].content).label = rich;
    if (constructAcceptedIdentityInverse(forward, current, undoId, history, wrong)) return false;
    history.entries.erase(history.entries.begin());
    return !constructAcceptedIdentityInverse(*inverse, undone, redoId, history, legacy) &&
        current.size() == 3 && current.designState() == std::optional{state};
}

bool identityPreflightPreservesScopedLineage() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    struct AcceptedFixture final : AppliedOperationView {
        std::optional<AppliedOperationEntry> entry;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            return entry && entry->canonical_operation.id == key ? entry : std::nullopt;
        }
    } accepted;
    using namespace canvas::semantic::internal;
    const DocumentId document{id(1201)};
    const OperationId created{id(1202)}, retiredBy{id(1203)}, nextOp{id(1204)};
    IdentityRecord linked;
    linked.key = {IdentityScope::kDocument, id(1205), std::nullopt, std::nullopt};
    linked.origin.kind = IdentityOriginKind::kCreated;
    linked.origin.creation_operation = created;
    linked.origin.initial_role = IdentityRole::kMaterialized;
    linked.origin.initial_owner = id(1206);
    linked.origin.initial_path = SourcePath{{id(1207), id(1208)}};
    linked.role = IdentityRole::kMaterialized;
    linked.current_owner = linked.origin.initial_owner;
    linked.current_path = linked.origin.initial_path;
    std::vector<IdentityRecord> before{linked}, after{linked};
    using I = IdentityPreflightIssue;
    after[0].retired_by = retiredBy;
    if (preflightIdentityTransition(document, retiredBy, before, after, accepted).issue != I::kNeedsFinalValidation) return false;
    if (preflightIdentityTransition(document, retiredBy, before, {}, accepted).issue != I::kLedgerLoss) return false;
    auto stolen = after;
    stolen[0].origin.creation_operation = nextOp;
    if (preflightIdentityTransition(document, nextOp, after, stolen, accepted).issue != I::kOriginChanged) return false;
    if (preflightIdentityTransition(document, nextOp, after, before, accepted).issue != I::kMissingWitness) return false;
    Operation retirement{retiredBy, document, 1, 1, EditDesignStateOpV1{}};
    accepted.entry = AppliedOperationEntry{retirement, std::nullopt};
    if (preflightIdentityTransition(document, nextOp, after, before, accepted).issue != I::kMissingWitness) return false;
    accepted.entry->canonical_operation.document_id = DocumentId{id(1210)};
    if (preflightIdentityTransition(document, nextOp, after, before, accepted).issue != I::kWrongDocument) return false;
    auto detached = linked;
    detached.role = IdentityRole::kObject;
    detached.current_owner.reset(); detached.current_path.reset();
    if (preflightIdentityTransition(document, nextOp, before, std::vector<IdentityRecord>{detached}, accepted).issue !=
        I::kMissingWitness) return false;
    IdentityMigration detach{linked.key, linked.role, detached.role, linked.current_owner, detached.current_owner,
        linked.current_path, detached.current_path};
    if (preflightIdentityTransition(document, nextOp, before, std::vector<IdentityRecord>{detached}, accepted,
            std::nullopt, std::vector<IdentityMigration>{detach}).issue != I::kNeedsFinalValidation) return false;
    auto instanceRoot = detached;
    instanceRoot.key.id = id(1223);
    instanceRoot.origin.initial_role = IdentityRole::kInstance;
    instanceRoot.origin.initial_owner.reset(); instanceRoot.origin.initial_path.reset();
    instanceRoot.role = IdentityRole::kInstance;
    auto detachedRoot = instanceRoot; detachedRoot.role = IdentityRole::kObject;
    IdentityMigration rootDetach{instanceRoot.key, instanceRoot.role, detachedRoot.role,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt};
    if (preflightIdentityTransition(document, nextOp, std::vector<IdentityRecord>{instanceRoot},
            std::vector<IdentityRecord>{detachedRoot}, accepted).issue != I::kMissingWitness) return false;
    if (preflightIdentityTransition(document, nextOp, std::vector<IdentityRecord>{instanceRoot},
            std::vector<IdentityRecord>{detachedRoot}, accepted, std::nullopt,
            std::vector<IdentityMigration>{rootDetach}).issue != I::kNeedsFinalValidation) return false;
    IdentityMigration rootUndo{instanceRoot.key, detachedRoot.role, instanceRoot.role,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt};
    if (preflightIdentityTransition(document, nextOp, std::vector<IdentityRecord>{detachedRoot},
            std::vector<IdentityRecord>{instanceRoot}, accepted, std::nullopt,
            std::vector<IdentityMigration>{rootUndo}).issue != I::kRoleChanged) return false;
    IdentityMigration reattach{linked.key, detached.role, linked.role, detached.current_owner, linked.current_owner,
        detached.current_path, linked.current_path};
    if (preflightIdentityTransition(document, nextOp, std::vector<IdentityRecord>{detached}, before, accepted,
            std::nullopt, std::vector<IdentityMigration>{reattach}).issue != I::kMissingWitness) return false;
    auto relocated = linked;
    relocated.current_owner = id(1213);
    relocated.current_path = SourcePath{{id(1207), id(1214)}};
    IdentityMigration relocation{linked.key, linked.role, relocated.role, linked.current_owner, relocated.current_owner,
        linked.current_path, relocated.current_path};
    if (preflightIdentityTransition(document, nextOp, before, std::vector<IdentityRecord>{relocated}, accepted,
            std::nullopt, std::vector<IdentityMigration>{relocation}).issue != I::kNeedsFinalValidation) return false;
    if (preflightIdentityTransition(document, nextOp, before, before, accepted,
            std::nullopt, std::vector<IdentityMigration>{relocation}).issue != I::kInvalid) return false;
    auto malformedMigration = relocation;
    malformedMigration.key.id = {};
    if (preflightIdentityTransition(document, nextOp, before, before, accepted,
            std::nullopt, std::vector<IdentityMigration>{malformedMigration}).issue != I::kInvalid) return false;
    IdentityRecord row;
    row.key = {IdentityScope::kTableRow, id(1211), id(1212), std::nullopt};
    row.origin.kind = IdentityOriginKind::kCreated; row.origin.creation_operation = nextOp;
    row.origin.initial_role = IdentityRole::kTableRow; row.role = IdentityRole::kTableRow;
    auto column = row;
    column.key.scope = IdentityScope::kTableColumn;
    column.origin.initial_role = IdentityRole::kTableColumn; column.role = IdentityRole::kTableColumn;
    std::vector<IdentityRecord> scoped{row, column};
    if (preflightIdentityTransition(document, nextOp, {}, scoped, accepted).issue != I::kNeedsFinalValidation) return false;
    auto rowOtherTable = row;
    rowOtherTable.key.owner = id(1215);
    rowOtherTable.origin.copy_source = IdentityCopySource{row.key, id(1213),
        SourcePath{{id(1207), id(1214)}}, std::array<std::uint8_t, 32>{1}};
    scoped.push_back(rowOtherTable);
    if (preflightIdentityTransition(document, nextOp, {}, scoped, accepted).issue != I::kNeedsFinalValidation) return false;
    auto invalidCopy = rowOtherTable;
    invalidCopy.origin.copy_source->source = invalidCopy.key;
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidCopy}, accepted).issue !=
        I::kInvalid) return false;
    IdentityRecord copiedBinding;
    copiedBinding.key = {IdentityScope::kDocument, id(1220), std::nullopt, std::nullopt};
    copiedBinding.origin.creation_operation = nextOp;
    copiedBinding.origin.initial_role = IdentityRole::kBinding; copiedBinding.role = IdentityRole::kBinding;
    copiedBinding.origin.copy_source = IdentityCopySource{
        {IdentityScope::kDocument, id(1221), std::nullopt, std::nullopt}, id(1213),
        SourcePath{{id(1207), id(1214)}}, std::array<std::uint8_t, 32>{1}};
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{copiedBinding}, accepted).issue !=
        I::kNeedsFinalValidation) return false;
    copiedBinding.origin.copy_source->source = copiedBinding.key;
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{copiedBinding}, accepted).issue !=
        I::kInvalid) return false;
    invalidCopy = rowOtherTable;
    invalidCopy.origin.copy_source->outer_instance = {};
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidCopy}, accepted).issue !=
        I::kInvalid) return false;
    invalidCopy = rowOtherTable;
    invalidCopy.origin.copy_source->source_path.clear();
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidCopy}, accepted).issue !=
        I::kInvalid) return false;
    invalidCopy = rowOtherTable;
    invalidCopy.origin.copy_source->source_preimage_digest.reset();
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidCopy}, accepted).issue !=
        I::kInvalid) return false;
    invalidCopy = rowOtherTable;
    invalidCopy.origin.copy_source->source.scope = IdentityScope::kTableColumn;
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidCopy}, accepted).issue !=
        I::kInvalid) return false;
    scoped.push_back(row);
    if (preflightIdentityTransition(document, nextOp, {}, scoped, accepted).issue != I::kDuplicate) return false;
    auto wrongRowOwner = row;
    wrongRowOwner.current_owner = id(1215);
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{wrongRowOwner}, accepted).issue !=
        I::kInvalid) return false;
    IdentityRecord paragraph;
    paragraph.key = {IdentityScope::kParagraph, id(1216), id(1212),
        TextContainer{TextContainerKind::kTableCell, id(1211), id(1217)}};
    paragraph.origin.creation_operation = nextOp;
    paragraph.origin.initial_role = IdentityRole::kParagraph;
    paragraph.role = IdentityRole::kParagraph;
    auto otherCell = paragraph;
    otherCell.key.owner = id(1215);
    auto otherContainer = paragraph;
    otherContainer.key.text_container->column_id = id(1218);
    if (preflightIdentityTransition(document, nextOp, {},
            std::vector<IdentityRecord>{paragraph, otherCell, otherContainer}, accepted).issue !=
        I::kNeedsFinalValidation) return false;
    if (preflightIdentityTransition(document, nextOp, {},
            std::vector<IdentityRecord>{paragraph, otherCell, paragraph}, accepted).issue != I::kDuplicate) return false;
    auto invalidVariable = detached;
    invalidVariable.origin.initial_role = IdentityRole::kVariable;
    invalidVariable.origin.initial_owner = linked.current_owner;
    invalidVariable.origin.initial_path = linked.current_path;
    invalidVariable.role = IdentityRole::kVariable;
    invalidVariable.current_owner = linked.current_owner;
    invalidVariable.current_path = linked.current_path;
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{invalidVariable}, accepted).issue !=
        I::kInvalid) return false;
    auto fakeObjectLocation = detached;
    fakeObjectLocation.current_owner = linked.current_owner;
    fakeObjectLocation.current_path = linked.current_path;
    IdentityMigration fakeMigration{detached.key, detached.role, fakeObjectLocation.role,
        detached.current_owner, fakeObjectLocation.current_owner, detached.current_path, fakeObjectLocation.current_path};
    if (preflightIdentityTransition(document, nextOp, std::vector<IdentityRecord>{detached},
            std::vector<IdentityRecord>{fakeObjectLocation}, accepted, std::nullopt,
            std::vector<IdentityMigration>{fakeMigration}).issue != I::kInvalid) return false;
    auto adopted = row;
    adopted.origin.kind = IdentityOriginKind::kAdopted;
    adopted.origin.creation_operation.reset();
    adopted.origin.adoption_basis = std::array<std::uint8_t, 32>{};
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{adopted}, accepted).issue !=
        I::kMissingWitness) return false;
    if (preflightIdentityTransition(document, nextOp, {}, std::vector<IdentityRecord>{adopted}, accepted,
            std::array<std::uint8_t, 32>{}).issue != I::kMissingWitness) return false;
    return true;
}

bool orderedTextWitnessRejectsAmbiguousImages() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    const auto fonts = internal::managedFonts();
    if (fonts.empty()) return false;
    TextStyle style;
    style.font_resource_id = fonts.front().entry.resource_id;
    style.font_size = 12; style.weight = 400; style.color = {0, 0, 0, 1};
    RichTextContent content;
    content.document.paragraphs = {{id(1301), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"aaa", style}}}};
    ObjectRecord object;
    object.id = id(1302); object.kind = ObjectKind::kRichText; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = content;
    object.transform.tx = 5; object.properties.entries = {{1U, false}};
    ReferenceObjectStore store;
    if (!internal::ObjectStoreMutator::insertFresh(store, object)) return false;
    const DocumentId document{id(1303)};
    EditRichTextOp edit;
    edit.object_id = object.id;
    edit.delta.delta_version = 2;
    edit.delta.expected_state_digest = richTextStateDigest(document, object);
    edit.delta.steps = {InsertTextStep{id(1301), 0, "a", style}};
    std::vector<TextRange> ranges{{id(1304), {id(1305), id(1301), 1, EndpointAffinity::kBefore},
                                             {id(1306), id(1301), 2, EndpointAffinity::kBefore}},
                                  {id(1310), {id(1311), id(1301), 2, EndpointAffinity::kBefore},
                                             {id(1312), id(1301), 3, EndpointAffinity::kBefore}}};
    DesignTarget target;
    target.object_id = object.id; target.kind = DesignTargetKind::kTextStyle;
    target.text_container = TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt};
    target.text_range_id = ranges[0].range_id;
    DesignStateV1 initialState;
    initialState.variables = {{id(1313), VariableType::kTextStyle, style}};
    initialState.ranges = ranges;
    initialState.bindings = {{id(1314), target, id(1313)}};
    target.text_range_id = ranges[1].range_id;
    initialState.bindings.push_back({id(1315), target, id(1313)});
    std::optional<DesignStateV1> installed{initialState};
    internal::ObjectStoreMutator::swapDesignState(store, installed);
    ReplaceObjectsStatePlanInputs plan;
    if (!validateEditRichTextStateForDocument(edit, store, &plan, document).ok() || plan.replacements.size() != 1)
        return false;
    auto transformed = internal::prepareDesignTextRangeTransform(content, edit.delta, ranges);
    if (!transformed.output) return false;
    using I = internal::DesignTextTransitionIssue;
    const auto check = [&](const EditRichTextOp& op, DocumentId doc, const ObjectRecord& post,
                           const DesignStateV1& after) {
        return internal::preflightOrdinaryDesignTextTransition(doc, op, store, object, post, after);
    };
    auto nextState = initialState;
    nextState.ranges = transformed.output->ranges;
    if (check(edit, document, plan.replacements[0], nextState) != I::kNeedsFinalValidation)
        return false;
    DesignTextTransitionV1 insertionWitness;
    insertionWitness.owner = {object.id, std::nullopt,
        TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt}};
    insertionWitness.delta = edit.delta;
    EditDesignStateOpV1 insertionEdit;
    insertionEdit.before = initialState; insertionEdit.after = nextState;
    insertionEdit.objects = {{object.id, object, plan.replacements[0]}};
    insertionEdit.text_transitions = {insertionWitness};
    Operation insertionOperation{OperationId{id(1321)}, document, 1, 1, insertionEdit};
    const auto insertionCandidate = internal::prepareOrdinaryDesignTextCandidate(insertionOperation, store);
    if (insertionCandidate.issue != I::kNeedsFinalValidation || !insertionCandidate.plan ||
        insertionCandidate.plan->replacements != std::vector<ObjectRecord>{plan.replacements[0]} ||
        !insertionCandidate.plan->design_state ||
        *insertionCandidate.plan->design_state != std::optional{nextState} || *store.find(object.id) != object)
        return false;
    auto foreignOperation = insertionOperation;
    foreignOperation.document_id = DocumentId{id(1322)};
    const auto foreignCandidate = internal::prepareOrdinaryDesignTextCandidate(foreignOperation, store);
    if (foreignCandidate.issue != I::kGuard || foreignCandidate.plan) return false;
    auto staleStateOperation = insertionOperation;
    std::get<EditDesignStateOpV1>(staleStateOperation.payload).before->ranges[0].start.scalar_offset = 0;
    const auto staleStateCandidate = internal::prepareOrdinaryDesignTextCandidate(staleStateOperation, store);
    if (staleStateCandidate.issue != I::kInvalid || staleStateCandidate.plan ||
        store.designState() != std::optional{initialState}) return false;
    auto ledgerState = initialState;
    internal::IdentityRecord rangeIdentity;
    rangeIdentity.key = {internal::IdentityScope::kDocument, ranges[0].range_id, std::nullopt, std::nullopt};
    rangeIdentity.origin.creation_operation = OperationId{id(1323)};
    rangeIdentity.origin.initial_role = internal::IdentityRole::kRange; rangeIdentity.role = internal::IdentityRole::kRange;
    ledgerState.document_identities = {rangeIdentity};
    ReferenceObjectStore ledgerStore;
    if (!internal::ObjectStoreMutator::insertFresh(ledgerStore, object)) return false;
    std::optional<DesignStateV1> ledgerInstalled{ledgerState};
    internal::ObjectStoreMutator::swapDesignState(ledgerStore, ledgerInstalled);
    auto ledgerAfter = ledgerState; ledgerAfter.ranges = nextState.ranges;
    if (internal::preflightOrdinaryDesignTextTransition(document, edit, ledgerStore, object,
            plan.replacements[0], ledgerAfter) != I::kNeedsFinalValidation ||
        ledgerStore.designState() != std::optional{ledgerState}) return false;
    auto changedLedger = ledgerAfter;
    changedLedger.document_identities[0].retired_by = OperationId{id(1326)};
    if (internal::preflightOrdinaryDesignTextTransition(document, edit, ledgerStore, object,
            plan.replacements[0], changedLedger) != I::kUnsupported) return false;
    auto ledgerInsertion = insertionOperation;
    auto& ledgerPayload = std::get<EditDesignStateOpV1>(ledgerInsertion.payload);
    ledgerPayload.before = ledgerState; ledgerPayload.after = ledgerAfter;
    const auto ledgerCandidate = internal::prepareOrdinaryDesignTextCandidate(ledgerInsertion, ledgerStore);
    if (ledgerCandidate.issue != I::kNeedsFinalValidation || !ledgerCandidate.plan ||
        ledgerStore.designState() != std::optional{ledgerState}) return false;
    ResourceManifest guardedManifest;
    const auto initialManifest = guardedManifest;
    AppliedOperationLedger guardedLedger;
    SemanticGenerationState guardedGeneration;
    CanonicalCommitClock guardedClock{RuntimeEpoch{1}};
    for (const auto source : {ApplySource::kLocalCommand, ApplySource::kRemoteSync, ApplySource::kRestoreReplay}) {
        const auto rejected = OperationEngine{}.apply(ledgerInsertion, source, ledgerStore, guardedManifest,
                                                       guardedLedger, guardedGeneration, guardedClock);
        if (rejected.disposition != ApplyDisposition::kRejected || rejected.commit_record ||
            ledgerStore.designState() != std::optional{ledgerState} || *ledgerStore.find(object.id) != object ||
            guardedManifest != initialManifest || guardedGeneration.current().value() != 0 ||
            guardedClock.lastCommittedOrdinal().value() != 0 || guardedLedger.find(ledgerInsertion.id)) return false;
    }
    auto differentInsertion = edit;
    differentInsertion.delta.steps = {InsertTextStep{id(1301), 1, "a", style}};
    const auto other = internal::prepareDesignTextRangeTransform(content, differentInsertion.delta, ranges);
    if (!other.output || other.output->text != transformed.output->text || other.output->ranges == transformed.output->ranges)
        return false;
    if (check(differentInsertion, document, plan.replacements[0], nextState) != I::kRanges)
        return false;
    if (check(edit, DocumentId{id(1307)}, plan.replacements[0], nextState) != I::kGuard)
        return false;
    auto wrongBefore = object; wrongBefore.transform.tx = 1;
    if (internal::preflightOrdinaryDesignTextTransition(document, edit, store, wrongBefore,
            plan.replacements[0], nextState) != I::kGuard) return false;
    auto wrongPost = plan.replacements[0]; wrongPost.transform.tx = 10;
    if (check(edit, document, wrongPost, nextState) != I::kPostimage) return false;
    auto omitted = nextState;
    omitted.ranges[1] = initialState.ranges[1];
    if (check(edit, document, plan.replacements[0], omitted) != I::kRanges) return false;
    omitted = nextState; omitted.ranges.pop_back(); omitted.bindings.pop_back();
    if (check(edit, document, plan.replacements[0], omitted) != I::kRanges) return false;
    auto intersecting = edit;
    intersecting.delta.steps = {DeleteTextStep{id(1301), 1, 1}, InsertTextStep{id(1301), 1, "a", style}};
    if (check(intersecting, document, object, initialState) != I::kRanges) return false;
    DesignTextTransitionV1 repairing;
    repairing.owner = {object.id, std::nullopt,
        TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt}};
    repairing.delta = intersecting.delta;
    auto repaired = ranges[0]; repaired.start.scalar_offset = 0; repaired.end.scalar_offset = 1;
    repairing.repairs = {{0, ranges[0].range_id, DesignTextRepairAction::kRepairAffected, ranges[0], repaired}};
    auto repairedState = initialState;
    repairedState.ranges[0] = repaired;
    repairedState.ranges[1].start.scalar_offset = 1;
    repairedState.ranges[1].end.scalar_offset = 3;
    if (internal::preflightOrdinaryDesignTextTransition(document, repairing, store, object, object, repairedState) !=
        I::kNeedsFinalValidation) return false;
    EditDesignStateOpV1 repairedEdit;
    repairedEdit.before = initialState; repairedEdit.after = repairedState;
    repairedEdit.objects = {{object.id, object, object}};
    repairedEdit.text_transitions = {repairing};
    Operation repairOperation{OperationId{id(1320)}, document, 1, 1, repairedEdit};
    auto repairCandidate = internal::prepareOrdinaryDesignTextCandidate(repairOperation, store);
    if (repairCandidate.issue != I::kNeedsFinalValidation || !repairCandidate.plan ||
        !repairCandidate.plan->replacements.empty() || !repairCandidate.plan->design_state ||
        *repairCandidate.plan->design_state != std::optional{repairedState}) return false;
    struct AcceptedFixture final : AppliedOperationView {
        std::optional<AppliedOperationEntry> entry;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            return entry && entry->canonical_operation.id == key ? entry : std::nullopt;
        }
    } history;
    if (internal::invertAcceptedDesignState(repairOperation.id, document, history)) return false;
    history.entry = AppliedOperationEntry{repairOperation, std::nullopt};
    const auto inverse = internal::invertAcceptedDesignState(repairOperation.id, document, history);
    if (!inverse || inverse->inverse_of_operation_id != repairOperation.id || !inverse->text_transitions.empty()) return false;
    Operation inverseOperation{OperationId{id(1324)}, document, 1, 1, *inverse};
    using HI = internal::DesignInverseIssue;
    if (internal::validateDesignInverseWitness(inverseOperation, repairOperation.id, history) != HI::kNone) return false;
    ReferenceObjectStore postStore;
    if (!internal::ObjectStoreMutator::insertFresh(postStore, object)) return false;
    std::optional<DesignStateV1> postInstalled{repairedState};
    internal::ObjectStoreMutator::swapDesignState(postStore, postInstalled);
    auto inverseCandidate = internal::prepareOrdinaryDesignTextInverseCandidate(inverseOperation, postStore, history);
    if (inverseCandidate.issue != I::kNeedsFinalValidation || !inverseCandidate.plan ||
        !inverseCandidate.plan->replacements.empty() || !inverseCandidate.plan->design_state ||
        *inverseCandidate.plan->design_state != std::optional{initialState} ||
        postStore.designState() != std::optional{repairedState}) return false;
    const auto staleInverse = internal::prepareOrdinaryDesignTextInverseCandidate(inverseOperation, store, history);
    if (staleInverse.issue != I::kInvalid || staleInverse.plan || store.designState() != std::optional{initialState})
        return false;
    const auto inverseWire = SemanticCodec::encodeProtobufOperation(inverseOperation);
    if (!inverseWire.ok() || !SemanticCodec::decodeProtobufOperation(inverseWire.bytes).ok()) return false;
    auto forgedInverse = inverseOperation;
    std::get<EditDesignStateOpV1>(forgedInverse.payload).after->ranges[1].end.scalar_offset = 2;
    if (internal::validateDesignInverseWitness(forgedInverse, repairOperation.id, history) != HI::kMismatch) return false;
    forgedInverse = inverseOperation;
    std::get<EditDesignStateOpV1>(forgedInverse.payload).inverse_of_operation_id.reset();
    if (internal::validateDesignInverseWitness(forgedInverse, repairOperation.id, history) != HI::kAnchoredTextUnsupported)
        return false;
    forgedInverse = inverseOperation;
    std::get<EditDesignStateOpV1>(forgedInverse.payload).text_transitions = {repairing};
    if (internal::validateDesignInverseWitness(forgedInverse, repairOperation.id, history) != HI::kMismatch) return false;
    history.entry = AppliedOperationEntry{inverseOperation, std::nullopt};
    const auto redo = internal::invertAcceptedDesignState(inverseOperation.id, document, history);
    if (!redo || redo->inverse_of_operation_id != inverseOperation.id) return false;
    Operation redoOperation{OperationId{id(1325)}, document, 1, 1, *redo};
    if (internal::validateDesignInverseWitness(redoOperation, inverseOperation.id, history) != HI::kNone) return false;
    struct AcceptedChain final : AppliedOperationView {
        std::vector<AppliedOperationEntry> entries;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            for (const auto& entry : entries) if (entry.canonical_operation.id == key) return entry;
            return std::nullopt;
        }
    } chain;
    chain.entries = {{repairOperation, std::nullopt}, {inverseOperation, std::nullopt}};
    const auto redoCandidate = internal::prepareOrdinaryDesignTextInverseCandidate(redoOperation, store, chain);
    if (redoCandidate.issue != I::kNeedsFinalValidation || !redoCandidate.plan ||
        !redoCandidate.plan->design_state || *redoCandidate.plan->design_state != std::optional{repairedState} ||
        store.designState() != std::optional{initialState}) return false;
    chain.entries.erase(chain.entries.begin());
    const auto missingForward = internal::prepareOrdinaryDesignTextInverseCandidate(redoOperation, store, chain);
    if (missingForward.issue != I::kHistory || missingForward.plan) return false;
    history.entry.reset();
    if (internal::validateDesignInverseWitness(redoOperation, inverseOperation.id, history) != HI::kMissingOriginal)
        return false;
    auto ledgerForward = repairOperation;
    std::get<EditDesignStateOpV1>(ledgerForward.payload).after->document_identities.push_back({});
    history.entry = AppliedOperationEntry{ledgerForward, std::nullopt};
    if (internal::invertAcceptedDesignState(ledgerForward.id, document, history)) return false;
    history.entry = AppliedOperationEntry{ledgerInsertion, std::nullopt};
    const auto ledgerInverse = internal::invertAcceptedDesignState(ledgerInsertion.id, document, history);
    if (!ledgerInverse || ledgerInverse->before != std::optional{ledgerAfter} ||
        ledgerInverse->after != std::optional{ledgerState} || ledgerInverse->inverse_of_operation_id != ledgerInsertion.id)
        return false;
    ReferenceObjectStore ledgerPostStore;
    if (!internal::ObjectStoreMutator::insertFresh(ledgerPostStore, plan.replacements[0])) return false;
    std::optional<DesignStateV1> ledgerPost{ledgerAfter};
    internal::ObjectStoreMutator::swapDesignState(ledgerPostStore, ledgerPost);
    Operation ledgerUndo{OperationId{id(1327)}, document, 1, 1, *ledgerInverse};
    const auto ledgerUndoCandidate = internal::prepareOrdinaryDesignTextInverseCandidate(ledgerUndo, ledgerPostStore, history);
    if (ledgerUndoCandidate.issue != I::kNeedsFinalValidation || !ledgerUndoCandidate.plan ||
        ledgerPostStore.designState() != std::optional{ledgerAfter} ||
        *ledgerPostStore.find(object.id) != plan.replacements[0]) return false;
    for (const auto source : {ApplySource::kUndoRedo, ApplySource::kRestoreReplay}) {
        const auto rejected = OperationEngine{}.apply(ledgerUndo, source, ledgerPostStore, guardedManifest,
                                                       guardedLedger, guardedGeneration, guardedClock);
        if (rejected.disposition != ApplyDisposition::kRejected || rejected.commit_record ||
            ledgerPostStore.designState() != std::optional{ledgerAfter} ||
            *ledgerPostStore.find(object.id) != plan.replacements[0] || guardedManifest != initialManifest ||
            guardedGeneration.current().value() != 0 || guardedClock.lastCommittedOrdinal().value() != 0 ||
            guardedLedger.find(ledgerUndo.id)) return false;
    }
    auto retiredForward = ledgerInsertion;
    std::get<EditDesignStateOpV1>(retiredForward.payload).after->document_identities[0].retired_by = retiredForward.id;
    history.entry = AppliedOperationEntry{retiredForward, std::nullopt};
    if (internal::invertAcceptedDesignState(retiredForward.id, document, history)) return false;
    auto wrongRepair = repairing;
    wrongRepair.repairs[0].before.start.scalar_offset = 0;
    if (internal::preflightOrdinaryDesignTextTransition(document, wrongRepair, store, object, object, repairedState) !=
        I::kRanges) return false;
    auto invalidCandidateOperation = repairOperation;
    std::get<EditDesignStateOpV1>(invalidCandidateOperation.payload).text_transitions = {wrongRepair};
    const auto invalidCandidate = internal::prepareOrdinaryDesignTextCandidate(invalidCandidateOperation, store);
    if (invalidCandidate.issue != I::kRanges || invalidCandidate.plan) return false;
    wrongRepair = repairing;
    wrongRepair.repairs[0].range_id = ranges[1].range_id;
    wrongRepair.repairs[0].before = ranges[1]; wrongRepair.repairs[0].after = ranges[1];
    if (internal::preflightOrdinaryDesignTextTransition(document, wrongRepair, store, object, object, repairedState) !=
        I::kRanges) return false;
    auto clearing = repairing;
    clearing.repairs[0].action = DesignTextRepairAction::kClearAffected;
    clearing.repairs[0].after.reset();
    auto clearedState = repairedState;
    clearedState.ranges.erase(clearedState.ranges.begin());
    clearedState.bindings.erase(clearedState.bindings.begin());
    if (internal::preflightOrdinaryDesignTextTransition(document, clearing, store, object, object, clearedState) !=
        I::kNeedsFinalValidation) return false;
    auto incompleteClear = clearedState;
    incompleteClear.bindings.insert(incompleteClear.bindings.begin(), initialState.bindings[0]);
    if (internal::preflightOrdinaryDesignTextTransition(document, clearing, store, object, object, incompleteClear) !=
        I::kRanges) return false;
    auto restore = edit; restore.delta.steps = {RestoreRichTextStateStep{}};
    if (check(restore, document, object, initialState) != I::kUnsupported) return false;
    EditDesignStateOpV1 designEdit;
    designEdit.before = initialState; designEdit.after = nextState;
    designEdit.objects.push_back({object.id, object, plan.replacements[0]});
    for (int scenario = 0; scenario != 2; ++scenario) {
        auto concurrentlyChanged = object;
        if (scenario == 0) concurrentlyChanged.transform.tx = 17;
        else concurrentlyChanged.properties.entries.push_back({2U, true});
        if (richTextStateDigest(document, concurrentlyChanged) != edit.delta.expected_state_digest) return false;
        ReferenceObjectStore staleStore;
        if (!internal::ObjectStoreMutator::insertFresh(staleStore, concurrentlyChanged)) return false;
        std::optional<DesignStateV1> staleState{initialState};
        internal::ObjectStoreMutator::swapDesignState(staleStore, staleState);
        PreparedApplyPlan rejected;
        if (internal::prepareDesignStateTransitions(designEdit, staleStore, rejected).ok() ||
            !rejected.replacements.empty() || rejected.design_state ||
            *staleStore.find(object.id) != concurrentlyChanged || staleStore.designState() != std::optional{initialState})
            return false;
        if (internal::preflightOrdinaryDesignTextTransition(document, edit, staleStore, object,
                plan.replacements[0], nextState) != I::kGuard) return false;
        const auto staleCandidate = internal::prepareOrdinaryDesignTextCandidate(insertionOperation, staleStore);
        if (staleCandidate.issue != I::kGuard || staleCandidate.plan ||
            *staleStore.find(object.id) != concurrentlyChanged) return false;
        AppliedOperationLedger staleLedger;
        SemanticGenerationState staleGeneration;
        CanonicalCommitClock staleClock{RuntimeEpoch{1}};
        Operation staleOperation{OperationId{id(1317 + scenario)}, document, 1, 1, designEdit};
        if (OperationEngine{}.apply(staleOperation, ApplySource::kLocalInteraction, staleStore, staleLedger,
                staleGeneration, staleClock).disposition != ApplyDisposition::kRejected ||
            *staleStore.find(object.id) != concurrentlyChanged || staleStore.designState() != std::optional{initialState} ||
            staleGeneration.current().value() != 0 || staleClock.lastCommittedOrdinal().value() != 0 ||
            staleLedger.find(staleOperation.id)) return false;
    }
    PreparedApplyPlan candidate;
    if (!internal::prepareDesignStateTransitions(designEdit, store, candidate).ok() ||
        candidate.replacements.size() != 1 || candidate.replacements[0] != plan.replacements[0] ||
        candidate.replacements[0].transform != object.transform ||
        candidate.replacements[0].properties != object.properties) return false;
    auto witnessed = designEdit;
    witnessed.text_transitions.push_back({});
    PreparedApplyPlan unsupportedText;
    if (internal::prepareDesignStateTransitions(witnessed, store, unsupportedText).ok() ||
        !unsupportedText.replacements.empty() || unsupportedText.design_state) return false;
    witnessed.text_transitions.clear(); witnessed.inverse_of_operation_id = OperationId{id(1319)};
    PreparedApplyPlan unsupportedInverse;
    if (internal::prepareDesignStateTransitions(witnessed, store, unsupportedInverse).ok() ||
        !unsupportedInverse.replacements.empty() || unsupportedInverse.design_state) return false;
    AppliedOperationLedger ledger;
    SemanticGenerationState generation;
    CanonicalCommitClock clock{RuntimeEpoch{1}};
    Operation operation{OperationId{id(1316)}, document, 1, 1, designEdit};
    if (OperationEngine{}.apply(operation, ApplySource::kLocalInteraction, store, ledger, generation, clock).disposition !=
            ApplyDisposition::kRejected || generation.current().value() != 0 || clock.lastCommittedOrdinal().value() != 0 ||
        ledger.find(operation.id)) return false;
    if (OperationEngine{}.apply(repairOperation, ApplySource::kLocalInteraction, store, ledger, generation, clock).disposition !=
            ApplyDisposition::kRejected || generation.current().value() != 0 || clock.lastCommittedOrdinal().value() != 0 ||
        ledger.find(repairOperation.id)) return false;
    return *store.find(object.id) == object && store.designState() == std::optional{initialState};
}

bool mergeWitnessRequiresExplicitRangeRepair() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    const auto fonts = internal::managedFonts();
    if (fonts.empty()) return false;
    TextStyle style;
    style.font_resource_id = fonts.front().entry.resource_id;
    style.font_size = 12; style.weight = 400; style.color = {0, 0, 0, 1};
    RichTextContent content;
    content.document.paragraphs = {{id(1401), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"a", style}}},
                                   {id(1402), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"b", style}}}};
    ObjectRecord object;
    object.id = id(1403); object.kind = ObjectKind::kRichText; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = content;
    TextRange range{id(1404), {id(1405), id(1401), 1, EndpointAffinity::kBefore},
                              {id(1406), id(1402), 0, EndpointAffinity::kBefore}};
    DesignTarget target;
    target.object_id = object.id; target.kind = DesignTargetKind::kTextStyle; target.text_range_id = range.range_id;
    target.text_container = TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt};
    DesignStateV1 state;
    state.ranges = {range}; state.variables = {{id(1407), VariableType::kTextStyle, style}};
    state.bindings = {{id(1408), target, id(1407)}};
    ReferenceObjectStore store;
    if (!internal::ObjectStoreMutator::insertFresh(store, object)) return false;
    std::optional<DesignStateV1> installed{state};
    internal::ObjectStoreMutator::swapDesignState(store, installed);
    const DocumentId document{id(1409)};
    EditRichTextOp edit;
    edit.object_id = object.id; edit.delta.delta_version = 2;
    edit.delta.expected_state_digest = richTextStateDigest(document, object);
    edit.delta.steps = {MergeParagraphStep{id(1401), id(1402)}};
    ReplaceObjectsStatePlanInputs plan;
    if (!validateEditRichTextStateForDocument(edit, store, &plan, document).ok() || plan.replacements.size() != 1)
        return false;
    using I = internal::DesignTextTransitionIssue;
    if (internal::preflightOrdinaryDesignTextTransition(document, edit, store, object, plan.replacements[0], state) !=
        I::kRanges) return false;
    DesignTextTransitionV1 transition;
    transition.owner = {object.id, std::nullopt, *target.text_container}; transition.delta = edit.delta;
    auto repaired = range; repaired.start.scalar_offset = 0; repaired.end.paragraph_id = id(1401);
    repaired.end.scalar_offset = 1;
    transition.repairs = {{0, range.range_id, DesignTextRepairAction::kRepairAffected, range, repaired}};
    auto after = state; after.ranges[0] = repaired;
    if (internal::preflightOrdinaryDesignTextTransition(document, transition, store, object, plan.replacements[0], after) !=
        I::kNeedsFinalValidation) return false;
    return *store.find(object.id) == object && store.designState() == std::optional{state};
}

template<class Store> bool atomicCarrierPreservesStateAndKind() {
    Store store;
    ObjectRecord before;
    before.id=ObjectId::fromUint64(201);
    before.kind=ObjectKind::kVectorStroke;
    before.kind_version=1;
    before.placement.order_key=OrderKey({1});
    before.content=VectorStrokeContent{};
    if (!internal::ObjectStoreMutator::insertFresh(store,before)) return false;
    ObjectRecord after=before;
    after.kind=ObjectKind::kShape;
    after.content=ShapeContent{1,2,3};
    EditDesignStateOpV1 op;
    op.after=DesignStateV1{};
    op.objects.push_back({before.id,before,after});
    PreparedApplyPlan plan;
    plan.operation.payload=op;
    if (!internal::prepareDesignStateTransitions(op,store,plan).ok()) return false;
    auto changes=internal::prepareChangeSet(plan);
    if (!changes) return false;
    const auto change=internal::finalizeChangeSet(std::move(*changes),SemanticGeneration{0},SemanticGeneration{1});
    if (!change.designStateChanged() || change.objects().size()!=1 ||
        change.objects().front().flags==SemanticChangeFlags::kNone) return false;
    if (internal::applyPreparedPlan(store,plan,true).status!=internal::AtomicApplyStatus::kApplied ||
        !store.designState() || !store.find(before.id) || *store.find(before.id)!=after) return false;
    if constexpr (std::is_same_v<Store,IndexedObjectStore>)
        if (store.inkStrokeCount()!=0 || !internal::ObjectStoreMutator::indexMatchesRebuild(store)) return false;
    auto inverse=internal::invertDesignState(op);
    if (!inverse) return false;
    PreparedApplyPlan undo;
    undo.operation.payload=*inverse;
    if (!internal::prepareDesignStateTransitions(*inverse,store,undo).ok() ||
        internal::applyPreparedPlan(store,undo,true).status!=internal::AtomicApplyStatus::kApplied ||
        store.designState() || !store.find(before.id) || *store.find(before.id)!=before) return false;
    if constexpr (std::is_same_v<Store,IndexedObjectStore>)
        if (store.inkStrokeCount()!=1 || !internal::ObjectStoreMutator::indexMatchesRebuild(store)) return false;
    PreparedApplyPlan invalid;
    invalid.operation.payload=op;
    invalid.design_state.emplace(DesignStateV1{});
    invalid.creates.push_back(before); // Duplicate identity forces preflight rejection.
    if (internal::applyPreparedPlan(store,invalid,true).status!=internal::AtomicApplyStatus::kPreconditionFailed ||
        store.designState() || !store.find(before.id) || *store.find(before.id)!=before) return false;
    return true;
}

template<class Store> bool legacyMutationsFailClosedWithDesignState() {
    Store store;
    ObjectRecord object;
    object.id = ObjectId::fromUint64(401);
    object.kind = ObjectKind::kShape;
    object.kind_version = 1;
    object.placement.order_key = OrderKey({1});
    object.content = ShapeContent{1, 10, 10};
    if (!internal::ObjectStoreMutator::insertFresh(store, object)) return false;
    Transform2D moved;
    moved.tx = 5;
    Operation op{OperationId{ObjectId::fromUint64(402)}, DocumentId{ObjectId::fromUint64(403)},
        1, 1, SetTransformsOp{{{object.id, moved}}}};
    AppliedOperationLedger ledger;
    OperationEngine engine;
    if (engine.prepare(op, {store, ledger}).disposition != PrepareDisposition::kPrepared) return false;
    std::optional<DesignStateV1> state{DesignStateV1{}};
    internal::ObjectStoreMutator::swapDesignState(store, state);
    StagedObjectView staged(store);
    if (!staged.designState() || staged.designState() != store.designState()) return false;
    staged.stageDesignState(std::nullopt);
    if (staged.designState() || !store.designState()) return false;
    staged.stageDesignState(DesignStateV1{});
    if (!staged.designState() || *staged.designState() != *store.designState()) return false;
    SemanticGenerationState generation;
    CanonicalCommitClock clock{RuntimeEpoch{1}};
    const auto result = engine.apply(op, ApplySource::kLocalInteraction, store, ledger, generation, clock);
    return result.disposition == ApplyDisposition::kRejected && store.designState() &&
        store.find(object.id) && *store.find(object.id) == object && !ledger.find(op.id) &&
        generation.current().value() == 0 && clock.lastCommittedOrdinal().value() == 0;
}

template<class Store> bool unsupportedDesignSnapshotCannotReplaceCanonicalData() {
    SemanticSnapshot snapshot;
    snapshot.document_id = DocumentId{ObjectId::fromUint64(1701)};
    snapshot.schema_version = 4;
    snapshot.manifest_present = true;
    snapshot.design_state = DesignStateV1{};
    ObjectRecord object;
    object.id = ObjectId::fromUint64(1702);
    object.kind = ObjectKind::kShape; object.kind_version = 1;
    object.content = ShapeContent{1, 10, 10}; object.placement.order_key = OrderKey({1});
    snapshot.objects = {object};
    internal::IdentityRecord active;
    active.key = {internal::IdentityScope::kDocument, object.id, {}, {}};
    active.origin.creation_operation = OperationId{ObjectId::fromUint64(1703)};
    active.origin.initial_role = internal::IdentityRole::kObject;
    active.role = internal::IdentityRole::kObject;
    auto retired = active;
    retired.key.id = ObjectId::fromUint64(1704);
    retired.retired_by = OperationId{ObjectId::fromUint64(1705)};
    snapshot.design_state->document_identities = {active, retired};
    const auto original = snapshot;
    Store store;
    ResourceManifest manifest; manifest.manifest_revision = 7;
    const auto previousManifest = manifest;
    SemanticGenerationState generation;
    auto lifecycle = DocumentRuntimeState::kLoading;
    SnapshotBootstrapper::CheckpointBinding binding{snapshot.document_id, 0, {}, {}};
    const auto result = SnapshotBootstrapper::restore(snapshot, SnapshotCapability::kCurrent, lifecycle,
                                                       store, manifest, generation, binding);
    return !result.restored && snapshot == original && store.size() == 0 && !store.designState() &&
        manifest == previousManifest && generation.current().value() == 0;
}

bool framePreflightRejectsInvalidChildren() {
    ObjectRecord parent;
    parent.id = ObjectId::fromUint64(501);
    parent.kind = ObjectKind::kFrame;
    parent.kind_version = 1;
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20};
    frame.height = {DesignSizing::kHug, std::nullopt};
    frame.main_align = DesignAlign::kStart;
    frame.cross_align = DesignAlign::kStart;
    ObjectRecord child;
    child.id = ObjectId::fromUint64(502);
    child.kind = ObjectKind::kShape;
    child.kind_version = 1;
    child.content = ShapeContent{1, 10, 10};
    child.placement.parent_id = parent.id;
    frame.children.push_back({child.id, DesignDimension{DesignSizing::kFixed, 0}, std::nullopt});
    parent.content = frame;
    std::vector<ObjectRecord> objects{parent, child};
    const DesignStateV1 state;
    using I = internal::FramePreflightIssue;
    if (internal::preflightFrameDocument(state, objects).issue != I::kNeedsCrossDomainValidation) return false;
    objects[1].placement.parent_id = ObjectId::fromUint64(503);
    if (internal::preflightFrameDocument(state, objects).issue != I::kChild) return false;
    objects[1].placement.parent_id = parent.id;
    objects[1].transform.b = 0.5;
    if (internal::preflightFrameDocument(state, objects).issue != I::kTransform) return false;
    objects[1].transform.b = 0;
    std::get<FrameContentV1>(objects[0].content).children.push_back(frame.children.front());
    if (internal::preflightFrameDocument(state, objects).issue != I::kInvalidFrame) return false;
    return true;
}

bool targetPreflightRejectsCollisions() {
    const auto object = ObjectId::fromUint64(601);
    DesignTarget color;
    color.object_id = object;
    color.kind = DesignTargetKind::kFillColor;
    color.instance_source = SourcePath{{ObjectId::fromUint64(607), ObjectId::fromUint64(608)}};
    DesignStateV1 state;
    state.bindings = {{ObjectId::fromUint64(602), color, ObjectId::fromUint64(603)}};
    state.local_overrides = {{ObjectId::fromUint64(604), color, ColorValue{0, 0, 0, 1}}};
    using I = internal::DesignTargetPreflightIssue;
    if (internal::preflightDesignTargetConflicts(state, {}).issue != I::kNeedsCrossDomainValidation) return false;
    state.bindings.push_back({ObjectId::fromUint64(605), color, ObjectId::fromUint64(603)});
    if (internal::preflightDesignTargetConflicts(state, {}).issue != I::kConflict) return false;
    state.bindings.pop_back();
    ComponentInstanceContentV1 instance;
    InstanceOverride item;
    item.override_id = ObjectId::fromUint64(606);
    item.action = InstanceOverrideAction::kSetValue;
    DesignTarget whole = color;
    whole.kind = DesignTargetKind::kProperty;
    whole.property_field_id = 0x100U;
    item.target = whole;
    item.value = PropertyValue{FillStyleValue{NoFill{}}};
    instance.overrides.push_back(item);
    ObjectRecord root;
    root.id = object;
    root.kind = ObjectKind::kComponentInstance;
    root.content = instance;
    std::vector<ObjectRecord> live{root};
    if (internal::preflightDesignTargetConflicts(state, live).issue != I::kConflict) return false;
    std::get<ComponentInstanceContentV1>(live[0].content).overrides[0].target->instance_source->push_back(
        {ObjectId::fromUint64(609), ObjectId::fromUint64(610)});
    if (internal::preflightDesignTargetConflicts(state, live).issue != I::kNeedsCrossDomainValidation) return false;
    return true;
}

bool referencePreflightRejectsMissingAndWrongTargets() {
    ObjectRecord frame;
    frame.id = ObjectId::fromUint64(701);
    frame.kind = ObjectKind::kFrame;
    frame.kind_version = 1;
    frame.placement.order_key = OrderKey({1});
    FrameContentV1 content;
    content.axis = DesignAxis::kHorizontal;
    content.width = {DesignSizing::kFixed, 20};
    content.height = {DesignSizing::kHug, std::nullopt};
    content.main_align = DesignAlign::kStart;
    content.cross_align = DesignAlign::kStart;
    frame.content = content;
    DesignTarget target;
    target.object_id = frame.id;
    target.kind = DesignTargetKind::kFrameGap;
    DesignStateV1 state;
    state.variables.push_back({ObjectId::fromUint64(702), VariableType::kSpacing, 4.0});
    state.bindings.push_back({ObjectId::fromUint64(703), target, state.variables[0].variable_id});
    std::vector<ObjectRecord> live{frame};
    ResourceManifest manifest;
    using I = internal::DesignReferenceIssue;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    Operation unsupported;
    unsupported.payload = InsertObjectsOp{{frame}};
    if (validatePayloadStructure(unsupported).ok()) return false;
    live[0].transform.a = std::numeric_limits<double>::infinity();
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kLeaf) return false;
    live[0] = frame;
    ObjectRecord child;
    child.id = ObjectId::fromUint64(706);
    child.kind = ObjectKind::kShape; child.kind_version = 1;
    child.placement.order_key = OrderKey({1}); child.placement.parent_id = frame.id;
    child.content = ShapeContent{1, 10, 10};
    live.push_back(child);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    live[1].placement.parent_id = ObjectId::fromUint64(999);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kHierarchy) return false;
    live.pop_back();
    state.bindings[0].target.object_id = ObjectId::fromUint64(704);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kReference) return false;
    state.bindings[0].target.object_id = frame.id;
    live[0].kind = ObjectKind::kShape;
    live[0].content = ShapeContent{1, 10, 10};
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kType) return false;
    live[0] = frame;
    state.bindings.push_back({ObjectId::fromUint64(705), target, state.variables[0].variable_id});
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kConflict) return false;
    state.bindings.pop_back();
    state.variables[0].type = VariableType::kColor;
    state.variables[0].default_value = ColorValue{0, 0, 0, 1};
    state.bindings[0].target.kind = DesignTargetKind::kFillColor;
    live[0].kind = ObjectKind::kSticky;
    live[0].content = StickyContent{10, 10};
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    live[0].kind = ObjectKind::kShape;
    live[0].content = ShapeContent{1, 10, 10};
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kType) return false;
    ObjectRecord a; a.id = ObjectId::fromUint64(710); a.kind = ObjectKind::kGroup;
    a.kind_version = 1; a.placement.order_key = OrderKey({1}); a.content = GroupContent{};
    auto b = a; b.id = ObjectId::fromUint64(711);
    a.placement.parent_id = b.id; b.placement.parent_id = a.id;
    if (internal::preflightDesignReferences(DesignStateV1{}, std::vector<ObjectRecord>{a, b}, manifest).issue != I::kHierarchy)
        return false;
    return true;
}

bool referencePreflightChecksNestedPaths() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    ObjectRecord root;
    root.id = id(811); root.kind = ObjectKind::kGroup; root.kind_version = 1; root.content = GroupContent{};
    root.placement.order_key = OrderKey({1});
    ObjectRecord nested;
    nested.id = id(812); nested.kind = ObjectKind::kComponentInstance; nested.kind_version = 1;
    nested.placement.order_key = OrderKey({1});
    nested.placement.parent_id = root.id;
    ComponentInstanceContentV1 inner;
    inner.definition_id = id(801);
    inner.mappings = {{{{id(801), id(821)}}, id(832)}};
    nested.content = inner;
    ObjectRecord shape;
    shape.id = id(821); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
    shape.placement.order_key = OrderKey({1});
    shape.content = ShapeContent{1, 10, 10};
    shape.properties.entries.push_back({0x100U, FillStyleValue{SolidFill{{1, 0, 0, 1}}}});
    DesignStateV1 state;
    state.definitions = {{id(800), 1, root.id, {root, nested}}, {id(801), 1, shape.id, {shape}}};
    state.variables = {{id(860), VariableType::kColor, ColorValue{1, 0, 0, 1}}};
    DesignTarget target;
    target.object_id = id(850);
    target.instance_source = SourcePath{{id(800), id(812)}, {id(801), id(821)}};
    target.kind = DesignTargetKind::kFillColor;
    state.bindings = {{id(861), target, id(860)}};
    ObjectRecord outer;
    outer.id = id(850); outer.kind = ObjectKind::kComponentInstance; outer.kind_version = 1;
    outer.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 instance;
    instance.definition_id = id(800);
    instance.mappings = {{{{id(800), id(811)}}, id(841)}, {{{id(800), id(812)}}, id(842)},
                         {{{id(800), id(812)}, {id(801), id(821)}}, id(843)}};
    outer.content = instance;
    std::vector<ObjectRecord> live{outer};
    ResourceManifest manifest;
    using I = internal::DesignReferenceIssue;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    InstanceOverride nestedOverride;
    nestedOverride.override_id = id(863); nestedOverride.action = InstanceOverrideAction::kSetValue;
    DesignTarget nestedTarget;
    nestedTarget.object_id = nested.id; nestedTarget.instance_source = SourcePath{{id(801), id(821)}};
    nestedTarget.kind = DesignTargetKind::kProperty; nestedTarget.property_field_id = 0x100U;
    nestedOverride.target = nestedTarget;
    nestedOverride.value = PropertyValue{FillStyleValue{SolidFill{{0, 1, 0, 1}}}};
    std::get<ComponentInstanceContentV1>(state.definitions[0].source_objects[1].content).overrides.push_back(nestedOverride);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    std::get<ComponentInstanceContentV1>(state.definitions[0].source_objects[1].content).overrides.clear();
    InstanceOverride whole;
    whole.override_id = id(862);
    whole.action = InstanceOverrideAction::kSetValue;
    auto wholeTarget = target;
    wholeTarget.kind = DesignTargetKind::kProperty;
    wholeTarget.property_field_id = 0x100U;
    whole.target = wholeTarget;
    whole.value = PropertyValue{FillStyleValue{SolidFill{{0, 1, 0, 1}}}};
    std::get<ComponentInstanceContentV1>(live[0].content).overrides.push_back(whole);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    std::get<ComponentInstanceContentV1>(live[0].content).overrides[0].value = PropertyValue{false};
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kType) return false;
    std::get<ComponentInstanceContentV1>(live[0].content).overrides.clear();
    (*state.bindings[0].target.instance_source)[0].source_object_id = root.id;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kReference) return false;
    (*state.bindings[0].target.instance_source)[0].source_object_id = nested.id;
    state.definitions[1].source_objects[0].properties.entries[0].value = FillStyleValue{NoFill{}};
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kType) return false;
    return true;
}

bool referencePreflightChecksRangeOwnership() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    const auto fonts = internal::managedFonts();
    if (fonts.empty()) return false;
    TextStyle style;
    style.font_resource_id = fonts.front().entry.resource_id;
    style.font_size = 12;
    style.weight = 400;
    style.color = {0, 0, 0, 1};
    RichTextContent content;
    content.document.paragraphs = {{id(910), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"abcd", style}}}};
    ObjectRecord text;
    text.id = id(901); text.kind = ObjectKind::kRichText; text.kind_version = 1; text.content = content;
    text.placement.order_key = OrderKey({1});
    DesignStateV1 state;
    state.variables = {{id(902), VariableType::kTextStyle, style}};
    state.ranges = {{id(903), {id(904), id(910), 0, EndpointAffinity::kBefore},
                              {id(905), id(910), 2, EndpointAffinity::kAfter}}};
    DesignTarget target;
    target.object_id = text.id; target.kind = DesignTargetKind::kTextStyle;
    target.text_range_id = id(903);
    target.text_container = TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt};
    state.bindings = {{id(906), target, id(902)}};
    std::vector<ObjectRecord> live{text};
    ResourceManifest manifest;
    using I = internal::DesignReferenceIssue;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    state.ranges.push_back({id(911), {id(912), id(910), 1, EndpointAffinity::kBefore},
                                     {id(913), id(910), 3, EndpointAffinity::kAfter}});
    auto overlapping = target;
    overlapping.text_range_id = id(911);
    state.bindings.push_back({id(909), overlapping, id(902)});
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kRange) return false;
    state.ranges[1].start.scalar_offset = 2;
    state.ranges[1].end.scalar_offset = 4;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kNeedsFinalValidation) return false;
    state.ranges[1].end.scalar_offset = 5;
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kRange) return false;
    state.ranges.pop_back();
    state.bindings.pop_back();
    auto other = text; other.id = id(907); live.push_back(other);
    auto otherTarget = target; otherTarget.object_id = other.id;
    state.bindings.push_back({id(908), otherTarget, id(902)});
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kRange) return false;
    state.bindings.pop_back();
    state.bindings[0].target.text_range_id = id(999);
    if (internal::preflightDesignReferences(state, live, manifest).issue != I::kSyntax) return false;

    // Distinct text owners form distinct strict-validation groups; reject an
    // overlap in the later group without mutating any input from either group.
    auto secondText = text;
    secondText.id = id(1001); secondText.placement.order_key = OrderKey({2});
    std::get<RichTextContent>(secondText.content).document.paragraphs[0].id = id(1002);
    DesignStateV1 grouped;
    grouped.variables = {{id(902), VariableType::kTextStyle, style}};
    grouped.ranges = {{id(1101), {id(1102), id(910), 0, EndpointAffinity::kBefore},
                                  {id(1103), id(910), 2, EndpointAffinity::kBefore}},
                      {id(1111), {id(1112), id(1002), 0, EndpointAffinity::kBefore},
                                  {id(1113), id(1002), 2, EndpointAffinity::kBefore}},
                      {id(1121), {id(1122), id(1002), 2, EndpointAffinity::kBefore},
                                  {id(1123), id(1002), 4, EndpointAffinity::kBefore}}};
    auto firstTarget = target; firstTarget.text_range_id = id(1101);
    auto secondTarget = target; secondTarget.object_id = secondText.id; secondTarget.text_range_id = id(1111);
    auto adjacentTarget = secondTarget; adjacentTarget.text_range_id = id(1121);
    grouped.bindings = {{id(1201), firstTarget, id(902)}, {id(1202), secondTarget, id(902)},
                        {id(1203), adjacentTarget, id(902)}};
    const std::vector<ObjectRecord> groupedLive{text, secondText};
    if (internal::preflightDesignReferences(grouped, groupedLive, manifest).issue != I::kNeedsFinalValidation)
        return false;
    grouped.ranges[2].start.scalar_offset = 1;
    const auto savedState = grouped; const auto savedLive = groupedLive; const auto savedManifest = manifest;
    if (internal::preflightDesignReferences(grouped, groupedLive, manifest).issue != I::kRange ||
        grouped != savedState || groupedLive != savedLive || manifest != savedManifest) return false;
    return true;
}

bool referencePreflightChecksDefinitionBindings() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    const auto fonts = internal::managedFonts();
    if (fonts.empty()) return false;
    TextStyle style;
    style.font_resource_id = fonts.front().entry.resource_id;
    style.font_size = 12; style.weight = 400; style.color = {0, 0, 0, 1};
    RichTextContent text;
    text.document.paragraphs = {{id(1815), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"abc", style}}}};
    ObjectRecord source;
    source.id = id(1802); source.kind = ObjectKind::kRichText; source.kind_version = 1;
    source.placement.order_key = OrderKey({1}); source.content = text;
    DesignStateV1 state;
    state.definitions = {{id(1801), 1, source.id, {source}}};
    state.variables = {{id(1810), VariableType::kTextStyle, style}};
    state.ranges = {{id(1811), {id(1812), id(1815), 0, EndpointAffinity::kBefore},
                               {id(1813), id(1815), 2, EndpointAffinity::kBefore}}};
    DesignTarget sourceTarget;
    sourceTarget.object_id = source.id; sourceTarget.kind = DesignTargetKind::kTextStyle;
    sourceTarget.text_range_id = id(1811);
    sourceTarget.text_container = TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt};
    state.bindings = {{id(1814), sourceTarget, id(1810)}};
    ObjectRecord outer;
    outer.id = id(1803); outer.kind = ObjectKind::kComponentInstance; outer.kind_version = 1;
    outer.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 instance;
    instance.definition_id = id(1801); instance.mappings = {{{{id(1801), source.id}}, id(1805)}};
    outer.content = instance;
    auto sibling = outer; sibling.id = id(1804); sibling.placement.order_key = OrderKey({2});
    std::get<ComponentInstanceContentV1>(sibling.content).mappings[0].materialized_id = id(1806);
    const std::vector<ObjectRecord> live{outer, sibling};
    using I = internal::DesignReferenceIssue;
    if (internal::preflightDesignReferences(state, live, ResourceManifest{}).issue != I::kNeedsFinalValidation)
        return false;
    auto specific = sourceTarget;
    specific.object_id = outer.id; specific.instance_source = SourcePath{{id(1801), source.id}};
    state.bindings.push_back({id(1816), specific, id(1810)});
    if (internal::preflightDesignReferences(state, live, ResourceManifest{}).issue != I::kRange) return false;
    state.bindings.pop_back(); state.bindings[0].target.object_id = id(1999);
    if (internal::preflightDesignReferences(state, live, ResourceManifest{}).issue != I::kReference) return false;
    return live == std::vector<ObjectRecord>{outer, sibling};
}

bool referencePreflightChecksConnectors() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    ObjectRecord shape;
    shape.id = id(920); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
    shape.placement.order_key = OrderKey({1}); shape.content = ShapeContent{1, 10, 10};
    ObjectRecord line;
    line.id = id(921); line.kind = ObjectKind::kConnector; line.kind_version = 1;
    line.placement.order_key = OrderKey({2});
    line.content = ConnectorContent{ConnectorEndpoint{AttachedEndpoint{shape.id, AutoPerimeterAnchor{}}},
        ConnectorEndpoint{FreePointEndpoint{{20, 20}}}, ConnectorRouting::kStraight};
    std::vector<ObjectRecord> live{shape, line};
    using I = internal::DesignReferenceIssue;
    if (internal::preflightDesignReferences(DesignStateV1{}, live, ResourceManifest{}).issue != I::kNeedsFinalValidation)
        return false;
    std::get<AttachedEndpoint>(std::get<ConnectorContent>(live[1].content).start.value).target_object_id = id(999);
    if (internal::preflightDesignReferences(DesignStateV1{}, live, ResourceManifest{}).issue != I::kConnector)
        return false;
    return true;
}

bool designNormalizationPreservesExplicitValues() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    DesignStateV1 state;
    state.variables = {{id(1002), VariableType::kSpacing, -0.0}, {id(1001), VariableType::kSpacing, 4.0}};
    DesignTarget target;
    target.object_id = id(1003); target.kind = DesignTargetKind::kFrameGap;
    state.local_overrides = {{id(1004), target, -0.0}};
    auto normalized = state;
    if (!internal::normalizeDesignState(normalized) || normalized.variables[0].variable_id != id(1001) ||
        std::signbit(std::get<double>(normalized.variables[1].default_value)) ||
        normalized.local_overrides.size() != 1 || std::signbit(std::get<double>(normalized.local_overrides[0].value)) ||
        !std::signbit(std::get<double>(state.variables[0].default_value))) return false;
    auto duplicate = normalized;
    duplicate.variables.push_back(duplicate.variables.front());
    if (internal::normalizeDesignState(duplicate)) return false;
    ObjectRecord frame;
    frame.id = id(1003); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
    frame.placement.order_key = OrderKey({1});
    FrameContentV1 content;
    content.axis = DesignAxis::kHorizontal;
    content.width = {DesignSizing::kFixed, -0.0};
    content.height = {DesignSizing::kHug, std::nullopt};
    content.gap = -0.0; content.main_align = DesignAlign::kStart; content.cross_align = DesignAlign::kStart;
    frame.content = content;
    EditDesignStateOpV1 operation;
    operation.after = state;
    operation.objects.push_back({frame.id, std::nullopt, frame});
    if (!internal::normalizeDesignOperation(operation) || !operation.after || !operation.objects[0].after) return false;
    const auto& result = std::get<FrameContentV1>(operation.objects[0].after->content);
    if (!result.width.fixed_value || std::signbit(*result.width.fixed_value) || std::signbit(result.gap) ||
        operation.after->local_overrides.size() != 1) return false;
    operation.objects.push_back(operation.objects.front());
    if (internal::normalizeDesignOperation(operation)) return false;
    return true;
}

int main() {
    const auto id = ObjectId::fromUint64(1);
    const auto second = ObjectId::fromUint64(2);
    DesignStateV1 state;
    state.variables.push_back({id, VariableType::kSpacing, 0.0});
    state.modes.push_back({second, {{id, 12.0}}});
    state.active_mode_id = second;
    if (!internal::validDesignStateSyntax(state)) return 18;
    auto invalid_state = state;
    invalid_state.modes.front().values.front().value = ColorValue{0, 0, 0, 1};
    if (internal::validDesignStateSyntax(invalid_state)) return 19;
    invalid_state = state;
    invalid_state.active_mode_id = ObjectId::fromUint64(99);
    if (internal::validDesignStateSyntax(invalid_state)) return 20;
    const auto copy = state;
    if (copy != state) return 1;
    state.modes.front().values.front().value = 0.0;
    if (copy == state) return 2;

    FrameChildConstraint child;
    child.object_id = id;
    child.width = DesignDimension{DesignSizing::kFixed, 0.0};
    if (!child.width.has_value() || child.width->fixed_value != 0.0 || child.height.has_value()) return 3;

    InstanceOverride override;
    override.override_id = second;
    override.action = InstanceOverrideAction::kSetValue;
    override.value = PropertyValue{FillStyleValue{NoFill{}}};
    if (!std::holds_alternative<PropertyValue>(override.value)) return 4;
    const auto explicit_override = override;
    override.value = std::monostate{};
    if (override == explicit_override) return 5;

    EditDesignStateOpV1 op;
    op.after = state;
    if (op.before.has_value() || !op.after.has_value()) return 6;
    op.before = DesignStateV1{};
    if (!op.before.has_value() || *op.before == *op.after) return 7;
    ObjectRecord historical;
    historical.id = id;
    op.objects.push_back({id, historical, std::nullopt});
    const auto inverse = internal::invertDesignState(op);
    if (!inverse || inverse->before != op.after || inverse->after != op.before || inverse->objects[0].before ||
        inverse->objects[0].after != historical || internal::invertDesignState(*inverse) != op) return 22;
    auto anchored = op;
    anchored.after->ranges.push_back({});
    if (internal::invertDesignState(anchored)) return 41;

    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 0.0};
    frame.height = {DesignSizing::kHug, std::nullopt};
    frame.main_align = DesignAlign::kStart;
    frame.cross_align = DesignAlign::kEnd;
    frame.children = {child};
    if (!internal::validFrameContentV1(frame)) return 8;
    frame.children.push_back(child);
    if (internal::validFrameContentV1(frame)) return 9;
    frame.children.pop_back();
    frame.width.fixed_value = std::numeric_limits<double>::infinity();
    if (internal::validFrameContentV1(frame)) return 10;
    frame.width = {DesignSizing::kFill, std::nullopt};
    if (internal::validFrameContentV1(frame)) return 11;
    if (internal::validSourcePath({}) || !internal::validSourcePath({{id, second}})) return 12;
    ObjectRecord source;
    source.kind = ObjectKind::kComponentInstance;
    source.kind_version = 1;
    ComponentInstanceContentV1 instance;
    instance.definition_id = second;
    source.content = instance;
    ComponentDefinitionV1 definition;
    definition.definition_id = id;
    definition.source_objects.push_back(source);
    if (!std::holds_alternative<ComponentInstanceContentV1>(definition.source_objects[0].content)) return 13;
    instance.mappings.push_back({{{second, id}}, ObjectId::fromUint64(9)});
    if (!internal::validInstanceContentV1(instance)) return 14;
    instance.mappings.push_back(instance.mappings.front());
    if (internal::validInstanceContentV1(instance)) return 15;
    instance.mappings.pop_back();
    InstanceOverride masked;
    masked.override_id = ObjectId::fromUint64(10);
    masked.action = InstanceOverrideAction::kMaskChild;
    masked.masked_child = SourcePath{{second, id}};
    instance.overrides.push_back(masked);
    if (!internal::validInstanceContentV1(instance)) return 16;
    instance.overrides[0].value = DesignValue{2.0};
    if (internal::validInstanceContentV1(instance)) return 17;
    if (!rejectsUnreadyOperation<ReferenceObjectStore>() || !rejectsUnreadyOperation<IndexedObjectStore>()) return 21;

    ReferenceObjectStore store;
    ObjectRecord prior;
    prior.id = ObjectId::fromUint64(22);
    prior.kind = ObjectKind::kShape;
    prior.kind_version = 1;
    prior.placement.order_key = OrderKey({1});
    prior.content = ShapeContent{1, 10, 10};
    if (!internal::ObjectStoreMutator::insertFresh(store, prior)) return 23;
    ObjectRecord changed = prior;
    changed.transform.tx = 2;
    EditDesignStateOpV1 guarded;
    guarded.after = DesignStateV1{};
    guarded.objects.push_back({prior.id, prior, changed});
    PreparedApplyPlan staged;
    if (!internal::prepareDesignStateTransitions(guarded, store, staged).ok() ||
        !staged.design_state || !*staged.design_state || staged.replacements != std::vector<ObjectRecord>{changed} ||
        *store.find(prior.id) != prior || store.designState()) return 24;
    guarded.objects.front().before->transform.tx = 7;
    PreparedApplyPlan rejected;
    if (internal::prepareDesignStateTransitions(guarded, store, rejected).ok() || rejected.design_state ||
        !rejected.replacements.empty() || *store.find(prior.id) != prior) return 25;
    std::optional<DesignStateV1> installed{DesignStateV1{}};
    internal::ObjectStoreMutator::swapDesignState(store, installed);
    const SemanticReadView view{store, SemanticGeneration{0}};
    if (view.isOwnerBound() || view.isCurrent() || view.documentId() || view.designState() ||
        view.designStateStatus()!=DesignStateReadStatus::kUnavailable) return 29;
    EditDesignStateOpV1 remove;
    remove.before = DesignStateV1{};
    PreparedApplyPlan removal;
    if (!internal::prepareDesignStateTransitions(remove, store, removal).ok() || !removal.design_state ||
        removal.design_state->has_value()) return 26;
    if (!atomicCarrierPreservesStateAndKind<ReferenceObjectStore>() ||
        !atomicCarrierPreservesStateAndKind<IndexedObjectStore>()) return 27;
    SemanticSnapshot unsupported;
    unsupported.document_id=DocumentId{ObjectId::fromUint64(300)};
    unsupported.schema_version=1;
    unsupported.design_state=DesignStateV1{};
    ReferenceObjectStore empty_store;
    SemanticGenerationState generation;
    auto loading=DocumentRuntimeState::kLoading;
    const auto restored=SnapshotBootstrapper::restore(unsupported,loading,empty_store,generation);
    if (restored.restored || empty_store.size()!=0 || empty_store.designState() || generation.current().value()!=0) return 28;
    const auto fonts=internal::managedFonts();
    if (fonts.empty()) return 30;
    TextStyle font_style;
    font_style.font_resource_id=fonts.front().entry.resource_id;
    font_style.font_size=12;
    font_style.weight=400;
    font_style.color={0,0,0,1};
    DesignStateV1 font_state;
    font_state.variables.push_back({ObjectId::fromUint64(301),VariableType::kTextStyle,font_style});
    ResourceManifest manifest;
    if (!internal::validateDesignFontReferences(font_state,{},manifest)) return 31;
    font_style.font_resource_id=ResourceId{ObjectId::fromUint64(999999)};
    font_state.variables.front().default_value=font_style;
    if (internal::validateDesignFontReferences(font_state,{},manifest)) return 32;
    if (!legacyMutationsFailClosedWithDesignState<ReferenceObjectStore>() ||
        !legacyMutationsFailClosedWithDesignState<IndexedObjectStore>()) return 33;
    if (!framePreflightRejectsInvalidChildren()) return 34;
    if (!targetPreflightRejectsCollisions()) return 35;
    if (!referencePreflightRejectsMissingAndWrongTargets()) return 36;
    if (!referencePreflightChecksNestedPaths()) return 37;
    if (!referencePreflightChecksRangeOwnership()) return 38;
    if (!referencePreflightChecksDefinitionBindings()) return 46;
    if (!referencePreflightChecksConnectors()) return 39;
    if (!designNormalizationPreservesExplicitValues()) return 40;
    if (!inverseWitnessRequiresAcceptedOriginal()) return 42;
    if (!identityPreflightPreservesScopedLineage()) return 43;
    if (!identityInverseRequiresExactAcceptedHistory()) return 48;
    if (!constructIdentityInverseFromAcceptedImages()) return 49;
    if (!firstEmptyFrameHistoryGuards()) return 52;
    if (!firstDesignFrameAndComponentIdentityInverse()) return 50;
    if (!firstDesignLegacyIdentityInverse()) return 51;
    if (!orderedTextWitnessRejectsAmbiguousImages()) return 44;
    if (!mergeWitnessRequiresExplicitRangeRepair()) return 45;
    if (!unsupportedDesignSnapshotCannotReplaceCanonicalData<ReferenceObjectStore>() ||
        !unsupportedDesignSnapshotCannotReplaceCanonicalData<IndexedObjectStore>()) return 47;
}
