#pragma once

#include "canvas/semantic/object_content.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace canvas::semantic::internal {

enum class TextRangeAffinity : std::uint8_t { before = 1, after = 2 };
struct RangeEndpoint final {
    ObjectId id{};
    ObjectId paragraph{};
    std::uint32_t offset = 0;
    TextRangeAffinity affinity = TextRangeAffinity::before;
    bool operator==(const RangeEndpoint&) const = default;
};
struct TextRangeAnchor final {
    ObjectId id{};
    RangeEndpoint start{}, end{};
    bool operator==(const TextRangeAnchor&) const = default;
};
enum class RangeTransformError {
    none, limit, invalid_text, invalid_range, invalid_delta,
    intersecting_deletion, unsupported_restore
};
struct RangeTransformOutput final {
    RichTextContent text;
    std::vector<TextRangeAnchor> ranges;
};
struct RangeTransformResult final {
    RangeTransformError error = RangeTransformError::none;
    std::optional<RangeTransformOutput> output;
};

// Validate existing anchors in one container without editing. When requested,
// reject overlaps at the same target specificity; adjacent ranges are valid.
[[nodiscard]] RangeTransformError validateTextRangeAnchors(
    const RichTextContent&, std::span<const TextRangeAnchor>, bool rejectOverlaps);

// Bounds: 65535 ranges, 65536 paragraphs/input runs, 4096 steps, 8 MiB cumulative input
// and inserted UTF-8 bytes, 64 MiB byte-work, 2 million range/paragraph-work.
// Caller supplies all ranges for one resolved container and performs normal
// semantic validation, ownership, digest, and transaction admission separately.
// No input is modified; failure returns no after-image.
[[nodiscard]] RangeTransformResult prepareTextRangeTransform(
    const RichTextContent&, const RichTextDelta&, std::span<const TextRangeAnchor>);

} // namespace canvas::semantic::internal
