#include "canvas/text/text_layout.hpp"
#include <cassert>
#include <cmath>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include "canvas/scene/bounds_system.hpp"

using namespace canvas;
std::vector<std::uint8_t> load(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
semantic::RichTextContent content(std::string value, semantic::ResourceId font) {
    semantic::TextStyle style{font, 16, 400, false, false, {0,0,0,1}};
    return {{{semantic::Paragraph{foundation::ObjectId::fromUint64(10),
         {semantic::ParagraphAlignment::kLeft, 1.0, 0, 0}, {{std::move(value), style}}}}}};
}
void shapeLabelLayoutReuse() {
    runtime::MemoryResourceProvider resources;
    text::RichTextLayoutService layout(resources, {128, 1});
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(700)};
    layout.registerFont({font, std::string(text::kRobotoSha256), 0});
    resources.publish(font.value, load(G47_LATIN_FONT));
    const auto id = foundation::ObjectId::fromUint64(90);
    semantic::ShapeContent shape{1, 120, 42};
    const auto empty = layout.resolveShape(id, shape, {});
    assert(empty && empty->shapeLabel && !empty->placeholder && empty->runs.empty());
    assert(empty->context.width == 104 && empty->context.height == 26);
    assert(layout.metrics().objectLayouts == 0);
    const auto prompt = layout.resolveShape(id, shape, {}, true);
    assert(prompt->placeholder && !prompt->runs.empty());
    assert(layout.resolveShape(id, shape, {})->digest == empty->digest);

    shape.label = content("one two three four five six seven eight nine ten", font);
    const auto clipped = layout.resolveShape(id, shape, {});
    assert(clipped->overflow && clipped->lines.size() == 1);
    const auto before = layout.metrics();
    const auto natural = layout.resolveShapeNatural(id, *shape.label, shape, {});
    assert(natural->lines.size() > clipped->lines.size());
    assert(layout.resolveShape(id, shape, {})->digest == clipped->digest);
    assert(layout.metrics().objectLayouts == before.objectLayouts);
    assert(layout.metrics().paragraphLayouts == before.paragraphLayouts);

    // Measuring another draft must not move a hidden caret below the last
    // visible line when we return to the cached, clipped label.
    (void)layout.resolveShapeNatural(id, content("Draft", font), shape, {});
    semantic::ObjectRecord record;
    record.id = id;
    record.kind = semantic::ObjectKind::kShape;
    record.kind_version = 3;
    record.content = shape;
    const auto caret = layout.shapeEditingGeometry(record, 48, 0);
    assert(caret.available && caret.layoutIdentity == clipped->digest);
    assert(std::abs(caret.caret.bottom - clipped->lines.back().bounds.bottom) < 0.01F);

    shape.width = 560;
    const auto wide = layout.resolveShape(id, shape, {});
    assert(!wide->overflow && wide->lines.size() == 1 && wide->digest != clipped->digest);
    shape.label = content("Edited", font);
    const auto edited = layout.resolveShape(id, shape, {});
    assert(!edited->runs.empty() && edited->contentDigest != wide->contentDigest);
    resources.markMissing(font.value);
    assert(!layout.resolveShape(id, shape, {})->diagnostics.empty());
    resources.publish(font.value, load(G47_LATIN_FONT));
    const auto restored = layout.resolveShape(id, shape, {});
    assert(restored->diagnostics.empty() && !restored->runs.empty());
    assert(restored->fonts.front().generation != edited->fonts.front().generation);
}
int main() {
    shapeLabelLayoutReuse();
    runtime::MemoryResourceProvider resources;
    text::RichTextLayoutService layout(resources, {128, 1});
    const semantic::ResourceId latin{foundation::ObjectId::fromUint64(700)};
    const semantic::ResourceId cjk{foundation::ObjectId::fromUint64(701)};
    const semantic::ResourceId latinWithCjk{foundation::ObjectId::fromUint64(702)};
    layout.registerFont({latin, std::string(text::kRobotoSha256), 0});
    layout.registerFont({cjk, std::string(text::kNotoSha256), 0});
    layout.registerFont({latinWithCjk, std::string(text::kRobotoSha256), 0, cjk});
    const auto id = foundation::ObjectId::fromUint64(1);
    auto input = content("Canvas A9", latin);
    const auto missing = layout.resolve(id, input);
    assert(!missing->diagnostics.empty() && missing->runs.empty());
    resources.publish(latin.value, load(G47_LATIN_FONT));
    resources.publish(latinWithCjk.value, load(G47_LATIN_FONT));
    const std::string overlayText="A long temporary label with enough words to wrap over several lines and be truncated cleanly at the final line without losing its readable beginning.";
    const auto overlay=layout.resolveTemporaryOverlayLabel(overlayText,100);
    assert(overlay && overlay->diagnostics.empty() && overlay->lines.size()==3 && overlay->overflow);
    assert(!overlay->runs.empty() && overlay->localBounds.right<=100.5F);
    assert(layout.resolveTemporaryOverlayLabel(overlayText,100)==overlay);
    const auto narrower=layout.resolveTemporaryOverlayLabel(overlayText,70);
    assert(narrower->lines.size()==3 && narrower->overflow && narrower->localBounds.right<=70.5F);
    const auto latinOnly = layout.resolve(id, content("Canvas A9", latinWithCjk));
    assert(latinOnly->diagnostics.empty() && !latinOnly->runs.empty());
    const auto mixedWithFallback = content("Canvas \xe6\x98\xaf", latinWithCjk);
    const auto fallbackPending = layout.resolve(id, mixedWithFallback);
    assert(std::find(fallbackPending->diagnostics.begin(), fallbackPending->diagnostics.end(),
                     "font-resource-missing") != fallbackPending->diagnostics.end());
    resources.publish(cjk.value, load(G47_CJK_FONT));
    const auto mixedReady = layout.resolve(id, mixedWithFallback);
    assert(mixedReady->diagnostics.empty());
    assert(std::any_of(mixedReady->runs.begin(), mixedReady->runs.end(), [&](const auto& run) {
        return mixedReady->fonts[run.font].resourceId == cjk;
    }));
    const auto ready = layout.resolve(id, input);
    if (ready->runs.empty() || !ready->diagnostics.empty() || ready->localBounds.bottom <= 1) {
        std::cerr << "G47-LAYOUT-001: ready exact font did not produce shaped layout\n";
        for (const auto& d : ready->diagnostics) std::cerr << d << '\n';
        return 1;
    }
    assert(layout.resolve(id, input) == ready);
    const auto geometry=layout.editingGeometry(id,input,0,2);
    assert(geometry.available && !geometry.selection.empty());
    const auto caretEnd=layout.editingGeometry(id,input,9,0);
    assert(caretEnd.available && caretEnd.caret.left>geometry.caret.left);
    const auto hit=layout.editingGeometry(id,input,0,0,foundation::WorldPoint{caretEnd.caret.left,caretEnd.caret.top+2});
    assert(hit.available && hit.hit && *hit.hit<=9);
    semantic::StickyContent sticky{120.0, 48.0};
    auto stickyText = content("one two three four five six seven eight nine ten", latin);
    const auto stickyPaint = layout.resolveStickyLabel(foundation::ObjectId::fromUint64(77),
                                                       stickyText, sticky, false);
    const auto stickyCaret = layout.stickyEditingGeometry(
        foundation::ObjectId::fromUint64(77), stickyText, sticky, 48, 0);
    assert(stickyPaint->overflow);
    assert(stickyCaret.available);
    assert(stickyCaret.caret.left >= 12.0F && stickyCaret.caret.right <= 108.0F);
    assert(stickyCaret.caret.top >= 12.0F && stickyCaret.caret.bottom <= 36.0F);
    // A caret beyond the ellipsis belongs to the last painted line, even
    // when one long paragraph wraps to many lines inside the note.
    const semantic::StickyContent wrappedNote{140, 100};
    auto overflowText = content(std::string(150, 'W'), latin);
    const auto overflowId = foundation::ObjectId::fromUint64(80);
    const auto visible = layout.resolveStickyLabel(overflowId, overflowText, wrappedNote, false);
    assert(visible->overflow && visible->lines.size() > 1);
    const auto hiddenEnd = layout.stickyEditingGeometry(overflowId, overflowText, wrappedNote, 150, 0);
    const auto& last = visible->lines.back().bounds;
    assert(hiddenEnd.available && std::abs(hiddenEnd.caret.top - last.top) < 0.01F);
    assert(std::abs(hiddenEnd.caret.bottom - last.bottom) < 0.01F);
    assert(std::abs(hiddenEnd.caret.left - std::min(last.right, 127.0F)) < 0.01F);
    const auto firstLine = layout.stickyEditingGeometry(overflowId, overflowText, wrappedNote, 1, 0);
    assert(firstLine.available && firstLine.caret.bottom <= hiddenEnd.caret.top + 0.01F);
    // Replacing the empty note's prompt with the same text must not move
    // the glyphs or the insertion line, even with custom paragraph metrics.
    const auto noteId = foundation::ObjectId::fromUint64(78);
    const semantic::StickyContent note{240, 160};
    auto emptyNote = content("", latin);
    auto& first = emptyNote.document.paragraphs.front();
    first.style = {semantic::ParagraphAlignment::kCenter, 1.4, 3, 0};
    first.runs.front().style.font_size = 22;
    const auto prompt = layout.resolveStickyLabel(noteId, emptyNote, note, true);
    auto entered = emptyNote;
    entered.document.paragraphs.front().runs.front().text = "Type text...";
    const auto typed = layout.resolveStickyLabel(noteId, entered, note, true);
    assert(prompt->placeholder && !typed->placeholder && prompt->lines.size() == 1);
    assert(!prompt->runs.empty() && !typed->runs.empty());
    assert(prompt->runs.front().positions == typed->runs.front().positions);
    const auto promptCaret = layout.stickyEditingGeometry(noteId, emptyNote, note, 0, 0,
                                                           foundation::WorldPoint{100, 30});
    const auto typedCaret = layout.stickyEditingGeometry(noteId, entered, note, 0, 0);
    assert(promptCaret.available && promptCaret.hit == 0 && typedCaret.available);
    assert(std::abs(promptCaret.caret.left - typedCaret.caret.left) < 0.01F);
    assert(std::abs(promptCaret.caret.top - typedCaret.caret.top) < 0.01F);
    assert(std::abs(promptCaret.caret.bottom - typedCaret.caret.bottom) < 0.01F);
    const auto cjkPrompt = layout.stickyEditingGeometry(noteId, content("", cjk), note, 0, 0);
    assert(cjkPrompt.available && cjkPrompt.diagnostics.empty());
    auto blankLines = emptyNote;
    blankLines.document.paragraphs.push_back(first);
    blankLines.document.paragraphs.back().id = foundation::ObjectId::fromUint64(79);
    assert(!layout.resolveStickyLabel(noteId, blankLines, note, true)->placeholder);
    auto label = content("A", latin);
    label.document.paragraphs.push_back(content("", latin).document.paragraphs.front());
    auto& nextLine = label.document.paragraphs.back();
    nextLine.id = foundation::ObjectId::fromUint64(82);
    semantic::ObjectRecord shape;
    shape.id = foundation::ObjectId::fromUint64(83);
    shape.kind = semantic::ObjectKind::kShape;
    shape.kind_version = 3;
    using Alignment = semantic::ParagraphAlignment;
    struct CaretCase { Alignment alignment; bool bulleted; float x; };
    // The 200-unit rectangle has 8 units of padding per side and a 24-unit list indent.
    constexpr CaretCase cases[] = {{Alignment::kLeft, false, 8}, {Alignment::kCenter, false, 100},
        {Alignment::kRight, false, 192}, {Alignment::kJustify, false, 8},
        {Alignment::kLeft, true, 32}, {Alignment::kCenter, true, 112}, {Alignment::kRight, true, 192}};
    for (const auto& test : cases) {
        nextLine.style.alignment = test.alignment;
        nextLine.style.bulleted = test.bulleted;
        shape.content = semantic::ShapeContent{1, 200, 120, label};
        const auto newline = layout.shapeEditingGeometry(shape, 2, 0);
        assert(newline.available && std::abs(newline.caret.left - test.x) < 0.01F);
    }
    // A label consisting of two blank paragraphs still has two insertion positions.
    label.document.paragraphs.front().runs.front().text.clear();
    shape.content = semantic::ShapeContent{1, 200, 120, label};
    const auto blanks = layout.resolveShape(shape.id, std::get<semantic::ShapeContent>(shape.content), {}, true);
    assert(!blanks->placeholder);
    const auto firstBlank = layout.shapeEditingGeometry(shape, 0, 0);
    const auto secondBlank = layout.shapeEditingGeometry(shape, 1, 0);
    assert(firstBlank.available && secondBlank.available && secondBlank.caret.top > firstBlank.caret.top);
    assert(std::abs(firstBlank.caret.left - 8) < 0.01F && std::abs(secondBlank.caret.left - 192) < 0.01F);
    // A split at the end stores an empty run list. The editing projection
    // carries a typing font, and both must make room for the same blank line.
    auto stored = content("A", latin);
    auto editing = stored;
    for (unsigned n = 0; n < 2; ++n) {
        auto blank = content("", latin).document.paragraphs.front();
        blank.id = foundation::ObjectId::fromUint64(86 + n);
        editing.document.paragraphs.push_back(blank);
        blank.runs.clear();
        stored.document.paragraphs.push_back(blank);
    }
    const semantic::ShapeContent triangle{3, 260, 168};
    const auto storedLayout = layout.resolveShapeNatural(shape.id, stored, triangle, {});
    const auto editingLayout = layout.resolveShapeNatural(shape.id, editing, triangle, {});
    assert(std::abs(storedLayout->localBounds.bottom - editingLayout->localBounds.bottom) < 0.01F);
    const auto breaks=layout.graphemeBoundaries(u"A\u0301\U0001F600B");
    assert((breaks==std::vector<std::uint32_t>{0,2,4,5}));

    // Object-local widths must not change another object or the legacy context.
    auto fixedNarrow=content("Canvas Canvas Canvas Canvas",latin);
    fixedNarrow.layout=semantic::RichTextLayout{50};
    auto fixedWide=fixedNarrow;fixedWide.layout->wrap_width=400;
    const auto small=layout.resolve(foundation::ObjectId::fromUint64(20),fixedNarrow);
    const auto large=layout.resolve(foundation::ObjectId::fromUint64(21),fixedWide);
    assert(small->diagnostics.empty() && large->diagnostics.empty());
    assert(small->lines.size()>large->lines.size());
    assert(layout.resolve(id,input)==ready);
    assert(layout.resolve(foundation::ObjectId::fromUint64(20),fixedNarrow)==small);
    assert(layout.resolve(foundation::ObjectId::fromUint64(21),fixedWide)==large);
    assert(small->digest!=large->digest);

    const auto narrow = layout.resolve(id, content("iiii", latin));
    const auto wide = layout.resolve(id, content("WWWW", latin));
    assert(wide->localBounds.right > narrow->localBounds.right);
    semantic::ObjectRecord object{};
    object.id=id; object.kind=semantic::ObjectKind::kRichText; object.content=content("WWWW",latin);
    const auto derivedBounds=computeBounds(object,wide.get());
    if (derivedBounds.geometry != wide->localBounds) {
        std::cerr << "G47-SCENE-003 RED: Scene has not consumed the layout snapshot\n";
        return 1;
    }
    text::RichTextLayoutService replay(resources, {128, 1});
    replay.registerFont({latin, std::string(text::kRobotoSha256), 0});
    replay.registerFont({cjk, std::string(text::kNotoSha256), 0});
    assert(replay.resolve(id, input)->digest == ready->digest);
    input.document.paragraphs[0].runs[0].style.weight = 700;
    const auto unavailableFace = layout.resolve(id, input);
    assert(!unavailableFace->diagnostics.empty() && unavailableFace->runs.empty());
    input.document.paragraphs[0].runs[0].style.weight = 400;
    input.document.paragraphs[0].runs[0].style.italic = true;
    assert(layout.resolve(id, input)->runs.empty());
    input = content("Canvas \xe6\x98\xaf A\xcc\x81", latin);
    input.document.paragraphs[0].runs = {{"Canvas ", input.document.paragraphs[0].runs[0].style},
        {"\xe6\x98\xaf", semantic::TextStyle{cjk,16,400,false,false,{0,0,0,1}}},
        {" A\xcc\x81", semantic::TextStyle{latin,16,400,false,false,{0,0,0,1}}}};
    const auto mixed = layout.resolve(id, input);
    assert(mixed->diagnostics.empty() && mixed->runs.size() >= 3);
    assert(!mixed->lines.empty() && !mixed->runs[0].utf8Clusters.empty());
    input.document.paragraphs[0].runs[0].style.underline = true;
    const auto decorated = layout.resolve(id, input);
    assert(decorated->diagnostics.empty());
    assert(!decorated->decorations.empty());
    auto workload = content("Canvas 0 A\xcc\x81", latin);
    workload.document.paragraphs[0].style.line_height = 1.2;
    auto underlined = workload.document.paragraphs[0].runs[0].style;
    underlined.underline = true;
    workload.document.paragraphs[0].runs[0].text += " ";
    workload.document.paragraphs[0].runs.push_back({"\xe6\x98\xaf", semantic::TextStyle{cjk,16,400,false,false,{0,0,0,1}}});
    workload.document.paragraphs[0].runs.push_back({" underline", underlined});
    const auto wrapped = layout.resolve(id, workload);
    if (!wrapped->diagnostics.empty()) {
        for (const auto& d : wrapped->diagnostics) std::cerr << d << '\n';
        return 1;
    }
    auto paragraph2 = input.document.paragraphs[0];
    paragraph2.id = foundation::ObjectId::fromUint64(11);
    input.document.paragraphs.push_back(paragraph2);
    (void)layout.resolve(id, input);
    const auto before = layout.metrics();
    input.document.paragraphs[0].runs[0].text += "!";
    (void)layout.resolve(id, input);
    assert(layout.metrics().paragraphLayouts == before.paragraphLayouts + 1);
    assert(layout.metrics().paragraphCacheHits > before.paragraphCacheHits);
    resources.markMissing(latin.value);
    assert(!layout.resolve(id, input)->diagnostics.empty());
    // Corrupt resources must never become an implicit platform font. Test both
    // a byte-integrity failure and valid identity for undecodable font bytes.
    const semantic::ResourceId corrupt{foundation::ObjectId::fromUint64(702)};
    layout.registerFont({corrupt, std::string(text::kRobotoSha256), 0});
    resources.publish(corrupt.value, {0,1,2,3});
    const auto badHash = layout.resolve(id, content("A", corrupt));
    assert(badHash->runs.empty());
    assert(std::find(badHash->diagnostics.begin(), badHash->diagnostics.end(),
                     "font-integrity-failed") != badHash->diagnostics.end());
    layout.registerFont({corrupt,
        "054edec1d0211f624fed0cbca9d4f9400b0e491c43742af2c5b0abebf0c990d8", 0});
    const auto badFont = layout.resolve(id, content("A", corrupt));
    assert(badFont->runs.empty());
    assert(std::find(badFont->diagnostics.begin(), badFont->diagnostics.end(),
                     "font-exact-face-unavailable") != badFont->diagnostics.end());
    resources.publish(latin.value, load(G47_LATIN_FONT));
    const auto emoji = layout.resolve(id, content("\xf0\x9f\xa7\xaa", latin));
    assert(std::find(emoji->diagnostics.begin(), emoji->diagnostics.end(),
                     "font-glyph-unavailable") != emoji->diagnostics.end());
    // The pinned Noto variable face must preserve the requested weight rather
    // than substitute the nearest named style or synthesize it.
    for (const std::uint32_t weight : {100U, 450U, 900U}) {
        auto exact = content("\xe6\x98\xaf", cjk);
        exact.document.paragraphs[0].runs[0].style.weight = weight;
        const auto shaped = layout.resolve(id, exact);
        assert(shaped->diagnostics.empty() && !shaped->runs.empty());
        assert(shaped->fonts[0].weight == weight);
        assert(replay.resolve(id, exact)->digest == shaped->digest);
    }
    auto outside = content("\xe6\x98\xaf", cjk);
    outside.document.paragraphs[0].runs[0].style.weight = 1000;
    assert(layout.resolve(id, outside)->runs.empty());
    std::cout << "G47 corrupt-font/unavailable-emoji/exact-variable-weight PASS\n";
    std::cout << "G47 layout/font/resource/paragraph-locality PASS\n";
}
