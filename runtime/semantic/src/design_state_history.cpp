#include "design_state_history.hpp"
#include "design_value_validation.hpp"

#include <new>
#include <utility>

namespace canvas::semantic::internal {
namespace {
bool hasLedger(const std::optional<DesignStateV1>& state) {
    return state && (!state->document_identities.empty() || !state->scoped_identities.empty());
}
std::optional<EditDesignStateOpV1> inverseForAccepted(const Operation& original) {
    const auto* forward = std::get_if<EditDesignStateOpV1>(&original.payload);
    if (!forward) return std::nullopt;
    if (hasLedger(forward->before) || hasLedger(forward->after)) {
        // A trusted original can justify swapping unchanged identity ledgers.
        // Identity creation, retirement and migration need their own exact
        // inverse semantics and cannot be implemented by swapping images.
        if (!forward->before || !forward->after ||
            forward->before->document_identities != forward->after->document_identities ||
            forward->before->scoped_identities != forward->after->scoped_identities ||
            !validDesignStateSyntax(*forward->before) || !validDesignStateSyntax(*forward->after)) return std::nullopt;
    }
    EditDesignStateOpV1 inverse;
    inverse.before = forward->after; inverse.after = forward->before;
    inverse.objects = forward->objects;
    for (auto& item : inverse.objects) std::swap(item.before, item.after);
    inverse.inverse_of_operation_id = original.id;
    return inverse;
}
} // namespace

std::optional<EditDesignStateOpV1> invertDesignState(const EditDesignStateOpV1& forward) {
    if (!forward.text_transitions.empty() || forward.inverse_of_operation_id ||
        hasLedger(forward.before) || hasLedger(forward.after) ||
        (forward.before && !forward.before->ranges.empty()) ||
        (forward.after && !forward.after->ranges.empty())) return std::nullopt;
    EditDesignStateOpV1 inverse = forward;
    std::swap(inverse.before, inverse.after);
    for (auto& transition : inverse.objects) std::swap(transition.before, transition.after);
    return inverse;
}

std::optional<EditDesignStateOpV1> invertAcceptedDesignState(
    OperationId originalId, DocumentId document, const AppliedOperationView& accepted) try {
    if (originalId.isZero() || document.isZero()) return std::nullopt;
    const auto entry = accepted.find(originalId);
    if (!entry || entry->canonical_operation.id != originalId || entry->canonical_operation.document_id != document)
        return std::nullopt;
    return inverseForAccepted(entry->canonical_operation);
} catch (const std::bad_alloc&) { return std::nullopt; }

DesignInverseIssue validateDesignInverseWitness(
    const Operation& candidate, OperationId originalId, const AppliedOperationView& accepted) try {
    if (originalId.isZero()) return DesignInverseIssue::kMissingOriginal;
    const auto original = accepted.find(originalId);
    if (!original || original->canonical_operation.id != originalId) return DesignInverseIssue::kMissingOriginal;
    const auto& forward = original->canonical_operation;
    if (candidate.document_id != forward.document_id || candidate.document_id.isZero())
        return DesignInverseIssue::kWrongDocument;
    if (candidate.id.isZero() || candidate.id == originalId || candidate.schema_version != forward.schema_version ||
        candidate.payload_version != forward.payload_version) return DesignInverseIssue::kMismatch;
    const auto* input = std::get_if<EditDesignStateOpV1>(&forward.payload);
    const auto* proposed = std::get_if<EditDesignStateOpV1>(&candidate.payload);
    if (!input || !proposed) return DesignInverseIssue::kMismatch;
    if (proposed->inverse_of_operation_id && *proposed->inverse_of_operation_id != originalId)
        return DesignInverseIssue::kMismatch;
    auto inverse = inverseForAccepted(forward);
    if (!inverse) return DesignInverseIssue::kAnchoredTextUnsupported;
    if (!proposed->inverse_of_operation_id) {
        if (!input->text_transitions.empty() || input->inverse_of_operation_id ||
            (input->before && !input->before->ranges.empty()) || (input->after && !input->after->ranges.empty()))
            return DesignInverseIssue::kAnchoredTextUnsupported;
        inverse->inverse_of_operation_id.reset(); // existing range-free local History seam
    }
    return *inverse == *proposed ? DesignInverseIssue::kNone : DesignInverseIssue::kMismatch;
} catch (const std::bad_alloc&) { return DesignInverseIssue::kResource; }

} // namespace canvas::semantic::internal
