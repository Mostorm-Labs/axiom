#include "fc08_container_fixture.hpp"
#include "canvas/interaction/editor_history.hpp"
#include "undoable_command.hpp"
#include "object_store_mutator.hpp"
#include <limits>
#include <cstdio>
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include "../../interaction/src/qualification_checkpoint.hpp"
namespace canvas::qualification {
class DesignHistoryAccess final {
  public:
    static void bind(interaction::EditorHistory& history, const std::shared_ptr<State>& state) {
        state->owner = &history;
        history.fc08Qualification_ = state;
    }
    static auto prepare(interaction::EditorHistory& history, const semantic::PreparedApplyPlan& plan,
                        const semantic::StatefulValidationContext& context,
                        const semantic::StagedObjectView& after, semantic::SemanticGeneration generation, bool intent) {
        return history.prepareDesignHistoryReservation(plan, context, after, generation, intent);
    }
    template<class Reservation> static bool check(interaction::EditorHistory& history, Reservation& reservation,
        const semantic::PreparedApplyPlan& plan, const semantic::StatefulValidationContext& context,
        const semantic::StagedObjectView& after, semantic::SemanticGeneration generation) {
        return history.checkDesignHistoryReservation(reservation, plan, context, after, generation);
    }
};
}
#endif
namespace {
using namespace fc08_test;
using namespace canvas::interaction;
template<class Store> struct HistoryRuntime : Runtime<Store>, HistorySubmitPort {
    EditorHistory history{*this};
    std::uint64_t nonce = 0x8000000000000000ULL;
    bool frozenIdSequence = false;
    ApplyDisposition last = ApplyDisposition::kRejected;
    std::vector<OperationId> submitted;
    std::size_t publicationCallbacks=0, publishedHistorySize=0;
    bool publishedCanUndo=false, publishedCanRedo=false;
    void publishAdmitted() noexcept override {
        ++publicationCallbacks; publishedHistorySize=history.size();
        publishedCanUndo=history.canUndo();publishedCanRedo=history.canRedo();
    }
    OperationId allocateOperationId() override {
        if (!frozenIdSequence) return OperationId{ObjectId::fromUint64(nonce++)};
        ObjectId value; const auto n=nonce++;
        for(unsigned i=0;i<8U;++i) value.bytes[15U-i]=static_cast<std::uint8_t>(n>>(i*8U));
        return OperationId{value};
    }
    SubmitResult submit(std::span<const Operation>, ApplySource) override { return SubmitResult::rejected(); }
    SubmitResult submitAdmitted(const Operation& operation, ApplySource source, OperationAdmission& admission) override {
        submitted.reserve(submitted.size() + 1U);
        const auto result = this->engine.apply(operation, source, this->objects, this->ledger,
            this->generation, this->clock, &admission);
        last = result.disposition;
        if (last == ApplyDisposition::kApplied) submitted.push_back(operation.id);
        return last == ApplyDisposition::kApplied || last == ApplyDisposition::kAlreadyApplied ?
            SubmitResult::acceptedResult() : SubmitResult::rejected();
    }
};
Operation forwardModel(const Json& row, const Json& input) {
    const auto wire = wireFor(row, "forward");
    if (row["variant_id"] != "FC08-T06/payload-permutation") {
        const auto d = SemanticCodec::decodeProtobufOperation(wire);
        if (!d.ok()) throw std::invalid_argument("forward");
        return d.operation;
    }
    p::Operation dto; literal(input["forward"], dto); Operation op;
    op.id = OperationId{id(input["forward"]["operation_id"]["value"].get<std::string>())};
    op.document_id = DocumentId{id(input["forward"]["document_id"]["value"].get<std::string>())};
    op.schema_version = 1; op.payload_version = 1;
    if (!canvas::semantic::internal::fromProtobufContainerOperation(dto.payload(), op.payload))
        throw std::invalid_argument("typed forward");
    return op;
}
class SectionHistoryFrozen : public testing::TestWithParam<Json> {};
template<class Store> void frozenHistory(const Json& row) {
    SCOPED_TRACE(row["variant_id"].get<std::string>());
    const auto input = read(root / row["input"]["path"].get<std::string>());
    const auto expected = read(root / row["expected"]["path"].get<std::string>());
    HistoryRuntime<Store> rt; rt.seed(input["before"]);
    if (input.contains("intervening_operation") && !input["intervening_operation"].is_null()) {
        ASSERT_EQ(rt.apply(carrier(input["intervening_operation"])).disposition, ApplyDisposition::kApplied);
    }
    const auto before = records(rt.objects);
    const auto generation = rt.generation.current().value();
    const auto ordinal = rt.clock.lastCommittedOrdinal().value();
    bool shouldApply = true;
    for (const auto& predicate : expected["predicates"])
        if (predicate["op"] == "equal" && predicate["path"] == "outcome")
            shouldApply = predicate["expected"] == "Applied";
    if (row["variant_id"] != "FC08-T06/payload-permutation") {
        const auto decoded = SemanticCodec::decodeProtobufOperation(wireFor(row, "forward"));
        if (!decoded.ok()) {
            ASSERT_FALSE(shouldApply); EXPECT_EQ(records(rt.objects), before);
            EXPECT_EQ(rt.history.size(), 0U); EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(), ordinal);
            return;
        }
    }
    const auto forward = forwardModel(row, input);
    const bool accepted = rt.history.executeUndoable(forward);
    std::printf("C forward variant=%s accepted=%d generation=%llu ordinal=%llu history=%zu\n",
        row["variant_id"].get<std::string>().c_str(), accepted,
        static_cast<unsigned long long>(rt.generation.current().value()),
        static_cast<unsigned long long>(rt.clock.lastCommittedOrdinal().value()), rt.history.size());
    ASSERT_EQ(accepted, shouldApply);
    if (!accepted) {
        EXPECT_EQ(records(rt.objects), before); EXPECT_EQ(rt.history.size(), 0U);
        EXPECT_EQ(rt.generation.current().value(), generation);
        EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(), ordinal); return;
    }
    const auto after = records(rt.objects);
    std::printf("C observed forward records=%s\n", after.dump().c_str());
    for (const auto& predicate : expected["predicates"]) {
        if (predicate["op"] == "equal" && predicate["path"] == "canonical.records") {
            EXPECT_EQ(after, predicate["expected"]);
        }
    }
    ASSERT_EQ(rt.history.size(), 1U);
    EXPECT_TRUE(rt.history.executeUndoable(forward));
    EXPECT_EQ(rt.history.size(), 1U); EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(), ordinal + 1U);
    ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(records(rt.objects), before);
    std::printf("C observed undo records=%s\n",records(rt.objects).dump().c_str());
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(records(rt.objects), after);
    std::printf("C observed redo records=%s\n",records(rt.objects).dump().c_str());
    EXPECT_EQ(rt.history.size(), 1U); EXPECT_EQ(rt.generation.current().value(), generation + 3U);
    EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(), ordinal + 3U);
    ASSERT_EQ(rt.submitted.size(), 3U);
    EXPECT_NE(rt.submitted[0], rt.submitted[1]); EXPECT_NE(rt.submitted[1], rt.submitted[2]);
    ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(records(rt.objects), before);
    if constexpr (std::is_same_v<Store, IndexedObjectStore>) {
        EXPECT_TRUE(canvas::semantic::internal::ObjectStoreMutator::indexMatchesRebuild(rt.objects));
    }
}
TEST_P(SectionHistoryFrozen,ReferenceOwner) { frozenHistory<ReferenceObjectStore>(GetParam()); }
TEST_P(SectionHistoryFrozen,IndexedOwner) { frozenHistory<IndexedObjectStore>(GetParam()); }
INSTANTIATE_TEST_SUITE_P(Frozen, SectionHistoryFrozen, testing::ValuesIn(cases(false)),
    [](const testing::TestParamInfo<Json>& i) { return std::to_string(i.index); });
