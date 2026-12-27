#include "object_scan.hpp"
#include "component_profile.hpp"
#include "design_identity_preflight.hpp"
#include "design_identity_inventory.hpp"
#include "theme_profile.hpp"
#include "design_value_validation.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/normalizer.hpp"

#include <map>
#include <cmath>
#include <new>
#include <set>
#include <string>
#include <utility>

namespace canvas::semantic::internal {
namespace {
void appendId(std::string& key, ObjectId id) {
    for (const auto byte : id.bytes) key.push_back(static_cast<char>(byte));
}
std::string keyFor(const IdentityKey& value) {
    std::string key;
    key.push_back(static_cast<char>(value.scope));
    appendId(key, value.id);
    if (value.owner) appendId(key, *value.owner);
    if (value.text_container) {
        const auto& container = *value.text_container;
        key.push_back(static_cast<char>(container.kind));
        if (container.row_id) appendId(key, *container.row_id);
        if (container.column_id) appendId(key, *container.column_id);
    }
    return key;
}
bool validContainer(const TextContainer& value) {
    if (value.kind == TextContainerKind::kTextObject || value.kind == TextContainerKind::kShapeLabel)
        return !value.row_id && !value.column_id;
    return value.kind == TextContainerKind::kTableCell && value.row_id && value.column_id &&
        !value.row_id->isZero() && !value.column_id->isZero();
}
bool validKey(const IdentityKey& value) {
    if (value.id.isZero() || (value.owner && value.owner->isZero())) return false;
    switch (value.scope) {
        case IdentityScope::kDocument: return !value.owner && !value.text_container;
        case IdentityScope::kTableRow:
        case IdentityScope::kTableColumn: return value.owner.has_value() && !value.text_container;
        case IdentityScope::kParagraph:
            return value.owner.has_value() && value.text_container && validContainer(*value.text_container);
        default: return false;
    }
}
bool validRecord(const IdentityRecord& value) {
    if (!validKey(value.key) ||
        (value.origin.initial_owner && value.origin.initial_owner->isZero()) ||
        (value.current_owner && value.current_owner->isZero()) ||
        (value.origin.initial_path && !validSourcePath(*value.origin.initial_path)) ||
        (value.current_path && !validSourcePath(*value.current_path)) ||
        (value.retired_by && value.retired_by->isZero())) return false;
    switch (value.key.scope) {
        case IdentityScope::kDocument:
            if (value.key.owner || value.key.text_container || value.role < IdentityRole::kObject ||
                value.role > IdentityRole::kEndpoint || value.origin.initial_role < IdentityRole::kObject ||
                value.origin.initial_role > IdentityRole::kEndpoint) return false;
            break;
        case IdentityScope::kTableRow:
            if (!value.key.owner || value.key.text_container || value.role != IdentityRole::kTableRow ||
                value.origin.initial_role != IdentityRole::kTableRow) return false;
            break;
        case IdentityScope::kTableColumn:
            if (!value.key.owner || value.key.text_container || value.role != IdentityRole::kTableColumn ||
                value.origin.initial_role != IdentityRole::kTableColumn) return false;
            break;
        case IdentityScope::kParagraph:
            if (!value.key.owner || !value.key.text_container || !validContainer(*value.key.text_container) ||
                value.role != IdentityRole::kParagraph || value.origin.initial_role != IdentityRole::kParagraph) return false;
            break;
        default: return false;
    }
    // The key carries the owner of scoped identities. Only materialized
    // identities use the additional owner/path pair in this candidate model.
    // Other associations must be checked against the staged graph, not
    // smuggled into this pair or treated as proof of ownership.
    const auto validRoleLocation = [](IdentityRole role, const std::optional<ObjectId>& owner,
                                      const std::optional<SourcePath>& path) {
        return role == IdentityRole::kMaterialized ? owner.has_value() && path.has_value()
                                                    : !owner && !path;
    };
    if (!validRoleLocation(value.role, value.current_owner, value.current_path) ||
        !validRoleLocation(value.origin.initial_role, value.origin.initial_owner, value.origin.initial_path))
        return false;
    if (value.origin.copy_source) {
        const auto& copy = *value.origin.copy_source;
        const bool scoped = value.key.scope != IdentityScope::kDocument;
        const bool documentCopy = value.origin.initial_role == IdentityRole::kBinding ||
            value.origin.initial_role == IdentityRole::kRange || value.origin.initial_role == IdentityRole::kEndpoint;
        if (value.origin.kind != IdentityOriginKind::kCreated || (!scoped && !documentCopy) ||
            !validKey(copy.source) || copy.source.scope != value.key.scope || copy.source == value.key ||
            copy.outer_instance.isZero() || !validSourcePath(copy.source_path) || !copy.source_preimage_digest)
            return false;
    }
    if (value.origin.kind == IdentityOriginKind::kCreated)
        return value.origin.creation_operation && !value.origin.creation_operation->isZero() && !value.origin.adoption_basis;
    if (value.origin.kind == IdentityOriginKind::kAdopted)
        return !value.origin.creation_operation && value.origin.adoption_basis.has_value();
    return false;
}
bool allowedRoleChange(IdentityRole before, IdentityRole after) {
    if (before == after) return true;
    return (before == IdentityRole::kMaterialized && (after == IdentityRole::kObject || after == IdentityRole::kInstance)) ||
           (after == IdentityRole::kMaterialized && (before == IdentityRole::kObject || before == IdentityRole::kInstance)) ||
           (before == IdentityRole::kInstance && after == IdentityRole::kObject);
}
bool matchesMigration(const IdentityMigration& migration, const IdentityRecord& before, const IdentityRecord& after) {
    return migration.key == before.key && migration.before_role == before.role && migration.after_role == after.role &&
        migration.before_owner == before.current_owner && migration.after_owner == after.current_owner &&
        migration.before_path == before.current_path && migration.after_path == after.current_path;
}

// Construct only the inverse ledger dictated by two accepted images. Keeping
// newly created keys as tombstones is essential: swapping ledgers would make
// those keys available for unrelated allocations.
bool inverseLedger(const std::vector<IdentityRecord>& before, const std::vector<IdentityRecord>& after,
                   OperationId forwardId, OperationId inverseId, bool forwardIsInverse,
                   std::vector<IdentityRecord>& result) {
    std::map<std::string, const IdentityRecord*> prior;
    for (const auto& record : before) prior.emplace(keyFor(record.key), &record);
    result = after;
    std::size_t found = 0;
    for (auto& record : result) {
        const auto item = prior.find(keyFor(record.key));
        if (item == prior.end()) {
            if (record.retired_by || record.origin.kind != IdentityOriginKind::kCreated ||
                record.origin.creation_operation != forwardId) return false;
            record.retired_by = inverseId;
            continue;
        }
        ++found;
        const auto& old = *item->second;
        if (old == record) continue;
        auto withoutRetirement = record;
        withoutRetirement.retired_by = old.retired_by;
        if (withoutRetirement != old) return false;
        if (!old.retired_by && record.retired_by == forwardId) {
            record = old;
        } else if (forwardIsInverse && old.retired_by && !record.retired_by) {
            record.retired_by = inverseId;
        } else return false;
    }
    return found == before.size();
}

// First-edit compensation retains adopted identities only when the owner
// supplies the commit-bound legacy graph. Full graph admission remains separate.
bool firstInverseState(const DesignStateV1& after, OperationId forwardId, OperationId inverseId,
                       DesignStateV1& result, const std::span<const ObjectRecord>* legacy = nullptr) {
    result = DesignStateV1{};
    const auto retire = [&](const auto& source, auto& destination) {
        destination = source;
        for (auto& record : destination) {
            if (record.retired_by) return false;
            if (record.origin.kind == IdentityOriginKind::kAdopted) {
                if (!legacy || record.origin.initial_role != record.role ||
                    record.origin.initial_owner != record.current_owner ||
                    record.origin.initial_path != record.current_path) return false;
            } else {
                if (record.origin.kind != IdentityOriginKind::kCreated ||
                    record.origin.creation_operation != forwardId) return false;
                record.retired_by = inverseId;
            }
        }
        return true;
    };
    return retire(after.document_identities, result.document_identities) &&
        retire(after.scoped_identities, result.scoped_identities) &&
        (!legacy || auditDesignIdentityInventory(result, *legacy).issue == IdentityInventoryIssue::kNeedsFinalValidation);
}

bool supportedSimpleProperty(std::uint32_t field, const PropertyValue& value) {
    if (field == 3U) {
        const auto* opacity = std::get_if<float>(&value);
        return opacity && std::isfinite(*opacity) && *opacity >= 0 && *opacity <= 1;
    }
    if (field != 0x100U) return false;
    const auto* fill = std::get_if<FillStyleValue>(&value);
    if (!fill) return false;
    if (std::holds_alternative<NoFill>(*fill)) return true;
    const auto* solid = std::get_if<SolidFill>(fill);
    if (!solid) return false;
    const auto valid = [](float c) { return std::isfinite(c) && c >= 0 && c <= 1; };
    return valid(solid->color.r) && valid(solid->color.g) && valid(solid->color.b) && valid(solid->color.a);
}

bool legacyGraphBounded(std::span<const ObjectRecord> legacy) {
    if (legacy.size() > 1414) return false;
    std::size_t bytes = 0, paragraphs = 0, runs = 0, work = legacy.size() * legacy.size();
    const auto add = [&](std::size_t n) { if (n > 16U * 1024U * 1024U - bytes) return false; bytes += n; return true; };
    const auto charge = [&](std::size_t n) { if (n > 2000000U - work) return false; work += n; return true; };
    for (const auto& o : legacy) {
        if (!charge(1) || !add(1024) || !add(o.placement.order_key.bytes().size()) || !o.erase_masks.empty() ||
            o.properties.entries.size() > 2 || (!o.properties.entries.empty() && o.kind != ObjectKind::kShape)) return false;
        for (const auto& property : o.properties.entries)
            if (!charge(1) || !add(1024) || !supportedSimpleProperty(property.field_id, property.value)) return false;
        if (std::holds_alternative<GroupContent>(o.content)) { if (o.kind != ObjectKind::kGroup) return false; }
        else if (const auto* shape = std::get_if<ShapeContent>(&o.content)) {
            if (o.kind != ObjectKind::kShape || shape->label) return false;
        } else if (const auto* text = std::get_if<RichTextContent>(&o.content)) {
            if (o.kind != ObjectKind::kRichText || text->document.paragraphs.size() > 65535 - paragraphs) return false;
            paragraphs += text->document.paragraphs.size();
            for (const auto& paragraph : text->document.paragraphs) {
                if (!charge(1) || !add(1024) || paragraph.runs.size() > 65535 - runs) return false;
                runs += paragraph.runs.size();
                for (const auto& run : paragraph.runs) if (!charge(1) || !add(1024) || !add(run.text.size())) return false;
            }
        } else return false;
    }
    return true;
}

bool legacyBeforeMatches(const EditDesignStateOpV1& edit, std::span<const ObjectRecord> legacy,
                         const ObjectStore* current) {
    if (!legacyGraphBounded(legacy) || edit.objects.size() > 65535 ||
        legacy.size() * legacy.size() + 32U * edit.objects.size() > 2000000U) return false;
    std::map<ObjectId, const ObjectRecord*> old;
    for (const auto& object : legacy)
        if (object.id.isZero() || !old.emplace(object.id, &object).second) return false;
    std::map<ObjectId, const DesignObjectTransitionV1*> transitions;
    std::size_t expected = old.size();
    for (const auto& item : edit.objects) {
        if (!transitions.emplace(item.object_id, &item).second) return false;
        const auto found = old.find(item.object_id);
        if (item.before ? (found == old.end() || *found->second != *item.before) : found != old.end()) return false;
        if (!item.before && item.after) ++expected;
        if (item.before && !item.after) --expected;
    }
    if (!current) return true;
    if (current->size() != expected) return false;
    for (const auto& [id, value] : old) {
        const auto change = transitions.find(id);
        const auto* actual = current->find(id);
        if (change == transitions.end()) { if (!actual || *actual != *value) return false; }
        else if (change->second->after ? (!actual || *actual != *change->second->after) : actual != nullptr) return false;
    }
    for (const auto& item : edit.objects) if (!item.before && item.after) {
        const auto* actual = current->find(item.object_id);
        if (!actual || *actual != *item.after) return false;
    }
    return true;
}

// Restrict scratch copies and protobuf mapping to a small, explicitly scanned
// subset. Units bound nodes/path elements/bytes visited, not process heap bytes.
struct InverseBudgetScan {
    static constexpr std::size_t limit = 100000;
    std::size_t work = 0;
    bool exhausted = false;
    bool sourceLimit = false;
    bool charge(std::size_t n) { if (n > limit - work) { exhausted = true; return false; } work += n; return true; }
    bool within(std::size_t n, std::size_t cap) { if (n > cap) { sourceLimit = true; return false; } return true; }
    bool path(const SourcePath& p) { return within(p.size(), 33) && charge(p.size()) && validSourcePath(p); }
    bool identity(const IdentityRecord& r) {
        return charge(1) && (!r.origin.initial_path || path(*r.origin.initial_path)) &&
            (!r.current_path || path(*r.current_path)) &&
            (!r.origin.copy_source || path(r.origin.copy_source->source_path));
    }
    bool object(const ObjectRecord& o) {
        if (!charge(1) || !o.erase_masks.empty() || o.properties.entries.size() > 2 ||
            (!o.properties.entries.empty() && o.kind != ObjectKind::kShape) ||
            !charge(o.placement.order_key.bytes().size())) return false;
        for (const auto& property : o.properties.entries)
            if (!charge(1 + 4 + 16) || !supportedSimpleProperty(property.field_id, property.value)) return false;
        if (const auto* frame = std::get_if<FrameContentV1>(&o.content))
            return within(frame->children.size(), 4096) && charge(frame->children.size());
        if (const auto* shape = std::get_if<ShapeContent>(&o.content)) return !shape->label;
        if (std::holds_alternative<GroupContent>(o.content)) return true;
        if (const auto* text = std::get_if<RichTextContent>(&o.content)) {
            if (!within(text->document.paragraphs.size(), 65535) || !charge(text->document.paragraphs.size())) return false;
            std::size_t runs = 0;
            for (const auto& paragraph : text->document.paragraphs) {
                if (paragraph.runs.size() > 65535 - runs) { sourceLimit = true; return false; }
                runs += paragraph.runs.size();
                if (!charge(paragraph.runs.size())) return false;
                for (const auto& run : paragraph.runs) if (!charge(run.text.size())) return false;
            }
            return true;
        }
        if (const auto* instance = std::get_if<ComponentInstanceContentV1>(&o.content)) {
            if (!within(instance->mappings.size(), 65535) || !within(instance->overrides.size(), 65535) ||
                !charge(instance->mappings.size()) || !charge(instance->overrides.size())) return false;
            for (const auto& mapping : instance->mappings) if (!path(mapping.source)) return false;
            for (const auto& item : instance->overrides) {
                const auto* property = std::get_if<PropertyValue>(&item.value);
                if (!charge(16 + 16 + 4 + 16) || item.action != InstanceOverrideAction::kSetValue || !item.target ||
                    item.masked_child || item.target->kind != DesignTargetKind::kProperty ||
                    !item.target->property_field_id || !item.target->instance_source || item.target->text_range_id ||
                    item.target->text_container || !path(*item.target->instance_source) || !property ||
                    !supportedSimpleProperty(*item.target->property_field_id, *property)) return false;
            }
            return true;
        }
        return false;
    }
    bool state(const DesignStateV1& s) {
        // Fixed palette: charge the complete bounded syntax and ledger scan.
        // Admission still requires the owner's graph and identity checks.
        if (boundedThemePalette(s)) return charge(1024);
        if (!s.variables.empty() || !s.modes.empty() || s.active_mode_id || !s.bindings.empty() ||
            !s.local_overrides.empty() || !s.ranges.empty() || !within(s.definitions.size(), 65535) ||
            !within(s.document_identities.size(), 65535) || !within(s.scoped_identities.size(), 65535) ||
            !charge(1 + s.definitions.size())) return false;
        for (const auto& definition : s.definitions) {
            if (!within(definition.source_objects.size(), 4096) || !charge(definition.source_objects.size())) return false;
            for (const auto& value : definition.source_objects) if (!object(value)) return false;
        }
        for (const auto& value : s.document_identities) if (!identity(value)) return false;
        for (const auto& value : s.scoped_identities) if (!identity(value)) return false;
        return true;
    }
};

bool exactIdentityInverse(const Operation& forward, const Operation& inverse,
                          const std::span<const ObjectRecord>* legacy = nullptr) {
    if (forward.id.isZero() || inverse.id.isZero() || forward.id == inverse.id ||
        forward.document_id.isZero() || forward.document_id != inverse.document_id ||
        forward.schema_version != inverse.schema_version || forward.payload_version != inverse.payload_version)
        return false;
    const auto* f = std::get_if<EditDesignStateOpV1>(&forward.payload);
    const auto* i = std::get_if<EditDesignStateOpV1>(&inverse.payload);
    if (!f || !i || !f->after || !i->before || !i->after ||
        i->inverse_of_operation_id != forward.id || !f->text_transitions.empty() ||
        !i->text_transitions.empty() || *i->before != *f->after || f->objects.size() != i->objects.size() ||
        (f->before && !validDesignStateSyntax(*f->before)) || !validDesignStateSyntax(*f->after) ||
        !validDesignStateSyntax(*i->after)) return false;
    for (std::size_t n = 0; n < f->objects.size(); ++n) {
        const auto& a = f->objects[n];
        const auto& b = i->objects[n];
        if (!f->before && a.before && !legacy) return false;
        if (a.object_id != b.object_id || a.before != b.after || a.after != b.before) return false;
    }
    if (!f->before) {
        if (f->inverse_of_operation_id) return false;
        DesignStateV1 expected;
        return (!legacy || legacyBeforeMatches(*f, *legacy, nullptr)) &&
            firstInverseState(*f->after, forward.id, inverse.id, expected, legacy) && expected == *i->after;
    }
    auto expected = *f->before;
    if (!inverseLedger(f->before->document_identities, f->after->document_identities, forward.id, inverse.id,
                       f->inverse_of_operation_id.has_value(), expected.document_identities) ||
        !inverseLedger(f->before->scoped_identities, f->after->scoped_identities, forward.id, inverse.id,
                       f->inverse_of_operation_id.has_value(), expected.scoped_identities)) return false;
    return expected == *i->after;
}
} // namespace

bool validIdentityRecord(const IdentityRecord& record) { return validRecord(record); }
bool validIdentityKey(const IdentityKey& key) { return validKey(key); }

namespace {
IdentityPreflightResult preflightIdentityTransitionImpl(
    DocumentId document, OperationId operation, std::span<const IdentityRecord> before,
    std::span<const IdentityRecord> after, const AppliedOperationView& accepted,
    std::optional<std::array<std::uint8_t, 32>> adoptionBasis,
    std::span<const IdentityMigration> migrations, bool verifiedInverse) try {
    if (document.isZero() || operation.isZero()) return {IdentityPreflightIssue::kInvalid};
    if (before.size() > 131070 || after.size() > 131070 || migrations.size() > 65535)
        return {IdentityPreflightIssue::kLimit};
    using Index = std::map<std::string, const IdentityRecord*>;
    const auto index = [](std::span<const IdentityRecord> values, Index& out) -> IdentityPreflightResult {
        std::size_t documentCount = 0, scopedCount = 0;
        for (const auto& value : values) {
            if (!validRecord(value)) return {IdentityPreflightIssue::kInvalid, value.key.id};
            if (value.key.scope == IdentityScope::kDocument) ++documentCount; else ++scopedCount;
            if (documentCount > 65535 || scopedCount > 65535) return {IdentityPreflightIssue::kLimit, value.key.id};
            if (!out.emplace(keyFor(value.key), &value).second) return {IdentityPreflightIssue::kDuplicate, value.key.id};
        }
        return {};
    };
    Index oldValues, newValues;
    auto result = index(before, oldValues);
    if (result.issue != IdentityPreflightIssue::kNeedsFinalValidation) return result;
    result = index(after, newValues);
    if (result.issue != IdentityPreflightIssue::kNeedsFinalValidation) return result;
    std::map<std::string, const IdentityMigration*> migrationIndex;
    for (const auto& migration : migrations) {
        if (!validKey(migration.key)) return {IdentityPreflightIssue::kInvalid, migration.key.id};
        if (!migrationIndex.emplace(keyFor(migration.key), &migration).second)
            return {IdentityPreflightIssue::kDuplicate, migration.key.id};
    }
    std::set<std::string> usedMigrations;
    for (const auto& [key, oldValue] : oldValues) {
        const auto found = newValues.find(key);
        if (found == newValues.end()) return {IdentityPreflightIssue::kLedgerLoss, oldValue->key.id};
        const auto& next = *found->second;
        if (oldValue->origin != next.origin) return {IdentityPreflightIssue::kOriginChanged, oldValue->key.id};
        if (!allowedRoleChange(oldValue->role, next.role)) return {IdentityPreflightIssue::kRoleChanged, oldValue->key.id};
        // Reattaching a detached identity requires the exact accepted detach
        // and its guarded preimage. A self-declared migration is insufficient.
        if (oldValue->role != IdentityRole::kMaterialized && next.role == IdentityRole::kMaterialized)
            return {IdentityPreflightIssue::kMissingWitness, oldValue->key.id};
        const bool migrated = oldValue->role != next.role || oldValue->current_owner != next.current_owner ||
            oldValue->current_path != next.current_path;
        if (migrated) {
            const auto witness = migrationIndex.find(key);
            if (witness == migrationIndex.end() || !matchesMigration(*witness->second, *oldValue, next))
                return {IdentityPreflightIssue::kMissingWitness, oldValue->key.id};
            usedMigrations.insert(key);
        }
        if ((oldValue->retired_by || next.retired_by) &&
            (oldValue->role != next.role || oldValue->current_owner != next.current_owner ||
             oldValue->current_path != next.current_path))
            return {IdentityPreflightIssue::kRoleChanged, oldValue->key.id};
        if (oldValue->role != next.role && next.role != IdentityRole::kMaterialized &&
            (next.current_owner || next.current_path)) return {IdentityPreflightIssue::kRoleChanged, oldValue->key.id};
        if (!oldValue->retired_by && next.retired_by && *next.retired_by != operation)
            return {IdentityPreflightIssue::kInvalid, oldValue->key.id};
        if (oldValue->retired_by && next.retired_by && oldValue->retired_by != next.retired_by)
            return {IdentityPreflightIssue::kInvalid, oldValue->key.id};
        if (oldValue->retired_by && !next.retired_by) {
            const auto witness = accepted.find(*oldValue->retired_by);
            if (!witness || witness->canonical_operation.id != *oldValue->retired_by)
                return {IdentityPreflightIssue::kMissingWitness, oldValue->key.id};
            if (witness->canonical_operation.document_id != document)
                return {IdentityPreflightIssue::kWrongDocument, oldValue->key.id};
            // The full-operation overload proves the exact accepted inverse;
            // the legacy span overload must always remain closed here.
            if (!verifiedInverse) return {IdentityPreflightIssue::kMissingWitness, oldValue->key.id};
        }
    }
    if (usedMigrations.size() != migrationIndex.size()) return {IdentityPreflightIssue::kInvalid};
    for (const auto& [key, value] : newValues) {
        if (oldValues.contains(key)) continue;
        if (value->retired_by) return {IdentityPreflightIssue::kInvalid, value->key.id};
        if (value->origin.kind == IdentityOriginKind::kCreated && value->origin.creation_operation != operation)
            return {IdentityPreflightIssue::kOriginChanged, value->key.id};
        if (value->origin.kind == IdentityOriginKind::kAdopted &&
            (!adoptionBasis || value->origin.adoption_basis != adoptionBasis))
            return {IdentityPreflightIssue::kMissingWitness, value->key.id};
        // A caller-supplied digest is not an owner-verified migration basis.
        if (value->origin.kind == IdentityOriginKind::kAdopted)
            return {IdentityPreflightIssue::kMissingWitness, value->key.id};
        if (value->origin.initial_role != value->role || value->origin.initial_owner != value->current_owner ||
            value->origin.initial_path != value->current_path) return {IdentityPreflightIssue::kRoleChanged, value->key.id};
    }
    return {};
} catch (const std::bad_alloc&) {
    return {IdentityPreflightIssue::kResource};
}
} // namespace

IdentityPreflightResult preflightIdentityTransition(
    DocumentId document, OperationId operation, std::span<const IdentityRecord> before,
    std::span<const IdentityRecord> after, const AppliedOperationView& accepted,
    std::optional<std::array<std::uint8_t, 32>> adoptionBasis,
    std::span<const IdentityMigration> migrations) {
    return preflightIdentityTransitionImpl(document, operation, before, after, accepted, adoptionBasis, migrations, false);
}

namespace {
IdentityPreflightResult preflightOperationWithLegacy(
    const Operation& candidate, const AppliedOperationView& accepted,
    std::span<const IdentityMigration> migrations, const std::span<const ObjectRecord>* legacy) try {
    const auto* edit = std::get_if<EditDesignStateOpV1>(&candidate.payload);
    if (!edit || !edit->before || !edit->after || !validDesignStateSyntax(*edit->before) ||
        !validDesignStateSyntax(*edit->after)) return {IdentityPreflightIssue::kInvalid};
    bool verifiedInverse = false;
    if (edit->inverse_of_operation_id) {
        const auto entry = accepted.find(*edit->inverse_of_operation_id);
        if (!entry || entry->canonical_operation.id != *edit->inverse_of_operation_id)
            return {IdentityPreflightIssue::kMissingWitness};
        const auto& forward = entry->canonical_operation;
        if (forward.document_id != candidate.document_id) return {IdentityPreflightIssue::kWrongDocument};
        const auto* forwardEdit = std::get_if<EditDesignStateOpV1>(&forward.payload);
        if (!forwardEdit) return {IdentityPreflightIssue::kMissingWitness};
        if (forwardEdit->inverse_of_operation_id) {
            const auto original = accepted.find(*forwardEdit->inverse_of_operation_id);
            if (!original || original->canonical_operation.id != *forwardEdit->inverse_of_operation_id ||
                original->canonical_operation.document_id != candidate.document_id)
                return {IdentityPreflightIssue::kMissingWitness};
            const auto* originalEdit = std::get_if<EditDesignStateOpV1>(&original->canonical_operation.payload);
            if (!originalEdit || originalEdit->inverse_of_operation_id ||
                !exactIdentityInverse(original->canonical_operation, forward, legacy))
                return {IdentityPreflightIssue::kMissingWitness};
        }
        if (!exactIdentityInverse(forward, candidate, legacy)) return {IdentityPreflightIssue::kMissingWitness};
        verifiedInverse = true;
    }
    std::vector<IdentityRecord> before = edit->before->document_identities;
    before.insert(before.end(), edit->before->scoped_identities.begin(), edit->before->scoped_identities.end());
    std::vector<IdentityRecord> after = edit->after->document_identities;
    after.insert(after.end(), edit->after->scoped_identities.begin(), edit->after->scoped_identities.end());
    return preflightIdentityTransitionImpl(candidate.document_id, candidate.id, before, after, accepted,
                                           std::nullopt, migrations, verifiedInverse);
} catch (const std::bad_alloc&) {
    return {IdentityPreflightIssue::kResource};
}
} // namespace

IdentityPreflightResult preflightIdentityTransition(
    const Operation& candidate, const AppliedOperationView& accepted, std::span<const IdentityMigration> migrations) {
    return preflightOperationWithLegacy(candidate, accepted, migrations, nullptr);
}

IdentityPreflightResult preflightIdentityTransition(
    const Operation& candidate, const AppliedOperationView& accepted, std::span<const ObjectRecord> legacy,
    std::span<const IdentityMigration> migrations) {
    return preflightOperationWithLegacy(candidate, accepted, migrations, &legacy);
}

namespace {
std::optional<Operation> constructAcceptedInverseWithLegacy(
    const Operation& original, const ObjectStore& current, OperationId inverseId,
    const AppliedOperationView& accepted, const std::span<const ObjectRecord>* legacy) try {
    if (original.id.isZero() || original.document_id.isZero() || inverseId.isZero() ||
        original.id == inverseId || accepted.find(inverseId)) return std::nullopt;
    const auto entry = accepted.find(original.id);
    if (!entry) return std::nullopt;
    const auto& published = entry->canonical_operation;
    if (published.id != original.id || published.document_id != original.document_id ||
        published.schema_version != original.schema_version || published.payload_version != original.payload_version ||
        published.payload != original.payload) return std::nullopt;
    const auto* edit = std::get_if<EditDesignStateOpV1>(&published.payload);
    if (!edit || !edit->after || current.designState() != edit->after ||
        (edit->before && !validDesignStateSyntax(*edit->before)) || !validDesignStateSyntax(*edit->after) ||
        !edit->text_transitions.empty() || edit->objects.size() > 65535 ||
        (edit->before == edit->after && edit->objects.empty())) return std::nullopt;
    if (!edit->before && edit->objects.empty() && *edit->after == DesignStateV1{}) return std::nullopt;
    if (!edit->before && (edit->inverse_of_operation_id ||
        (legacy ? !legacyBeforeMatches(*edit, *legacy, &current) : current.size() != edit->objects.size()))) return std::nullopt;
    if (edit->inverse_of_operation_id) {
        const auto prior = accepted.find(*edit->inverse_of_operation_id);
        const auto* originalEdit = prior ? std::get_if<EditDesignStateOpV1>(&prior->canonical_operation.payload) : nullptr;
        if (!originalEdit) return std::nullopt;
        if (!originalEdit->before) {
            // A first edit without a retained legacy graph is supported only
            // for a genuinely empty pre-edit document. Check the complete
            // current store, not just the inverse's affected objects.
            if (!legacy) {
                if (current.size() != 0) return std::nullopt;
            } else {
                if (!legacyGraphBounded(*legacy) || current.size() != legacy->size()) return std::nullopt;
                std::set<ObjectId> seen;
                for (const auto& object : *legacy) {
                    const auto* actual = current.find(object.id);
                    if (!seen.insert(object.id).second || !actual || *actual != object) return std::nullopt;
                }
            }
        }
    }
    const ObjectId* previous = nullptr;
    for (const auto& item : edit->objects) {
        if (item.object_id.isZero() || (previous && !(*previous < item.object_id)) ||
            (!edit->before && item.before && !legacy) ||
            (!item.before && !item.after) || (item.before && item.before->id != item.object_id) ||
            (item.after && item.after->id != item.object_id) ||
            (item.before && item.after && *item.before == *item.after)) return std::nullopt;
        const auto* actual = current.find(item.object_id);
        if (item.after ? (!actual || *actual != *item.after) : actual != nullptr) return std::nullopt;
        previous = &item.object_id;
    }
    EditDesignStateOpV1 inverse;
    inverse.before = edit->after;
    if (!edit->before) {
        if (legacy) {
            InverseBudgetScan scan;
            if (!scan.state(*edit->after) || !scan.charge(edit->objects.size())) return std::nullopt;
            for (const auto& item : edit->objects)
                if ((item.before && !scan.object(*item.before)) || (item.after && !scan.object(*item.after))) return std::nullopt;
            for (const auto& object : *legacy) if (!scan.object(object)) return std::nullopt;
        }
        const auto live = current.allObjects();
        if (live.size() != current.size() ||
            auditDesignIdentityInventory(*edit->after, live).issue != IdentityInventoryIssue::kNeedsFinalValidation)
            return std::nullopt;
        DesignStateV1 first;
        if (!firstInverseState(*edit->after, published.id, inverseId, first, legacy)) return std::nullopt;
        inverse.after = std::move(first);
    } else {
        inverse.after = edit->before;
        if (!inverseLedger(edit->before->document_identities, edit->after->document_identities,
                           published.id, inverseId, edit->inverse_of_operation_id.has_value(),
                           inverse.after->document_identities) ||
            !inverseLedger(edit->before->scoped_identities, edit->after->scoped_identities,
                           published.id, inverseId, edit->inverse_of_operation_id.has_value(),
                           inverse.after->scoped_identities)) return std::nullopt;
    }
    inverse.objects = edit->objects;
    for (auto& item : inverse.objects) std::swap(item.before, item.after);
    inverse.inverse_of_operation_id = published.id;
    Operation candidate{inverseId, published.document_id, published.schema_version, published.payload_version,
                        std::move(inverse)};
    if (preflightOperationWithLegacy(candidate, accepted, {}, legacy).issue != IdentityPreflightIssue::kNeedsFinalValidation)
        return std::nullopt;
    return candidate;
} catch (const std::bad_alloc&) {
    return std::nullopt;
}
} // namespace

std::optional<Operation> constructAcceptedIdentityInverse(
    const Operation& original, const ObjectStore& current, OperationId inverseId, const AppliedOperationView& accepted) {
    return constructAcceptedInverseWithLegacy(original, current, inverseId, accepted, nullptr);
}

std::optional<Operation> constructAcceptedIdentityInverse(
    const Operation& original, const ObjectStore& current, OperationId inverseId, const AppliedOperationView& accepted,
    std::span<const ObjectRecord> legacy) {
    return constructAcceptedInverseWithLegacy(original, current, inverseId, accepted, &legacy);
}

DesignHistoryInverseBudgetResult prepareDesignHistoryInverseBudget(
    const Operation& forward, const ObjectStore& before, const ObjectStore& after) try {
    using I = DesignHistoryInverseBudgetIssue;
    const auto* edit = std::get_if<EditDesignStateOpV1>(&forward.payload);
    if (!edit || forward.id.isZero() || forward.document_id.isZero() || !edit->after ||
        edit->inverse_of_operation_id || !edit->text_transitions.empty())
        return {I::kUnsupported};
    if (edit->objects.size() > 65535) return {I::kSourceLimit};
    InverseBudgetScan scan;
    const auto failedScan = [&]() -> DesignHistoryInverseBudgetResult {
        return {scan.exhausted ? I::kWorkLimit : scan.sourceLimit ? I::kSourceLimit : I::kUnsupported};
    };
    if (!scan.charge(edit->objects.size()) || (edit->before && !scan.state(*edit->before)) ||
        !scan.state(*edit->after)) return failedScan();
    for (const auto& item : edit->objects)
        if ((item.before && !scan.object(*item.before)) || (item.after && !scan.object(*item.after))) return failedScan();
    if (before.designState() != edit->before || after.designState() != edit->after) return {I::kGuard};
    std::vector<ObjectRecord> legacy;
    if (!edit->before && before.size() != 0) {
        if (before.size() > 1414) return {I::kSourceLimit};
        bool failed = false;
        if (!ObjectScan::visit(before, [&](const ObjectRecord& object) {
                if (!scan.object(object)) { failed = true; return false; }
                return true;
            })) return failed ? failedScan() : DesignHistoryInverseBudgetResult{I::kUnsupported};
        legacy = before.allObjects();
        if (legacy.size() != before.size() || !legacyGraphBounded(legacy) ||
            !legacyBeforeMatches(*edit, legacy, &after)) return {I::kGuard};
    } else if (!edit->before && after.size() != edit->objects.size()) return {I::kGuard};
    bool detach = false;
    const ObjectId* previous = nullptr;
    for (const auto& item : edit->objects) {
        if (item.before && item.after && item.before->kind == ObjectKind::kComponentInstance &&
            item.after->kind == ObjectKind::kGroup) detach = true;
        if (item.object_id.isZero() || (previous && !(*previous < item.object_id)) ||
            (!item.before && !item.after) || (!edit->before && item.before && legacy.empty()) ||
            (item.before && item.before->id != item.object_id) || (item.after && item.after->id != item.object_id) ||
            (item.before && item.after && *item.before == *item.after)) return {I::kGuard};
        const auto* a = before.find(item.object_id); const auto* b = after.find(item.object_id);
        if ((item.before ? (!a || *a != *item.before) : a != nullptr) ||
            (item.after ? (!b || *b != *item.after) : b != nullptr)) return {I::kGuard};
        previous = &item.object_id;
    }
    if (!edit->before && edit->objects.empty() && *edit->after == DesignStateV1{}) return {I::kGuard};
    if (!edit->before) {
        auto live = after.allObjects();
        if (live.size() != after.size()) return {I::kGuard};
        if (auditDesignIdentityInventory(*edit->after, live).issue != IdentityInventoryIssue::kNeedsFinalValidation)
            return {I::kGuard};
    }
    const auto normalized = normalizeOperation(forward);
    if (!normalized.ok() || normalized.value.payload != forward.payload)
        return {I::kEncoding, 0, 0, SemanticError::kInvalidSemanticValue};
    const auto forwardMeasure = SemanticCodec::measureProtobufOperation(forward);
    if (!forwardMeasure.ok()) return {I::kEncoding, 0, 0, forwardMeasure.error};
    // Every Id128 has the same wire length. This local measurement value is
    // never returned, submitted, reserved, or treated as accepted history.
    OperationId sample{ObjectId::fromUint64(1)};
    if (sample == forward.id) sample = OperationId{ObjectId::fromUint64(2)};
    EditDesignStateOpV1 inverse;
    inverse.before = edit->after;
    if (!edit->before) {
        DesignStateV1 root;
        const std::span<const ObjectRecord> legacySpan{legacy};
        if (!firstInverseState(*edit->after, forward.id, sample, root, legacy.empty() ? nullptr : &legacySpan)) return {I::kUnsupported};
        inverse.after = std::move(root);
    } else {
        inverse.after = edit->before;
        // Only measure this bounded detach. An inverse still requires
        // accepted operation evidence and is never admitted by this scan.
        // A failed role migration must not fall back to an unchanged ledger.
        if (detach) {
            if (before.size() != 1 || after.size() != 2 || edit->objects.size() != 2) return {I::kUnsupported};
            const auto prior = before.allObjects();
            if (prior.size() != 1 || !exactComponentDetach(*edit->before, prior.front(),
                *edit->after, after.allObjects(), forward.id, ResourceManifest{})) return {I::kUnsupported};
        } else if (!inverseLedger(edit->before->document_identities, edit->after->document_identities,
                           forward.id, sample, false, inverse.after->document_identities) ||
            !inverseLedger(edit->before->scoped_identities, edit->after->scoped_identities,
                           forward.id, sample, false, inverse.after->scoped_identities)) return {I::kUnsupported};
    }
    inverse.objects = edit->objects;
    for (auto& item : inverse.objects) std::swap(item.before, item.after);
    inverse.inverse_of_operation_id = forward.id;
    Operation candidate{sample, forward.document_id, forward.schema_version, forward.payload_version, std::move(inverse)};
    const auto measure = SemanticCodec::measureProtobufOperation(candidate);
    if (!measure.ok()) return {I::kEncoding, 0, 0, measure.error};
    return {I::kReady, measure.bytes, scan.work};
} catch (const std::bad_alloc&) {
    return {DesignHistoryInverseBudgetIssue::kResource};
}
} // namespace canvas::semantic::internal
