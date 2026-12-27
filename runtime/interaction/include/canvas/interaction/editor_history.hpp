#pragma once

#include "canvas/interaction/interaction_ports.hpp"
#include "canvas/semantic/apply_source.hpp"
#include "canvas/semantic/operation.hpp"
#include "canvas/semantic/object_store.hpp"
#include "canvas/semantic/semantic_generation.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include <memory>
namespace canvas::qualification { struct State; class Access; class DesignHistoryAccess; }
#endif

namespace canvas::semantic { class OperationAdmission; class AppliedOperationView; struct PreparedApplyPlan; struct StatefulValidationContext; class StagedObjectView; struct CanonicalCommitRecord; }
namespace canvas::interaction {
class HistoryCommandAdmission;
class CanvasEditingRuntime;

enum class HistoryAspect : std::uint8_t { kWholeRecord, kTransform, kSize, kPlacement, kProperties, kRichTextContent, kTopology, kDocumentBackground, kDesignState };
struct HistoryExpectation final {
    semantic::ObjectId objectId{};
    std::optional<semantic::ObjectRecord> record;
    HistoryAspect aspect = HistoryAspect::kWholeRecord;
    std::vector<std::uint32_t> fields;
    foundation::DocumentBackground background{};
    // Null represents the absent design state. Share immutable images so
    // ordinary per-object expectations do not embed a full DesignStateV1.
    std::shared_ptr<const semantic::DesignStateV1> designState{};
};
[[nodiscard]] bool historyExpectationsMatch(const semantic::ObjectStore&,
                                          std::span<const HistoryExpectation>) noexcept;

// The history boundary owns local intention records only. Canonical state is
// changed exclusively by the submit port with ordinary typed Operations.
class HistorySubmitPort {
  public:
    enum class DesignSubmitDisposition { kRejected, kAlreadyApplied, kApplied };
    using DesignCommit = void (*)(void*, const semantic::CanonicalCommitRecord&,
                                  const semantic::Operation&) noexcept;
    class DesignOperationIdReservation {
      protected:
        DesignOperationIdReservation() = default;
      public:
        DesignOperationIdReservation(const DesignOperationIdReservation&) = delete;
        DesignOperationIdReservation& operator=(const DesignOperationIdReservation&) = delete;
        virtual ~DesignOperationIdReservation() noexcept = default;
        [[nodiscard]] virtual semantic::OperationId id() const noexcept = 0;
    };
    // Owner-scoped, unique and abortable; destruction before commit cannot
    // consume the owner's operation ordinal.
    [[nodiscard]] virtual std::unique_ptr<DesignOperationIdReservation> reserveDesignCompensationId() noexcept {
        return {};
    }
    [[nodiscard]] virtual std::optional<semantic::Operation> constructReservedDesignHistoryInverse(
        const semantic::Operation&, const DesignOperationIdReservation&) { return std::nullopt; }
    [[nodiscard]] virtual DesignSubmitDisposition submitReservedDesignCompensation(
        const semantic::Operation&, std::span<const HistoryExpectation>, DesignOperationIdReservation&,
        DesignCommit, void*) noexcept { return DesignSubmitDisposition::kRejected; }
    // Owner-thread only. Applied invokes commit exactly once after ledger
    // publication and before leaving the non-reentrant commit lane.
    [[nodiscard]] virtual std::optional<semantic::SemanticGeneration> historyAdmissionGeneration() const noexcept {
        return std::nullopt;
    }
    [[nodiscard]] virtual DesignSubmitDisposition submitDesignAdmitted(
        const semantic::Operation&, semantic::OperationAdmission&, DesignCommit, void*) noexcept {
        return DesignSubmitDisposition::kRejected;
    }
    // Existing history compensation: only a true committed and ledger-bound
    // operation may invoke the callback. An idempotent repeat is not a commit.
    [[nodiscard]] virtual DesignSubmitDisposition submitDesignCompensation(
        const semantic::Operation&, std::span<const HistoryExpectation>, DesignCommit, void*) noexcept {
        return DesignSubmitDisposition::kRejected;
    }
    // Borrowed from the owner, valid only on its serialized thread. A missing
    // ledger cannot establish provenance for design history.
    [[nodiscard]] virtual const semantic::AppliedOperationView* acceptedOperations() const noexcept { return nullptr; }
    // Owner-thread, borrowed inputs only; the result is an uncommitted candidate.
    [[nodiscard]] virtual std::optional<semantic::Operation> constructDesignHistoryInverse(
        const semantic::Operation&, semantic::OperationId) { return std::nullopt; }
    [[nodiscard]] virtual SubmitResult submitAdmitted(const semantic::Operation&,
        semantic::ApplySource, semantic::OperationAdmission&) { return SubmitResult::rejected(); }
    // Called only after the reserved entry/cursor has committed. Derived Scene
    // publication remains in the existing owner and cannot reject canonical.
    virtual void publishAdmitted() noexcept {}
    virtual ~HistorySubmitPort() = default;
    [[nodiscard]] virtual semantic::OperationId allocateOperationId() = 0;
    [[nodiscard]] virtual SubmitResult submit(
        std::span<const semantic::Operation> operations,
        semantic::ApplySource source) = 0;
    // The owner checks expectations and deletion closure in the same serialized
    // phase as apply. Owners without this capability fail closed.
    [[nodiscard]] virtual SubmitResult submitConditional(
        std::span<const semantic::Operation> operations, semantic::ApplySource source,
        std::span<const HistoryExpectation> expectations) {
        return expectations.empty() ? submit(operations, source) : SubmitResult::rejected();
    }
};

class EditorHistory final {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    friend class canvas::qualification::Access;
    friend class canvas::qualification::DesignHistoryAccess;
    std::shared_ptr<canvas::qualification::State> fc08Qualification_;
#endif
  public:
    struct PreparedEntry final {
        semantic::Operation forward;
        std::vector<semantic::Operation> inverse;
        std::vector<HistoryExpectation> before;
        std::vector<HistoryExpectation> after;
        bool admissionRequired = false;
        std::vector<semantic::Operation> intentForwards;
        std::optional<semantic::ObjectId> groupId = std::nullopt;
        std::optional<std::size_t> replacedGroupIndex = std::nullopt;
        // Set only after a single undo submission succeeds; the actual ledger
        // is checked before using it as redo provenance.
        std::optional<semantic::OperationId> acceptedUndoId = std::nullopt;
        // Actual submitted operation IDs, retained only after commit.
        std::vector<semantic::OperationId> latestCommitted{};
    };
    [[nodiscard]] std::optional<PreparedEntry> prepareRecord(
        const semantic::Operation& forward, const std::vector<semantic::Operation>& inverse,
        std::vector<HistoryExpectation> before, std::vector<HistoryExpectation> after);
    void commitPrepared(PreparedEntry&&) noexcept;
    [[nodiscard]] std::optional<PreparedEntry> prepareIntentRecord(
        std::vector<semantic::Operation> forwards, std::vector<semantic::Operation> inverses,
        std::vector<HistoryExpectation> before, std::vector<HistoryExpectation> after);
    [[nodiscard]] std::optional<PreparedEntry> prepareGroupedIntentRecord(
        semantic::ObjectId groupId, std::vector<semantic::Operation> forwards,
        std::vector<semantic::Operation> inverses, std::vector<HistoryExpectation> before,
        std::vector<HistoryExpectation> after, const semantic::ObjectStore& current,
        const semantic::ObjectStore& finalState);
    // The existing submit owner invokes precommit admission on the actual plan.
    [[nodiscard]] bool executeUndoable(const semantic::Operation&);
    explicit EditorHistory(HistorySubmitPort& submit) noexcept : submit_(submit) {}
    using IntentCommit = void (*)(void*) noexcept;
    using IntentSubmit = bool (*)(void*, std::span<const semantic::Operation>,
                                  std::span<const HistoryExpectation>, IntentCommit, void*);
    void setIntentSubmitter(void* context, IntentSubmit submit) noexcept {
        intentContext_ = context;
        intentSubmit_ = submit;
    }

