#pragma once

#include "canvas/semantic/design_state.hpp"

#include <optional>

namespace canvas::interaction::document_variables {

// Unstamped calculation only. It is not a SemanticReadView, a freshness or
// document-identity proof, or authority to publish a layout. Its caller must
// establish one owner-bound, validated read before invoking it.
enum class FrameValueError { none, invalid_target, invalid_mode, invalid_binding,
                             invalid_value, unsupported_instance };
struct FrameValues final {
    double gap = 0, left = 0, top = 0, right = 0, bottom = 0;
};
struct FrameValueResult final {
    FrameValueError error = FrameValueError::none;
    std::optional<FrameValues> values;
};
[[nodiscard]] FrameValueResult calculateFrameValues(
    const semantic::DesignStateV1&, const semantic::ObjectRecord&);

} // namespace canvas::interaction::document_variables