TEST(SectionHistory,RealPrecommitHistoryEntryExists) {
    EXPECT_TRUE(supportsUndoableCommand(OperationKind::kEditContainerTopology));
}
ObjectRecord section(std::uint64_t value = 2) {
    ObjectRecord r; r.id = ObjectId::fromUint64(value); r.kind = ObjectKind::kSection;
    r.kind_version = 1; r.placement.order_key = OrderKey({static_cast<std::uint8_t>(value)});
    r.content = SectionContent{{0,0,100,80},"Section",4,16}; return r;
}
Operation operation(OperationPayload payload, std::uint64_t value = 100) {
    return {OperationId{ObjectId::fromUint64(value)},DocumentId{ObjectId::fromUint64(200)},1,1,std::move(payload)};
}
Operation rename(const ObjectRecord& r, const std::string& title, std::uint64_t value = 101) {
    auto content = std::get<SectionContent>(r.content); auto next = content; next.title = title;
    return operation(SetSectionContentOp{{{r.id, 1, content, next}},{}}, value);
}
TEST(SectionHistory,InjectedDesignStatePlanDoesNotPassObjectOnlyHistoryGuards) {
    HistoryRuntime<IndexedObjectStore> rt;
    const auto f = operation(InsertObjectsOp{{section()}});
    auto prepared = rt.engine.prepare(f, {rt.objects, rt.ledger});
    ASSERT_EQ(prepared.disposition, PrepareDisposition::kPrepared);
    ASSERT_TRUE(prepared.plan);
    StagedObjectView after(rt.objects);
    ASSERT_TRUE(after.stageCreate(section()));
    const std::vector<HistoryExpectation> expected{{section().id, section(), HistoryAspect::kWholeRecord, {}}};
    EXPECT_TRUE(historyFootprintMatches(*prepared.plan, expected));
    prepared.plan->design_state.emplace(std::nullopt);
    EXPECT_FALSE(historyFootprintMatches(*prepared.plan, expected));
    EXPECT_FALSE(prepareUndoableCommand(*prepared.plan, {rt.objects, rt.ledger}, after));
    prepared.plan->design_state.emplace(DesignStateV1{});
    EXPECT_FALSE(historyFootprintMatches(*prepared.plan, expected));
    EXPECT_FALSE(prepareUndoableCommand(*prepared.plan, {rt.objects, rt.ledger}, after));
    EXPECT_FALSE(supportsUndoableCommand(OperationKind::kEditDesignState));
}

TEST(SectionHistory,DesignBudgetPreparationRetainsImagesWithoutAdmittingHistory) {
    using namespace canvas::semantic::internal;
    HistoryRuntime<ReferenceObjectStore> rt;
    const auto forwardId = OperationId{ObjectId::fromUint64(600)};
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20}; frame.height = {DesignSizing::kFixed, 20};
    frame.main_align = DesignAlign::kStart; frame.cross_align = DesignAlign::kStart;
    ObjectRecord object;
    object.id = ObjectId::fromUint64(602); object.kind = ObjectKind::kFrame;
    object.kind_version = 1; object.placement.order_key = OrderKey({1}); object.content = frame;
    IdentityRecord identity;
    identity.key = {IdentityScope::kDocument, object.id, {}, {}};
    identity.role = IdentityRole::kObject; identity.origin.initial_role = identity.role;
    identity.origin.creation_operation = forwardId;
    DesignStateV1 state;
    state.document_identities = {identity};
    EditDesignStateOpV1 edit;
    edit.after = state; edit.objects = {{object.id, std::nullopt, object}};
    PreparedApplyPlan plan;
    plan.operation = {forwardId, DocumentId{ObjectId::fromUint64(603)}, 1, 1, edit};
    plan.creates.push_back(object); plan.design_state.emplace(state);
    StagedObjectView after(rt.objects);
    after.stageDesignState(state);
    ASSERT_TRUE(after.stageCreate(object));
    const auto prepared = prepareDesignHistory(plan, {rt.objects, rt.ledger}, after);
    ASSERT_TRUE(prepared);
    EXPECT_GT(prepared->inverseWireBytes, 0U);
    EXPECT_GT(prepared->boundedWorkUnits, 0U);
    ASSERT_EQ(prepared->before.size(), 2U);
    ASSERT_EQ(prepared->after.size(), 2U);
    EXPECT_FALSE(prepared->before[0].record);
    EXPECT_EQ(prepared->after[0].record, object);
    EXPECT_FALSE(prepared->before[1].designState);
    ASSERT_TRUE(prepared->after[1].designState);
    EXPECT_EQ(*prepared->after[1].designState, state);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    auto reservation = canvas::qualification::DesignHistoryAccess::prepare(
        rt.history, plan, {rt.objects, rt.ledger}, after, rt.generation.current(), false);
    ASSERT_TRUE(reservation);
    EXPECT_FALSE(canvas::qualification::DesignHistoryAccess::check(rt.history, *reservation, plan,
        {rt.objects, rt.ledger}, after, SemanticGeneration(rt.generation.current().value() + 1U)));
    EXPECT_TRUE(canvas::qualification::DesignHistoryAccess::check(rt.history, *reservation, plan,
        {rt.objects, rt.ledger}, after, rt.generation.current()));
    reservation.reset(); // Aborted preparation must leave existing history untouched.
    EXPECT_EQ(rt.history.size(), 0U);
#endif
    EXPECT_FALSE(prepareUndoableCommand(plan, {rt.objects, rt.ledger}, after));
    auto missingPlanWrite = plan;
    missingPlanWrite.creates.clear();
    EXPECT_FALSE(prepareDesignHistory(missingPlanWrite, {rt.objects, rt.ledger}, after));
    EXPECT_FALSE(rt.ledger.find(forwardId));
    EXPECT_EQ(rt.objects.size(), 0U);
    EXPECT_FALSE(rt.objects.designState());
    EXPECT_EQ(rt.history.size(), 0U);

#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    ASSERT_TRUE(rt.history.undo());
    ASSERT_TRUE(rt.history.canRedo());
    StagedObjectView guardedAfter(rt.objects);
    guardedAfter.stageDesignState(state);
    ASSERT_TRUE(guardedAfter.stageCreate(object));
    struct Observer final : canvas::qualification::Observer {
        std::array<canvas::qualification::Event, 4> events{};
        std::size_t count = 0;
        void observe(const canvas::qualification::Event& event) noexcept override {
            if (count < events.size()) events[count++] = event;
        }
    };
    auto observer = std::make_shared<Observer>();
    auto qualification = std::make_shared<canvas::qualification::State>();
    qualification->observer = observer;
    canvas::qualification::DesignHistoryAccess::bind(rt.history, qualification);
    const auto generation = rt.generation.current();
    const auto ordinal = rt.clock.lastCommittedOrdinal();
    for (const bool intent : {false, true}) {
        for (const auto point : {canvas::qualification::Point::kHistBeforeReserve,
                                 canvas::qualification::Point::kHistReady}) {
            observer->count = 0;
            qualification->armed = point;
            auto blocked = canvas::qualification::DesignHistoryAccess::prepare(
                rt.history, plan, {rt.objects, rt.ledger}, guardedAfter, generation, intent);
            EXPECT_FALSE(blocked);
            ASSERT_GT(observer->count, 0U);
            EXPECT_EQ(observer->events[observer->count - 1U].point, point);
            EXPECT_TRUE(observer->events[observer->count - 1U].rejectionSelected);
            EXPECT_EQ(observer->events[observer->count - 1U].historySize, 1U);
            EXPECT_EQ(observer->events[observer->count - 1U].historyCursor, 0U);
            EXPECT_FALSE(qualification->armed);
            EXPECT_EQ(rt.history.size(), 1U);
            EXPECT_TRUE(rt.history.canRedo()); EXPECT_FALSE(rt.history.canUndo());
            EXPECT_EQ(rt.generation.current(), generation);
            EXPECT_EQ(rt.clock.lastCommittedOrdinal(), ordinal);
            EXPECT_FALSE(rt.ledger.find(forwardId));
        }
        qualification->armed = canvas::qualification::Point::kSemPublish;
        auto cancelled = canvas::qualification::DesignHistoryAccess::prepare(
            rt.history, plan, {rt.objects, rt.ledger}, guardedAfter, generation, intent);
        ASSERT_TRUE(cancelled);
        EXPECT_FALSE(qualification->armed);
        cancelled.reset();
        EXPECT_TRUE(rt.history.canRedo());
    }
    ASSERT_TRUE(rt.history.redo()); // Existing ordinary History remains usable.
    ASSERT_TRUE(rt.history.undo());
#endif

    StagedObjectView presentBefore(rt.objects);
    presentBefore.stageDesignState(DesignStateV1{});
    StagedObjectView presentAfter(static_cast<const ObjectStore&>(presentBefore));
    presentAfter.stageDesignState(state);
    ASSERT_TRUE(presentAfter.stageCreate(object));
    std::get<EditDesignStateOpV1>(plan.operation.payload).before = DesignStateV1{};
    const auto present = prepareDesignHistory(plan, {presentBefore, rt.ledger}, presentAfter);
    ASSERT_TRUE(present);
    ASSERT_TRUE(present->before.back().designState);
    EXPECT_EQ(*present->before.back().designState, DesignStateV1{});
    EXPECT_FALSE(rt.ledger.find(forwardId));
}

