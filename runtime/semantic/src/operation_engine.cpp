#include "component_identity_projection.hpp"
#include "component_profile.hpp"
#include "canvas/semantic/operation_engine.hpp"

#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/validator.hpp"

#include "atomic_apply.hpp"
#include "object_store_mutator.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "change_set_builder.hpp"
#include "protobuf_codec_internal.hpp"
#include "design_state_plan.hpp"
#include "design_identity_preflight.hpp"
#include "design_document_audit.hpp"
#include "nested_frame_profile.hpp"
#include "theme_profile.hpp"
#include "accepted_operation_access.hpp"

#include <algorithm>
#include <chrono>
#include "canvas/semantic/idempotency.hpp"
#include "canvas/semantic/geometry_accounting_v1.hpp"
#include <exception>
#include <new>
#include <limits>
#include <set>
#include <utility>

#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include "qualification_checkpoint.hpp"
#define FC08_ENGINE_SCOPE \
    if (canvas::qualification::observing(fc08Qualification_)) return {}; \
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()}; \
    canvas::qualification::ApplyContext fc08Context{fc08Qualification_.get(), this, \
        generation.current().value(), canonical_commit_clock.lastCommittedOrdinal().value(), \
        canvas::qualification::kApplyPlan};
#define FC08_ENGINE_STAGED \
    if (canvas::qualification::notify(&fc08Context, canvas::qualification::Point::kSemStaged, prepared.plan->operation)) \
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
#define FC08_ENGINE_RESERVED \
    fc08Context.resources |= canvas::qualification::kChangeSet; \
    if (canvas::qualification::notify(&fc08Context, canvas::qualification::Point::kSemReserved, prepared.plan->operation)) \
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
#define FC08_ENGINE_DONE \
    fc08Context.generation = generation.current().value(); \
    fc08Context.ordinal = canonical_commit_clock.lastCommittedOrdinal().value(); \
    fc08Context.resources |= canvas::qualification::kPublished; \
    (void)canvas::qualification::notify(&fc08Context, canvas::qualification::Point::kSemDone, prepared.plan->operation);
#define FC08_ATOMIC_ARGUMENT , &fc08Context
#else
#define FC08_ENGINE_SCOPE
#define FC08_ENGINE_STAGED
#define FC08_ENGINE_RESERVED
#define FC08_ENGINE_DONE
#define FC08_ATOMIC_ARGUMENT
#endif


