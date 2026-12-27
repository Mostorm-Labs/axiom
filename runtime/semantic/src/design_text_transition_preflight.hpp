#pragma once

#include "canvas/semantic/operation_payload.hpp"
#include "canvas/semantic/stateful_validation.hpp"
#include "canvas/semantic/design_state.hpp"

namespace canvas::semantic::internal {

enum class DesignTextTransitionIssue {
    kNeedsFinalValidation, kInvalid, kGuard, kUnsupported, kText, kRanges, kPostimage, kLimit, kResource, kHistory
};

// A private, deliberately incomplete witness check for an ordinary live text
// object or shape label. Its ranges are derived from the stored preimage; the
// full resulting DesignState and object must match. This does not establish
// owner/document provenance, validate the full graph, authorize, or commit.
// Definitions, instance paths, table cells and restores stay closed. The
// repair overload permits affected-range repair/clear for one container only.
[[nodiscard]] DesignTextTransitionIssue preflightOrdinaryDesignTextTransition(
    DocumentId document, const EditRichTextOp& edit, const ObjectStore& before,
    const ObjectRecord& expectedBefore, const ObjectRecord& expectedAfter, const DesignStateV1& expectedAfterState);
[[nodiscard]] DesignTextTransitionIssue preflightOrdinaryDesignTextTransition(
    DocumentId document, const DesignTextTransitionV1& edit, const ObjectStore& before,
    const ObjectRecord& expectedBefore, const ObjectRecord& expectedAfter, const DesignStateV1& expectedAfterState);

} // namespace canvas::semantic::internal