TEST(SectionHistory,InjectedSingleDesignAdmissionConsumesOnlyCommitCallback) {
    using namespace canvas::semantic::internal;
    struct Runtime final : HistoryRuntime<ReferenceObjectStore> {
        const PreparedApplyPlan* plan = nullptr;
        const StagedObjectView* after = nullptr;
        bool already = false, failAfterAdmission = false, repeatAdmission = false, repeatedWasAdmitted = false;
        std::optional<SemanticGeneration> historyAdmissionGeneration() const noexcept override {
            return generation.current();
        }
        DesignSubmitDisposition submitDesignAdmitted(const Operation& requested, OperationAdmission& admission,
            DesignCommit commit, void* context) noexcept override {
            try {
                if (already) return DesignSubmitDisposition::kAlreadyApplied;
                if (repeatAdmission && plan && after) {
                    auto wrong = *plan;
                    wrong.operation.document_id = DocumentId{ObjectId::fromUint64(604)};
                    const bool first = admission.admit(wrong, {objects, ledger}, *after);
                    const bool second = admission.admit(*plan, {objects, ledger}, *after);
                    repeatedWasAdmitted = first || second;
                    return DesignSubmitDisposition::kRejected;
                }
                if (!plan || !after || !admission.admit(*plan, {objects, ledger}, *after) || failAfterAdmission)
                    return DesignSubmitDisposition::kRejected;
                // This is an injected owner response, not an engine apply or ledger publication.
                const auto before = generation.current();
                const CanonicalCommitRecord record{requested.id, ApplySource::kLocalInteraction,
                    before, SemanticGeneration(before.value() + 1U), {RuntimeEpoch(37), CommitOrdinal(1)},
                    ChangeSet::fromChanges(before, SemanticGeneration(before.value() + 1U), {}, {}, false, true)};
                commit(context, record, plan->operation);
                return DesignSubmitDisposition::kApplied;
            } catch (const std::bad_alloc&) { return DesignSubmitDisposition::kRejected; }
        }
    } rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    ASSERT_TRUE(rt.history.undo());
    ASSERT_TRUE(rt.history.canRedo());
    const OperationId forwardId{ObjectId::fromUint64(600)};
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20}; frame.height = {DesignSizing::kFixed, 20};
    frame.main_align = DesignAlign::kStart; frame.cross_align = DesignAlign::kStart;
    ObjectRecord object;
    object.id = ObjectId::fromUint64(602); object.kind = ObjectKind::kFrame; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = frame;
    IdentityRecord identity;
    identity.key = {IdentityScope::kDocument, object.id, {}, {}};
    identity.role = IdentityRole::kObject; identity.origin.initial_role = identity.role;
    identity.origin.creation_operation = forwardId;
    DesignStateV1 state; state.document_identities = {identity};
    EditDesignStateOpV1 edit; edit.after = state; edit.objects = {{object.id, std::nullopt, object}};
    PreparedApplyPlan plan;
    plan.operation = {forwardId, DocumentId{ObjectId::fromUint64(603)}, 1, 1, edit};
    plan.creates.push_back(object); plan.design_state.emplace(state);
    StagedObjectView after(rt.objects);
    after.stageDesignState(state); ASSERT_TRUE(after.stageCreate(object));
    rt.plan = &plan; rt.after = &after;
    rt.failAfterAdmission = true;
    EXPECT_FALSE(rt.history.executeUndoable(plan.operation));
    EXPECT_TRUE(rt.history.canRedo()); EXPECT_EQ(rt.history.size(), 1U);
    rt.failAfterAdmission = false; rt.already = true;
    EXPECT_TRUE(rt.history.executeUndoable(plan.operation));
    EXPECT_TRUE(rt.history.canRedo()); EXPECT_EQ(rt.history.size(), 1U);
    rt.already = false;
    auto mismatch = plan.operation;
    mismatch.document_id = DocumentId{ObjectId::fromUint64(604)};
    EXPECT_FALSE(rt.history.executeUndoable(mismatch));
    EXPECT_TRUE(rt.history.canRedo());
    rt.repeatAdmission = true;
    EXPECT_FALSE(rt.history.executeUndoable(plan.operation));
    EXPECT_FALSE(rt.repeatedWasAdmitted);
    EXPECT_TRUE(rt.history.canRedo());
    rt.repeatAdmission = false;
    ASSERT_TRUE(rt.history.executeUndoable(plan.operation));
    EXPECT_TRUE(rt.history.canUndo()); EXPECT_FALSE(rt.history.canRedo());
    EXPECT_EQ(rt.history.size(), 1U);
    EXPECT_FALSE(rt.ledger.find(forwardId)); // Injected callback did not publish an operation.
}

TEST(SectionHistory,DesignStateExpectationChecksAbsenceAndCompleteValue) {
    IndexedObjectStore base;
    StagedObjectView view(base);
    HistoryExpectation expected;
    expected.aspect = HistoryAspect::kDesignState;
    EXPECT_TRUE(historyExpectationsMatch(view, std::span(&expected, 1)));
    DesignStateV1 state;
    state.active_mode_id = ObjectId::fromUint64(34);
    view.stageDesignState(state);
    EXPECT_FALSE(historyExpectationsMatch(view, std::span(&expected, 1)));
    expected.designState = std::make_shared<const DesignStateV1>(state);
    EXPECT_TRUE(historyExpectationsMatch(view, std::span(&expected, 1)));
    state.active_mode_id = ObjectId::fromUint64(35);
    view.stageDesignState(state);
    EXPECT_FALSE(historyExpectationsMatch(view, std::span(&expected, 1)));
    view.stageDesignState(std::nullopt);
    EXPECT_FALSE(historyExpectationsMatch(view, std::span(&expected, 1)));
}

