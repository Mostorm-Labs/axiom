#include "text_range_transform.hpp"
#include "rich_text_state_plan.hpp"
#include "text_range_work.hpp"

#include <algorithm>
#include <limits>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace canvas::semantic::internal {
namespace {
constexpr std::size_t kMaxRanges = 65535, kMaxParagraphs = 65536, kMaxSteps = 4096;
constexpr std::size_t kMaxBytes = 8U * 1024U * 1024U, kMaxByteWork = 64U * 1024U * 1024U;
constexpr std::size_t kMaxWork = 2000000;
using Index = std::unordered_map<ObjectId, std::pair<std::size_t, std::uint32_t>, foundation::ObjectIdHash>;
RangeTransformResult fail(RangeTransformError e) { return {e, std::nullopt}; }

// Strict Unicode scalar count: rejects overlong encodings, surrogates and > U+10FFFF.
bool scalarCount(std::string_view text, std::uint32_t& result) {
    std::uint64_t n = 0;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::size_t width = 0; std::uint32_t cp = 0;
        if (c < 0x80) { width = 1; cp = c; }
        else if (c >= 0xc2 && c <= 0xdf) { width = 2; cp = c & 0x1fU; }
        else if (c >= 0xe0 && c <= 0xef) { width = 3; cp = c & 0x0fU; }
        else if (c >= 0xf0 && c <= 0xf4) { width = 4; cp = c & 0x07U; }
        else return false;
        if (width > text.size() - i) return false;
        for (std::size_t j = 1; j < width; ++j) {
            const auto b = static_cast<unsigned char>(text[i+j]);
            if ((b & 0xc0U) != 0x80U) return false;
            cp = (cp << 6U) | (b & 0x3fU);
        }
        if ((width == 3 && cp < 0x800) || (width == 4 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff || ++n > UINT32_MAX) return false;
        i += width;
    }
    result = static_cast<std::uint32_t>(n); return true;
}
bool buildIndex(const RichTextContent& text, Index& index) {
    index.clear();
    if (text.document.paragraphs.size() > kMaxParagraphs) return false;
    for (std::size_t i = 0; i < text.document.paragraphs.size(); ++i) {
        const auto& p = text.document.paragraphs[i]; std::uint64_t count = 0;
        if (p.id.isZero()) return false;
        for (const auto& run : p.runs) {
            std::uint32_t n = 0; if (!scalarCount(run.text, n)) return false;
            count += n; if (count > UINT32_MAX) return false;
        }
        if (!index.emplace(p.id, std::make_pair(i, static_cast<std::uint32_t>(count))).second) return false;
    }
    return true;
}
using Pos = std::pair<std::size_t, std::uint32_t>;
std::optional<Pos> position(const Index& index, const RangeEndpoint& e) {
    const auto it = index.find(e.paragraph);
    if (it == index.end() || e.offset > it->second.second || e.id.isZero() ||
        (e.affinity != TextRangeAffinity::before && e.affinity != TextRangeAffinity::after)) return {};
    return Pos{it->second.first, e.offset};
}
bool validRanges(const Index& index, std::span<const TextRangeAnchor> ranges) {
    std::unordered_set<ObjectId, foundation::ObjectIdHash> ids;
    for (const auto& range : ranges) {
        if (range.id.isZero() || !ids.insert(range.id).second ||
            !ids.insert(range.start.id).second || !ids.insert(range.end.id).second) return false;
        const auto a = position(index, range.start), b = position(index, range.end);
        if (!a || !b || *a >= *b) return false;
    }
    return true;
}
} // namespace

RangeTransformError validateTextRangeAnchors(const RichTextContent& text,
                                             std::span<const TextRangeAnchor> ranges,
                                             bool rejectOverlaps) {
    if (ranges.size() > kMaxRanges || text.document.paragraphs.size() > kMaxParagraphs)
        return RangeTransformError::limit;
    std::size_t bytes = 0, runs = 0;
    for (const auto& paragraph : text.document.paragraphs) {
        if (paragraph.runs.size() > kMaxParagraphs - runs) return RangeTransformError::limit;
        runs += paragraph.runs.size();
        for (const auto& run : paragraph.runs) {
            if (run.text.size() > kMaxBytes - bytes) return RangeTransformError::limit;
            bytes += run.text.size();
        }
    }
    std::size_t work = 0;
    if (!chargeTextRangeValidationWork(ranges.size(), text.document.paragraphs.size(), runs,
                                       rejectOverlaps, work, kMaxWork))
        return RangeTransformError::limit;
    Index index;
    if (!buildIndex(text, index)) return RangeTransformError::invalid_text;
    if (!validRanges(index, ranges)) return RangeTransformError::invalid_range;
    if (rejectOverlaps) {
        std::vector<std::pair<Pos, Pos>> positions;
        positions.reserve(ranges.size());
        for (const auto& range : ranges) positions.emplace_back(*position(index, range.start), *position(index, range.end));
        std::sort(positions.begin(), positions.end());
        for (std::size_t i = 1; i < positions.size(); ++i)
            if (positions[i].first < positions[i - 1].second) return RangeTransformError::invalid_range;
    }
    return RangeTransformError::none;
}

