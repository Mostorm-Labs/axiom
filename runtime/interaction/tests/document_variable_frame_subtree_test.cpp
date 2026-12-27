#include "../src/document_variable_frame_subtree.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace fixture = canvas::interaction::document_variables::test;

namespace {
const FrameValues& values(const FrameSubtreeResult& result, ObjectId id) {
    assert(result.error == FrameSubtreeError::none && result.entries);
    for (const auto& entry : *result.entries) if (entry.id == id) return entry.values;
    std::abort();
}
}
int main() {
    const auto fonts = canvas::semantic::internal::managedFonts(); assert(!fonts.empty());
    auto f = fixture::fixture(fonts.front().entry.resource_id);
    const auto recordsBefore = f.records;
    auto initial = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(initial.entries && initial.entries->size() == 2);
    const auto& light = values(initial, fixture::id(1));
    assert(light.gap == 12 && light.left == 0 && light.top == 12 && light.right == 12 && light.bottom == 12);
    const auto& nested = values(initial, fixture::id(2));
    assert(nested.gap == 5 && nested.left == 1 && nested.top == 2 && nested.right == 3 && nested.bottom == 4);
    std::cout << "[pure] five fields and complete nested subtree: passed" << std::endl;
    f.state.active_mode_id = fixture::id(22);
    auto switched = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    const auto& dark = values(switched, fixture::id(1));
    assert(dark.gap == 12 && dark.left == 0 && dark.top == 24 && dark.right == 24 && dark.bottom == 24);
    assert(f.records == recordsBefore);
    std::cout << "[pure] theme switch with equal and zero overrides, unchanged text/geometry: passed" << std::endl;
    const auto other = calculateFrameSubtreeValues(f.state, f.records, fixture::id(5));
    const auto& independent = values(other, fixture::id(5));
    assert(other.entries->size() == 1 && independent.gap == 5 && independent.left == 1 && independent.bottom == 4);
    f.state.local_overrides.clear();
    auto cleared = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    const auto& inherited = values(cleared, fixture::id(1));
    assert(inherited.gap == 24 && inherited.left == 24 && inherited.top == 24 && inherited.right == 24 && inherited.bottom == 24);
    std::cout << "[pure] clear restores inheritance and unrelated Frame stays unchanged: passed" << std::endl;
    f.state.modes[1].values.clear();
    assert(values(calculateFrameSubtreeValues(f.state, f.records, fixture::id(1)), fixture::id(1)).gap == 8);
    f.state.bindings[3].variable_id = fixture::id(99);
    auto failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(failed.error == FrameSubtreeError::invalid_value && failed.reason == FrameValueError::invalid_binding && !failed.entries);
    f.state.bindings[3].variable_id = fixture::id(20);
    f.state.local_overrides = {{fixture::id(28), fixture::target(1, DesignTargetKind::kFramePaddingBottom), -1.0}};
    failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(failed.error == FrameSubtreeError::invalid_value && failed.reason == FrameValueError::invalid_value && !failed.entries);
    f.state.local_overrides.clear();
    f.state.bindings.push_back({fixture::id(30), fixture::target(1, DesignTargetKind::kFrameGap), fixture::id(20)});
    failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(failed.error == FrameSubtreeError::invalid_value && failed.reason == FrameValueError::invalid_binding && !failed.entries);
    f.state.bindings.pop_back();
    f.state.bindings[0].target.instance_source = SourcePath{};
    failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(failed.error == FrameSubtreeError::unsupported && !failed.entries);
    f.state.bindings[0].target.instance_source.reset();
    auto duplicate = f.records; duplicate.push_back(duplicate.front());
    failed = calculateFrameSubtreeValues(f.state, duplicate, fixture::id(1));
    assert(failed.error == FrameSubtreeError::invalid_graph && !failed.entries);
    auto component = f.records;
    component.back().kind = ObjectKind::kComponentInstance;
    component.back().content = ComponentInstanceContentV1{};
    failed = calculateFrameSubtreeValues(f.state, component, fixture::id(1));
    assert(failed.error == FrameSubtreeError::unsupported && !failed.entries);
    failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(99));
    assert(failed.error == FrameSubtreeError::invalid_graph && !failed.entries);
    f.state.active_mode_id = fixture::id(99);
    failed = calculateFrameSubtreeValues(f.state, f.records, fixture::id(1));
    assert(failed.error == FrameSubtreeError::invalid_value && failed.reason == FrameValueError::invalid_mode && !failed.entries);
    std::cout << "[pure] fallback, invalid bindings/values/mode, duplicate IDs and unsupported instances: passed" << std::endl;
}
