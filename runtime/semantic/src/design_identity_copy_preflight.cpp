#include "design_identity_copy_preflight.hpp"
#include "design_identity_digest.hpp"
#include "design_identity_preflight.hpp"
#include "design_value_validation.hpp"
#include "canvas/semantic/component_document_graph.hpp"

#include <algorithm>
#include <new>

namespace canvas::semantic::internal {

IdentityCopyIssue preflightScopedIdentityCopy(
    DocumentId document, OperationId operation, const IdentityRecord& destination, const DesignStateV1& before,
    std::span<const ObjectRecord> beforeLive, const ObjectRecord& destinationObject) try {
    using I = IdentityCopyIssue;
    if (document.isZero() || operation.isZero() || !validIdentityRecord(destination) || destination.retired_by ||
        destination.origin.kind != IdentityOriginKind::kCreated || destination.origin.creation_operation != operation ||
        !destination.origin.copy_source || destination.origin.initial_role != destination.role) return I::kInvalid;
    if (destination.key.scope == IdentityScope::kDocument) return I::kUnsupported;
    const auto& copy = *destination.origin.copy_source;
    if (!destination.key.owner || *destination.key.owner != destinationObject.id ||
        destination.key.scope != copy.source.scope || destination.key.id != copy.source.id ||
        destination.key.text_container != copy.source.text_container ||
        !scopedIdentityExistsInObject(destination.key, destination.role, destinationObject)) return I::kSource;
    if (!validDesignStateSyntax(before)) return I::kInvalid;
    if (validateComponentDocumentGraph(before, beforeLive).issue != ComponentDocumentIssue::kCrossDomainNeedsValidation)
        return I::kGraph;
    const auto sourceIdentity = std::lower_bound(before.scoped_identities.begin(), before.scoped_identities.end(),
        identityKeyOrder(copy.source), [](const IdentityRecord& item, const auto& key) { return identityKeyOrder(item.key) < key; });
    if (sourceIdentity == before.scoped_identities.end() || sourceIdentity->key != copy.source ||
        sourceIdentity->role != destination.role || sourceIdentity->retired_by) return I::kSource;
    const auto outer = std::find_if(beforeLive.begin(), beforeLive.end(), [&](const auto& item) { return item.id == copy.outer_instance; });
    if (outer == beforeLive.end()) return I::kMapping;
    const auto* instance = std::get_if<ComponentInstanceContentV1>(&outer->content);
    if (!instance || outer->kind != ObjectKind::kComponentInstance) return I::kMapping;
    const auto mapping = std::find_if(instance->mappings.begin(), instance->mappings.end(),
        [&](const auto& item) { return item.source == copy.source_path; });
    if (mapping == instance->mappings.end() || mapping->materialized_id != destinationObject.id) return I::kMapping;
    ObjectId definitionId = instance->definition_id;
    const ObjectRecord* sourceObject = nullptr;
    for (std::size_t index = 0; index < copy.source_path.size(); ++index) {
        const auto& element = copy.source_path[index];
        if (element.definition_id != definitionId) return I::kMapping;
        const auto definition = std::lower_bound(before.definitions.begin(), before.definitions.end(), definitionId,
            [](const ComponentDefinitionV1& item, ObjectId id) { return item.definition_id < id; });
        if (definition == before.definitions.end() || definition->definition_id != definitionId) return I::kMapping;
        const auto object = std::lower_bound(definition->source_objects.begin(), definition->source_objects.end(),
            element.source_object_id, [](const ObjectRecord& item, ObjectId id) { return item.id < id; });
        if (object == definition->source_objects.end() || object->id != element.source_object_id) return I::kMapping;
        sourceObject = &*object;
        if (index + 1 != copy.source_path.size()) {
            const auto* nested = std::get_if<ComponentInstanceContentV1>(&sourceObject->content);
            if (!nested || sourceObject->kind != ObjectKind::kComponentInstance) return I::kMapping;
            definitionId = nested->definition_id;
        }
    }
    if (!sourceObject || !copy.source.owner || *copy.source.owner != sourceObject->id) return I::kSource;
    const auto digest = designIdentityCopyDigest(document, copy, destination.role, sourceObject, nullptr);
    if (!digest || !copy.source_preimage_digest || *digest != *copy.source_preimage_digest) return I::kDigest;
    return I::kNeedsFinalValidation;
} catch (const std::bad_alloc&) { return IdentityCopyIssue::kResource; }

} // namespace canvas::semantic::internal
