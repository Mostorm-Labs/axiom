#pragma once
#include "design_document_audit.hpp"
#include "design_value_validation.hpp"
#include "object_record_semantics_internal.hpp"

namespace canvas::semantic::internal {
// First-party creation only. No legacy adoption, scoped IDs, copies, retirement,
// object updates, ranges, component or Frame admission in this profile.
inline bool boundedThemePalette(const DesignStateV1& state) {
    if (state.version != 1 || !state.definitions.empty() || !state.ranges.empty() ||
        !state.local_overrides.empty() || !state.scoped_identities.empty() ||
        state.variables.size() != 3 || state.modes.size() != 2 || !state.active_mode_id ||
        state.bindings.size() != 1 || state.document_identities.size() != 7) return false;
    const auto& target = state.bindings.front().target;
    if (target.kind != DesignTargetKind::kFillColor || target.instance_source ||
        target.text_container || target.text_range_id || target.property_field_id) return false;
    for (const auto& mode : state.modes) if (mode.values.size() != state.variables.size()) return false;
    const auto creation = state.document_identities.front().origin.creation_operation;
    if (!creation || creation->isZero()) return false;
    for (const auto& record : state.document_identities) {
        if (record.key.scope != IdentityScope::kDocument || record.key.owner || record.key.text_container ||
            record.origin.creation_operation != creation || record.origin.kind != IdentityOriginKind::kCreated ||
            record.origin.initial_role != record.role || record.origin.initial_owner || record.origin.initial_path ||
            record.origin.adoption_basis || record.origin.copy_source || record.current_owner || record.current_path ||
            record.retired_by) return false;
    }
    for (const auto type : {VariableType::kColor, VariableType::kSpacing, VariableType::kTextStyle}) {
        bool found = false;
        for (const auto& variable : state.variables) if (variable.type == type) found = true;
        if (!found) return false;
    }
    return validDesignStateSyntax(state);
}

inline bool validThemeGraph(const DesignStateV1& state, std::span<const ObjectRecord> live,
                            const ResourceManifest& manifest) {
    if (live.size() != 1 || !boundedThemePalette(state) ||
        !manifest.entries.empty() || !manifest.retired_entries.empty()) return false;
    const auto& object = live.front();
    const auto* shape = std::get_if<ShapeContent>(&object.content);
    if (object.id != state.bindings.front().target.object_id || object.kind != ObjectKind::kShape ||
        object.kind_version != 1 || !shape || shape->label || object.placement.parent_id ||
        object.placement.order_key != OrderKey({1}) || !object.erase_masks.empty() ||
        object.properties.entries.size() != 1 || object.properties.entries.front().field_id != 0x100U) return false;
    const auto* fill = std::get_if<FillStyleValue>(&object.properties.entries.front().value);
    return fill && std::holds_alternative<SolidFill>(*fill) && validateObjectRecord(object) &&
        auditDesignDocument(state, live, manifest).issue == DesignDocumentAuditIssue::kNeedsFinalValidation;
}
} // namespace canvas::semantic::internal
