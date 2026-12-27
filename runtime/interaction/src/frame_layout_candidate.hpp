#pragma once

#include "canvas/interaction/internal/frame_layout_document.hpp"
#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::interaction::internal {
// Owned staging only, never a layout result or evidence of authorization.
// The owner must apply the shared whole-document budget and graph audit before
// measuring or solving. No borrowed semantic records escape this operation.
enum class FrameCandidateStatus { kRejected, kNeedsAudit, kNeedsFinalValidation };
struct FrameReadCandidate final {
  FrameCandidateStatus status = FrameCandidateStatus::kRejected;
  FrameDocumentError error = FrameDocumentError::kNone;
  std::optional<LayoutNode> root;
  std::vector<semantic::ObjectId> preorder;
  std::vector<semantic::ObjectRecord> textRecords;
};
[[nodiscard]] FrameReadCandidate prepareFrameReadCandidate(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&, semantic::ObjectId root, const FrameReadBasis&);
// Pure mapping of the callback's copied records. This function does not verify
// provenance, authorize solving, or substitute for the shared document audit.
// Pure structural staging only; the result is always kNeedsAudit. Callers
// must establish the scope and resolve every dynamic dependency before solving.
[[nodiscard]] FrameReadCandidate stageFrameReadRecords(
    std::span<const semantic::ObjectRecord>, semantic::ObjectId root);
[[nodiscard]] FrameReadCandidate mapFrameReadRecords(
    const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord>, semantic::ObjectId root);
[[nodiscard]] FrameReadCandidate prepareAuditedFrameReadCandidate(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&, semantic::ObjectId root, const FrameReadBasis&);
} // namespace canvas::interaction::internal
