// Pure calculation over W18 expansion results. These inputs are test data and
// do not prove an owner, a byte budget, cross-domain admission or freshness.
#include "../src/document_variable_instance_colors.hpp"
#include "detach_fixture.hpp"

#include <cassert>
#include <limits>
#include <utility>

using namespace canvas::semantic;
using namespace canvas::semantic::test;
using namespace canvas::interaction::document_variables;

namespace {
const ColorValue red{1, 0, 0, 1}, blue{0, 0, 1, 1}, green{0, 1, 0, 1};

DesignTarget colorTarget(ObjectId object, std::optional<SourcePath> path = {}) {
    DesignTarget target;
    target.object_id = object;
    target.instance_source = std::move(path);
    target.kind = DesignTargetKind::kFillColor;
    return target;
}
PropertyValue fill(ColorValue color) { return FillStyleValue{SolidFill{color}}; }
InstanceOverride colorOverride(unsigned id, ObjectId object, const SourcePath& path, ColorValue value) {
    InstanceOverride result;
    result.override_id = detachId(id);
    result.action = InstanceOverrideAction::kSetValue;
    result.target = colorTarget(object, path);
    result.value = DesignValue{value};
    return result;
}
InstanceOverride wholeOverride(unsigned id, ObjectId object, const SourcePath& path, FillStyleValue value) {
    auto result = colorOverride(id, object, path, red);
    result.target->kind = DesignTargetKind::kProperty;
    result.target->property_field_id = 0x100U;
    result.value = PropertyValue{std::move(value)};
    return result;
}
void theme(DesignStateV1& state, ObjectId source) {
    state.variables = {{detachId(200), VariableType::kColor, red}};
    state.modes = {{detachId(201), {{detachId(200), blue}}}, {detachId(202), {{detachId(200), green}}}};
    state.active_mode_id = detachId(201);
    state.bindings = {{detachId(203), colorTarget(source), detachId(200)}};
}
InstanceColorResult calculate(const DesignStateV1& state, const std::vector<ObjectRecord>& live,
                              ObjectId root, const SourcePath& path, ObjectId materialized) {
    const auto expansion = expandComponentCandidate(state, live, root);
    assert(expansion.issue == ComponentExpansionIssue::kNeedsResolution);
    return calculateInstanceFillColor(state, live, expansion, root, path, materialized);
}
void expectColor(const InstanceColorResult& result, ColorValue color, Source source) {
    assert(result.error == InstanceColorError::none && result.value);
    const auto* solid = std::get_if<SolidFill>(&result.value->fill);
    assert(solid && solid->color == color && result.value->source == source);
}
void expectError(const InstanceColorResult& result, InstanceColorError error) {
    assert(result.error == error && !result.value);
}
} // namespace

