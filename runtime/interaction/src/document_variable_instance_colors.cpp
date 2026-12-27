#include "document_variable_instance_colors.hpp"

#include <algorithm>
#include <new>
#include <utility>
#include <vector>

namespace canvas::interaction::document_variables {
using namespace semantic;
namespace {
constexpr std::size_t kMaxWork = 2000000;
struct Work final {
    std::size_t used = 0;
    bool charge(std::size_t amount = 1) {
        if (amount > kMaxWork - used) return false;
        used += amount;
        return true;
    }
};
struct Scope final {
    DesignTarget color;
    DesignTarget whole;
    const ComponentInstanceContentV1* instance = nullptr;
};
ColorValue* colorOf(FillStyleValue& fill) {
    if (auto* solid = std::get_if<SolidFill>(&fill)) return &solid->color;
    if (auto* pattern = std::get_if<PatternFillV1>(&fill)) return &pattern->color;
    return nullptr;
}
bool prefix(const SourcePath& a, const SourcePath& b) {
    return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin());
}
bool malformedRelevantTarget(const DesignTarget& target, const Scope& scope) {
    if (target.object_id != scope.color.object_id || target.instance_source != scope.color.instance_source)
        return false;
    if (target.kind == DesignTargetKind::kFillColor) return target != scope.color;
    return target.kind == DesignTargetKind::kProperty && target.property_field_id == 0x100U && target != scope.whole;
}
const ObjectRecord* sourceAt(const DesignStateV1& state, const SourcePathElement& element,
                             Work& work, InstanceColorError& error) {
    const ComponentDefinitionV1* definition = nullptr;
    for (const auto& item : state.definitions) {
        if (!work.charge()) { error = InstanceColorError::limit; return nullptr; }
        if (item.definition_id != element.definition_id) continue;
        if (definition) { error = InstanceColorError::invalid_input; return nullptr; }
        definition = &item;
    }
    if (!definition) { error = InstanceColorError::invalid_input; return nullptr; }
    const ObjectRecord* found = nullptr;
    for (const auto& object : definition->source_objects) {
        if (!work.charge()) { error = InstanceColorError::limit; return nullptr; }
        if (object.id != element.source_object_id) continue;
        if (found) { error = InstanceColorError::invalid_input; return nullptr; }
        found = &object;
    }
    if (!found) error = InstanceColorError::invalid_input;
    return found;
}
Scope makeScope(ObjectId object, std::optional<SourcePath> path,
                const ComponentInstanceContentV1* instance) {
    DesignTarget color;
    color.object_id = object;
    color.instance_source = std::move(path);
    color.kind = DesignTargetKind::kFillColor;
    auto whole = color;
    whole.kind = DesignTargetKind::kProperty;
    whole.property_field_id = 0x100U;
    return {std::move(color), std::move(whole), instance};
}
} // namespace