TEST(SectionHistory,SubstitutedAdmittedOperationCannotReplaceRequestedHistory) {
    struct Runtime final : HistoryRuntime<IndexedObjectStore> {
        bool substitute = false;
        SubmitResult submitAdmitted(const Operation& requested, ApplySource source,
                                   OperationAdmission& admission) override {
            if (!substitute) return HistoryRuntime<IndexedObjectStore>::submitAdmitted(requested, source, admission);
            auto other = requested;
            other.payload = InsertObjectsOp{{section(4)}};
            const auto result = engine.apply(other, source, objects, ledger, generation, clock, &admission);
            return result.disposition == ApplyDisposition::kApplied ?
                SubmitResult::acceptedResult() : SubmitResult::rejected();
        }
    } rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    ASSERT_TRUE(rt.history.undo());
    const auto ordinal = rt.clock.lastCommittedOrdinal();
    rt.substitute = true;
    const auto requested = operation(InsertObjectsOp{{section(3)}}, 1003);
    EXPECT_FALSE(rt.history.executeUndoable(requested));
    EXPECT_FALSE(rt.objects.contains(section(3).id));
    EXPECT_FALSE(rt.objects.contains(section(4).id));
    EXPECT_FALSE(rt.ledger.find(requested.id));
    EXPECT_EQ(rt.clock.lastCommittedOrdinal(), ordinal);
    EXPECT_EQ(rt.history.size(), 1U);
    EXPECT_TRUE(rt.history.canRedo());
    EXPECT_FALSE(rt.history.canUndo());
}
TEST(SectionHistory,InjectedAcceptedWithoutAdmissionDoesNotAdvanceUndoCursor) {
    struct Runtime final : HistoryRuntime<IndexedObjectStore> {
        bool injectAccepted = false;
        SubmitResult submitAdmitted(const Operation& requested, ApplySource source,
                                   OperationAdmission& admission) override {
            if (injectAccepted) return SubmitResult::acceptedResult();
            return HistoryRuntime<IndexedObjectStore>::submitAdmitted(requested, source, admission);
        }
    } rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    const auto ordinal = rt.clock.lastCommittedOrdinal();
    rt.injectAccepted = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_TRUE(rt.objects.contains(section().id));
    EXPECT_EQ(rt.clock.lastCommittedOrdinal(), ordinal);
    EXPECT_EQ(rt.history.size(), 1U);
    EXPECT_TRUE(rt.history.canUndo());
    EXPECT_FALSE(rt.history.canRedo());
    rt.injectAccepted = false;
    ASSERT_TRUE(rt.history.undo());
    ASSERT_TRUE(rt.history.redo());
}
TEST(SectionHistory,LedgerChecksForwardAndActualUndoBeforeRedo) {
    struct FilteredLedger final : AppliedOperationView {
        const AppliedOperationView* source = nullptr;
        std::optional<OperationId> hidden;
        std::optional<AppliedOperationEntry> find(const OperationId& id) const override {
            if (hidden && *hidden == id) return std::nullopt;
            return source->find(id);
        }
    };
    struct Runtime final : HistoryRuntime<IndexedObjectStore> {
        FilteredLedger view;
        Runtime() { view.source = &ledger; }
        const AppliedOperationView* acceptedOperations() const noexcept override { return &view; }
    } rt;
    const auto forward = operation(InsertObjectsOp{{section()}});
    ASSERT_TRUE(rt.history.executeUndoable(forward));
    rt.view.hidden = forward.id;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_TRUE(rt.history.canUndo());
    rt.view.hidden.reset();
    ASSERT_TRUE(rt.history.undo());
    ASSERT_EQ(rt.submitted.size(), 2U);
    rt.view.hidden = rt.submitted.back();
    EXPECT_FALSE(rt.history.redo());
    EXPECT_TRUE(rt.history.canRedo());
    EXPECT_FALSE(rt.objects.contains(section().id));
    rt.view.hidden.reset();
    ASSERT_TRUE(rt.history.redo());
    EXPECT_TRUE(rt.objects.contains(section().id));
    ASSERT_EQ(rt.submitted.size(), 3U);
    rt.view.hidden = rt.submitted.back();
    EXPECT_FALSE(rt.history.undo());
    EXPECT_TRUE(rt.history.canUndo());
    EXPECT_TRUE(rt.objects.contains(section().id));
    rt.view.hidden.reset();
    ASSERT_TRUE(rt.history.undo());
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section(3)}}, 1003)));
    EXPECT_FALSE(rt.history.canRedo());
}
TEST(SectionHistory,InjectedSingleOperationIntentTracksCommittedLineage) {
    struct Runtime final : HistoryRuntime<IndexedObjectStore> {
        bool reject = false;
        std::optional<OperationId> hidden;
        struct View final : AppliedOperationView {
            const Runtime* owner = nullptr;
            std::optional<AppliedOperationEntry> find(const OperationId& id) const override {
                if (owner->hidden == id) return std::nullopt;
                return owner->ledger.find(id);
            }
        } view;
        Runtime() { view.owner = this; history.setIntentSubmitter(this, &submitIntent); }
        const AppliedOperationView* acceptedOperations() const noexcept override { return &view; }
        static bool submitIntent(void* context, std::span<const Operation> operations,
                                 std::span<const HistoryExpectation>, EditorHistory::IntentCommit commit,
                                 void* commitContext) {
            auto& rt = *static_cast<Runtime*>(context);
            if (rt.reject || operations.size() != 1U) return false;
            const auto result = rt.engine.apply(operations.front(), ApplySource::kUndoRedo,
                rt.objects, rt.ledger, rt.generation, rt.clock);
            if (result.disposition != ApplyDisposition::kApplied) return false;
            rt.submitted.push_back(operations.front().id);
            commit(commitContext);
            return true;
        }
    } rt;
    const auto forward = operation(InsertObjectsOp{{section()}});
    const auto inverse = operation(DeleteObjectsOp{{section().id}}, 101);
    ASSERT_EQ(rt.engine.apply(forward, ApplySource::kLocalInteraction, rt.objects, rt.ledger,
                              rt.generation, rt.clock).disposition, ApplyDisposition::kApplied);
    auto entry = rt.history.prepareIntentRecord({forward}, {inverse}, {}, {});
    ASSERT_TRUE(entry);
    rt.history.commitPrepared(std::move(*entry));
    rt.reject = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_TRUE(rt.history.canUndo());
    rt.reject = false;
    ASSERT_TRUE(rt.history.undo());
    rt.hidden = rt.submitted.back();
    EXPECT_FALSE(rt.history.redo());
    EXPECT_TRUE(rt.history.canRedo());
    rt.hidden.reset();
    ASSERT_TRUE(rt.history.redo());
    rt.hidden = rt.submitted.back();
    EXPECT_FALSE(rt.history.undo());
    EXPECT_TRUE(rt.history.canUndo());
    rt.hidden.reset();
    EXPECT_TRUE(rt.history.undo());
}
TEST(SectionHistory,InjectedDesignIntentRequestsOwnerCandidateAfterFreshId) {
    struct Runtime final : HistorySubmitPort, AppliedOperationView {
        EditorHistory history{*this};
        std::vector<Operation> accepted;
        std::uint64_t nonce = 2000;
        unsigned constructs = 0, commits = 0;
        bool rejectCandidate = true;
        bool rejectSubmission = false;
        bool alreadyCompensation = false;
        bool corruptOrder = false;
        bool sawRetainedRedoRoot = false;
        bool throwCandidate = false, staleGeneration = false;
        std::uint64_t fakeGeneration = 0;
        bool reservationActive = false, tryReentry = false, reentryRejected = false;
        unsigned reservations = 0, releases = 0;
        struct Token final : DesignOperationIdReservation {
            Runtime& owner;
            OperationId value;
            Token(Runtime& runtime, OperationId id) : owner(runtime), value(id) {}
            ~Token() noexcept override { owner.reservationActive = false; ++owner.releases; }
            OperationId id() const noexcept override { return value; }
        };
        Runtime() { history.setIntentSubmitter(this, &submitIntent); }
        OperationId allocateOperationId() override { return OperationId{ObjectId::fromUint64(nonce++)}; }
        SubmitResult submit(std::span<const Operation>, ApplySource) override { return SubmitResult::rejected(); }
        std::optional<SemanticGeneration> historyAdmissionGeneration() const noexcept override {
            return SemanticGeneration(fakeGeneration + (staleGeneration && reservationActive ? 1U : 0U));
        }
        const AppliedOperationView* acceptedOperations() const noexcept override { return this; }
        std::optional<AppliedOperationEntry> find(const OperationId& id) const override {
            for (const auto& op : accepted) if (op.id == id) return AppliedOperationEntry{op, std::nullopt};
            return std::nullopt;
        }
        std::unique_ptr<DesignOperationIdReservation> reserveDesignCompensationId() noexcept override {
            if (reservationActive) return {};
            try {
                auto token = std::make_unique<Token>(*this, OperationId{ObjectId::fromUint64(nonce)});
                reservationActive = true;
                ++reservations;
                return token;
            } catch (const std::bad_alloc&) { return {}; }
        }
        std::optional<Operation> constructReservedDesignHistoryInverse(const Operation& original,
            const DesignOperationIdReservation& token) override {
            ++constructs;
            if (!reservationActive || token.id() != OperationId{ObjectId::fromUint64(nonce)}) return std::nullopt;
            if (tryReentry) {
                tryReentry = false;
                const bool undoRejected = !history.undo();
                const auto object = section(7);
                const bool recordRejected = !history.record(operation(InsertObjectsOp{{object}}, 700),
                    {operation(DeleteObjectsOp{{object.id}}, 701)});
                reentryRejected = undoRejected && recordRejected;
            }
            if (throwCandidate) throw std::runtime_error("injected candidate failure");
            if (rejectCandidate) return std::nullopt;
            auto candidate = original;
            candidate.id = token.id();
            auto& edit = std::get<EditDesignStateOpV1>(candidate.payload);
            std::swap(edit.before, edit.after);
            for (auto& transition : edit.objects) std::swap(transition.before, transition.after);
            if (corruptOrder) std::reverse(edit.objects.begin(), edit.objects.end());
            if (!edit.after) edit.after = DesignStateV1{}; // Injected retained root.
            edit.inverse_of_operation_id = original.id;
            return candidate;
        }
        static bool submitIntent(void* context, std::span<const Operation> operations,
                                 std::span<const HistoryExpectation> expectations, EditorHistory::IntentCommit commit,
                                 void* commitContext) {
            auto& rt = *static_cast<Runtime*>(context);
            if (rt.rejectSubmission || operations.size() != 1U) return false;
            if (rt.commits == 1U) {
                rt.sawRetainedRedoRoot = std::any_of(expectations.begin(), expectations.end(), [](const auto& item) {
                    return item.aspect == HistoryAspect::kDesignState && static_cast<bool>(item.designState);
                });
            }
            rt.accepted.push_back(operations.front());
            ++rt.commits;
            commit(commitContext);
            return true;
        }
        DesignSubmitDisposition submitReservedDesignCompensation(const Operation& candidate,
            std::span<const HistoryExpectation> expectations, DesignOperationIdReservation& token,
            DesignCommit commit, void* context) noexcept override {
            try {
                if (!reservationActive || token.id() != candidate.id ||
                    token.id() != OperationId{ObjectId::fromUint64(nonce)}) return DesignSubmitDisposition::kRejected;
                if (rejectSubmission) return DesignSubmitDisposition::kRejected;
                if (alreadyCompensation) return DesignSubmitDisposition::kAlreadyApplied;
                if (commits == 1U) {
                    sawRetainedRedoRoot = std::any_of(expectations.begin(), expectations.end(), [](const auto& item) {
                        return item.aspect == HistoryAspect::kDesignState && static_cast<bool>(item.designState);
                    });
                }
                accepted.push_back(candidate); // Injected ledger, not an Engine publication.
                const CanonicalCommitRecord record{candidate.id, ApplySource::kUndoRedo,
                    SemanticGeneration(fakeGeneration), SemanticGeneration(fakeGeneration + 1U),
                    {RuntimeEpoch(37), CommitOrdinal(fakeGeneration + 1U)},
                    ChangeSet::fromChanges(SemanticGeneration(fakeGeneration), SemanticGeneration(fakeGeneration + 1U), {}, {}, false, true)};
                ++fakeGeneration;
                ++commits;
                ++nonce; // Injected owner consumes once after its simulated commit.
                commit(context, record, accepted.back());
                return DesignSubmitDisposition::kApplied;
            } catch (const std::bad_alloc&) { return DesignSubmitDisposition::kRejected; }
        }
    } rt;
    EditDesignStateOpV1 edit;
    edit.after = DesignStateV1{};
    const auto first = section(2), second = section(3);
    edit.objects = {{first.id, std::nullopt, first}, {second.id, std::nullopt, second}};
    const auto forward = operation(edit);
    rt.accepted.push_back(forward); // Injected ledger, not an engine commit.
    EditorHistory::PreparedEntry entry;
    entry.forward = forward;
    entry.inverse.push_back(forward);
    entry.intentForwards.push_back(forward);
    entry.admissionRequired = true;
    entry.before.push_back({first.id, std::nullopt, HistoryAspect::kWholeRecord, {}});
    entry.before.push_back({second.id, std::nullopt, HistoryAspect::kWholeRecord, {}});
    HistoryExpectation absent;
    absent.aspect = HistoryAspect::kDesignState;
    entry.before.push_back(absent);
    rt.history.commitPrepared(std::move(entry)); // Injected history, not production admission.
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.constructs, 1U);
    EXPECT_EQ(rt.commits, 0U);
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.rejectCandidate = false;
    rt.throwCandidate = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.throwCandidate = false;
    rt.staleGeneration = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.staleGeneration = false;
    rt.rejectSubmission = true;
    rt.tryReentry = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.commits, 0U);
    EXPECT_TRUE(rt.reentryRejected);
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.rejectSubmission = false;
    rt.alreadyCompensation = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.commits, 0U);
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.alreadyCompensation = false;
    rt.corruptOrder = true;
    EXPECT_FALSE(rt.history.undo());
    EXPECT_EQ(rt.commits, 0U);
    EXPECT_EQ(rt.nonce, 2000U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_TRUE(rt.history.canUndo());
    rt.corruptOrder = false;
    ASSERT_TRUE(rt.history.undo());
    EXPECT_EQ(rt.accepted.back().id, OperationId{ObjectId::fromUint64(2000)});
    ASSERT_TRUE(rt.history.redo());
    EXPECT_TRUE(rt.sawRetainedRedoRoot);
    EXPECT_EQ(rt.accepted.back().id, OperationId{ObjectId::fromUint64(2001)});
    EXPECT_FALSE(rt.history.undo()); // Longer chain is unsupported.
    EXPECT_EQ(rt.commits, 2U);
    EXPECT_EQ(rt.nonce, 2002U);
    EXPECT_FALSE(rt.reservationActive);
    EXPECT_EQ(rt.reservations, rt.releases);
}
TEST(SectionHistory,SetSectionContentUsesRealInverseAndPreservesRedoOnRejection) {
    HistoryRuntime<IndexedObjectStore> rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    ASSERT_TRUE(rt.history.executeUndoable(rename(*rt.objects.find(section().id), "new title")));
    ASSERT_TRUE(rt.history.undo());
    const auto before = rt.objects.allObjects(); const auto ordinal = rt.clock.lastCommittedOrdinal();
    auto stale = rename(section(), "rejected"); std::get<SetSectionContentOp>(stale.payload).items[0].expected_content.title = "wrong";
    EXPECT_FALSE(rt.history.executeUndoable(stale)); EXPECT_TRUE(rt.history.canRedo());
    EXPECT_EQ(rt.objects.allObjects(), before); EXPECT_EQ(rt.clock.lastCommittedOrdinal(), ordinal);
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(std::get<SectionContent>(rt.objects.find(section().id)->content).title, "new title");
}
TEST(SectionHistory,SectionBoundaryInverseUsesRealPostStateGeometryBasis) {
    HistoryRuntime<IndexedObjectStore> rt; const auto r = section();
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{r}})));
    auto next = std::get<SectionContent>(r.content); next.boundary = {-10,-20,200,160};
    auto op = operation(SetSectionContentOp{{{r.id,1,std::get<SectionContent>(r.content),next}},{{r.id,r.kind,r.kind_version,r.placement,r.transform}}},102);
    ASSERT_TRUE(rt.history.executeUndoable(op)); ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(*rt.objects.find(r.id), r);
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(std::get<SectionContent>(rt.objects.find(r.id)->content), next);
}
TEST(SectionHistory,DeleteUsesActualClosureAndRestoreAndConnectorIndex) {
    HistoryRuntime<IndexedObjectStore> rt; auto wrapper = section();
    auto child = wrapper; child.id = ObjectId::fromUint64(3); child.kind = ObjectKind::kShape;
    child.content = ShapeContent{1,20,20}; child.placement.parent_id = wrapper.id;
    auto connector = child; connector.id = ObjectId::fromUint64(4); connector.kind = ObjectKind::kConnector;
    connector.placement.parent_id.reset(); connector.placement.order_key = OrderKey({4});
    connector.content = ConnectorContent{ConnectorEndpoint{AttachedEndpoint{child.id,StablePortAnchor{1}}},ConnectorEndpoint{FreePointEndpoint{{200,100}}},ConnectorRouting::kStraight};
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{wrapper, child, connector}})));
    const auto original = rt.objects.allObjects();
    ASSERT_TRUE(rt.history.executeUndoable(operation(DeleteObjectsOp{{wrapper.id}},103)));
    EXPECT_EQ(rt.objects.size(),0U); ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(rt.objects.allObjects(), original);
    EXPECT_TRUE(canvas::semantic::internal::ObjectStoreMutator::indexMatchesRebuild(rt.objects));
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(rt.objects.size(),0U);
}
TEST(SectionHistory,LateChildMakesUndoRejectWithoutAbsorbingIt) {
    HistoryRuntime<IndexedObjectStore> rt; const auto r = section();
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{r}})));
    auto child = r; child.id = ObjectId::fromUint64(3); child.kind = ObjectKind::kShape;
    child.content = ShapeContent{1,20,20}; child.placement.parent_id = r.id;
    ASSERT_EQ(rt.engine.apply(operation(InsertObjectsOp{{child}},104),ApplySource::kRemoteSync,rt.objects,rt.ledger,rt.generation,rt.clock).disposition,ApplyDisposition::kApplied);
    const auto before = rt.objects.allObjects(); const auto ordinal = rt.clock.lastCommittedOrdinal();
    EXPECT_FALSE(rt.history.undo()); EXPECT_TRUE(rt.history.canUndo()); EXPECT_FALSE(rt.history.canRedo());
    EXPECT_EQ(rt.objects.allObjects(), before); EXPECT_EQ(rt.clock.lastCommittedOrdinal(), ordinal);
}
TEST(SectionHistory,ReusedMoveAndPropertiesRoundTripThroughRealHistory) {
    HistoryRuntime<IndexedObjectStore> rt; auto r = section(); r.properties.entries={{3U,PropertyValue{0.8F}}};
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{r}})));
    auto transform = r.transform; transform.tx = 47; transform.ty = -31;
    ASSERT_TRUE(rt.history.executeUndoable(operation(SetTransformsOp{{{r.id,transform}}},105)));
    ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(rt.objects.find(r.id)->transform,r.transform);
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(rt.objects.find(r.id)->transform,transform);
    ASSERT_TRUE(rt.history.executeUndoable(operation(PatchPropertiesOp{{{r.id,3U,PropertyPatchAction::kSet,PropertyValue{0.5F}}}},106)));
    ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(rt.objects.find(r.id)->properties,r.properties);
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(std::get<float>(rt.objects.find(r.id)->properties.entries[0].value),0.5F);
}
TEST(SectionHistory,SmallDeleteWithOversizedRealInverseRejectsBeforeWrite) {
    HistoryRuntime<IndexedObjectStore> rt; std::vector<ObjectId> ids;
    for (std::uint64_t value = 2; value < 35; ++value) {
        auto r = section(value); std::get<SectionContent>(r.content).title.assign(1024U*1024U,'x');
        ASSERT_EQ(rt.engine.apply(operation(InsertObjectsOp{{r}},200+value),ApplySource::kRestoreReplay,rt.objects,rt.ledger,rt.generation,rt.clock).disposition,ApplyDisposition::kApplied);
        ids.push_back(r.id);
    }
    const auto ordinal = rt.clock.lastCommittedOrdinal(); const auto gen = rt.generation.current();
    auto command = operation(DeleteObjectsOp{ids},300);
    EXPECT_LT(SemanticCodec::measureProtobufOperation(command).bytes, 1024U);
    const auto plan = rt.engine.prepare(command,{rt.objects,rt.ledger}); ASSERT_TRUE(plan.plan);
    RestoreObjectsOp inverse; for (const auto& id : plan.plan->deletes) inverse.objects.push_back(*rt.objects.find(id));
    const auto measure = SemanticCodec::measureProtobufOperation(operation(std::move(inverse),301));
    EXPECT_EQ(measure.error,SemanticError::kLimitExceeded); EXPECT_GT(measure.bytes,33554432U);
    std::printf("C inverse-budget actual=%zu limit=33554432 forward=%zu\n",measure.bytes,SemanticCodec::measureProtobufOperation(command).bytes);
    EXPECT_FALSE(rt.history.executeUndoable(command)); EXPECT_EQ(rt.objects.size(),33U);
    EXPECT_EQ(rt.generation.current(),gen); EXPECT_EQ(rt.clock.lastCommittedOrdinal(),ordinal);
    EXPECT_FALSE(rt.ledger.find(command.id)); EXPECT_EQ(rt.history.size(),0U);
}
TEST(SectionHistory,CompleteMeasurementMatchesFrozenCanonicalWire) {
    std::size_t measured = 0;
    for (const auto& row : cases(false)) {
        const auto wire = wireFor(row,"forward"); const auto decoded = SemanticCodec::decodeProtobufOperation(wire);
        if (!decoded.ok()) continue;
        const auto measure = SemanticCodec::measureProtobufOperation(decoded.operation);
        ASSERT_TRUE(measure.ok()); EXPECT_EQ(measure.bytes,wire.size()); ++measured;
    }
    EXPECT_GT(measured,20U);
}
TEST(SectionHistory,OverLimitStringIsRejectedAndNoOpDoesNotCreateHistory) {
    HistoryRuntime<IndexedObjectStore> rt; auto r = section();
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{r}})));
    const auto ordinal = rt.clock.lastCommittedOrdinal();
    EXPECT_FALSE(rt.history.executeUndoable(rename(r,"Section",401)));
    EXPECT_FALSE(rt.history.executeUndoable(rename(r,std::string(1024U*1024U+1U,'x'),402)));
    EXPECT_EQ(rt.history.size(),1U); EXPECT_EQ(rt.clock.lastCommittedOrdinal(),ordinal);
}
TEST(SectionHistory,OldPostcommitRecordCannotAdmitTopology) {
    HistoryRuntime<IndexedObjectStore> rt;
    auto forward = operation(EditContainerTopologyOp{},501);
    EXPECT_FALSE(rt.history.record(forward,{operation(DeleteObjectsOp{{section().id}},502)}));
    EXPECT_EQ(rt.history.size(),0U);
}