RangeTransformResult prepareTextRangeTransform(const RichTextContent& before,
                                                const RichTextDelta& delta,
                                                std::span<const TextRangeAnchor> ranges) {
    if (ranges.size() > kMaxRanges || before.document.paragraphs.size() > kMaxParagraphs ||
        delta.steps.empty() || delta.steps.size() > kMaxSteps) return fail(RangeTransformError::limit);
    std::size_t bytes = 0, splits = 0, runs = 0;
    auto addBytes = [&](std::size_t n) { if (n > kMaxBytes - bytes) return false; bytes += n; return true; };
    for (const auto& p : before.document.paragraphs) {
        if (p.runs.size() > kMaxParagraphs - runs) return fail(RangeTransformError::limit);
        runs += p.runs.size();
        for (const auto& run : p.runs) if (!addBytes(run.text.size())) return fail(RangeTransformError::limit);
    }
    for (const auto& step : delta.steps) {
        if (const auto* ins = std::get_if<InsertTextStep>(&step)) {
            if (!addBytes(ins->text.size())) return fail(RangeTransformError::limit);
            std::uint32_t n = 0; if (!scalarCount(ins->text, n)) return fail(RangeTransformError::invalid_text);
        }
        if (std::holds_alternative<SplitParagraphStep>(step)) ++splits;
        if (std::holds_alternative<RestoreRichTextStateStep>(step)) return fail(RangeTransformError::unsupported_restore);
    }
    if (splits > kMaxParagraphs - before.document.paragraphs.size()) return fail(RangeTransformError::limit);
    const auto passes = delta.steps.size() + 1;
    if (bytes > kMaxByteWork / passes ||
        ranges.size() + before.document.paragraphs.size() + splits + runs > kMaxWork / passes)
        return fail(RangeTransformError::limit);
    Index index;
    if (!buildIndex(before, index)) return fail(RangeTransformError::invalid_text);
    if (!validRanges(index, ranges)) return fail(RangeTransformError::invalid_range);
    RangeTransformOutput result{before, {ranges.begin(), ranges.end()}};
    for (const auto& step : delta.steps) {
        std::uint32_t insertedScalars = 0;
        if (const auto* ins = std::get_if<InsertTextStep>(&step))
            if (!scalarCount(ins->text, insertedScalars)) return fail(RangeTransformError::invalid_text);
        if (const auto* del = std::get_if<DeleteTextStep>(&step)) {
            const auto it = index.find(del->paragraph_id);
            if (it == index.end() || del->scalar_count == 0 || del->start_scalar > it->second.second ||
                del->scalar_count > it->second.second - del->start_scalar) return fail(RangeTransformError::invalid_delta);
            const auto end = del->start_scalar + del->scalar_count;
            const Pos a{it->second.first, del->start_scalar}, b{it->second.first, end};
            for (const auto& range : result.ranges) {
                const auto start = *position(index, range.start), finish = *position(index, range.end);
                if (start < b && a < finish) return fail(RangeTransformError::intersecting_deletion);
                for (const auto* endpoint : {&range.start, &range.end})
                    if (endpoint->paragraph == del->paragraph_id && endpoint->offset > del->start_scalar && endpoint->offset < end)
                        return fail(RangeTransformError::intersecting_deletion);
            }
        }
        const auto update = [&](RangeEndpoint& e) -> bool {
            if (const auto* ins = std::get_if<InsertTextStep>(&step); ins && e.paragraph == ins->paragraph_id) {
                if (e.offset > ins->scalar_offset || (e.offset == ins->scalar_offset && e.affinity == TextRangeAffinity::after)) {
                    if (insertedScalars > UINT32_MAX - e.offset) return false;
                    e.offset += insertedScalars;
                }
            } else if (const auto* del = std::get_if<DeleteTextStep>(&step); del && e.paragraph == del->paragraph_id) {
                const auto end = del->start_scalar + del->scalar_count;
                if (e.offset >= end) e.offset -= del->scalar_count;
            } else if (const auto* split = std::get_if<SplitParagraphStep>(&step); split && e.paragraph == split->paragraph_id) {
                if (e.offset > split->scalar_offset || (e.offset == split->scalar_offset && e.affinity == TextRangeAffinity::after)) {
                    e.paragraph = split->new_paragraph_id; e.offset -= split->scalar_offset;
                }
            } else if (const auto* merge = std::get_if<MergeParagraphStep>(&step); merge && e.paragraph == merge->second_paragraph_id) {
                const auto it = index.find(merge->first_paragraph_id); if (it == index.end()) return false;
                if (it->second.second > UINT32_MAX - e.offset) return false;
                e.offset += it->second.second; e.paragraph = merge->first_paragraph_id;
            }
            return true;
        };
        for (auto& range : result.ranges)
            if (!update(range.start) || !update(range.end)) return fail(RangeTransformError::invalid_delta);
        RichTextDelta one; one.delta_version = delta.delta_version; one.steps.push_back(step);
        RichTextContent next;
        if (!prepareRichTextDeltaState(result.text, one, &next).ok()) return fail(RangeTransformError::invalid_delta);
        result.text = std::move(next);
        if (!buildIndex(result.text, index)) return fail(RangeTransformError::invalid_text);
        if (!validRanges(index, result.ranges)) return fail(RangeTransformError::invalid_range);
    }
    return {RangeTransformError::none, std::move(result)};
}
} // namespace canvas::semantic::internal