namespace canvas::semantic {
namespace internal {
namespace {
thread_local IntentPrepareTestObserver intentPrepareObserver = nullptr;
thread_local void* intentPrepareObserverContext = nullptr;
}
void setIntentPrepareTestObserver(IntentPrepareTestObserver observer, void* context) noexcept {
    intentPrepareObserver = observer;
    intentPrepareObserverContext = context;
}
void observeIntentPrepare(unsigned phase, std::size_t operation) noexcept {
    if (intentPrepareObserver) intentPrepareObserver(intentPrepareObserverContext, phase, operation);
}
}
class PreparedOperationIntent::State final {
  public:
    State(IndexedObjectStore& store, AppliedOperationLedger& ledger)
        : objects(store), applied(ledger) {
        stages.push_back(std::make_unique<StagedObjectView>(store));
    }
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    ~State() { canvas::qualification::clearGroup(qualification.get()); }
    std::shared_ptr<canvas::qualification::State> qualification;
    bool qualified = false;
#endif
    std::vector<std::unique_ptr<StagedObjectView>> stages;
    IndexedObjectStore& objects;
    AppliedOperationLedger& applied;
    const SemanticGenerationState* generationOwner = nullptr;
    const CanonicalCommitClock* clockOwner = nullptr;
    SemanticGeneration basis;
    CommitOrdinal ordinal;
    RuntimeEpoch epoch;
    std::vector<PreparedApplyPlan> plans;
    std::vector<std::unique_ptr<internal::PreparedIndexedContainerApply>> storage;
    std::vector<std::map<OperationId, AppliedOperationEntry>::node_type> ledger;
    std::vector<CanonicalCommitRecord> records;
    bool consumed = false;
};

PreparedOperationIntent::PreparedOperationIntent(std::unique_ptr<State> state)
    : state_(std::move(state)) {}
PreparedOperationIntent::~PreparedOperationIntent() = default;
const StagedObjectView& PreparedOperationIntent::postState() const noexcept { return *state_->stages.back(); }
const std::vector<PreparedApplyPlan>& PreparedOperationIntent::plans() const noexcept { return state_->plans; }
const std::vector<CanonicalCommitRecord>& PreparedOperationIntent::records() const noexcept { return state_->records; }
CanonicalCommitRecord PreparedOperationIntent::takeLastRecord() noexcept {
    return std::move(state_->records.back());
}

class PreparedEraseOperation::State final {
 public:
 State(Operation value,IndexedObjectStore& store,AppliedOperationLedger& entries,const SemanticGenerationState& generation,const CanonicalCommitClock& clock):input(std::move(value)),objects(store),applied(entries),basis(generation.current()),ordinal(clock.lastCommittedOrdinal()),epoch(clock.runtimeEpoch()){}
 Operation input;IndexedObjectStore& objects;AppliedOperationLedger& applied;SemanticGeneration basis;CommitOrdinal ordinal;RuntimeEpoch epoch;
 std::size_t cursor=0;bool failed=false,complete=false,consumed=false;
 std::vector<std::unique_ptr<internal::PreparedIndexedContainerApply>> storage;
 std::vector<ObjectSemanticChange> changes;
 std::optional<CanonicalCommitRecord> record;
 std::optional<AppliedOperationLedger::ReservedEntry> ledger;
 unsigned finalPhase=0;
 std::vector<std::vector<std::uint8_t>> encodedItems;std::vector<std::uint8_t> encoded;
};
PreparedEraseOperation::PreparedEraseOperation(std::unique_ptr<State> value):state_(std::move(value)){}
PreparedEraseOperation::~PreparedEraseOperation()=default;
PreparedEraseOperation::Progress PreparedEraseOperation::progress() const noexcept {
 return {state_->cursor,state_->finalPhase,state_->complete,state_->failed};
}
bool PreparedEraseOperation::ready()const noexcept{return state_->complete&&!state_->failed;}
const Operation& PreparedEraseOperation::operation()const noexcept{return state_->input;}
std::span<const std::uint8_t> PreparedEraseOperation::encoded()const noexcept{return state_->encoded;}
bool PreparedEraseOperation::advance(std::size_t maxTargets,std::uint64_t micros)try{
 auto& s=*state_;if(s.failed||s.consumed)return false;if(s.complete)return true;if(!maxTargets||!micros)return true;
 auto& items=std::get<AddEraseMasksOp>(s.input.payload).items;const auto began=std::chrono::steady_clock::now();
 for(std::size_t steps=0;s.cursor<items.size()&&steps<maxTargets;++steps){
  if(std::chrono::steady_clock::now()-began>=std::chrono::microseconds(micros))return true;
  Operation one{s.input.id,s.input.document_id,s.input.schema_version,s.input.payload_version,AddEraseMasksOp{{std::move(items[s.cursor])}}};
  OperationEngine engine;auto plan=engine.prepare(one,{s.objects,s.applied});if(!plan.plan||plan.disposition!=PrepareDisposition::kPrepared){s.failed=true;return false;}
  auto storage=internal::ObjectStoreMutator::prepareContainerPlan(s.objects,*plan.plan,true);if(!storage){s.failed=true;return false;}
  auto normalized=std::get<AddEraseMasksOp>(std::move(plan.plan->operation.payload));items[s.cursor]=std::move(normalized.items.front());s.storage.push_back(std::move(storage));s.changes.push_back({items[s.cursor].object_id,SemanticChangeFlags::kEraseMasks,{}});
#if defined(CANVAS_SEMANTIC_PROTOBUF)
  auto encoded=internal::encodePreparedEraseItem(s.input,s.cursor);if(!encoded.ok()){s.failed=true;return false;}s.encodedItems.push_back(std::move(encoded.bytes));
#endif
  ++s.cursor;
 }
 if(std::chrono::steady_clock::now()-began>=std::chrono::microseconds(micros))return true;
 if(s.cursor==items.size()){
  // Separate aggregate validation, fallible ledger reservation and final
  // changeset allocation so none buys an extra per-object time allowance.
  if(s.finalPhase==0){if(!validatePayloadStructure(s.input).ok()){s.failed=true;return false;}++s.finalPhase;return true;}
  if(s.finalPhase==1){s.ledger=s.applied.reserveContainerEntry(s.input,true);if(!s.ledger){s.failed=true;return false;}++s.finalPhase;return true;}
#if defined(CANVAS_SEMANTIC_PROTOBUF)
  if(s.finalPhase==2){auto bytes=internal::framePreparedEraseOperation(s.input,s.encodedItems);if(!bytes.ok()){s.failed=true;return false;}s.encoded=std::move(bytes.bytes);std::vector<std::vector<std::uint8_t>>{}.swap(s.encodedItems);++s.finalPhase;return true;}
#endif
  auto change=ChangeSet::fromChanges(s.basis,SemanticGeneration{s.basis.value()+1},std::move(s.changes));
  s.record=CanonicalCommitRecord{s.input.id,ApplySource::kLocalInteraction,s.basis,SemanticGeneration{s.basis.value()+1},{s.epoch,CommitOrdinal{s.ordinal.value()+1}},std::move(change)};s.complete=true;
 }
 return true;
}catch(const std::bad_alloc&){state_->failed=true;return false;}
std::unique_ptr<PreparedEraseOperation> OperationEngine::prepareErase(Operation input,IndexedObjectStore& objects,AppliedOperationLedger& applied,const SemanticGenerationState& generation,const CanonicalCommitClock& clock)const try{
 if(input.kind()!=OperationKind::kAddEraseMasks||!validateEnvelope(input,{true,true}).ok()||clock.runtimeEpoch().value()==0||classifyOperation(input,applied).disposition!=IdempotencyDisposition::kNew)return {};
 auto& items=std::get<AddEraseMasksOp>(input.payload).items;if(items.empty()||items.size()>65535)return {};
 std::sort(items.begin(),items.end(),[](const auto& a,const auto& b){return a.object_id<b.object_id;});for(std::size_t i=1;i<items.size();++i)if(items[i-1].object_id==items[i].object_id)return {};
 const auto count=items.size();auto state=std::make_unique<PreparedEraseOperation::State>(std::move(input),objects,applied,generation,clock);state->storage.reserve(count);state->changes.reserve(count);
 return std::unique_ptr<PreparedEraseOperation>(new PreparedEraseOperation(std::move(state)));
}catch(const std::bad_alloc&){return {};}
ApplyResult OperationEngine::commitErase(PreparedEraseOperation& prepared,ApplySource source,SemanticGenerationState& generation,CanonicalCommitClock& clock)const noexcept{
 auto& s=*prepared.state_;if(!prepared.ready()||s.consumed||generation.current()!=s.basis||clock.runtimeEpoch()!=s.epoch||clock.lastCommittedOrdinal()!=s.ordinal)return {};
 SemanticGeneration after;CommitOrdinal ordinal;if(!generation.prepareSuccessor(after)||!clock.prepareSuccessor(ordinal))return {};
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
 if(canvas::qualification::observing(fc08Qualification_))return {};
 canvas::qualification::FaultScope scope{fc08Qualification_.get()};canvas::qualification::ApplyContext context{fc08Qualification_.get(),this,generation.current().value(),clock.lastCommittedOrdinal().value(),canvas::qualification::kApplyPlan|canvas::qualification::kChangeSet};
 if(canvas::qualification::notify(&context,canvas::qualification::Point::kSemStaged,s.input)||canvas::qualification::notify(&context,canvas::qualification::Point::kSemReserved,s.input)||canvas::qualification::notify(&context,canvas::qualification::Point::kSemPublish,s.input))return {};
#endif
 s.consumed=true;for(auto& target:s.storage)target->publish();if(!s.applied.recordReservedOrApplied(s.input,std::move(s.ledger)))std::terminate();generation.commitSuccessor(after);clock.commitSuccessor(ordinal);
 auto record=std::move(*s.record);record.source=source;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
 context.generation=after.value();context.ordinal=ordinal.value();context.resources|=canvas::qualification::kPublished;(void)canvas::qualification::notify(&context,canvas::qualification::Point::kSemDone,s.input);
#endif
 return {ApplyDisposition::kApplied,{},CommitBlockReason::kNone,std::move(record)};
}

std::unique_ptr<PreparedOperationIntent> OperationEngine::prepareIntent(
    std::span<const Operation> operations, ApplySource source, IndexedObjectStore& objects,
    ResourceManifest& manifest, AppliedOperationLedger& applied,
    const SemanticGenerationState& generation, const CanonicalCommitClock& clock) const {
    return prepareIntentInternal(operations, source, objects, manifest, applied, generation, clock, false);
}

std::unique_ptr<PreparedOperationIntent> OperationEngine::prepareFirstFrameIntent(
    const Operation& operation, IndexedObjectStore& objects, ResourceManifest& manifest,
    AppliedOperationLedger& applied, const SemanticGenerationState& generation,
    const CanonicalCommitClock& clock) const {
    if (!internal::boundedFirstEmptyFrameInput(operation)) {
        // Only the private owner lane can stage a component. Ordinary
        // prepare/apply and external replay retain their existing fence.
        const auto* edit = std::get_if<EditDesignStateOpV1>(&operation.payload);
        if (!edit || !edit->after || edit->inverse_of_operation_id || !edit->text_transitions.empty() ||
            edit->objects.size() > 2 || edit->before != objects.designState() ||
            !validateEnvelope(operation, OperationFieldPresence{true,true}).ok() ||
            !validatePayloadStructure(operation).ok()) return {};
        if (!edit->before) {
            if (objects.size() || generation.current().value() || clock.lastCommittedOrdinal().value() ||
                !internal::firstComponent(operation, manifest) ||
                internal::preflightIdentityTransition(operation.document_id, operation.id, {},
                    edit->after->document_identities, applied).issue !=
                    internal::IdentityPreflightIssue::kNeedsFinalValidation) return {};
        }
        const auto normalized = normalizeOperation(operation);
        if (!normalized.ok() || normalized.value.payload != operation.payload) return {};
        PreparedApplyPlan plan;
        plan.operation = operation;
        if (!internal::prepareDesignStateTransitions(*edit, objects, plan).ok()) return {};
        if (edit->before) {
            if (objects.size() != 1 || !plan.deletes.empty()) return {};
            const auto prior = objects.allObjects();
            if (prior.size() != 1) return {};
            StagedObjectView next(objects);
            for (const auto& item : plan.replacements) if (!next.stageReplace(item)) return {};
            for (const auto& item : plan.creates) if (!next.stageCreate(item)) return {};
            const auto live = next.allObjects();
            std::vector<internal::IdentityMigration> migrations;
            if (live.size() == 2) {
                if (!internal::exactComponentDetach(*edit->before, prior.front(), *edit->after,
                        live, operation.id, manifest)) return {};
                for (const auto& identity : edit->before->document_identities) {
                    if (identity.role != internal::IdentityRole::kInstance &&
                        identity.role != internal::IdentityRole::kMaterialized) continue;
                    internal::IdentityMigration migration;
                    migration.key = identity.key;
                    migration.before_role = identity.role;
                    migration.before_owner = identity.current_owner;
                    migration.before_path = identity.current_path;
                    migration.after_role = internal::IdentityRole::kObject;
                    migrations.push_back(migration);
                }
            } else if (live.size() != 1 || !internal::componentOccurrence(*edit->before, prior.front(), manifest) ||
                       !internal::componentOccurrence(*edit->after, live.front(), manifest)) return {};
            if (internal::preflightComponentIdentityProjection(*edit->before, prior, edit->before->document_identities,
                    *edit->after, live, edit->after->document_identities, migrations).issue !=
                    internal::ComponentIdentityIssue::kNeedsFinalValidation ||
                internal::preflightIdentityTransition(operation, applied, migrations).issue !=
                    internal::IdentityPreflightIssue::kNeedsFinalValidation) return {};
            // Instance property changes may leave the design root identical.
            plan.design_state.emplace(edit->after);
        }
        return prepareIntentInternal(std::span<const Operation>(&operation, 1), ApplySource::kLocalInteraction,
            objects, manifest, applied, generation, clock, false, &plan);
    }
    return prepareIntentInternal(std::span<const Operation>(&operation, 1), ApplySource::kLocalInteraction,
        objects, manifest, applied, generation, clock, true);
}

std::unique_ptr<PreparedOperationIntent> OperationEngine::prepareFirstFrameCompensationIntent(
    const Operation& operation, IndexedObjectStore& objects, ResourceManifest& manifest,
    AppliedOperationLedger& applied, const SemanticGenerationState& generation,
    const CanonicalCommitClock& clock, std::span<const ObjectRecord> legacy) const try {
    const auto* edit = std::get_if<EditDesignStateOpV1>(&operation.payload);
    if (!legacy.empty() || !edit || !edit->inverse_of_operation_id || !edit->before || !edit->after ||
        edit->objects.size() != 1 || !edit->text_transitions.empty() || operation.id.isZero() ||
        operation.document_id.isZero() || manifest.schema_version != 1 || !manifest.entries.empty() ||
        !manifest.retired_entries.empty() || objects.designState() != edit->before ||
        internal::AcceptedOperationAccess::find(applied, operation.id)) return {};
    const auto* original = internal::AcceptedOperationAccess::find(applied, *edit->inverse_of_operation_id);
    if (!original || original->document_id != operation.document_id) return {};
    const auto* originalEdit = std::get_if<EditDesignStateOpV1>(&original->payload);
    if (!originalEdit) return {};
    const auto* forward = original;
    if (originalEdit->inverse_of_operation_id) {
        forward = internal::AcceptedOperationAccess::find(applied, *originalEdit->inverse_of_operation_id);
        if (!forward || forward->document_id != operation.document_id) return {};
    }
    if (!internal::boundedFirstEmptyFrameInput(*forward) && !internal::firstComponent(*forward, manifest)) return {};
    const auto expected = internal::constructAcceptedIdentityInverse(*original, objects, operation.id, applied, legacy);
    if (!expected || expected->id != operation.id || expected->document_id != operation.document_id ||
        expected->schema_version != operation.schema_version || expected->payload_version != operation.payload_version ||
        expected->payload != operation.payload ||
        internal::preflightIdentityTransition(operation, applied, legacy).issue != internal::IdentityPreflightIssue::kNeedsFinalValidation ||
        !validateEnvelope(operation, OperationFieldPresence{true, true}).ok() || !validatePayloadStructure(operation).ok()) return {};
    const auto normalized = normalizeOperation(operation);
    if (!normalized.ok() || normalized.value.payload != operation.payload) return {};
    const auto& transition = edit->objects.front();
    const auto* current = objects.find(transition.object_id);
    if ((transition.before ? (!current || *current != *transition.before) : current != nullptr) ||
        (transition.before && transition.after) || (!transition.before && !transition.after) ||
        objects.size() != (transition.before ? 1U : 0U)) return {};
    const auto currentObjects = current ? std::span<const ObjectRecord>{current, 1} : std::span<const ObjectRecord>{};
    const auto nextObjects = transition.after ? std::span<const ObjectRecord>{&*transition.after, 1} : std::span<const ObjectRecord>{};
    if (internal::auditDesignDocument(*edit->before, currentObjects, manifest).issue != internal::DesignDocumentAuditIssue::kNeedsFinalValidation ||
        internal::auditDesignDocument(*edit->after, nextObjects, manifest).issue != internal::DesignDocumentAuditIssue::kNeedsFinalValidation) return {};
    PreparedApplyPlan plan;
    plan.operation = operation;
    plan.design_state.emplace(edit->after);
    if (transition.before) plan.deletes.push_back(transition.object_id);
    else plan.creates.push_back(*transition.after);
    return prepareIntentInternal(std::span<const Operation>(&operation, 1), ApplySource::kUndoRedo,
        objects, manifest, applied, generation, clock, false, &plan);
} catch (...) { return {}; }

std::unique_ptr<PreparedOperationIntent> OperationEngine::prepareThemeIntent(
    const Operation& operation, IndexedObjectStore& objects, ResourceManifest& manifest,
    AppliedOperationLedger& applied, const SemanticGenerationState& generation,
    const CanonicalCommitClock& clock) const try {
    const auto* edit = std::get_if<EditDesignStateOpV1>(&operation.payload);
    if (!edit || !edit->after || edit->inverse_of_operation_id || !edit->text_transitions.empty() ||
        operation.document_id.isZero() || operation.id.isZero() || internal::AcceptedOperationAccess::find(applied, operation.id) ||
        edit->before != objects.designState()) return {};
    const bool nested = edit->after->document_identities.size() == 3;
    if (!nested && !internal::boundedThemePalette(*edit->after)) return {};
    std::vector<ObjectRecord> live;
    const bool combined = !edit->after->definitions.empty() && !edit->after->ranges.empty();
    const auto count = nested ? 3U : combined ? 4U : edit->after->ranges.empty() ? 1U : 3U;
    if (!edit->before) {
        if (!edit->after->definitions.empty() || objects.size() || generation.current().value() || clock.lastCommittedOrdinal().value() ||
            edit->objects.size() != count) return {};
        for (const auto& o : edit->objects) {
            if (o.before || !o.after) return {};
            live.push_back(*o.after);
        }
    } else if (nested) {
        if (objects.size() != 3 || edit->objects.size() != 1 || edit->before != edit->after) return {};
        live = objects.allObjects();
        if (!internal::validNestedFrames(*edit->before, live, manifest)) return {};
        const auto& item = edit->objects.front();
        const auto root = std::ranges::find_if(live, [](const auto& o){ return !o.placement.parent_id; });
        if (root == live.end() || !item.before || *item.before != *root || !item.after ||
            item.after->id != root->id || item.after->kind != ObjectKind::kFrame) return {};
        auto& prior = std::get<FrameContentV1>(root->content).children.front().width;
        const auto* updated = std::get_if<FrameContentV1>(&item.after->content);
        if (!updated || updated->children.size() != 1 || updated->children.front().width == prior) return {};
        prior = updated->children.front().width;
        if (*root != *item.after) return {};
    } else if (!edit->after->definitions.empty() && edit->before->modes.empty()) {
        const auto base = combined ? internal::layoutComponentBase(*edit->after) : internal::componentThemeBase(*edit->after);
        if (edit->objects.size() != count - 1 || objects.size() != 1 || generation.current().value() != 1 ||
            clock.lastCommittedOrdinal().value() != 1 || base != edit->before ||
            edit->before->document_identities.size() != 4) return {};
        const auto creation = edit->before->document_identities.front().origin.creation_operation;
        if (!creation || !internal::AcceptedOperationAccess::find(applied, *creation)) return {};
        live = objects.allObjects();
        for (const auto& item : edit->objects) {
            if (item.before || !item.after) return {};
            live.push_back(*item.after);
        }
        std::ranges::sort(live, {}, &ObjectRecord::id);
    } else {
        if (!edit->objects.empty() || objects.size() != count || !internal::boundedThemePalette(*edit->before) ||
            edit->before->active_mode_id == edit->after->active_mode_id) return {};
        auto expected = *edit->before;
        expected.active_mode_id = edit->after->active_mode_id;
        if (expected != *edit->after) return {};
        live = objects.allObjects();
    }
    using namespace internal;
    const auto ledger = [](const DesignStateV1& state) {
        auto ids = state.document_identities;
        ids.insert(ids.end(), state.scoped_identities.begin(), state.scoped_identities.end());
        return ids;
    };
    if (!(nested ? validNestedFrames(*edit->after, live, manifest) : validThemeGraph(*edit->after, live, manifest)) ||
        preflightIdentityTransition(operation.document_id, operation.id,
            edit->before ? ledger(*edit->before) : std::vector<IdentityRecord>{},
            ledger(*edit->after), applied).issue != IdentityPreflightIssue::kNeedsFinalValidation ||
        !validateEnvelope(operation, OperationFieldPresence{true, true}).ok() || !validatePayloadStructure(operation).ok() ||
        !SemanticCodec::measureProtobufOperation(operation).ok()) return {};
    PreparedApplyPlan plan;
    plan.operation = operation;
    if (!prepareDesignStateTransitions(*edit, objects, plan).ok()) return {};
    // A constraint replacement retains the complete ledger as its History guard.
    if (nested && edit->before) plan.design_state.emplace(edit->after);
    return prepareIntentInternal({&operation, 1}, ApplySource::kLocalInteraction, objects, manifest,
                                 applied, generation, clock, false, &plan);
} catch (const std::bad_alloc&) { return {}; }

std::unique_ptr<PreparedOperationIntent> OperationEngine::prepareIntentInternal(
    std::span<const Operation> operations, ApplySource source, IndexedObjectStore& objects,
    ResourceManifest& manifest, AppliedOperationLedger& applied,
    const SemanticGenerationState& generation, const CanonicalCommitClock& clock, bool firstFrame,
    const PreparedApplyPlan* verifiedDesignPlan) const try {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return {};
    canvas::qualification::FaultScope fault{fc08Qualification_.get()};
    canvas::qualification::ApplyContext qualification{fc08Qualification_.get(), this,
        generation.current().value(), clock.lastCommittedOrdinal().value(), canvas::qualification::kApplyPlan};
#endif
    if (operations.empty() || (verifiedDesignPlan && (firstFrame || operations.size() != 1 || (source != ApplySource::kUndoRedo && source != ApplySource::kLocalInteraction) ||
        verifiedDesignPlan->operation.id != operations.front().id)) || (firstFrame && (operations.size() != 1 ||
        source != ApplySource::kLocalInteraction ||
        !internal::boundedFirstEmptyFrameInput(operations.front()))) || clock.runtimeEpoch().value() == 0 ||
        operations.size() > std::numeric_limits<std::uint64_t>::max() - generation.current().value() ||
        operations.size() > std::numeric_limits<std::uint64_t>::max() - clock.lastCommittedOrdinal().value()) return {};
    // One intent belongs to one document. The Runtime also checks its own
    // document before calling this API; keep this invariant in Semantic too.
    const auto document = operations.front().document_id;
    for (const auto& operation : operations)
        if (operation.document_id != document) return {};
    auto state = std::make_unique<PreparedOperationIntent::State>(objects, applied);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    state->qualification = fc08Qualification_;
    state->qualified = true;
#endif
    state->generationOwner = &generation;
    state->clockOwner = &clock;
    state->basis = generation.current();
    state->ordinal = clock.lastCommittedOrdinal();
    state->epoch = clock.runtimeEpoch();
    internal::observeIntentPrepare(108U, 0U);
    state->plans.reserve(operations.size());
    internal::observeIntentPrepare(109U, 0U);
    internal::observeIntentPrepare(110U, 0U);
    state->storage.reserve(operations.size());
    internal::observeIntentPrepare(111U, 0U);
    internal::observeIntentPrepare(112U, 0U);
    state->ledger.reserve(operations.size());
    internal::observeIntentPrepare(113U, 0U);
    internal::observeIntentPrepare(114U, 0U);
    state->records.reserve(operations.size());
    internal::observeIntentPrepare(115U, 0U);
    std::set<OperationId> ids;
    for (const auto& operation : operations) {
        const auto kind = operation.kind();
        if ((kind != OperationKind::kSetTransforms && kind != OperationKind::kPatchProperties &&
             kind != OperationKind::kInsertObjects && kind != OperationKind::kRestoreObjects &&
             kind != OperationKind::kDeleteObjects && kind != OperationKind::kSetSectionContent &&
             kind != OperationKind::kEditContainerTopology && kind != OperationKind::kEditTable &&
             !((firstFrame || verifiedDesignPlan) && kind == OperationKind::kEditDesignState)) || !ids.insert(operation.id).second) return {};
        const auto& beforeState = *state->stages.back();
        auto prepared = verifiedDesignPlan ? PrepareResult{PrepareDisposition::kPrepared, {}, *verifiedDesignPlan}
                                             : prepare(operation, {beforeState, applied, &manifest});
        if (prepared.disposition != PrepareDisposition::kPrepared || !prepared.plan ||
            prepared.plan->manifest) return {};
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
        qualification.generation = state->basis.value() + state->plans.size();
        qualification.ordinal = state->ordinal.value() + state->plans.size();
        qualification.resources = canvas::qualification::kApplyPlan;
        if (canvas::qualification::notify(&qualification, canvas::qualification::Point::kSemStaged,
                                          prepared.plan->operation)) return {};
#endif
        const auto i = state->plans.size();
        internal::observeIntentPrepare(100U, i);
        auto storage = internal::ObjectStoreMutator::prepareContainerPlan(objects, *prepared.plan, true, &beforeState, i);
        internal::observeIntentPrepare(101U, i);
        internal::observeIntentPrepare(102U, i);
        auto changes = internal::prepareChangeSet(*prepared.plan);
        internal::observeIntentPrepare(103U, i);
        internal::observeIntentPrepare(104U, i);
        auto reservation = applied.reserveContainerEntry(prepared.plan->operation, true);
        internal::observeIntentPrepare(105U, i);
        if (!storage || !changes || !reservation) return {};
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
        qualification.resources |= canvas::qualification::kChangeSet;
        if (canvas::qualification::notify(&qualification, canvas::qualification::Point::kSemReserved,
                                          prepared.plan->operation)) return {};
#endif
        internal::observeIntentPrepare(106U, i);
        auto afterState = std::make_unique<StagedObjectView>(static_cast<const ObjectStore&>(beforeState));
        for (const auto& item : prepared.plan->creates)
            if (!afterState->stageCreate(item)) return {};
        for (const auto& item : prepared.plan->replacements)
            if (!afterState->stageReplace(item)) return {};
        for (const auto& id : prepared.plan->deletes)
            if (!afterState->stageDelete(id)) return {};
        if (prepared.plan->design_state) afterState->stageDesignState(*prepared.plan->design_state);
        internal::observeIntentPrepare(107U, i);
        const auto before = SemanticGeneration(state->basis.value() + i);
        const auto after = SemanticGeneration(before.value() + 1U);
        const auto ordinal = CommitOrdinal(state->ordinal.value() + i + 1U);
        state->records.push_back(CanonicalCommitRecord{
            prepared.plan->operation.id, source, before, after,
            CanonicalCommitStamp{state->epoch, ordinal},
            internal::finalizeChangeSet(std::move(*changes), before, after)});
        state->plans.push_back(std::move(*prepared.plan));
        state->stages.push_back(std::move(afterState));
        state->storage.push_back(std::move(storage));
        state->ledger.push_back(std::move(*reservation));
    }
    auto result = std::unique_ptr<PreparedOperationIntent>(new PreparedOperationIntent(std::move(state)));
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    fault.state = nullptr; // The prepared intent owns fault cleanup until cancellation or commit.
#endif
    return result;
} catch (const std::bad_alloc&) { return {}; }

bool OperationEngine::commitIntent(PreparedOperationIntent& intent, SemanticGenerationState& generation,
                                   CanonicalCommitClock& clock) const noexcept {
    auto& s = *intent.state_;
    if (s.consumed || &generation != s.generationOwner || &clock != s.clockOwner ||
        generation.current() != s.basis || clock.runtimeEpoch() != s.epoch ||
        clock.lastCommittedOrdinal() != s.ordinal) {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
        if (s.qualified) canvas::qualification::clearGroup(s.qualification.get());
#endif
        return false;
    }
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (s.qualified && canvas::qualification::observing(s.qualification)) {
        canvas::qualification::clearGroup(s.qualification.get());
        return false;
    }
    canvas::qualification::ApplyContext qualification{s.qualification.get(), this, s.basis.value(),
        s.ordinal.value(), canvas::qualification::kApplyPlan | canvas::qualification::kChangeSet};
    if (s.qualified) for (std::size_t i = 0; i < s.plans.size(); ++i) {
        qualification.generation = s.records[i].before_generation.value();
        qualification.ordinal = s.records[i].commit_stamp.ordinal.value() - 1U;
        if (canvas::qualification::notify(&qualification, canvas::qualification::Point::kSemPublish,
                                          s.plans[i].operation)) {
            canvas::qualification::clearGroup(s.qualification.get());
            return false;
        }
    }
#endif
    // A private first Frame intent always has one reserved node. Check its
    // exact envelope before publication, then insert it before the no-fail
    // store swap. No observer can see the intermediate ledger state.
    const bool frame = s.plans.size() == 1 && s.plans.front().operation.kind() == OperationKind::kEditDesignState;
    if (frame) {
        const auto& operation = s.plans.front().operation;
        if (s.ledger.size() != 1 || !s.ledger.front() || s.ledger.front().key() != operation.id) return false;
        const auto& reserved = s.ledger.front().mapped().canonical_operation;
        if (reserved.id != operation.id || reserved.document_id != operation.document_id ||
            reserved.schema_version != operation.schema_version || reserved.payload_version != operation.payload_version ||
            reserved.payload != operation.payload ||
            !s.applied.recordReservedOrApplied(operation, std::move(s.ledger.front()))) return false;
    }
    s.consumed = true;
    for (std::size_t i = 0; i < s.plans.size(); ++i) {
        s.storage[i]->publish();
        if (!frame && !s.applied.recordReservedOrApplied(s.plans[i].operation, std::move(s.ledger[i])))
            std::terminate();
        generation.commitSuccessor(s.records[i].after_generation);
        clock.commitSuccessor(s.records[i].commit_stamp.ordinal);
    }
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (s.qualified) {
        qualification.resources |= canvas::qualification::kPublished;
        for (std::size_t i = 0; i < s.plans.size(); ++i) {
            qualification.generation = s.records[i].after_generation.value();
            qualification.ordinal = s.records[i].commit_stamp.ordinal.value();
            (void)canvas::qualification::notify(&qualification, canvas::qualification::Point::kSemDone,
                                                 s.plans[i].operation);
        }
        canvas::qualification::clearGroup(s.qualification.get());
    }
#endif
    return true;
}
namespace {
bool admitPlan(OperationAdmission* admission, const PreparedApplyPlan& plan,
               const StatefulValidationContext& context,
               const SemanticGenerationState& generation, const CanonicalCommitClock& clock) {
    if (!admission) return true;
    const auto kind = plan.operation.kind();
    if (plan.manifest || (kind != OperationKind::kSetSectionContent &&
        kind != OperationKind::kEditContainerTopology && kind != OperationKind::kInsertObjects &&
        kind != OperationKind::kRestoreObjects && kind != OperationKind::kDeleteObjects &&
        kind != OperationKind::kSetTransforms && kind != OperationKind::kPatchProperties &&
        kind != OperationKind::kSetDocumentBackground && kind != OperationKind::kEditTable)) return false;
    const auto basisGeneration = generation.current();
    const auto basisOrdinal = clock.lastCommittedOrdinal();
    StagedObjectView after(context.objects);
    for (const auto& r : plan.creates) if (!after.stageCreate(r)) return false;
    for (const auto& r : plan.replacements) if (!after.stageReplace(r)) return false;
    for (const auto& id : plan.deletes) if (!after.stageDelete(id)) return false;
    if (plan.background) after.stageDocumentBackground(*plan.background);
    if (plan.design_state) after.stageDesignState(*plan.design_state);
    return admission->admit(plan, context, after) &&
        generation.current() == basisGeneration && clock.lastCommittedOrdinal() == basisOrdinal;
}
}
PrepareResult OperationEngine::prepare(const Operation& operation, const StatefulValidationContext& context) const {
    // No ordinary mutation may bypass design reference validation. Until the
    // complete cross-domain validator is wired into every operation, reject
    // mutations of a design-bearing document rather than corrupt references.
    if (context.objects.designState())
        return {PrepareDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, std::nullopt};
    if (operation.kind() == OperationKind::kEditDesignState && !internal::boundedFirstEmptyFrameInput(operation))
        return {PrepareDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, std::nullopt};
    // Typed/direct/replay mutation uses the same envelope, normalization and
    // structural admission before the stateful planner. There is no V1 bypass.
    if (!validateEnvelope(operation, OperationFieldPresence{true, true}).ok()) {
        return {PrepareDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, std::nullopt};
    }
    const NormalizeResult normalized = normalizeOperation(operation);
    if (!normalized.ok() || !validatePayloadStructure(normalized.value).ok()) {
        return {PrepareDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, std::nullopt};
    }
    if ((operation.kind() == OperationKind::kSetSectionContent || operation.kind() == OperationKind::kEditContainerTopology) &&
        !SemanticCodec::encodeProtobufOperation(normalized.value).ok())
        return {PrepareDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, std::nullopt};
    return prepareApplyPlan(normalized.value, context);
}

ApplyResult OperationEngine::apply(
    const Operation& operation,
    ApplySource source,
    ReferenceObjectStore& objects,
    AppliedOperationLedger& applied_operations,
    SemanticGenerationState& generation,
    CanonicalCommitClock& canonical_commit_clock, OperationAdmission* admission) const try {
    FC08_ENGINE_SCOPE
    const PrepareResult prepared = prepare(
        operation, StatefulValidationContext{objects, applied_operations});
    if (prepared.disposition == PrepareDisposition::kAlreadyApplied) {
        return {ApplyDisposition::kAlreadyApplied, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (prepared.disposition == PrepareDisposition::kRejected) {
        return {ApplyDisposition::kRejected, prepared.error, CommitBlockReason::kNone, std::nullopt};
    }
    if (!prepared.plan.has_value()) {
        std::terminate();
    }
    if (operation.kind() == OperationKind::kEditDesignState)
        return {ApplyDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, CommitBlockReason::kNone, std::nullopt};

    if (!admitPlan(admission, *prepared.plan, {objects, applied_operations}, generation, canonical_commit_clock))
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    FC08_ENGINE_STAGED
    if (canonical_commit_clock.runtimeEpoch().value() == 0U) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kInvalidRuntimeEpoch, std::nullopt};
    }

    const SemanticGeneration before = generation.current();
    SemanticGeneration after;
    if (!generation.prepareSuccessor(after)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    CommitOrdinal next_ordinal;
    if (!canonical_commit_clock.prepareSuccessor(next_ordinal)) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kCommitLaneExhausted, std::nullopt};
    }
    auto prepared_changes = internal::prepareChangeSet(*prepared.plan);
    if (!prepared_changes.has_value()) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }

    auto reserved_ledger = applied_operations.reserveContainerEntry(prepared.plan->operation, admission != nullptr);
    FC08_ENGINE_RESERVED
    if (internal::applyPreparedPlan(objects, *prepared.plan, admission != nullptr FC08_ATOMIC_ARGUMENT).status != internal::AtomicApplyStatus::kApplied) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (!applied_operations.recordReservedOrApplied(prepared.plan->operation, std::move(reserved_ledger))) {
        std::terminate();
    }
    generation.commitSuccessor(after);
    canonical_commit_clock.commitSuccessor(next_ordinal);
    ChangeSet change_set = internal::finalizeChangeSet(std::move(*prepared_changes), before, after);
    CanonicalCommitRecord record{
        prepared.plan->operation.id,
        source,
        before,
        after,
        CanonicalCommitStamp{canonical_commit_clock.runtimeEpoch(), next_ordinal},
        std::move(change_set)};
    FC08_ENGINE_DONE
    return {
        ApplyDisposition::kApplied,
        {},
        CommitBlockReason::kNone,
        std::move(record)};
} catch (const std::bad_alloc&) {
    if (admission || operation.kind() == OperationKind::kSetSectionContent || operation.kind() == OperationKind::kEditContainerTopology)
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    throw;
}