TEST(SectionHistory,TopologyUndoRedoPreservesUnrelatedLeafContent) {
    const auto rows = cases(false);
    const auto selected=std::find_if(rows.begin(),rows.end(),[](const auto& v){return v["case_id"]=="FC08-T02";});
    ASSERT_NE(selected,rows.end()); const auto row=*selected; const auto input = read(root/row["input"]["path"].get<std::string>());
    HistoryRuntime<IndexedObjectStore> rt; rt.seed(input["before"]);
    const auto forward = forwardModel(row,input); ASSERT_TRUE(rt.history.executeUndoable(forward));
    auto values=rt.objects.allObjects();
    const auto leaf=std::find_if(values.begin(),values.end(),[](const auto& r){return r.kind==ObjectKind::kShape;});
    ASSERT_NE(leaf,values.end()); const auto originalPlacement = leaf->placement;
    ASSERT_EQ(rt.engine.apply(operation(SetObjectSizeOp{{{leaf->id,123,87}}},600),ApplySource::kRemoteSync,rt.objects,rt.ledger,rt.generation,rt.clock).disposition,ApplyDisposition::kApplied);
    const auto changedContent=rt.objects.find(leaf->id)->content;
    ASSERT_TRUE(rt.history.undo()); EXPECT_EQ(rt.objects.find(leaf->id)->content,changedContent);
    ASSERT_TRUE(rt.history.redo()); EXPECT_EQ(rt.objects.find(leaf->id)->content,changedContent);
    EXPECT_EQ(rt.objects.find(leaf->id)->placement,originalPlacement);
}
TEST(SectionHistory,KeyedBatchOverLimitRejectsBeforeWrite) {
    HistoryRuntime<IndexedObjectStore> rt; SetTransformsOp payload;
    for(std::uint64_t i=1;i<=65536U;++i) payload.items.push_back({ObjectId::fromUint64(i),Transform2D{}});
    auto command=operation(std::move(payload),601);
    EXPECT_FALSE(SemanticCodec::measureProtobufOperation(command).ok());
    EXPECT_FALSE(rt.history.executeUndoable(command)); EXPECT_EQ(rt.objects.size(),0U);
    EXPECT_EQ(rt.history.size(),0U); EXPECT_EQ(rt.generation.current().value(),0U);
    EXPECT_FALSE(rt.ledger.find(command.id));
}

