#pragma once
#include "document_variable_frame_subtree.hpp"
#include "document_variable_text_style_projection.hpp"

namespace canvas::interaction::document_variables {
// Owned result for the scope capability. All IDs in textObjects, including
// those outside the requested subtree, require successful measureThemed in
// this same scope before it may publish anything.
struct FrameTextSubtreeValues final {
    std::vector<FrameSubtreeEntry> frames;
    std::vector<semantic::ObjectId> textObjects;
};
struct FrameTextSubtreeResult final {
    FrameSubtreeError error = FrameSubtreeError::invalid_graph;
    FrameValueError reason = FrameValueError::none;
    std::optional<FrameTextSubtreeValues> values;
};
// Only the audited scope owner may call this with its own state, live records
// and single non-resettable budget. Neither this function nor its result proves
// provenance, font readiness, freshness, commit authorization or publication.
// Failure has no values and never refunds prior budget consumption.
[[nodiscard]] FrameTextSubtreeResult calculateFrameTextSubtreeValues(
    const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord>,
    semantic::ObjectId root, TextStyleProjectionBudget&);
}
