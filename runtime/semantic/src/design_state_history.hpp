#pragma once

#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/stateful_validation.hpp"

namespace canvas::semantic::internal {

// Creates only a range-free candidate inverse. Anchored text requires the
// validated original operation and an inverse witness; simple image swapping
// cannot prove the original edit. Construction is not an undo commit.
[[nodiscard]] std::optional<EditDesignStateOpV1> invertDesignState(const EditDesignStateOpV1&);

// Construct an inverse only from the owner's accepted ledger. Ordered forward
// text steps remain in the accepted original; the inverse references it and
// swaps exact guarded images. Unchanged valid identity ledgers may be carried;
// identity creation, retirement and migration stay closed.
[[nodiscard]] std::optional<EditDesignStateOpV1> invertAcceptedDesignState(
    OperationId original, DocumentId document, const AppliedOperationView& accepted);

enum class DesignInverseIssue { kNone, kMissingOriginal, kWrongDocument, kMismatch, kAnchoredTextUnsupported, kResource };
// The real engine must supply its accepted-operation ledger, not an untrusted
// operation supplied by the caller. This checks history provenance and exact
// images only; identity lifecycle, graph, authorization and commit remain open.
[[nodiscard]] DesignInverseIssue validateDesignInverseWitness(
    const Operation& candidate, OperationId originalId, const AppliedOperationView& accepted);

} // namespace canvas::semantic::internal