ApplyResult OperationEngine::apply(
    const Operation& operation,
    ApplySource source,
    IndexedObjectStore& objects,
    AppliedOperationLedger& applied_operations,
    SemanticGenerationState& generation,
    CanonicalCommitClock& canonical_commit_clock, OperationAdmission* admission) const try {
    FC08_ENGINE_SCOPE
    const PrepareResult prepared = prepare(
        operation, StatefulValidationContext{objects, applied_operations});
    if (prepared.disposition == PrepareDisposition::kAlreadyApplied) {
        return {ApplyDisposition::kAlreadyApplied, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (prepared.disposition == PrepareDisposition::kRejected) {
        return {ApplyDisposition::kRejected, prepared.error, CommitBlockReason::kNone, std::nullopt};
    }
    if (!prepared.plan.has_value()) {
        std::terminate();
    }
    if (operation.kind() == OperationKind::kEditDesignState)
        return {ApplyDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, CommitBlockReason::kNone, std::nullopt};
    if (!admitPlan(admission, *prepared.plan, {objects, applied_operations}, generation, canonical_commit_clock))
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    FC08_ENGINE_STAGED
    if (canonical_commit_clock.runtimeEpoch().value() == 0U) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kInvalidRuntimeEpoch, std::nullopt};
    }
    const SemanticGeneration before = generation.current();
    SemanticGeneration after;
    if (!generation.prepareSuccessor(after)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    CommitOrdinal next_ordinal;
    if (!canonical_commit_clock.prepareSuccessor(next_ordinal)) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kCommitLaneExhausted, std::nullopt};
    }
    auto prepared_changes = internal::prepareChangeSet(*prepared.plan);
    if (!prepared_changes.has_value()) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    auto reserved_ledger = applied_operations.reserveContainerEntry(prepared.plan->operation, admission != nullptr);
    FC08_ENGINE_RESERVED
    if (internal::applyPreparedPlan(objects, *prepared.plan, admission != nullptr FC08_ATOMIC_ARGUMENT).status != internal::AtomicApplyStatus::kApplied) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (!applied_operations.recordReservedOrApplied(prepared.plan->operation, std::move(reserved_ledger))) {
        std::terminate();
    }
    generation.commitSuccessor(after);
    canonical_commit_clock.commitSuccessor(next_ordinal);
    ChangeSet change_set = internal::finalizeChangeSet(std::move(*prepared_changes), before, after);
    CanonicalCommitRecord record{
        prepared.plan->operation.id,
        source,
        before,
        after,
        CanonicalCommitStamp{canonical_commit_clock.runtimeEpoch(), next_ordinal},
        std::move(change_set)};
    FC08_ENGINE_DONE
    return {ApplyDisposition::kApplied, {}, CommitBlockReason::kNone, std::move(record)};
} catch (const std::bad_alloc&) {
    if (admission || operation.kind() == OperationKind::kSetSectionContent || operation.kind() == OperationKind::kEditContainerTopology)
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    throw;
}

