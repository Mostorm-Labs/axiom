#include "canvas/semantic/component_expansion_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include <utility>

namespace canvas::semantic {
ComponentOwnerExpansionResult expandComponentOwnerCandidate(
    const interaction::CanvasEditingRuntime& owner, const SemanticReadView& view, ObjectId instanceRoot) {
  if (!view.isOwnerBound()) return {};
  if (!view.isCurrent()) return {ComponentOwnerExpansionIssue::kStale, {}};
  if (!owner.ownsSemanticReadView(view)) return {ComponentOwnerExpansionIssue::kForeignOwner, {}};
  const auto document = view.documentId();
  const auto epoch = view.resourceEpoch();
  const auto revision = view.manifestRevision();
  if (!document || document->isZero() || !epoch || !revision)
    return {ComponentOwnerExpansionIssue::kUnavailable, {}};
  if (view.designStateStatus() == DesignStateReadStatus::kAbsent)
    return {ComponentOwnerExpansionIssue::kAbsent, {}};
  const auto* state = view.designState();
  if (!state) return {ComponentOwnerExpansionIssue::kStale, {}};
  const auto generation = view.generation();
  const auto objects = view.allObjects();
  if (!view.isCurrent() || !owner.ownsSemanticReadView(view)) return {ComponentOwnerExpansionIssue::kStale, {}};
  auto candidate = expandComponentCandidate(*state, objects, instanceRoot);
  if (!view.isCurrent() || !owner.ownsSemanticReadView(view)) return {ComponentOwnerExpansionIssue::kStale, {}};
  if (candidate.issue != ComponentExpansionIssue::kNeedsResolution)
    return {ComponentOwnerExpansionIssue::kInvalid, {}};
  return {ComponentOwnerExpansionIssue::kNeedsResolution,
          ComponentOwnerExpansionValue{*document, generation, *epoch, *revision, std::move(candidate)}};
}
} // namespace canvas::semantic
