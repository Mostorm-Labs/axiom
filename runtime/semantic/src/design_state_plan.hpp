#pragma once

#include "canvas/semantic/apply_plan.hpp"
#include "canvas/semantic/object_store.hpp"
#include "design_text_transition_preflight.hpp"

namespace canvas::semantic::internal {

// Constant-size input preflight, performed before normalization or graph
// allocation. This accepts only a single new unparented Frame and one created
// identity; it is not authorization or a commit capability.
[[nodiscard]] bool boundedFirstEmptyFrameInput(const Operation&) noexcept;

// Fail-closed checks in the real planner for the narrow empty-document Frame
// creation shape. Even when these checks pass the result is a rejection:
// owner-issued identity, history, resource freshness, layout/scene publication
// and recovery are not established by the request or by this function.
enum class OrdinaryFrameBlockReason {
    kUnsupportedDesignShape,
    kPreimageMismatch,
    kObjectAlreadyExists,
    kIdentityProvenanceUnavailable,
    kResourceEvidenceUnavailable,
    kCommitPrerequisitesUnavailable,
    kInspectionUnavailable,
};
[[nodiscard]] OrdinaryFrameBlockReason rejectUnreadyOrdinaryFrameCreation(
    const Operation&, const EditDesignStateOpV1&, const StatefulValidationContext&);

// Prepares only exact preimage-guarded object transitions. A caller must
// validate the complete post-state, resource and identity graph before apply.
[[nodiscard]] StatefulResult prepareDesignStateTransitions(
    const EditDesignStateOpV1&, const ObjectStore&, PreparedApplyPlan&);

struct OrdinaryDesignTextCandidate final {
    DesignTextTransitionIssue issue = DesignTextTransitionIssue::kInvalid;
    std::optional<PreparedApplyPlan> plan = std::nullopt;
};
// Builds a private candidate only. Even a returned plan is not admitted:
// owner-bound document/generation, complete final graph, identity lineage,
// authorization and accepted-history checks remain mandatory. Engine keeps
// rejecting this payload until all checks and snapshot migration are wired.
[[nodiscard]] OrdinaryDesignTextCandidate prepareOrdinaryDesignTextCandidate(
    const Operation&, const ObjectStore&);
// History-only inverse/redo candidate. The accepted view must be the runtime's
// own ledger; this returns needs-final, not authorization or a commit.
[[nodiscard]] OrdinaryDesignTextCandidate prepareOrdinaryDesignTextInverseCandidate(
    const Operation&, const ObjectStore&, const AppliedOperationView& accepted);

} // namespace canvas::semantic::internal