ApplyResult OperationEngine::apply(
    const Operation& operation,
    ApplySource source,
    ReferenceObjectStore& objects,
    ResourceManifest& manifest,
    AppliedOperationLedger& applied_operations,
    SemanticGenerationState& generation,
    CanonicalCommitClock& canonical_commit_clock,
    OperationAdmission* admission) const try {
    FC08_ENGINE_SCOPE
    const PrepareResult prepared =
        prepare(operation, StatefulValidationContext{objects, applied_operations, &manifest});
    if (prepared.disposition == PrepareDisposition::kAlreadyApplied) {
        return {ApplyDisposition::kAlreadyApplied, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (prepared.disposition == PrepareDisposition::kRejected || !prepared.plan) {
        return {ApplyDisposition::kRejected, prepared.error, CommitBlockReason::kNone, std::nullopt};
    }
    if (operation.kind() == OperationKind::kEditDesignState)
        return {ApplyDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, CommitBlockReason::kNone, std::nullopt};
    if (!admitPlan(admission, *prepared.plan, {objects, applied_operations, &manifest}, generation, canonical_commit_clock)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    FC08_ENGINE_STAGED
    if (canonical_commit_clock.runtimeEpoch().value() == 0) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kInvalidRuntimeEpoch, std::nullopt};
    }
    const SemanticGeneration before = generation.current();
    SemanticGeneration after;
    if (!generation.prepareSuccessor(after)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    CommitOrdinal ordinal;
    if (!canonical_commit_clock.prepareSuccessor(ordinal)) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kCommitLaneExhausted, std::nullopt};
    }
    auto changes = internal::prepareChangeSet(*prepared.plan);
    if (!changes) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    auto reserved_ledger = applied_operations.reserveContainerEntry(prepared.plan->operation, admission != nullptr);
    FC08_ENGINE_RESERVED
    if (internal::applyPreparedPlan(objects, manifest, *prepared.plan, admission != nullptr FC08_ATOMIC_ARGUMENT).status != internal::AtomicApplyStatus::kApplied) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (!applied_operations.recordReservedOrApplied(prepared.plan->operation, std::move(reserved_ledger))) {
        std::terminate();
    }
    generation.commitSuccessor(after);
    canonical_commit_clock.commitSuccessor(ordinal);
    auto cs = internal::finalizeChangeSet(std::move(*changes), before, after);
    CanonicalCommitRecord record{
        prepared.plan->operation.id,
        source,
        before,
        after,
        CanonicalCommitStamp{canonical_commit_clock.runtimeEpoch(), ordinal},
        std::move(cs)};
    FC08_ENGINE_DONE
    return {ApplyDisposition::kApplied, {}, CommitBlockReason::kNone, std::move(record)};
} catch (const std::bad_alloc&) {
    if (admission || operation.kind() == OperationKind::kSetSectionContent || operation.kind() == OperationKind::kEditContainerTopology) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    throw;
}

