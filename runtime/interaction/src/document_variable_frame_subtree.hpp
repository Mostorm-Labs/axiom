#pragma once

#include "document_variable_frame_values.hpp"
#include <span>
#include <vector>

namespace canvas::interaction::document_variables {
// Pure candidate for use inside the caller's existing audited callback. It
// proves neither owner, freshness, complete layout support nor authorization.
// W17 must resolve and consume it in the same callback as its record mapping;
// do not combine it with records captured from another view or nested read.
struct FrameSubtreeEntry final {
    semantic::ObjectId id;
    FrameValues values;
};
enum class FrameSubtreeError { none, invalid_graph, unsupported, invalid_value, limit };
struct FrameSubtreeResult final {
    FrameSubtreeError error = FrameSubtreeError::invalid_graph;
    FrameValueError reason = FrameValueError::none;
    std::optional<std::vector<FrameSubtreeEntry>> entries;
};
[[nodiscard]] FrameSubtreeResult calculateFrameSubtreeValues(
    const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord>, semantic::ObjectId root);
} // namespace canvas::interaction::document_variables