    // The inverse is the semantic preimage captured by the owning command.
    // Both values are retained as immutable local intention data; neither is
    // applied here and neither can mutate canonical storage directly.
    [[nodiscard]] bool record(semantic::Operation forward,
                              std::vector<semantic::Operation> inverse);
    [[nodiscard]] bool recordConditional(semantic::Operation forward,
        std::vector<semantic::Operation> inverse,
        std::vector<HistoryExpectation> before, std::vector<HistoryExpectation> after);
    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();
    [[nodiscard]] bool canUndo() const noexcept { return cursor_ > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return cursor_ < entries_.size(); }
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    [[nodiscard]] bool containsAppliedGroup(semantic::ObjectId id) const noexcept;

  private:
    friend class HistoryCommandAdmission;
    friend class CanvasEditingRuntime;
    class PreparedDesignHistoryReservation final {
        friend class EditorHistory;
        PreparedDesignHistoryReservation(EditorHistory* owner, PreparedEntry entry,
            semantic::SemanticGeneration generation, std::uint64_t revision,
            std::size_t cursor, std::size_t size, std::size_t bytes, std::size_t work) noexcept;
        EditorHistory* owner_ = nullptr;
        PreparedEntry entry_;
        semantic::SemanticGeneration generation_{};
        std::uint64_t revision_ = 0;
        std::size_t cursor_ = 0, size_ = 0, inverseWireBytes_ = 0, boundedWorkUnits_ = 0;
        bool checked_ = false;
      public:
        PreparedDesignHistoryReservation(const PreparedDesignHistoryReservation&) = delete;
        PreparedDesignHistoryReservation& operator=(const PreparedDesignHistoryReservation&) = delete;
        PreparedDesignHistoryReservation(PreparedDesignHistoryReservation&&) noexcept;
        PreparedDesignHistoryReservation& operator=(PreparedDesignHistoryReservation&&) = delete;
        ~PreparedDesignHistoryReservation() = default;
    };
    [[nodiscard]] std::optional<PreparedDesignHistoryReservation> prepareDesignHistoryReservation(
        const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
        const semantic::StagedObjectView&, semantic::SemanticGeneration, bool intent);
    [[nodiscard]] bool checkDesignHistoryReservation(PreparedDesignHistoryReservation&,
        const semantic::PreparedApplyPlan&, const semantic::StatefulValidationContext&,
        const semantic::StagedObjectView&, semantic::SemanticGeneration) const;
    [[nodiscard]] bool designPublicationReady(const PreparedDesignHistoryReservation&,
        const semantic::CanonicalCommitRecord&, const semantic::Operation&) const noexcept;
    void commitDesignHistoryReservation(PreparedDesignHistoryReservation&&,
        const semantic::CanonicalCommitRecord&, const semantic::Operation& published) noexcept;
    [[nodiscard]] std::optional<PreparedEntry> prepareValidatedRecord(
        const semantic::Operation&, const std::vector<semantic::Operation>&,
        std::vector<HistoryExpectation>, std::vector<HistoryExpectation>, bool admitted);
    using Entry = PreparedEntry;

