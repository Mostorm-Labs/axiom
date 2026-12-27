#include "design_identity_inventory.hpp"
#include "design_identity_preflight.hpp"
#include "design_value_validation.hpp"

#include <map>
#include <new>

namespace canvas::semantic::internal {
namespace {
constexpr std::size_t kMaxWork = 16000000;
struct KeyLess final {
    bool operator()(const IdentityKey& a, const IdentityKey& b) const {
        return identityKeyOrder(a) < identityKeyOrder(b);
    }
};
struct Expected final {
    IdentityRole role;
    std::optional<ObjectId> owner;
    std::optional<SourcePath> path;
};

class Inventory final {
  public:
    IdentityInventoryResult result() const { return result_; }
    bool add(IdentityKey key, IdentityRole role, std::optional<ObjectId> owner = {},
             const SourcePath* path = nullptr) {
        if (!validIdentityKey(key) || (path && !validSourcePath(*path)))
            return fail(IdentityInventoryIssue::kInvalid, key.id);
        const bool doc = key.scope == IdentityScope::kDocument;
        auto& count = doc ? documentCount_ : scopedCount_;
        if (count == 65535 || work_ >= kMaxWork) return fail(IdentityInventoryIssue::kLimit, key.id);
        ++count;
        // A tree comparison is bounded by a 16-bit collection cap; include a
        // conservative fixed comparison charge and path copying before insert.
        const auto cost = 32U + (path ? path->size() : 0U);
        if (cost > kMaxWork - work_) return fail(IdentityInventoryIssue::kLimit, key.id);
        work_ += cost;
        Expected entry{role, owner, std::nullopt};
        if (path) entry.path = *path;
        if (!expected_.emplace(key, std::move(entry)).second)
            return fail(IdentityInventoryIssue::kDuplicate, key.id);
        return true;
    }
    bool doc(ObjectId id, IdentityRole role, std::optional<ObjectId> owner = {}, const SourcePath* path = nullptr) {
        return add({IdentityScope::kDocument, id, {}, {}}, role, owner, path);
    }
    bool text(ObjectId owner, const TextContainer& container, const RichTextContent& content) {
        for (const auto& paragraph : content.document.paragraphs)
            if (!add({IdentityScope::kParagraph, paragraph.id, owner, container}, IdentityRole::kParagraph)) return false;
        return true;
    }
    bool object(const ObjectRecord& object, bool source) {
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
        if ((object.kind == ObjectKind::kComponentInstance) != (instance != nullptr))
            return fail(IdentityInventoryIssue::kInvalid, object.id);
        if (!doc(object.id, source ? IdentityRole::kSourceObject :
                 instance ? IdentityRole::kInstance : IdentityRole::kObject)) return false;
        if (instance) {
            for (const auto& mapping : instance->mappings)
                if (!doc(mapping.materialized_id, IdentityRole::kMaterialized, object.id, &mapping.source)) return false;
            for (const auto& value : instance->overrides)
                if (!doc(value.override_id, IdentityRole::kInstanceOverride)) return false;
        }
        if (const auto* rich = std::get_if<RichTextContent>(&object.content)) {
            if (object.kind != ObjectKind::kRichText) return fail(IdentityInventoryIssue::kInvalid, object.id);
            if (!text(object.id, {TextContainerKind::kTextObject, {}, {}}, *rich)) return false;
        }
        if (const auto* shape = std::get_if<ShapeContent>(&object.content)) {
            if (object.kind != ObjectKind::kShape) return fail(IdentityInventoryIssue::kInvalid, object.id);
            if (shape->label && !text(object.id, {TextContainerKind::kShapeLabel, {}, {}}, *shape->label)) return false;
        }
        if (const auto* table = std::get_if<TableContent>(&object.content)) {
            if (object.kind != ObjectKind::kTable || (table->columns.empty() && !table->cells.empty()) ||
                (!table->columns.empty() && table->rows.size() > 65535U / table->columns.size()) ||
                table->rows.size() * table->columns.size() != table->cells.size())
                return fail(IdentityInventoryIssue::kInvalid, object.id);
            for (const auto& row : table->rows)
                if (!add({IdentityScope::kTableRow, row.id, object.id, {}}, IdentityRole::kTableRow)) return false;
            for (const auto& column : table->columns)
                if (!add({IdentityScope::kTableColumn, column.id, object.id, {}}, IdentityRole::kTableColumn)) return false;
            for (std::size_t r = 0; r < table->rows.size(); ++r)
                for (std::size_t c = 0; c < table->columns.size(); ++c)
                    if (!text(object.id, {TextContainerKind::kTableCell, table->rows[r].id, table->columns[c].id},
                              table->cells[r * table->columns.size() + c].text)) return false;
        }
        return true;
    }
    bool compare(const std::vector<IdentityRecord>& records, IdentityScope scope) {
        if (records.size() > 65535) return fail(IdentityInventoryIssue::kLimit, {});
        std::map<IdentityKey, const IdentityRecord*, KeyLess> indexed;
        for (const auto& record : records) {
            if (work_ > kMaxWork - 32U) return fail(IdentityInventoryIssue::kLimit, record.key.id);
            work_ += 32U;
            if (!validIdentityRecord(record) || ((record.key.scope == IdentityScope::kDocument) != (scope == IdentityScope::kDocument)))
                return fail(IdentityInventoryIssue::kInvalid, record.key.id);
            if (!indexed.emplace(record.key, &record).second) return fail(IdentityInventoryIssue::kDuplicate, record.key.id);
        }
        for (const auto& [key, value] : expected_) {
            if ((key.scope == IdentityScope::kDocument) != (scope == IdentityScope::kDocument)) continue;
            const auto found = indexed.find(key);
            if (found == indexed.end() || found->second->retired_by) return fail(IdentityInventoryIssue::kMissing, key.id);
            const auto& record = *found->second;
            if (record.role != value.role || record.current_owner != value.owner || record.current_path != value.path)
                return fail(IdentityInventoryIssue::kRole, key.id);
        }
        for (const auto& [key, record] : indexed)
            if (!record->retired_by && !expected_.contains(key)) return fail(IdentityInventoryIssue::kMissing, key.id);
        return true;
    }
  private:
    bool fail(IdentityInventoryIssue issue, ObjectId id) { result_ = {issue, id}; return false; }
    std::map<IdentityKey, Expected, KeyLess> expected_;
    IdentityInventoryResult result_{};
    std::size_t documentCount_ = 0, scopedCount_ = 0, work_ = 0;
};
}

IdentityInventoryResult auditDesignIdentityInventory(const DesignStateV1& state, std::span<const ObjectRecord> live) try {
    Inventory result;
    if (state.version != 1) return {IdentityInventoryIssue::kInvalid, {}};
    if (live.size() > 65535 || state.definitions.size() > 65535)
        return {IdentityInventoryIssue::kLimit, {}};
    for (const auto& definition : state.definitions) {
        if (!result.doc(definition.definition_id, IdentityRole::kDefinition)) return result.result();
        if (definition.source_objects.size() > 4096) return {IdentityInventoryIssue::kLimit, definition.definition_id};
        for (const auto& object : definition.source_objects) if (!result.object(object, true)) return result.result();
    }
    for (const auto& object : live) if (!result.object(object, false)) return result.result();
    for (const auto& value : state.variables) if (!result.doc(value.variable_id, IdentityRole::kVariable)) return result.result();
    for (const auto& value : state.modes) if (!result.doc(value.mode_id, IdentityRole::kMode)) return result.result();
    for (const auto& value : state.bindings) if (!result.doc(value.binding_id, IdentityRole::kBinding)) return result.result();
    for (const auto& value : state.local_overrides) if (!result.doc(value.override_id, IdentityRole::kLocalOverride)) return result.result();
    for (const auto& range : state.ranges)
        if (!result.doc(range.range_id, IdentityRole::kRange) || !result.doc(range.start.endpoint_id, IdentityRole::kEndpoint) ||
            !result.doc(range.end.endpoint_id, IdentityRole::kEndpoint)) return result.result();
    if (!result.compare(state.document_identities, IdentityScope::kDocument) ||
        !result.compare(state.scoped_identities, IdentityScope::kParagraph)) return result.result();
    return {};
} catch (const std::bad_alloc&) { return {IdentityInventoryIssue::kResource, {}}; }

} // namespace canvas::semantic::internal
