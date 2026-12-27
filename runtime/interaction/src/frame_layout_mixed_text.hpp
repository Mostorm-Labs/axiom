#pragma once
#include "frame_layout_audited_text.hpp"

namespace canvas::interaction::internal {
// Diagnostic calculation only; the shared scope owns classification, budget,
// coverage and font freshness. It does not authorize painting or commit.
[[nodiscard]] AuditedFrameCalculation calculateMixedFrameCandidate(
    runtime::RuntimeCompositionCore&, const CanvasEditingRuntime&, const semantic::SemanticReadView&,
    semantic::ObjectId root, const FrameReadBasis&);
}