ApplyResult OperationEngine::apply(
    const Operation& operation,
    ApplySource source,
    IndexedObjectStore& objects,
    ResourceManifest& manifest,
    AppliedOperationLedger& applied_operations,
    SemanticGenerationState& generation,
    CanonicalCommitClock& canonical_commit_clock,
    OperationAdmission* admission) const try {
    FC08_ENGINE_SCOPE
    const PrepareResult prepared =
        prepare(operation, StatefulValidationContext{objects, applied_operations, &manifest});
    if (prepared.disposition == PrepareDisposition::kAlreadyApplied) {
        return {ApplyDisposition::kAlreadyApplied, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (prepared.disposition == PrepareDisposition::kRejected || !prepared.plan) {
        return {ApplyDisposition::kRejected, prepared.error, CommitBlockReason::kNone, std::nullopt};
    }
    if (operation.kind() == OperationKind::kEditDesignState)
        return {ApplyDisposition::kRejected, {StatefulIssue::kInvalidApplicability}, CommitBlockReason::kNone, std::nullopt};
    if (!admitPlan(admission, *prepared.plan, {objects, applied_operations, &manifest}, generation, canonical_commit_clock)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    FC08_ENGINE_STAGED
    if (canonical_commit_clock.runtimeEpoch().value() == 0) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kInvalidRuntimeEpoch, std::nullopt};
    }
    const SemanticGeneration before = generation.current();
    SemanticGeneration after;
    if (!generation.prepareSuccessor(after)) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    CommitOrdinal ordinal;
    if (!canonical_commit_clock.prepareSuccessor(ordinal)) {
        return {ApplyDisposition::kCommitBlocked, {}, CommitBlockReason::kCommitLaneExhausted, std::nullopt};
    }
    auto changes = internal::prepareChangeSet(*prepared.plan);
    if (!changes) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    auto reserved_ledger = applied_operations.reserveContainerEntry(prepared.plan->operation, admission != nullptr);
    FC08_ENGINE_RESERVED
    if (internal::applyPreparedPlan(objects, manifest, *prepared.plan, admission != nullptr FC08_ATOMIC_ARGUMENT).status != internal::AtomicApplyStatus::kApplied) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    if (!applied_operations.recordReservedOrApplied(prepared.plan->operation, std::move(reserved_ledger))) {
        std::terminate();
    }
    generation.commitSuccessor(after);
    canonical_commit_clock.commitSuccessor(ordinal);
    auto cs = internal::finalizeChangeSet(std::move(*changes), before, after);
    CanonicalCommitRecord record{
        prepared.plan->operation.id,
        source,
        before,
        after,
        CanonicalCommitStamp{canonical_commit_clock.runtimeEpoch(), ordinal},
        std::move(cs)};
    FC08_ENGINE_DONE
    return {ApplyDisposition::kApplied, {}, CommitBlockReason::kNone, std::move(record)};
} catch (const std::bad_alloc&) {
    if (admission || operation.kind() == OperationKind::kSetSectionContent || operation.kind() == OperationKind::kEditContainerTopology) {
        return {ApplyDisposition::kRejected, {}, CommitBlockReason::kNone, std::nullopt};
    }
    throw;
}

} // namespace canvas::semantic