InstanceColorResult calculateInstanceFillColor(const DesignStateV1& state,
    std::span<const ObjectRecord> live, const ComponentExpansionCandidate& expanded,
    ObjectId root, const SourcePath& path, ObjectId materialized) try {
    using E = InstanceColorError;
    if (state.version != 1 || root.isZero() || materialized.isZero() || path.empty() || path.size() > 33 ||
        expanded.issue != ComponentExpansionIssue::kNeedsResolution) return {E::invalid_input, {}};
    Work work;
    const ObjectRecord* outer = nullptr;
    for (const auto& object : live) {
        if (!work.charge()) return {E::limit, {}};
        if (object.id != root) continue;
        if (outer) return {E::invalid_input, {}};
        outer = &object;
    }
    const auto* instance = outer && outer->kind == ObjectKind::kComponentInstance ?
        std::get_if<ComponentInstanceContentV1>(&outer->content) : nullptr;
    if (!instance || instance->definition_id != path.front().definition_id) return {E::invalid_input, {}};
    std::size_t mappings = 0;
    for (const auto& item : instance->mappings) {
        if (!work.charge(path.size() + 1)) return {E::limit, {}};
        if (item.source == path) {
            if (item.materialized_id != materialized) return {E::invalid_input, {}};
            ++mappings;
        } else if (item.materialized_id == materialized) return {E::invalid_input, {}};
    }
    if (mappings != 1) return {E::invalid_input, {}};
    for (const auto& masked : expanded.maskedChildren) {
        if (!work.charge(path.size() + 1)) return {E::limit, {}};
        if (masked.instanceRoot == root && prefix(masked.sourcePath, path)) return {E::invalid_input, {}};
    }
    const ComponentExpansionNode* node = nullptr;
    for (const auto& candidate : expanded.nodes) {
        if (!work.charge(path.size() + 1)) return {E::limit, {}};
        if (candidate.instance_root == root && candidate.source_path == path) {
            if (node || candidate.materialized_id != materialized) return {E::invalid_input, {}};
            node = &candidate;
        } else if (candidate.materialized_id == materialized) return {E::invalid_input, {}};
    }
    if (!node) return {E::invalid_input, {}};
    std::vector<const ObjectRecord*> sources;
    sources.reserve(path.size());
    InstanceColorError lookupError = E::none;
    ObjectId expectedDefinition = instance->definition_id;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i].definition_id != expectedDefinition) return {E::invalid_input, {}};
        const auto* source = sourceAt(state, path[i], work, lookupError);
        if (!source) return {lookupError, {}};
        sources.push_back(source);
        if (i + 1 < path.size()) {
            const auto* nested = source->kind == ObjectKind::kComponentInstance ?
                std::get_if<ComponentInstanceContentV1>(&source->content) : nullptr;
            if (!nested) return {E::invalid_input, {}};
            expectedDefinition = nested->definition_id;
        }
    }
    const auto& shape = *sources.back();
    if (node->source != shape) return {E::invalid_input, {}};
    const auto* shapeContent = std::get_if<ShapeContent>(&shape.content);
    if (shape.kind != ObjectKind::kShape || !shapeContent || shapeContent->label || !shape.erase_masks.empty())
        return {E::unsupported, {}};
    const FillStyleValue* authored = nullptr;
    for (const auto& entry : shape.properties.entries) {
        if (!work.charge()) return {E::limit, {}};
        if (entry.field_id != 0x100U) continue;
        if (authored) return {E::invalid_input, {}};
        authored = std::get_if<FillStyleValue>(&entry.value);
        if (!authored) return {E::unsupported, {}};
    }
    if (!authored) return {E::unsupported, {}};
    FillStyleValue resultFill = *authored;
    const auto* authoredColor = colorOf(resultFill);
    if (!authoredColor) return {E::unsupported, {}};
    const ColorValue baseColor = *authoredColor;

    // The definition has depth 0; W18 orders the outer occurrence before each
    // successively nested source instance. Equal-depth overlaps are rejected.
    std::vector<Scope> scopes;
    scopes.push_back(makeScope(shape.id, {}, nullptr));
    scopes.push_back(makeScope(root, path, instance));
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const auto* nested = std::get_if<ComponentInstanceContentV1>(&sources[i]->content);
        scopes.push_back(makeScope(sources[i]->id,
            SourcePath(path.begin() + static_cast<std::ptrdiff_t>(i + 1), path.end()), nested));
    }
    const BindingV1* binding = nullptr;
    std::vector<Override> overrides;
    for (std::size_t depth = 0; depth < scopes.size(); ++depth) {
        const auto& scope = scopes[depth];
        for (const auto& candidate : state.bindings) {
            if (!work.charge(path.size() + 1)) return {E::limit, {}};
            if (malformedRelevantTarget(candidate.target, scope)) return {E::invalid_input, {}};
            if (candidate.target == scope.whole) return {E::unsupported, {}};
            if (candidate.target != scope.color) continue;
            if (binding) return {E::ambiguous_binding, {}};
            if (candidate.binding_id.isZero() || candidate.variable_id.isZero()) return {E::invalid_binding, {}};
            binding = &candidate;
        }
        for (const auto& local : state.local_overrides) {
            if (!work.charge(path.size() + 1)) return {E::limit, {}};
            if (malformedRelevantTarget(local.target, scope)) return {E::invalid_input, {}};
            if (local.target == scope.whole) return {E::unsupported, {}};
            if (local.target != scope.color) continue;
            const auto* color = std::get_if<ColorValue>(&local.value);
            if (!color || local.override_id.isZero()) return {E::invalid_value, {}};
            overrides.push_back({depth, *color});
        }
        if (!scope.instance) continue;
        for (const auto& item : scope.instance->overrides) {
            if (!work.charge(path.size() + 1)) return {E::limit, {}};
            if (item.action != InstanceOverrideAction::kSetValue || !item.target) continue;
            if (malformedRelevantTarget(*item.target, scope)) return {E::invalid_input, {}};
            if (*item.target == scope.color) {
                const auto* design = std::get_if<DesignValue>(&item.value);
                const auto* color = design ? std::get_if<ColorValue>(design) : nullptr;
                if (!color || item.override_id.isZero()) return {E::invalid_value, {}};
                overrides.push_back({depth, *color});
            } else if (*item.target == scope.whole) {
                const auto* property = std::get_if<PropertyValue>(&item.value);
                const auto* fill = property ? std::get_if<FillStyleValue>(property) : nullptr;
                if (!fill || item.override_id.isZero()) return {E::invalid_value, {}};
                auto selected = *fill;
                const auto* color = colorOf(selected);
                if (!color) return {E::unsupported, {}};
                overrides.push_back({depth, *color});
                resultFill = std::move(selected);
            }
        }
    }
    const ThemeModeV1* mode = nullptr;
    if (state.modes.empty()) {
        if (state.active_mode_id) return {E::invalid_mode, {}};
    } else {
        if (!state.active_mode_id || state.active_mode_id->isZero()) return {E::invalid_mode, {}};
        for (const auto& candidate : state.modes) {
            if (!work.charge()) return {E::limit, {}};
            if (candidate.mode_id != *state.active_mode_id) continue;
            if (mode) return {E::invalid_mode, {}};
            mode = &candidate;
        }
        if (!mode) return {E::invalid_mode, {}};
    }
    std::optional<Value> fallback, active;
    if (binding) {
        const VariableV1* variable = nullptr;
        for (const auto& candidate : state.variables) {
            if (!work.charge()) return {E::limit, {}};
            if (candidate.variable_id != binding->variable_id) continue;
            if (variable) return {E::invalid_binding, {}};
            variable = &candidate;
        }
        if (!variable || variable->type != VariableType::kColor) return {E::invalid_binding, {}};
        const auto* fallbackColor = std::get_if<ColorValue>(&variable->default_value);
        if (!fallbackColor) return {E::invalid_binding, {}};
        fallback = *fallbackColor;
        if (mode) for (const auto& entry : mode->values) {
            if (!work.charge()) return {E::limit, {}};
            if (entry.variable_id != variable->variable_id) continue;
            if (active) return {E::invalid_mode, {}};
            const auto* color = std::get_if<ColorValue>(&entry.value);
            if (!color) return {E::invalid_mode, {}};
            active = *color;
        }
    }
    const auto resolved = resolve({baseColor, fallback, active, overrides});
    if (resolved.error == Error::ambiguous_override) return {E::conflict, {}};
    if (resolved.error != Error::none || !resolved.value) return {E::invalid_value, {}};
    const auto* color = std::get_if<ColorValue>(&*resolved.value);
    auto* destination = colorOf(resultFill);
    if (!color || !destination) return {E::invalid_value, {}};
    *destination = *color;
    return {E::none, InstanceColorValue{std::move(resultFill), resolved.source}};
} catch (const std::bad_alloc&) { return {InstanceColorError::limit, {}}; }
} // namespace canvas::interaction::document_variables