TEST(SectionHistory,RecordByteLimitAppliesBeforeLocalCanonicalPublication) {
    HistoryRuntime<IndexedObjectStore> rt; auto r=section(); r.kind=ObjectKind::kRichText;
    RichTextContent text; Paragraph paragraph; paragraph.id=ObjectId::fromUint64(700);
    paragraph.style.alignment=ParagraphAlignment::kLeft; paragraph.style.line_height=1.2;
    for(unsigned i=0;i<17U;++i) {
        TextStyle style; style.font_resource_id=ResourceId{ObjectId::fromUint64(0xFC0202)}; style.font_size=16+(i%2); style.weight=400; style.color={0,0,0,1};
        paragraph.runs.push_back({std::string(1024U*1024U,'x'),style});
    }
    text.document.paragraphs.push_back(std::move(paragraph)); r.content=std::move(text);
    auto command=operation(InsertObjectsOp{{r}},701);
    const auto measure=SemanticCodec::measureProtobufOperation(command);
    EXPECT_EQ(measure.error,SemanticError::kLimitExceeded);
    EXPECT_GT(measure.bytes,16777216U); EXPECT_LT(measure.bytes,33554432U);
    std::printf("C record-budget actual-operation=%zu record-limit=16777216\n",measure.bytes);
    EXPECT_FALSE(rt.history.executeUndoable(command)); EXPECT_EQ(rt.objects.size(),0U);
    EXPECT_EQ(rt.history.size(),0U); EXPECT_FALSE(rt.ledger.find(command.id));
}

