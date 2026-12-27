#pragma once

#include <algorithm>
#include "canvas/semantic/operation.hpp"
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
        state.document_identities.size() < 4 || state.document_identities.size() > 65535 || root.kind != ObjectKind::kComponentInstance ||
        root.kind_version != 1 || root.placement.parent_id || root.placement.order_key != OrderKey({1}) ||
        !root.properties.entries.empty() || !root.erase_masks.empty()) return {};
    const auto& definition = state.definitions.front();
    const auto* instance = std::get_if<ComponentInstanceContentV1>(&root.content);
    if (!instance || instance->version != 1 || instance->mappings.size() != 1 || instance->overrides.size() > 1 ||
        instance->definition_id != definition.definition_id || !definition.revision ||
        definition.source_objects.size() != 1 || !validateDesignObjectRecord(root)) return {};
    const auto& source = definition.source_objects.front();
    const SourcePath path{{definition.definition_id, source.id}};
    const auto& mapping = instance->mappings.front();
    if (source.placement.parent_id || !componentShape(source) || source.id != definition.root_source_id ||
        mapping.source != path) return {};
    const auto& identities = state.document_identities;
    const auto origin = std::find_if(identities.begin(), identities.end(),
        [&](const auto& value) { return value.key.id == root.id; });
    if (origin == identities.end()) return {};
    const auto creation = origin->origin.creation_operation;
    if (!creation || creation->isZero()) return {};
    if (!instance->overrides.empty()) {
        const auto& item = instance->overrides.front();
        DesignTarget target;
        target.kind = DesignTargetKind::kProperty;
        target.object_id = root.id;
        target.property_field_id = 3;
        target.instance_source = path;
        const auto* property = std::get_if<PropertyValue>(&item.value);
        if (item.action != InstanceOverrideAction::kSetValue || item.target != target ||
            item.masked_child || !property || !std::holds_alternative<float>(*property)) return {};
    }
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
        } else if (identity.role == IdentityRole::kInstanceOverride) {
            expected.role = identity.role;
            expected.origin.creation_operation = identity.origin.creation_operation;
            if (!expected.origin.creation_operation || *expected.origin.creation_operation == *creation ||
                expected.origin.creation_operation->isZero()) return {};
            if (identity.retired_by) {
                if (identity.retired_by == creation || identity.retired_by == identity.origin.creation_operation ||
                    identity.retired_by->isZero() || (!instance->overrides.empty() && instance->overrides.front().override_id == identity.key.id)) return {};
                expected.retired_by = identity.retired_by;
            } else if (instance->overrides.empty() || instance->overrides.front().override_id != identity.key.id) return {};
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
    if (!normalizeObjectRecord(node.source) || !componentShape(node.source)) return {};
    return std::move(node.source);
}

// A detached pair must be the exact projection of a valid single occurrence.
// Reconstruct only a transient validation image from immutable origin fields.
inline bool detachedComponent(const DesignStateV1& state, std::span<const ObjectRecord> live,
    const ResourceManifest& manifest) {
    if (live.size() != 2 || state.definitions.size() != 1 || state.definitions.front().source_objects.size() != 1 ||
        state.document_identities.size() < 4 || state.document_identities.size() > 65535) return false;
    const auto& group = live[live.front().kind == ObjectKind::kGroup ? 0 : 1];
    const auto& child = live[live.front().kind == ObjectKind::kGroup ? 1 : 0];
    if (group.kind != ObjectKind::kGroup || !std::holds_alternative<GroupContent>(group.content) ||
        !componentShape(child) || child.placement.parent_id != group.id || !validateDesignObjectRecord(group)) return false;
    auto linked = state;
    for (auto& identity : linked.document_identities) {
        if (identity.key.id != group.id && identity.key.id != child.id) continue;
        if (identity.role != IdentityRole::kObject || identity.current_owner || identity.current_path) return false;
        identity.role = identity.origin.initial_role;
        identity.current_owner = identity.origin.initial_owner;
        identity.current_path = identity.origin.initial_path;
    }
    auto root = group;
    root.kind = ObjectKind::kComponentInstance;
    ComponentInstanceContentV1 instance;
    const auto& definition = state.definitions.front();
    instance.definition_id = definition.definition_id;
    instance.mappings = {{SourcePath{{definition.definition_id, definition.root_source_id}}, child.id}};
    root.content = std::move(instance);
    auto expected = componentOccurrence(linked, root, manifest);
    // A retired explicit opacity may be baked into the independent child.
    // The live detach additionally compares the complete pre-detach resolution.
    if (expected && state.document_identities.size() > 4) {
        auto& entries = expected->properties.entries;
        std::erase_if(entries, [](const auto& value) { return value.field_id == 3; });
        for (const auto& value : child.properties.entries)
            if (value.field_id == 3) entries.insert(entries.begin(), value);
    }
    return expected && *expected == child &&
        auditDesignDocument(state, live, manifest).issue == DesignDocumentAuditIssue::kNeedsFinalValidation;
}

