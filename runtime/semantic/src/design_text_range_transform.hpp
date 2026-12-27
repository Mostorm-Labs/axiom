#pragma once

#include "canvas/semantic/design_value.hpp"
#include "text_range_transform.hpp"

#include <optional>
#include <span>
#include <vector>

namespace canvas::semantic::internal {

struct DesignTextRangeOutput final {
    RichTextContent text;
    std::vector<TextRange> ranges;
};
struct DesignTextRangeResult final {
    RangeTransformError error = RangeTransformError::none;
    std::optional<DesignTextRangeOutput> output;
};

[[nodiscard]] RangeTransformError validateDesignTextRanges(
    const RichTextContent&, std::span<const TextRange>, bool rejectOverlaps);

// Inputs must be all ranges for exactly one resolved text container in the
// captured generation. This computes an after-image only; no commit is made.
[[nodiscard]] DesignTextRangeResult prepareDesignTextRangeTransform(
    const RichTextContent&, const RichTextDelta&, std::span<const TextRange>);

} // namespace canvas::semantic::internal