    [[nodiscard]] bool submitFresh(std::span<const semantic::Operation> operations,
                                  std::span<const HistoryExpectation> expectations, bool admissionRequired = false,
                                  std::vector<semantic::OperationId>* committed = nullptr,
                                  Entry* designEntry = nullptr, bool redo = false);
    [[nodiscard]] bool submitFreshIntent(std::span<const semantic::Operation>,
                                         std::span<const HistoryExpectation>, bool redo);
    [[nodiscard]] bool identityKnown(const semantic::OperationId& id) const noexcept;
    [[nodiscard]] std::optional<semantic::Operation> constructDesignCompensation(
        const Entry&, bool redo, const HistorySubmitPort::DesignOperationIdReservation&);
    [[nodiscard]] bool submitDesignCompensation(bool redo);

    HistorySubmitPort& submit_;
    void* intentContext_ = nullptr;
    IntentSubmit intentSubmit_ = nullptr;
    std::vector<Entry> entries_;
    std::size_t cursor_ = 0;
    std::uint64_t historyRevision_ = 0;
    // The stack identity couples the private submit callback to this exact
    // History invocation, including its owner-created compensation token.
    struct DesignHandoff {
        EditorHistory& history;
        const semantic::Operation& operation;
        using Check = bool (*)(void*, const semantic::CanonicalCommitRecord&, const semantic::Operation&) noexcept;
        Check check;
        HistorySubmitPort::DesignCommit commit;
        void* context;
        const HistorySubmitPort::DesignOperationIdReservation* token;
        DesignHandoff(EditorHistory& owner, const semantic::Operation& op, Check validate, HistorySubmitPort::DesignCommit fn,
                      void* value, const HistorySubmitPort::DesignOperationIdReservation* reservation) noexcept
            : history(owner), operation(op), check(validate), commit(fn), context(value), token(reservation) {
            history.designHandoff_ = this;
        }
        // These addresses remain valid inside one synchronous Engine call.
        // Only Runtime can seal a checked handoff after Engine publication.
        const semantic::CanonicalCommitRecord* sealedRecord = nullptr;
        const semantic::Operation* sealedOperation = nullptr;
        bool sealed(const semantic::CanonicalCommitRecord& record, const semantic::Operation& op) const noexcept {
            return sealedRecord == &record && sealedOperation == &op;
        }
        ~DesignHandoff() { history.designHandoff_ = nullptr; }
        DesignHandoff(const DesignHandoff&) = delete;
        DesignHandoff& operator=(const DesignHandoff&) = delete;
    };
    DesignHandoff* designHandoff_ = nullptr;
    bool designCompensationActive_ = false;
    std::vector<semantic::OperationId> emittedOperationIds_;
};

} // namespace canvas::interaction
