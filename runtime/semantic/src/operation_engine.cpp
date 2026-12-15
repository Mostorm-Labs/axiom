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
    std::vector<std::unique_ptr<StagedObjectView>> stages;
    IndexedObjectStore& objects;
    AppliedOperationLedger& applied;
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
    const SemanticGenerationState& generation, const CanonicalCommitClock& clock) const try {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    // The new path must never bypass the existing qualification checkpoints.
    // Its hook-aware implementation is not yet available.
    (void)operations; (void)source; (void)objects; (void)manifest; (void)applied;
    (void)generation; (void)clock;
    return {};
#else
    if (operations.empty() || clock.runtimeEpoch().value() == 0 ||
        operations.size() > std::numeric_limits<std::uint64_t>::max() - generation.current().value() ||
        operations.size() > std::numeric_limits<std::uint64_t>::max() - clock.lastCommittedOrdinal().value()) return {};
    auto state = std::make_unique<PreparedOperationIntent::State>(objects, applied);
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
             kind != OperationKind::kEditContainerTopology && kind != OperationKind::kEditTable) || !ids.insert(operation.id).second) return {};
        const auto& beforeState = *state->stages.back();
        auto prepared = prepare(operation, {beforeState, applied, &manifest});
        if (prepared.disposition != PrepareDisposition::kPrepared || !prepared.plan ||
            prepared.plan->manifest) return {};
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
        internal::observeIntentPrepare(106U, i);
        auto afterState = std::make_unique<StagedObjectView>(static_cast<const ObjectStore&>(beforeState));
        for (const auto& item : prepared.plan->creates)
            if (!afterState->stageCreate(item)) return {};
        for (const auto& item : prepared.plan->replacements)
            if (!afterState->stageReplace(item)) return {};
        for (const auto& id : prepared.plan->deletes)
            if (!afterState->stageDelete(id)) return {};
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
    return std::unique_ptr<PreparedOperationIntent>(new PreparedOperationIntent(std::move(state)));
#endif
} catch (const std::bad_alloc&) { return {}; }

bool OperationEngine::commitIntent(PreparedOperationIntent& intent, SemanticGenerationState& generation,
                                   CanonicalCommitClock& clock) const noexcept {
    auto& s = *intent.state_;
    if (s.consumed || generation.current() != s.basis || clock.runtimeEpoch() != s.epoch ||
        clock.lastCommittedOrdinal() != s.ordinal) return false;
    s.consumed = true;
    for (std::size_t i = 0; i < s.plans.size(); ++i) {
        s.storage[i]->publish();
        if (!s.applied.recordReservedOrApplied(s.plans[i].operation, std::move(s.ledger[i])))
            std::terminate();
        generation.commitSuccessor(s.records[i].after_generation);
        clock.commitSuccessor(s.records[i].commit_stamp.ordinal);
    }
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
    return admission->admit(plan, context, after) &&
        generation.current() == basisGeneration && clock.lastCommittedOrdinal() == basisOrdinal;
}
}
PrepareResult OperationEngine::prepare(const Operation& operation, const StatefulValidationContext& context) const {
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
