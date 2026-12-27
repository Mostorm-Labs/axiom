#pragma once

#include "component_property_resolution.hpp"
#include "design_document_audit.hpp"
#include "object_record_semantics_internal.hpp"

namespace canvas::semantic::internal {
// Flat, resource-free Shape/1 profile. An audit alone is insufficient for
// publication. Require exact provenance and one fully resolved occurrence.
inline bool componentShape(const ObjectRecord& object) {
    const auto* shape = std::get_if<ShapeContent>(&object.content);
    if (!shape || shape->label || (shape->shape_kind != 1 && shape->shape_kind != 2) ||
        object.kind != ObjectKind::kShape || object.kind_version != 1 || !object.erase_masks.empty() ||
        object.properties.entries.size() > 2 || object.placement.order_key != OrderKey({1})) return false;
    for (const auto& property : object.properties.entries) {
        if (property.field_id == 3 && std::holds_alternative<float>(property.value)) continue;
        const auto* fill = std::get_if<FillStyleValue>(&property.value);
        if (property.field_id != 0x100 || !fill ||
            (!std::holds_alternative<SolidFill>(*fill) && !std::holds_alternative<NoFill>(*fill))) return false;
    }
    return validateDesignObjectRecord(object);
}

inline std::optional<ObjectRecord> componentOccurrence(const DesignStateV1& state,
    const ObjectRecord& root, const ResourceManifest& manifest) {
    if (manifest.schema_version != 1 || !manifest.entries.empty() || !manifest.retired_entries.empty() ||
        state.version != 1 || state.definitions.size() != 1 || !state.variables.empty() ||
        !state.modes.empty() || state.active_mode_id || !state.bindings.empty() ||
        !state.local_overrides.empty() || !state.ranges.empty() || !state.scoped_identities.empty() ||
        state.document_identities.size() != 4 || root.kind != ObjectKind::kComponentInstance ||
        root.kind_version != 1 || root.placement.parent_id || root.placement.order_key != OrderKey({1}) ||
        !root.properties.entries.empty() || !root.erase_masks.empty()) return {};
    const auto& definition = state.definitions.front();
    const auto* instance = std::get_if<ComponentInstanceContentV1>(&root.content);
    if (!instance || instance->version != 1 || instance->mappings.size() != 1 || !instance->overrides.empty() ||
        instance->definition_id != definition.definition_id || definition.revision != 1 ||
        definition.source_objects.size() != 1 || !validateDesignObjectRecord(root)) return {};
    const auto& source = definition.source_objects.front();
    const SourcePath path{{definition.definition_id, source.id}};
    const auto& mapping = instance->mappings.front();
    if (source.placement.parent_id || !componentShape(source) || source.id != definition.root_source_id ||
        mapping.source != path) return {};
    const auto creation = state.document_identities.front().origin.creation_operation;
    if (!creation || creation->isZero()) return {};
    for (const auto& identity : state.document_identities) {
        IdentityRecord expected;
        expected.key.id = identity.key.id;
        expected.origin.creation_operation = creation;
        if (expected.key.id == root.id) expected.role = IdentityRole::kInstance;
        else if (expected.key.id == definition.definition_id) expected.role = IdentityRole::kDefinition;
        else if (expected.key.id == source.id) expected.role = IdentityRole::kSourceObject;
        else if (expected.key.id == mapping.materialized_id) {
            expected.role = IdentityRole::kMaterialized;
            expected.origin.initial_path = expected.current_path = path;
            expected.origin.initial_owner = expected.current_owner = root.id;
        } else return {};
        expected.origin.initial_role = expected.role;
        if (identity != expected) return {};
    }
    const std::span<const ObjectRecord> live{&root, 1};
    if (auditDesignDocument(state, live, manifest).issue != DesignDocumentAuditIssue::kNeedsFinalValidation) return {};
    auto resolved = resolveComponentPropertiesAfterAudit(state, live, root.id);
    if (resolved.issue != ComponentPropertyIssue::kNeedsFinalValidation || resolved.nodes.size() != 1 ||
        !resolved.maskedChildren.empty()) return {};
    auto& node = resolved.nodes.front();
    if (node.instance_root != root.id || node.source_path != path || node.materialized_id != mapping.materialized_id ||
        node.parent_id != root.id) return {};
    node.source.id = mapping.materialized_id;
    node.source.placement.parent_id = root.id;
    if (!componentShape(node.source)) return {};
    return std::move(node.source);
}
} // namespace canvas::semantic::internal