std::vector<Json> historyCases() {
    std::vector<Json> values;
    for(const auto& row:manifest()["variants"])
        if(row["case_id"]=="FC08-H01" || row["case_id"]=="FC08-H02") values.push_back(row);
    return values;
}
class SectionHistoryAccepted : public testing::TestWithParam<Json> {};
template<class Store> void acceptedHistory(const Json& row) {
    SCOPED_TRACE(row["variant_id"].get<std::string>());
    const auto input=read(root/row["input"]["path"].get<std::string>());
    const auto expected=read(root/row["expected"]["path"].get<std::string>());
    HistoryRuntime<Store> rt;rt.nonce=1002;rt.frozenIdSequence=true;rt.seed(input["before"]);
    if(input.contains("setup")) {
        for(const auto& setup:input["setup"]) {
            ASSERT_EQ(rt.apply(carrier(setup["operation"])).disposition,ApplyDisposition::kApplied);
        }
    }
    const auto ordinal=rt.clock.lastCommittedOrdinal().value();
    const auto wire=carrier(input["forward"]);const auto decoded=SemanticCodec::decodeProtobufOperation(wire);
    ASSERT_TRUE(decoded.ok());const auto forward=decoded.operation;
    const bool accepted=rt.history.executeUndoable(forward);
    Json observed=Json::object();
    const auto cursor=[&](){return rt.history.canUndo()?1U:0U;};
    if(row["case_id"]=="FC08-H01") {
        if(rt.history.size()) {
            ASSERT_TRUE(accepted);
            Json timeline=Json::array({Json{{"size",rt.history.size()},{"cursor",cursor()}}});
            ASSERT_TRUE(rt.history.undo());observed["undo_records"]=records(rt.objects);
            timeline.push_back({{"size",rt.history.size()},{"cursor",cursor()}});
            ASSERT_TRUE(rt.history.redo());timeline.push_back({{"size",rt.history.size()},{"cursor",cursor()}});
            observed["history_timeline"]=timeline;
            Json ids=Json::array();for(const auto& value:rt.submitted) {
                const auto& raw=value.value().bytes;
                ids.push_back({{"value",hex(std::string(raw.begin(),raw.end()))}});
            }
            observed["emitted_operation_ids"]=ids;
        }
        observed["history.size"]=rt.history.size();observed["history.cursor"]=cursor();
        observed["canonical_commit_delta"]=rt.clock.lastCommittedOrdinal().value()-ordinal;
    } else {
        ASSERT_TRUE(accepted);ASSERT_TRUE(input.contains("intervening_operation"));
        ASSERT_EQ(rt.apply(carrier(input["intervening_operation"])).disposition,ApplyDisposition::kApplied);
        const auto beforeUndo=rt.objects.allObjects();const auto gen=rt.generation.current();const auto stamp=rt.clock.lastCommittedOrdinal();
        const bool undone=rt.history.undo();observed["outcome"]=undone?"Applied":"HistoryConflict";
        observed["history.size"]=rt.history.size();observed["history.cursor"]=cursor();
        if(!undone) {
            EXPECT_EQ(rt.objects.allObjects(),beforeUndo);EXPECT_EQ(rt.generation.current(),gen);EXPECT_EQ(rt.clock.lastCommittedOrdinal(),stamp);
        } else {
            for(const auto& r:rt.objects.allObjects()) if(const auto* shape=std::get_if<ShapeContent>(&r.content))
                if(shape->width==30 && shape->height==40) observed["retained_leaf_size"]=Json::array({shape->width,shape->height});
        }
    }
    for(const auto& predicate:expected["predicates"]) {
        if(predicate["op"]=="equal") {
            const auto name=predicate["path"].get<std::string>();ASSERT_TRUE(observed.contains(name))<<name;
            EXPECT_EQ(observed[name],predicate["expected"])<<name;
        } else if(predicate["op"]=="unchanged") {
            ASSERT_EQ(row["case_id"],"FC08-H02"); // compared at the real Undo boundary above
        } else FAIL()<<predicate.dump();
    }
    std::printf("C accepted variant=%s observations=%s\n",row["variant_id"].get<std::string>().c_str(),observed.dump().c_str());
}
TEST_P(SectionHistoryAccepted,ReferenceOwner){acceptedHistory<ReferenceObjectStore>(GetParam());}
TEST_P(SectionHistoryAccepted,IndexedOwner){acceptedHistory<IndexedObjectStore>(GetParam());}
INSTANTIATE_TEST_SUITE_P(Accepted,SectionHistoryAccepted,testing::ValuesIn(historyCases()),
    [](const testing::TestParamInfo<Json>& i){return std::to_string(i.index);});

std::vector<Json> budgetCases() {
    std::vector<Json> values;
    for(const auto& row:manifest()["variants"]) {
        const auto variant=row["variant_id"].get<std::string>();
        if(row["case_id"]=="FC08-H03" || (row["case_id"]=="FC08-H04" && variant.find("/operation-")!=std::string::npos)) values.push_back(row);
    }
    return values;
}
class SectionHistoryBudget : public testing::TestWithParam<Json> {};
TEST_P(SectionHistoryBudget,ActualBidirectionalAdmission) {
    const auto row=GetParam();const auto variant=row["variant_id"].get<std::string>();SCOPED_TRACE(variant);
    const auto expected=read(root/row["expected"]["path"].get<std::string>());
    const auto name=variant.substr(variant.find('/')+1);
    const bool amended=row["case_id"]=="FC08-H03";
    const auto path=std::filesystem::path(AXIOM_FC08_HISTORY_FIXTURE_DIR)/(amended?"h03-input-overlay-v0.1":"frozen-budgets");
    if(amended) {
        const auto overlay=read(root/"tests/fc08/fixtures/input-overlay.json");
        ASSERT_EQ(overlay["status"],"ACCEPTED_BY_USER_FOR_C_VERIFICATION");
        std::printf("C H03 active input=H03-v0.1 expected=%s original-input-preserved=%s\n",
            row["expected"]["sha256"].get<std::string>().c_str(),row["input"]["sha256"].get<std::string>().c_str());
    }
    const auto forward=bytes(path/(name+".pb"));ASSERT_FALSE(forward.empty());
    HistoryRuntime<IndexedObjectStore> rt;
    if(row["case_id"]=="FC08-H03") {
        const auto seedBytes=bytes(path/(name+".seed.pb"));
        const auto seed=SemanticCodec::decodeProtobufOperation(seedBytes);
        ASSERT_TRUE(seed.ok())<<"seed decode error="<<static_cast<int>(seed.error)<<" bytes="<<seedBytes.size();
        const auto prepared=rt.engine.prepare(seed.operation,{rt.objects,rt.ledger});
        ASSERT_EQ(prepared.disposition,PrepareDisposition::kPrepared)<<"seed prepare issue="<<static_cast<int>(prepared.error.issue);
        ASSERT_EQ(rt.apply(seedBytes).disposition,ApplyDisposition::kApplied);
    }
    const auto before=rt.objects.allObjects();const auto ordinal=rt.clock.lastCommittedOrdinal();const auto generation=rt.generation.current();
    const auto trace=[&](const char* phase) {
        const Json observed={{"variant_id",variant},{"input_version",amended?"H03-v0.1":"original"},
            {"phase",phase},{"objects",rt.objects.size()},{"generation",rt.generation.current().value()},
            {"ordinal",rt.clock.lastCommittedOrdinal().value()},{"history_size",rt.history.size()},
            {"can_undo",rt.history.canUndo()},{"can_redo",rt.history.canRedo()},
            {"applied_submissions",rt.submitted.size()},{"last_history_submit_disposition",static_cast<int>(rt.last)}};
        std::printf("C budget SUT observation=%s\n",observed.dump().c_str());
    };
    trace("before-forward");
    bool admitted=false;
    const auto decoded=SemanticCodec::decodeProtobufOperation(forward);
    if(amended) {
        ASSERT_TRUE(decoded.ok())<<"amended forward must be valid before inverse-budget admission";
        const auto prepared=rt.engine.prepare(decoded.operation,{rt.objects,rt.ledger});
        ASSERT_EQ(prepared.disposition,PrepareDisposition::kPrepared);ASSERT_TRUE(prepared.plan);
        EXPECT_EQ(prepared.plan->creates.size(),1U);EXPECT_TRUE(prepared.plan->deletes.empty());
        EXPECT_TRUE(prepared.plan->replacements.empty());
    }
    if(decoded.ok()) admitted=rt.history.executeUndoable(decoded.operation);
    trace("after-forward-attempt");
    bool independentSizePredicate=SemanticCodec::preflightOperationBytes(forward)==SemanticError::kNone;
    if(row["case_id"]=="FC08-H03") independentSizePredicate=rt.objects.size()<=65535U && before.size()+1U<=65535U;
    for(const auto& predicate:expected["predicates"]) {
        ASSERT_EQ(predicate["op"],"equal");
        if(predicate["path"]=="command_admitted") EXPECT_EQ(admitted,predicate["expected"].get<bool>());
        else if(predicate["path"]=="independent_size_predicate") EXPECT_EQ(independentSizePredicate,predicate["expected"].get<bool>());
        else FAIL()<<predicate.dump();
    }
    if(!admitted) {
        EXPECT_EQ(rt.objects.allObjects(),before);EXPECT_EQ(rt.history.size(),0U);
        EXPECT_EQ(rt.generation.current(),generation);EXPECT_EQ(rt.clock.lastCommittedOrdinal(),ordinal);
        if(decoded.ok()) {
            EXPECT_FALSE(rt.ledger.find(decoded.operation.id));
        }
        EXPECT_FALSE(rt.history.canUndo());EXPECT_FALSE(rt.history.canRedo());
        if(amended) { EXPECT_EQ(before.size()+1U,65536U);EXPECT_EQ(rt.last,ApplyDisposition::kRejected); }
    } else {
        const auto after=rt.objects.allObjects();
        if(amended) { EXPECT_EQ(after.size(),65535U);EXPECT_EQ(before.size(),65534U); }
        ASSERT_TRUE(rt.history.undo());EXPECT_EQ(rt.objects.allObjects(),before);
        trace("after-real-undo");
        ASSERT_TRUE(rt.history.redo());EXPECT_EQ(rt.history.size(),1U);
        trace("after-real-redo");
        EXPECT_EQ(rt.objects.allObjects(),after);
        ASSERT_EQ(rt.submitted.size(),3U);
        EXPECT_NE(rt.submitted[0],rt.submitted[1]);EXPECT_NE(rt.submitted[1],rt.submitted[2]);
        EXPECT_NE(rt.submitted[0],rt.submitted[2]);
        Json emitted=Json::array();
        for(const auto& value:rt.submitted) {
            const auto& raw=value.value().bytes;
            emitted.push_back(hex(std::string(raw.begin(),raw.end())));
        }
        std::printf("C budget actual F/U/Redo operation IDs=%s\n",emitted.dump().c_str());
        EXPECT_EQ(rt.generation.current().value(),generation.value()+3U);
        EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(),ordinal.value()+3U);
    }
    std::printf("C budget variant=%s forward-wire=%zu admitted=%d size-predicate=%d history=%zu\n",variant.c_str(),forward.size(),admitted,independentSizePredicate,rt.history.size());
}
INSTANTIATE_TEST_SUITE_P(Accepted,SectionHistoryBudget,testing::ValuesIn(budgetCases()),
    [](const testing::TestParamInfo<Json>& i){return std::to_string(i.index);});

