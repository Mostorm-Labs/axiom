#pragma once

#include "component_profile.hpp"
#include "design_value_validation.hpp"

namespace canvas::semantic::internal {
// Only the first unmodified occurrence can acquire a theme. There is no
// implicit migration from override, retirement, detach or mixed layout graphs.
inline bool boundedComponentTheme(const DesignStateV1& state) {
    if (state.version != 1 || state.definitions.size() != 1 ||
        state.definitions.front().source_objects.size() != 1 ||
        state.definitions.front().revision != 1 || !state.scoped_identities.empty() ||
        state.document_identities.size() != 8 || !state.ranges.empty() ||
        !state.local_overrides.empty() || state.variables.size() != 1 ||
        state.modes.size() != 2 || !state.active_mode_id || state.bindings.size() != 1) return false;
    const auto& source = state.definitions.front().source_objects.front();
    if (!componentShape(source) || source.properties.entries.size() != 1 ||
        source.properties.entries.front().field_id != 0x100U) return false;
    const auto& fill = std::get<FillStyleValue>(source.properties.entries.front().value);
    const auto* solid = std::get_if<SolidFill>(&fill);
    const auto& variable = state.variables.front();
    const auto& binding = state.bindings.front();
    if (!solid || variable.type != VariableType::kColor || variable.default_value != DesignValue{solid->color} ||
        binding.variable_id != variable.variable_id || !binding.target.instance_source ||
        binding.target.instance_source->size() != 1) return false;
    for (const auto& mode : state.modes)
        if (mode.values.size() != 1 || mode.values.front().variable_id != variable.variable_id ||
            !std::holds_alternative<ColorValue>(mode.values.front().value)) return false;
    return validDesignStateSyntax(state);
}

inline std::optional<DesignStateV1> componentThemeBase(const DesignStateV1& state) {
    if (!boundedComponentTheme(state)) return {};
    auto base = state;
    base.variables.clear();
    base.modes.clear();
    base.active_mode_id.reset();
    base.bindings.clear();
    std::optional<OperationId> creation;
    for (const auto& entry : state.document_identities) {
        IdentityRecord expected;
        expected.key.id = entry.key.id;
        if (entry.key.id == state.variables.front().variable_id) expected.role = IdentityRole::kVariable;
        else if (entry.key.id == state.bindings.front().binding_id) expected.role = IdentityRole::kBinding;
        else if (entry.key.id == state.modes.front().mode_id || entry.key.id == state.modes.back().mode_id)
            expected.role = IdentityRole::kMode;
        else continue;
        if (!creation) creation = entry.origin.creation_operation;
        expected.origin.initial_role = expected.role;
        expected.origin.creation_operation = creation;
        if (!creation || creation->isZero() || entry != expected) return {};
    }
    std::erase_if(base.document_identities, [](const auto& entry) {
        return entry.role == IdentityRole::kVariable || entry.role == IdentityRole::kBinding ||
               entry.role == IdentityRole::kMode;
    });
    if (!creation || base.document_identities.size() != 4 ||
        base.document_identities.front().origin.creation_operation == creation) return {};
    return base;
}

inline std::optional<ObjectRecord> componentThemeChild(const DesignStateV1& state,
    const ObjectRecord& root, const ResourceManifest& manifest) {
    const auto base = componentThemeBase(state);
    if (!base) return {};
    auto child = componentOccurrence(*base, root, manifest);
    if (!child) return {};
    const auto& mapping = std::get<ComponentInstanceContentV1>(root.content).mappings.front();
    DesignTarget expected;
    expected.kind = DesignTargetKind::kFillColor;
    expected.object_id = root.id;
    expected.instance_source = mapping.source;
    if (state.bindings.front().target != expected || auditDesignDocument(state, {&root, 1}, manifest).issue !=
        DesignDocumentAuditIssue::kNeedsFinalValidation) return {};
    return child;
}
} // namespace canvas::semantic::internal
