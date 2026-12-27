#pragma once

#include "canvas/interaction/internal/frame_layout.hpp"
#include "canvas/semantic/object_record.hpp"
#include "canvas/text/text_layout.hpp"

#include <vector>

namespace canvas::interaction::internal {
// The caller owns the records and service for the entire solve. Keys are indices
// into records; non-text leaf measurement is delegated to the supplied owner.
void configureFrameTextLeaf(LayoutNode&, const semantic::ObjectRecord&, std::size_t key);
[[nodiscard]] LayoutMeasure makeFrameTextMeasurer(
    text::RichTextLayoutService&, std::vector<const semantic::ObjectRecord*> records,
    LayoutMeasure nonText = {});
}  // namespace canvas::interaction::internal
