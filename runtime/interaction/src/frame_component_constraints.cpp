#include "canvas/interaction/internal/frame_component_constraints.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace canvas::interaction::internal {
namespace {
using namespace semantic;
bool validPath(const SourcePath& path) {
  return !path.empty() && path.size() <= 33 && std::all_of(path.begin(), path.end(), [](const auto& e) {
    return !e.definition_id.isZero() && !e.source_object_id.isZero();
  });
}
bool directPath(const SourcePath& frame, const SourcePath& child, ObjectId sourceChild) {
  return frame.size() == child.size() && !frame.empty() &&
      std::equal(frame.begin(), frame.end() - 1, child.begin()) &&
      frame.back().definition_id == child.back().definition_id && child.back().source_object_id == sourceChild;
}
bool validDimension(const DesignDimension& d) {
  if (d.sizing == DesignSizing::kFixed)
    return d.fixed_value && std::isfinite(*d.fixed_value) && *d.fixed_value >= 0 && *d.fixed_value <= 1000000;
  return !d.fixed_value && (d.sizing == DesignSizing::kHug || d.sizing == DesignSizing::kFill);
}
} // namespace

FrameConstraintProposal proposeFrameComponentConstraints(
    const semantic::ComponentExpansionCandidate& candidate, semantic::ObjectId frameId,
    std::span<const FrameMaskedChildEvidence> masks) {
  using namespace semantic;
  if (candidate.issue != ComponentExpansionIssue::kNeedsResolution || candidate.nodes.empty() ||
      candidate.nodes.size() > 4096 || frameId.isZero() || masks.size() > 4096) return {};
  for (const auto& evidence : masks)
    if (evidence.instanceRoot.isZero() || evidence.parentMaterialized.isZero() || !validPath(evidence.sourcePath)) return {};
  const ComponentExpansionNode* frame = nullptr;
  std::set<ObjectId> ids;
  for (const auto& node : candidate.nodes) {
    if (node.instance_root.isZero() || node.materialized_id.isZero() || !validPath(node.source_path) ||
        node.source_path.back().source_object_id != node.source.id || !ids.insert(node.materialized_id).second) return {};
    if (node.materialized_id == frameId) frame = &node;
  }
  if (!frame || frame->source.kind != ObjectKind::kFrame || frame->source.kind_version != 1)
    return {FrameConstraintProposalIssue::kInvalidFrame, {}};
  const auto* content = std::get_if<FrameContentV1>(&frame->source.content);
  if (!content || content->version != 1 || content->children.size() > 4096)
    return {FrameConstraintProposalIssue::kInvalidFrame, {}};
  FrameConstraintProposal result; result.issue = FrameConstraintProposalIssue::kNeedsResolution;
  std::set<ObjectId> sourceIds;
  for (const auto& constraint : content->children) {
    if (constraint.object_id.isZero() || (!constraint.width && !constraint.height) || !sourceIds.insert(constraint.object_id).second)
      return {FrameConstraintProposalIssue::kInvalidFrame, {}};
    if ((constraint.width && !validDimension(*constraint.width)) || (constraint.height && !validDimension(*constraint.height)))
      return {FrameConstraintProposalIssue::kInvalidFrame, {}};
    const ComponentExpansionNode* found = nullptr;
    for (const auto& node : candidate.nodes) {
      if (!directPath(frame->source_path, node.source_path, constraint.object_id)) continue;
      if (node.instance_root != frame->instance_root || node.parent_id != frame->materialized_id ||
          node.source.placement.parent_id != frame->source.id || found)
        return {FrameConstraintProposalIssue::kAmbiguousChild, {}};
      found = &node;
    }
    const FrameMaskedChildEvidence* masked = nullptr;
    for (const auto& evidence : masks) {
      if (!directPath(frame->source_path, evidence.sourcePath, constraint.object_id)) continue;
      if (evidence.instanceRoot != frame->instance_root || evidence.parentMaterialized != frame->materialized_id || masked)
        return {FrameConstraintProposalIssue::kAmbiguousChild, {}};
      masked = &evidence;
    }
    if (found && masked) return {FrameConstraintProposalIssue::kAmbiguousChild, {}};
    if (!found && !masked) return {FrameConstraintProposalIssue::kMissingChild, {}};
    if (found) result.items.push_back({found->source_path, found->materialized_id, false, constraint.width, constraint.height});
    else result.items.push_back({masked->sourcePath, {}, true, constraint.width, constraint.height});
  }
  return result;
}
} // namespace canvas::interaction::internal