// Measurement and commit must agree on the exact migration. In particular,
// an unrelated but individually valid Group/Shape pair cannot witness detach.
inline bool exactComponentDetach(const DesignStateV1& before, const ObjectRecord& instance,
    const DesignStateV1& after, std::span<const ObjectRecord> live, OperationId operation,
    const ResourceManifest& manifest) {
    const auto child = componentOccurrence(before, instance, manifest);
    if (!child || !detachedComponent(after, live, manifest) || operation.isZero()) return false;
    auto group = instance;
    group.kind = ObjectKind::kGroup;
    group.content = GroupContent{};
    if (std::find(live.begin(), live.end(), group) == live.end() ||
        std::find(live.begin(), live.end(), *child) == live.end()) return false;
    auto expected = before;
    for (auto& id : expected.document_identities) {
        if (id.key.id == instance.id || id.key.id == child->id) {
            id.role = IdentityRole::kObject;
            id.current_owner.reset();
            id.current_path.reset();
        } else if (id.role == IdentityRole::kInstanceOverride && !id.retired_by) {
            id.retired_by = operation;
        }
    }
    return expected == after;
}

inline bool firstComponent(const Operation& op, const ResourceManifest& manifest) {
    const auto* edit = std::get_if<EditDesignStateOpV1>(&op.payload);
    return edit && !edit->before && edit->after && !edit->inverse_of_operation_id &&
        edit->text_transitions.empty() && edit->objects.size() == 1 && !edit->objects.front().before &&
        edit->objects.front().after && edit->objects.front().object_id == edit->objects.front().after->id &&
        edit->after->document_identities.size() == 4 &&
        componentOccurrence(*edit->after, *edit->objects.front().after, manifest) &&
        edit->after->definitions.front().revision == 1 &&
        edit->after->document_identities.front().origin.creation_operation == op.id;
}

inline bool retiredComponent(const DesignStateV1& state, const ResourceManifest& manifest) {
    if (state.document_identities.size() != 4 || manifest.schema_version != 1 ||
        !manifest.entries.empty() || !manifest.retired_entries.empty()) return false;
    DesignStateV1 expected;
    const auto creation = state.document_identities.front().origin.creation_operation;
    const auto retirement = state.document_identities.front().retired_by;
    if (!creation || !retirement || creation == retirement || creation->isZero() || retirement->isZero()) return false;
    ObjectId definition{}, source{}, instance{}, materialized{};
    for (const auto& id : state.document_identities) {
        if (id.role == IdentityRole::kDefinition) definition = id.key.id;
        else if (id.role == IdentityRole::kSourceObject) source = id.key.id;
        else if (id.role == IdentityRole::kInstance) instance = id.key.id;
        else if (id.role == IdentityRole::kMaterialized) materialized = id.key.id;
        else return false;
    }
    if (definition.isZero() || source.isZero() || instance.isZero() || materialized.isZero()) return false;
    for (const auto& id : state.document_identities) {
        IdentityRecord record;
        record.key.id = id.key.id;
        record.retired_by = retirement;
        record.origin.creation_operation = creation;
        record.role = record.origin.initial_role = id.role;
        if (id.role == IdentityRole::kMaterialized) {
            record.current_owner = record.origin.initial_owner = instance;
            record.current_path = record.origin.initial_path = SourcePath{{definition, source}};
        }
        expected.document_identities.push_back(record);
    }
    return state == expected && auditDesignDocument(state, {}, manifest).issue ==
        DesignDocumentAuditIssue::kNeedsFinalValidation;
}
} // namespace canvas::semantic::internal
