#pragma once
#include "frame_layout_audited_text.hpp"

namespace canvas::interaction::internal {
// Diagnostic-only calculation inside the same owner, audit and text scope.
// Dynamic support is limited to W19's ordinary-Frame spacing values; a result
// never grants graph admission, render publication or persistent authority.
[[nodiscard]] AuditedFrameCalculation calculateThemedFrameCandidate(
    runtime::RuntimeCompositionCore&, const CanvasEditingRuntime&, const semantic::SemanticReadView&,
    semantic::ObjectId root, const FrameReadBasis&);
} // namespace canvas::interaction::internal
