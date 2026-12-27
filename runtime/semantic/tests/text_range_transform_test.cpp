#include "../src/text_range_transform.hpp"
#include "../src/rich_text_state_plan.hpp"
#include "../src/text_range_work.hpp"

#include <algorithm>
#include <array>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <limits>
#include <string>

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(std::uint64_t n) { return ObjectId::fromUint64(n); }
RangeEndpoint endpoint(std::uint64_t n, std::uint64_t p, std::uint32_t off, TextRangeAffinity a) {
    return {id(n), id(p), off, a};
}
TextRangeAnchor range(std::uint32_t a, std::uint32_t b, TextRangeAffinity left, TextRangeAffinity right) {
    return {id(10), endpoint(11, 1, a, left), endpoint(12, 1, b, right)};
}
RichTextContent text(std::string value) {
    RichTextContent t; Paragraph p; p.id = id(1); p.runs.push_back({std::move(value), {}});
    t.document.paragraphs.push_back(std::move(p)); return t;
}
RichTextDelta delta(std::vector<RichTextStep> steps) { RichTextDelta d; d.delta_version = 1; d.steps = std::move(steps); return d; }
void failUnchanged(const RichTextContent& t, const RichTextDelta& d, const TextRangeAnchor& r, RangeTransformError error) {
    const auto savedText = t; const auto savedRange = r;
    auto out = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(out.error == error && !out.output && t == savedText && r == savedRange);
}
}
int main() {
    auto t = text("a\xC3\xA9\xF0\x9F\x98\x80" "bc"); // five Unicode scalars
    auto r = range(1, 3, TextRangeAffinity::before, TextRangeAffinity::after);
    auto d = delta({InsertTextStep{id(1), 1, "\xE7\x8C\xAB", {}}});
    auto x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0].start.offset == 1 && x.output->ranges[0].end.offset == 4);
    RichTextContent actual; assert(prepareRichTextDeltaState(t, d, &actual).ok() && actual == x.output->text);
    r.start.affinity = TextRangeAffinity::after;
    x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0].start.offset == 2 && x.output->ranges[0].end.offset == 4);
    r = range(1, 3, TextRangeAffinity::before, TextRangeAffinity::before);
    d = delta({InsertTextStep{id(1), 3, "X", {}}});
    x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0].end.offset == 3);
    r.end.affinity = TextRangeAffinity::after;
    x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0].end.offset == 4);
    d = delta({DeleteTextStep{id(1), 0, 1}, InsertTextStep{id(1), 0, "X", {}}});
    x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0].start.offset == 0 && x.output->ranges[0].end.offset == 3);
    assert(prepareRichTextDeltaState(t, d, &actual).ok() && actual == x.output->text);
    failUnchanged(t, delta({DeleteTextStep{id(1), 0, 2}, InsertTextStep{id(1), 0, "x", {}}}), r, RangeTransformError::intersecting_deletion);
    failUnchanged(t, delta({DeleteTextStep{id(1), 1, 1}}), r, RangeTransformError::intersecting_deletion);
    x = prepareTextRangeTransform(t, delta({DeleteTextStep{id(1), 3, 1}}), std::span{&r, 1});
    assert(x.output && x.output->ranges[0].end.offset == 3);
    d = delta({SplitParagraphStep{id(1), 1, id(2)}, MergeParagraphStep{id(1), id(2)}});
    x = prepareTextRangeTransform(t, d, std::span{&r, 1});
    assert(x.output && x.output->ranges[0] == r && x.output->text == t);
    r.start.affinity = TextRangeAffinity::after;
    x = prepareTextRangeTransform(t, delta({SplitParagraphStep{id(1), 1, id(2)}}), std::span{&r, 1});
    assert(x.output && x.output->ranges[0].start.paragraph == id(2) && x.output->ranges[0].start.offset == 0);
    auto splitText = x.output->text; auto splitRange = x.output->ranges[0];
    failUnchanged(splitText, delta({DeleteTextStep{id(2), 0, 1}}), splitRange, RangeTransformError::intersecting_deletion);
    x = prepareTextRangeTransform(splitText, delta({MergeParagraphStep{id(1), id(2)}}), std::span{&splitRange, 1});
    assert(x.output && x.output->ranges[0] == r && x.output->text == t);
    x = prepareTextRangeTransform(t, delta({SetInlineStyleStep{id(1), 1, 1, {}}}), std::span{&r, 1});
    assert(x.output && x.output->ranges[0] == r);
    r.start.affinity = TextRangeAffinity::before;
    x = prepareTextRangeTransform(t, delta({SplitParagraphStep{id(1), 1, id(2)}}), std::span{&r, 1});
    assert(x.output && x.output->ranges[0].start.paragraph == id(1) && x.output->ranges[0].start.offset == 1);
    r = range(2, 2, TextRangeAffinity::before, TextRangeAffinity::after);
    failUnchanged(t, delta({InsertTextStep{id(1), 0, "x", {}}}), r, RangeTransformError::invalid_range);
    r = range(3, 1, TextRangeAffinity::before, TextRangeAffinity::after);
    failUnchanged(t, delta({InsertTextStep{id(1), 0, "x", {}}}), r, RangeTransformError::invalid_range);
    r = range(1, 3, TextRangeAffinity::before, TextRangeAffinity::after);
    failUnchanged(t, delta({InsertTextStep{id(1), 0, "\xC0\x80", {}}}), r, RangeTransformError::invalid_text);
    failUnchanged(t, delta({InsertTextStep{id(1), UINT32_MAX, "x", {}}}), r, RangeTransformError::invalid_delta);
    failUnchanged(t, delta({RestoreRichTextStateStep{}}), r, RangeTransformError::unsupported_restore);
    auto duplicate = r; duplicate.id = id(20);
    std::array sameEndpoints{r, duplicate};
    assert(prepareTextRangeTransform(t, delta({InsertTextStep{id(1), 0, "x", {}}}), sameEndpoints).error == RangeTransformError::invalid_range);
    auto many = delta(std::vector<RichTextStep>(4097, SetRichTextLayoutStep{}));
    failUnchanged(t, many, r, RangeTransformError::limit);
    auto boundaryText = text(std::string(65535, 'a'));
    const auto boundaryDelta = delta({InsertTextStep{id(1), 65535, "x", {}}});
    const auto originalText = boundaryText;
    std::vector<TextRangeAnchor> boundaryRanges;
    boundaryRanges.reserve(65536);
    for (std::uint32_t i = 0; i < 65535; ++i) {
        const auto base = 100ULL + 3ULL * i;
        boundaryRanges.push_back({id(base), endpoint(base + 1, 1, i, TextRangeAffinity::before),
                                  endpoint(base + 2, 1, i + 1, TextRangeAffinity::before)});
    }
    const auto originalRanges = boundaryRanges;
    assert(validateTextRangeAnchors(boundaryText, boundaryRanges, true) == RangeTransformError::none);
    const auto boundary = prepareTextRangeTransform(boundaryText, boundaryDelta, boundaryRanges);
    assert(boundary.error == RangeTransformError::none && boundary.output &&
           boundary.output->ranges == boundaryRanges && boundaryText == originalText);
    boundaryRanges.push_back({id(500000), endpoint(500001, 1, 0, TextRangeAffinity::before),
                              endpoint(500002, 1, 1, TextRangeAffinity::before)});
    const auto overLimitRanges = boundaryRanges;
    assert(validateTextRangeAnchors(boundaryText, boundaryRanges, true) == RangeTransformError::limit &&
           boundaryText == originalText && boundaryRanges == overLimitRanges);
    const auto rejected = prepareTextRangeTransform(boundaryText, boundaryDelta, boundaryRanges);
    assert(rejected.error == RangeTransformError::limit && !rejected.output &&
           boundaryText == originalText && boundaryRanges == overLimitRanges &&
           std::equal(originalRanges.begin(), originalRanges.end(), boundaryRanges.begin()));
    auto large = text(std::string(8U * 1024U * 1024U + 1, 'a'));
    failUnchanged(large, delta({InsertTextStep{id(1), 0, "x", {}}}), r, RangeTransformError::limit);

    // Two strict groups consume their scan and sort costs cumulatively. The
    // second fits exactly, whereas one less unit rejects without changing the
    // accumulated value, including on arithmetic extremes.
    constexpr std::size_t limit = 2000000;
    std::size_t work = 951436;
    assert(chargeTextRangeValidationWork(32768, 1, 1, true, work, limit));
    assert(chargeTextRangeValidationWork(32767, 1, 1, true, work, limit) && work == limit);
    work = 951437;
    assert(chargeTextRangeValidationWork(32768, 1, 1, true, work, limit));
    const auto beforeReject = work;
    assert(!chargeTextRangeValidationWork(32767, 1, 1, true, work, limit) && work == beforeReject);
    assert(!chargeTextRangeValidationWork(std::numeric_limits<std::size_t>::max(), 1, 1, true, work, limit) &&
           work == beforeReject);
    assert(!chargeTextRangeSortWork(std::numeric_limits<std::size_t>::max(), work, limit) && work == beforeReject);
}
