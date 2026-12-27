#pragma once

#include "frame_layout_candidate.hpp"

namespace canvas::runtime { class RuntimeCompositionCore; }
namespace canvas::interaction::internal {
// Internal, non-publishable calculation. kNeedsFinalValidation means the
// shared same-graph audit and text resource scope succeeded, but final graph
// admission and production use are not proved. Never cache or paint it.
struct AuditedFrameCalculation final {
  FrameCandidateStatus status = FrameCandidateStatus::kRejected;
  FrameDocumentError error = FrameDocumentError::kNone;
  LayoutError layoutError = LayoutError::kNone;
  std::vector<FrameObjectBox> boxes;
};
[[nodiscard]] AuditedFrameCalculation calculateAuditedFrameCandidate(
    runtime::RuntimeCompositionCore&, const CanvasEditingRuntime&, const semantic::SemanticReadView&,
    semantic::ObjectId root, const FrameReadBasis&);
} // namespace canvas::interaction::internal