TEST(SectionHistory,H03HistoricalOriginalRecipesRemainInvalid) {
    for(const auto& row:budgetCases())if(row["case_id"]=="FC08-H03") {
        const auto name=row["variant_id"].get<std::string>().substr(9);
        const auto original=std::filesystem::path(AXIOM_FC08_HISTORY_FIXTURE_DIR)/"frozen-budgets";
        const auto seedBytes=bytes(original/(name+".seed.pb"));ASSERT_FALSE(seedBytes.empty());
        const auto seed=SemanticCodec::decodeProtobufOperation(seedBytes);
        EXPECT_FALSE(seed.ok());
        std::printf("C historical H03 original remains rejected before setup variant=%s error=%d; not a product budget PASS\n",
            row["variant_id"].get<std::string>().c_str(),static_cast<int>(seed.error));
    }
}

TEST(SectionHistory,ChangedCanonicalBasisAfterHistoryReserveRejectsLocalPublish) {
    struct Runtime final : HistoryRuntime<IndexedObjectStore> {
        bool inject=false;
        SubmitResult submitAdmitted(const Operation& forward,ApplySource source,OperationAdmission& inner) override {
            if(!inject)return HistoryRuntime<IndexedObjectStore>::submitAdmitted(forward,source,inner);
            struct LateAdmission final:OperationAdmission {
                Runtime& runtime;OperationAdmission& inner;
                LateAdmission(Runtime& r,OperationAdmission& a):runtime(r),inner(a){}
                bool admit(const PreparedApplyPlan& plan,const StatefulValidationContext& before,const StagedObjectView& after) override {
                    if(!inner.admit(plan,before,after))return false;
                    auto remote=section(4);
                    return runtime.engine.apply(operation(InsertObjectsOp{{remote}},1004),ApplySource::kRemoteSync,
                        runtime.objects,runtime.ledger,runtime.generation,runtime.clock).disposition==ApplyDisposition::kApplied;
                }
            } admission(*this,inner);
            const auto result=engine.apply(forward,source,objects,ledger,generation,clock,&admission);
            return result.disposition==ApplyDisposition::kApplied?SubmitResult::acceptedResult():SubmitResult::rejected();
        }
    } rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    ASSERT_TRUE(rt.history.undo());ASSERT_TRUE(rt.history.canRedo());
    const auto ordinal=rt.clock.lastCommittedOrdinal();rt.inject=true;
    const auto forward=operation(InsertObjectsOp{{section(3)}},1003);
    EXPECT_FALSE(rt.history.executeUndoable(forward));
    EXPECT_FALSE(rt.objects.contains(section(3).id));EXPECT_TRUE(rt.objects.contains(section(4).id));
    EXPECT_FALSE(rt.ledger.find(forward.id));EXPECT_EQ(rt.history.size(),1U);
    EXPECT_TRUE(rt.history.canRedo());EXPECT_FALSE(rt.history.canUndo());
    EXPECT_EQ(rt.clock.lastCommittedOrdinal().value(),ordinal.value()+1U); // the real intervening commit only
}

TEST(SectionHistory,PublicationFollowsReservedHistoryAndCursorCommit) {
    HistoryRuntime<IndexedObjectStore> rt;
    ASSERT_TRUE(rt.history.executeUndoable(operation(InsertObjectsOp{{section()}})));
    EXPECT_EQ(rt.publishedHistorySize,1U);EXPECT_TRUE(rt.publishedCanUndo);EXPECT_FALSE(rt.publishedCanRedo);
    ASSERT_TRUE(rt.history.undo());EXPECT_FALSE(rt.publishedCanUndo);EXPECT_TRUE(rt.publishedCanRedo);
    ASSERT_TRUE(rt.history.redo());EXPECT_TRUE(rt.publishedCanUndo);EXPECT_FALSE(rt.publishedCanRedo);
    EXPECT_EQ(rt.publicationCallbacks,3U);
}

TEST(SectionHistory,CompanionRootMembershipBudgetWithValidKeys) {
    // Companion verification of the same published limits. It is NOT a
    // replacement or PASS for the immutable, currently invalid H03 fixtures.
    const auto key=[](std::size_t ordinal){return OrderKey({static_cast<std::uint8_t>(ordinal>>16U),static_cast<std::uint8_t>(ordinal>>8U),static_cast<std::uint8_t>(ordinal),1});};
    for(const std::size_t count:{65534U,65535U}) {
        HistoryRuntime<IndexedObjectStore> rt;std::vector<ObjectRecord> records;
        records.reserve(count);
        for(std::size_t i=0;i<count;++i) {
            auto r=section();r.id=ObjectId::fromUint64(100+i);r.kind=ObjectKind::kShape;
            r.content=ShapeContent{1,20,20};r.placement.order_key=key(i+1);records.push_back(std::move(r));
        }
        ASSERT_EQ(rt.engine.apply(operation(InsertObjectsOp{records},900),ApplySource::kRestoreReplay,
            rt.objects,rt.ledger,rt.generation,rt.clock).disposition,ApplyDisposition::kApplied);
        auto wrapper=section();wrapper.id=ObjectId::fromUint64(90000);wrapper.placement.order_key=key(count+1);
        EditContainerTopologyOp payload;payload.effect=IntroduceWrappersEffect{{wrapper}};
        ContainerChildrenExpectation rootSet;
        for(const auto& r:records)rootSet.complete_members.push_back({r.id,r.placement.order_key});
        payload.guard.child_sets.push_back(std::move(rootSet));
        const auto before=rt.clock.lastCommittedOrdinal();const auto command=operation(std::move(payload),901);
        const bool admitted=rt.history.executeUndoable(command);
        EXPECT_EQ(admitted,count==65534U);
        if(admitted) { ASSERT_TRUE(rt.history.undo());EXPECT_EQ(rt.objects.size(),count);ASSERT_TRUE(rt.history.redo()); }
        else { EXPECT_EQ(rt.objects.size(),count);EXPECT_EQ(rt.history.size(),0U);EXPECT_EQ(rt.clock.lastCommittedOrdinal(),before);EXPECT_FALSE(rt.ledger.find(command.id)); }
        std::printf("C VALID-KEY-COMPANION root=%zu admitted=%d (not frozen H03 qualification)\n",count,admitted);
    }
}

}
