#include "design_text_range_transform.hpp"

namespace canvas::semantic::internal {
namespace {

bool convert(const TextEndpoint& in, RangeEndpoint& out) {
    TextRangeAffinity affinity;
    if (in.affinity == EndpointAffinity::kBefore) affinity = TextRangeAffinity::before;
    else if (in.affinity == EndpointAffinity::kAfter) affinity = TextRangeAffinity::after;
    else return false;
    out = {in.endpoint_id, in.paragraph_id, in.scalar_offset, affinity};
    return true;
}
TextEndpoint convert(const RangeEndpoint& in) {
    return {in.id, in.paragraph, in.offset,
        in.affinity == TextRangeAffinity::before ? EndpointAffinity::kBefore : EndpointAffinity::kAfter};
}
bool adapt(std::span<const TextRange> ranges, std::vector<TextRangeAnchor>& adapted) {
    adapted.reserve(ranges.size());
    for (const auto& range : ranges) {
        TextRangeAnchor item;
        item.id = range.range_id;
        if (!convert(range.start, item.start) || !convert(range.end, item.end)) return false;
        adapted.push_back(item);
    }
    return true;
}
} // namespace

RangeTransformError validateDesignTextRanges(
    const RichTextContent& text, std::span<const TextRange> ranges, bool rejectOverlaps) {
    if (ranges.size() > 65535) return RangeTransformError::limit;
    std::vector<TextRangeAnchor> adapted;
    if (!adapt(ranges, adapted)) return RangeTransformError::invalid_range;
    return validateTextRangeAnchors(text, adapted, rejectOverlaps);
}

DesignTextRangeResult prepareDesignTextRangeTransform(
    const RichTextContent& text, const RichTextDelta& delta, std::span<const TextRange> ranges) {
    if (ranges.size() > 65535) return {RangeTransformError::limit, std::nullopt};
    std::vector<TextRangeAnchor> adapted;
    if (!adapt(ranges, adapted)) return {RangeTransformError::invalid_range, std::nullopt};
    auto prepared = prepareTextRangeTransform(text, delta, adapted);
    if (!prepared.output) return {prepared.error, std::nullopt};
    DesignTextRangeOutput output;
    output.text = std::move(prepared.output->text);
    output.ranges.reserve(prepared.output->ranges.size());
    for (const auto& item : prepared.output->ranges)
        output.ranges.push_back({item.id, convert(item.start), convert(item.end)});
    return {RangeTransformError::none, std::move(output)};
}

} // namespace canvas::semantic::internal
