#include "../src/document_variable_text_style_projection.hpp"
#include "rich_text_state_plan.hpp"
#include <cassert>
#include <cstdint>

using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
TextStyle style(double size) { TextStyle s; s.font_resource_id = ResourceId{id(19)}; s.font_size = size; s.weight = 400; return s; }
TextStyleProjectionResult project(const DesignStateV1& state, const ObjectRecord& object) {
    TextStyleProjectionBudget budget;
    return resolveTextStyleProjection(state, object, budget);
}
}
int main() {
    const auto base = style(12), light = style(16), dark = style(24), local = style(20);
    ObjectRecord object; object.id = id(1); object.kind = ObjectKind::kRichText; object.kind_version = 3;
    RichTextContent content;
    Paragraph a; a.id = id(2); a.style.alignment = ParagraphAlignment::kLeft; a.style.line_height = 1;
    a.runs.push_back({"a\xc3\xa9", base}); a.runs.push_back({"\xf0\x9f\x99\x82\xe4\xb8\xad" "z", base});
    Paragraph b; b.id = id(3); b.style = a.style; b.runs.push_back({"b\xc3\x98" "c", base});
    Paragraph c; c.id = id(4); c.style = a.style; c.runs.push_back({"unrelated", base});
    content.document.paragraphs = {a, b, c}; object.content = content;
    const auto original = object;
    DesignTarget target; target.object_id = object.id; target.kind = DesignTargetKind::kTextStyle;
    target.text_range_id = id(5); target.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
    auto adjacent = target; adjacent.text_range_id = id(6);
    DesignStateV1 state; state.variables = {{id(7), VariableType::kTextStyle, base}, {id(8), VariableType::kTextStyle, local}};
    state.bindings = {{id(9), target, id(7)}, {id(10), adjacent, id(8)}};
    state.ranges = {{id(5), {id(11), id(2), 1, EndpointAffinity::kBefore}, {id(12), id(3), 1, EndpointAffinity::kAfter}},
                    {id(6), {id(13), id(3), 1, EndpointAffinity::kBefore}, {id(14), id(3), 3, EndpointAffinity::kAfter}}};
    state.modes = {{id(15), {{id(7), light}}}, {id(16), {{id(7), dark}}}}; state.active_mode_id = id(15);
    auto result = project(state, object);
    assert(result.error == ObjectValueError::none && result.content && object == original);
    // Differential oracle: the exact existing semantic planner, applied to the
    // same UTF-8 text with the same two nonoverlapping multi-paragraph ranges.
    RichTextDelta first; first.delta_version = 1;
    first.steps.push_back(SetInlineStyleStep{id(2), 1, 4, light});
    first.steps.push_back(SetInlineStyleStep{id(3), 0, 1, light});
    RichTextContent expected;
    assert(semantic::internal::prepareRichTextDeltaState(content, first, &expected).ok());
    RichTextDelta second; second.delta_version = 1; second.steps.push_back(SetInlineStyleStep{id(3), 1, 2, local});
    RichTextContent expectedAgain;
    assert(semantic::internal::prepareRichTextDeltaState(expected, second, &expectedAgain).ok());
    assert(*result.content == expectedAgain && result.content->document.paragraphs[2] == c);
    auto boundary = state; boundary.ranges[0].start.scalar_offset = 5;
    const auto boundaryResult = project(boundary, object);
    assert(boundaryResult.content && boundaryResult.content->document.paragraphs[0] == a);
    state.local_overrides.push_back({id(17), target, light});
    state.active_mode_id = id(16);
    result = project(state, object); assert(result.content && *result.content == expectedAgain);
    state.local_overrides.clear(); result = project(state, object);
    assert(result.content && result.content->document.paragraphs[0].runs[1].style == dark);
    auto unrelated = object; unrelated.id = id(18);
    const auto unchanged = project(state, unrelated);
    assert(unchanged.error == ObjectValueError::none && unchanged.content && *unchanged.content == content);
    auto missing = state; missing.ranges.clear(); result = project(missing, object);
    assert(result.error == ObjectValueError::invalid_anchor && !result.content);
    auto invalid = state; invalid.ranges[0].end.scalar_offset = 100; result = project(invalid, object);
    assert(result.error == ObjectValueError::invalid_anchor && !result.content);
    auto overlap = state; overlap.ranges[1].start.scalar_offset = 0; result = project(overlap, object);
    assert(result.error == ObjectValueError::overlapping_range && !result.content);
    auto malformed = object; std::get<RichTextContent>(malformed.content).document.paragraphs[0].runs[0].text = "\xc0\x80";
    result = project(state, malformed); assert(result.error == ObjectValueError::invalid_anchor && !result.content);
    auto tooMany = state;
    for (unsigned i = 0; i < 256; ++i) {
        auto extra = target; extra.text_range_id = id(1000 + i);
        tooMany.bindings.push_back({id(2000 + i), extra, id(7)});
    }
    result = project(tooMany, object); assert(result.error == ObjectValueError::invalid_target && !result.content);
    TextStyleProjectionBudget budget;
    assert(resolveTextStyleProjection(state, object, budget).content);
    const auto targetsUsed = 256 - budget.targets;
    const auto bytesUsed = 64U * 1024U * 1024U - budget.bytes;
    const auto workUsed = 2000000 - budget.work;
    TextStyleProjectionBudget exact{targetsUsed, bytesUsed, workUsed};
    assert(resolveTextStyleProjection(state, object, exact).content);
    assert(!resolveTextStyleProjection(state, object, exact).content);
    TextStyleProjectionBudget shortBytes{targetsUsed, bytesUsed - 1, workUsed};
    result = resolveTextStyleProjection(state, object, shortBytes);
    assert(result.error == ObjectValueError::invalid_target && !result.content);
    TextStyleProjectionBudget shortWork{targetsUsed, bytesUsed, workUsed - 1};
    result = resolveTextStyleProjection(state, object, shortWork);
    assert(result.error == ObjectValueError::invalid_target && !result.content);
    assert(object == original);
}