int main() {
    auto f = ordinaryDetachFixture();
    const SourcePath path{{f.definition, f.sourceChild}};
    f.before.definitions[0].source_objects[1].properties.entries = {{0x100U, fill(red)}};
    theme(f.before, f.sourceChild);
    auto& first = std::get<ComponentInstanceContentV1>(f.beforeLive[0].content);
    first.overrides.push_back(colorOverride(204, f.instance, path, blue));
    expectColor(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), blue, Source::override_value);
    expectColor(calculate(f.before, f.beforeLive, f.sibling, path, detachId(112)), blue, Source::mode);
    f.before.active_mode_id = detachId(202);
    expectColor(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), blue, Source::override_value);
    expectColor(calculate(f.before, f.beforeLive, f.sibling, path, detachId(112)), green, Source::mode);
    first.overrides.clear();
    expectColor(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), green, Source::mode);
    f.before.modes[1].values.clear();
    expectColor(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), red, Source::variable_default);
    f.before.modes[1].values = {{detachId(200), green}};
    f.before.local_overrides = {{detachId(205), colorTarget(f.sourceChild), DesignValue{red}}};
    expectColor(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), red, Source::override_value);
    f.before.local_overrides.clear();

    // Whole fill and color subtarget both retain the rest of the pattern.
    PatternFillV1 pattern; pattern.color = blue; pattern.gap = 17;
    first.overrides = {wholeOverride(204, f.instance, path, FillStyleValue{pattern})};
    auto result = calculate(f.before, f.beforeLive, f.instance, path, f.materialChild);
    assert(result.value && result.value->source == Source::override_value);
    assert(std::get<PatternFillV1>(result.value->fill) == pattern);
    f.before.local_overrides = {{detachId(205), colorTarget(f.instance, path), DesignValue{green}}};
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::conflict);
    f.before.local_overrides.clear();
    first.overrides = {wholeOverride(204, f.instance, path, FillStyleValue{NoFill{}})};
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::unsupported);
    first.overrides = {colorOverride(204, f.instance, path, red)};
    first.overrides[0].target->property_field_id = 0x100U;
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::invalid_input);
    first.overrides.clear();

    // The same source binding and occurrence binding have no defined winner.
    f.before.bindings.push_back({detachId(206), colorTarget(f.instance, path), detachId(200)});
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::ambiguous_binding);
    expectColor(calculate(f.before, f.beforeLive, f.sibling, path, detachId(112)), green, Source::mode);
    f.before.bindings.pop_back();
    const auto expansion = expandComponentCandidate(f.before, f.beforeLive, f.instance);
    assert(expansion.issue == ComponentExpansionIssue::kNeedsResolution);
    expectError(calculateInstanceFillColor(f.before, f.beforeLive, expansion, f.instance, path, detachId(112)), InstanceColorError::invalid_input);
    auto wrongPath = path; wrongPath[0].definition_id = detachId(250);
    expectError(calculateInstanceFillColor(f.before, f.beforeLive, expansion, f.instance, wrongPath, f.materialChild), InstanceColorError::invalid_input);
    auto broken = f.beforeLive;
    auto& brokenMappings = std::get<ComponentInstanceContentV1>(broken[0].content).mappings;
    brokenMappings.erase(brokenMappings.begin() + 1);
    assert(expandComponentCandidate(f.before, broken, f.instance).issue != ComponentExpansionIssue::kNeedsResolution);
    expectError(calculateInstanceFillColor(f.before, broken, expansion, f.instance, path, f.materialChild), InstanceColorError::invalid_input);
    auto forged = expansion; forged.nodes.back().source.properties.entries[0].value = fill(blue);
    expectError(calculateInstanceFillColor(f.before, f.beforeLive, forged, f.instance, path, f.materialChild), InstanceColorError::invalid_input);
    f.before.active_mode_id = detachId(250);
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::invalid_mode);
    f.before.active_mode_id = detachId(202);
    f.before.variables[0].default_value = std::numeric_limits<double>::quiet_NaN();
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::invalid_binding);
    f.before.variables[0].default_value = red;
    f.before.modes[1].values[0].value = ColorValue{0, 0, 0, std::numeric_limits<float>::quiet_NaN()};
    expectError(calculate(f.before, f.beforeLive, f.instance, path, f.materialChild), InstanceColorError::invalid_value);
    f.before.modes[1].values[0].value = green;
    InstanceOverride mask; mask.override_id = detachId(207); mask.action = InstanceOverrideAction::kMaskChild;
    mask.masked_child = path; first.overrides = {mask};
    const auto masked = expandComponentCandidate(f.before, f.beforeLive, f.instance);
    assert(masked.issue == ComponentExpansionIssue::kNeedsResolution && !masked.maskedChildren.empty());
    expectError(calculateInstanceFillColor(f.before, f.beforeLive, masked, f.instance, path, f.materialChild), InstanceColorError::invalid_input);
    expectColor(calculate(f.before, f.beforeLive, f.sibling, path, detachId(112)), green, Source::mode);

    auto n = nestedDetachFixture();
    auto& leaf = n.before.definitions[1].source_objects[0];
    leaf.properties.entries = {{0x100U, fill(red)}};
    theme(n.before, leaf.id);
    n.before.active_mode_id = detachId(202);
    const SourcePath full{{detachId(1), detachId(12)}, {detachId(2), detachId(21)}};
    const SourcePath relative{{detachId(2), detachId(21)}};
    auto& outer = std::get<ComponentInstanceContentV1>(n.beforeLive[0].content);
    auto& nested = std::get<ComponentInstanceContentV1>(n.before.definitions[0].source_objects[1].content);
    outer.overrides = {wholeOverride(204, detachId(100), full, FillStyleValue{pattern})};
    nested.overrides = {colorOverride(205, detachId(12), relative, red)};
    result = calculate(n.before, n.beforeLive, detachId(100), full, detachId(103));
    assert(result.value && result.value->source == Source::override_value);
    auto resolvedPattern = std::get<PatternFillV1>(result.value->fill);
    assert(resolvedPattern.color == red && resolvedPattern.gap == 17);
    expectColor(calculate(n.before, n.beforeLive, detachId(110), full, detachId(113)), red, Source::override_value);
    nested.overrides.clear();
    result = calculate(n.before, n.beforeLive, detachId(100), full, detachId(103));
    assert(result.value && std::get<PatternFillV1>(result.value->fill) == pattern);
    expectColor(calculate(n.before, n.beforeLive, detachId(110), full, detachId(113)), green, Source::mode);
    n.before.bindings.push_back({detachId(206), colorTarget(detachId(12), relative), detachId(200)});
    expectError(calculate(n.before, n.beforeLive, detachId(100), full, detachId(103)), InstanceColorError::ambiguous_binding);
    n.before.bindings.erase(n.before.bindings.begin());
    n.before.bindings.push_back({detachId(207), colorTarget(detachId(100), full), detachId(200)});
    expectError(calculate(n.before, n.beforeLive, detachId(100), full, detachId(103)), InstanceColorError::ambiguous_binding);
    n.before.bindings.clear();
    const auto nestedExpansion = expandComponentCandidate(n.before, n.beforeLive, detachId(100));
    assert(nestedExpansion.issue == ComponentExpansionIssue::kNeedsResolution);
    expectError(calculateInstanceFillColor(n.before, n.beforeLive, nestedExpansion, detachId(100), relative, detachId(103)), InstanceColorError::invalid_input);
}
