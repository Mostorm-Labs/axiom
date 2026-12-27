#include "../src/document_variable_frame_text_subtree.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include <cassert>
#include <iostream>

using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace fixture = canvas::interaction::document_variables::test;
namespace {
DesignTarget textTarget(unsigned object, unsigned range) {
    auto target = fixture::target(object, DesignTargetKind::kTextStyle);
    target.text_range_id = fixture::id(range);
    target.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
    return target;
}
FrameTextSubtreeResult calculate(const DesignStateV1& state, const std::vector<ObjectRecord>& records) {
    TextStyleProjectionBudget budget;
    return calculateFrameTextSubtreeValues(state, records, fixture::id(1), budget);
}
}
int main() {
    auto f = fixture::fixture(ResourceId{fixture::id(40)});
    auto outside = f.records[2]; outside.id = fixture::id(7); outside.placement.parent_id = fixture::id(5);
    std::get<RichTextContent>(outside.content).document.paragraphs[0].id = fixture::id(8);
    f.records.push_back(outside);
    auto base = std::get<RichTextContent>(f.records[2].content).document.paragraphs[0].runs[0].style;
    auto light = base; light.font_size = 20;
    auto dark = base; dark.font_size = 26;
    f.state.variables.push_back({fixture::id(30), VariableType::kTextStyle, base});
    f.state.modes[0].values.push_back({fixture::id(30), light});
    f.state.modes[1].values.push_back({fixture::id(30), dark});
    const auto first = textTarget(3, 31), second = textTarget(3, 32), third = textTarget(7, 33);
    f.state.bindings.push_back({fixture::id(34), first, fixture::id(30)});
    f.state.bindings.push_back({fixture::id(35), second, fixture::id(30)});
    f.state.bindings.push_back({fixture::id(36), third, fixture::id(30)});
    f.state.local_overrides.push_back({fixture::id(37), first, light});
    f.state.ranges = {
        {fixture::id(31), {fixture::id(41), fixture::id(6), 0, EndpointAffinity::kBefore}, {fixture::id(42), fixture::id(6), 4, EndpointAffinity::kAfter}},
        {fixture::id(32), {fixture::id(43), fixture::id(6), 4, EndpointAffinity::kBefore}, {fixture::id(44), fixture::id(6), 8, EndpointAffinity::kAfter}},
        {fixture::id(33), {fixture::id(45), fixture::id(8), 0, EndpointAffinity::kBefore}, {fixture::id(46), fixture::id(8), 4, EndpointAffinity::kAfter}}};
    const auto original = f.records;
    const auto old = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(old.error == FrameSubtreeError::unsupported && !old.entries);
    auto result = calculate(f.state, f.records);
    assert(result.error == FrameSubtreeError::none && result.values && result.values->frames.size() == 2);
    assert(result.values->textObjects == std::vector<ObjectId>({fixture::id(3), fixture::id(7)}));
    assert(result.values->frames[0].values.gap == 12 && result.values->frames[0].values.left == 0);
    assert(f.records == original);
    std::cout << "[pure] complete five-field Frame values; text object coverage includes an outside object" << std::endl;
    f.state.active_mode_id = fixture::id(22);
    result = calculate(f.state, f.records);
    assert(result.values && result.values->frames[0].values.gap == 12 && result.values->frames[0].values.left == 0 &&
           result.values->frames[0].values.top == 24);
    f.state.local_overrides.clear(); result = calculate(f.state, f.records);
    assert(result.values && result.values->frames[0].values.gap == 24 && result.values->frames[0].values.left == 24);
    std::cout << "[pure] spacing theme, equal/zero override and clearing" << std::endl;
    auto missing = f.state; missing.ranges.pop_back(); result = calculate(missing, f.records);
    assert(result.error == FrameSubtreeError::unsupported && !result.values);
    auto orphan = f.state; orphan.ranges.push_back({fixture::id(50), {fixture::id(51), fixture::id(6), 0, EndpointAffinity::kBefore},
        {fixture::id(52), fixture::id(6), 1, EndpointAffinity::kAfter}});
    result = calculate(orphan, f.records); assert(result.error == FrameSubtreeError::invalid_graph && !result.values);
    auto badContainer = f.state; badContainer.bindings[5].target.text_container = TextContainer{TextContainerKind::kShapeLabel, {}, {}};
    result = calculate(badContainer, f.records); assert(result.error == FrameSubtreeError::unsupported && !result.values);
    auto conflict = f.state; conflict.bindings[6].target.text_range_id = fixture::id(31);
    result = calculate(conflict, f.records); assert(result.error == FrameSubtreeError::unsupported && !result.values);
    auto badEndpoint = f.state; badEndpoint.ranges[0].start.affinity = EndpointAffinity::kInvalid;
    result = calculate(badEndpoint, f.records); assert(result.error == FrameSubtreeError::invalid_graph && !result.values);
    auto unsupported = f.state; unsupported.bindings[5].target.kind = DesignTargetKind::kFillColor;
    result = calculate(unsupported, f.records); assert(result.error == FrameSubtreeError::unsupported && !result.values);
    auto instances = f.records; instances[3].kind = ObjectKind::kComponentInstance; instances[3].content = ComponentInstanceContentV1{};
    result = calculate(f.state, instances); assert(result.error == FrameSubtreeError::unsupported && !result.values);
    auto duplicate = f.records; duplicate.push_back(duplicate.front());
    result = calculate(f.state, duplicate); assert(result.error == FrameSubtreeError::invalid_graph && !result.values);
    TextStyleProjectionBudget budget;
    assert(calculateFrameTextSubtreeValues(f.state, f.records, fixture::id(1), budget).values);
    assert(budget.targets == 256 && budget.bytes < 64U * 1024U * 1024U && budget.work < 2000000);
    const auto usedBytes = 64U * 1024U * 1024U - budget.bytes;
    const auto usedWork = 2000000 - budget.work;
    TextStyleProjectionBudget exact{256, usedBytes, usedWork};
    assert(calculateFrameTextSubtreeValues(f.state, f.records, fixture::id(1), exact).values);
    assert(!calculateFrameTextSubtreeValues(f.state, f.records, fixture::id(1), exact).values);
    TextStyleProjectionBudget shortBytes{256, usedBytes - 1, usedWork};
    result = calculateFrameTextSubtreeValues(f.state, f.records, fixture::id(1), shortBytes);
    assert(result.error == FrameSubtreeError::limit && !result.values);
    TextStyleProjectionBudget shortWork{256, usedBytes, usedWork - 1};
    result = calculateFrameTextSubtreeValues(f.state, f.records, fixture::id(1), shortWork);
    assert(result.error == FrameSubtreeError::limit && !result.values && f.records == original);
    std::cout << "[pure] syntax, coverage list and shared budget; font/anchor geometry requires scope measurement" << std::endl;
}
