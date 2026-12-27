#pragma once

#include "canvas/semantic/component_expansion_candidate.hpp"

#include <span>
#include <vector>

namespace canvas::interaction::internal {
// Structural evidence from the expansion owner, not an authorization or a
// canonical deletion. A missing visible child is never itself a mask.
struct FrameMaskedChildEvidence final {
  semantic::ObjectId instanceRoot{};
  semantic::ObjectId parentMaterialized{};
  semantic::SourcePath sourcePath;
};
enum class FrameConstraintProposalIssue { kNeedsResolution, kInvalidCandidate, kInvalidFrame, kAmbiguousChild, kMissingChild };
struct FrameConstraintProposalItem final {
  semantic::SourcePath sourcePath;
  semantic::ObjectId materializedId{}; // zero for an explicitly masked child
  bool masked = false;
  std::optional<semantic::DesignDimension> width, height;
};
struct FrameConstraintProposal final {
  FrameConstraintProposalIssue issue = FrameConstraintProposalIssue::kInvalidCandidate;
  // Diagnostic-only structural proposal. No conversion to a solver input is
  // provided: current generation, resolved values and resources are unproven.
  std::vector<FrameConstraintProposalItem> items;
};
// Constraints are keyed by source child, and their proposed identities remain
// local to the frame's complete instance path. The expansion owner must supply
// every visible direct child in source order (including unconstrained children),
// complete explicit mask evidence, resolved source values and a current-document
// proof before any later consumer can form layout inputs. This audit neither
// establishes completeness nor translates coordinates across instance edges.
[[nodiscard]] FrameConstraintProposal proposeFrameComponentConstraints(
    const semantic::ComponentExpansionCandidate&, semantic::ObjectId frameMaterialized,
    std::span<const FrameMaskedChildEvidence> masks);
} // namespace canvas::interaction::internal
