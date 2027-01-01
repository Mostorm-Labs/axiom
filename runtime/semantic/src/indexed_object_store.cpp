#include "canvas/semantic/indexed_object_store.hpp"

#include "object_index.hpp"
#include "object_store_mutator.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "canvas/semantic/apply_plan.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include <type_traits>
#include "canvas/semantic/object_content.hpp"
#include "g1_08_indexed_access_probe_internal.hpp"

#include <map>
#include <new>
#include <set>
#include <utility>

namespace canvas::semantic {

namespace {
constexpr bool isInk(const ObjectRecord& record) noexcept {
    return record.kind == ObjectKind::kVectorStroke || record.kind == ObjectKind::kDabStroke;
}
thread_local bool probe_enabled = false;
thread_local internal::IndexedAccessProbeSnapshot probe{};
thread_local std::size_t failReservation = 0;

void reserveDirectOwner(const ObjectRecord& record, std::set<ObjectId>& owners) noexcept {
    if (!std::holds_alternative<RichTextContent>(record.content)) return;
    try {
        if (failReservation && --failReservation == 0) throw std::bad_alloc{};
        owners.insert(record.id);
    } catch (const std::bad_alloc&) {
        ++probe.failed_text_reservations;
        // An absent node keeps richTextCount above the indexed count.
        // Paragraph checks then scan all records until the gap is repaired.
    }
}
}

class IndexedObjectStore::Storage final {
  public:
    std::map<ObjectId, ObjectRecord> records;
    std::size_t inkCount = 0;
    // A text edit can replace every paragraph in an indexed owner,
    // and different owners may contain the same paragraph identity.
    std::size_t richTextCount = 0;
    std::set<ObjectId> richTextOwners;

    void added(const ObjectRecord& record, std::set<ObjectId>& reservedOwners) noexcept {
        inkCount += isInk(record);
        if (std::holds_alternative<RichTextContent>(record.content)) {
            ++richTextCount;
            // Transfer a preallocated node even for a prepared replacement.
            richTextOwners.insert(reservedOwners.extract(record.id));
        }
    }
    void removed(const ObjectRecord& record) noexcept {
        inkCount -= isInk(record);
        if (std::holds_alternative<RichTextContent>(record.content)) {
            --richTextCount;
            richTextOwners.erase(record.id);
        }
    }
};

IndexedObjectStore::IndexedObjectStore()
    : storage_(std::make_unique<Storage>()), object_index_(std::make_unique<internal::ObjectIndex>()) {}

IndexedObjectStore::~IndexedObjectStore() = default;

std::size_t IndexedObjectStore::size() const noexcept {
    return storage_->records.size();
}

std::size_t IndexedObjectStore::inkStrokeCount() const noexcept {
    return storage_->inkCount;
}

std::vector<ObjectId> IndexedObjectStore::inkStrokeIds() const {
    std::vector<ObjectId> result;
    result.reserve(storage_->inkCount);
    for (const auto& [id, record] : storage_->records)
        if (isInk(record)) result.push_back(id);
    return result;
}

bool IndexedObjectStore::contains(const ObjectId& id) const noexcept {
    if (probe_enabled) { ++probe.contains_calls; }
    return storage_->records.contains(id);
}

const ObjectRecord* IndexedObjectStore::find(const ObjectId& id) const noexcept {
    if (probe_enabled) { ++probe.find_calls; }
    const auto record_it = storage_->records.find(id);
    return record_it == storage_->records.end() ? nullptr : &record_it->second;
}

bool IndexedObjectStore::containsRichTextParagraph(const ObjectId& id) const noexcept {
    const auto matches = [&](const ObjectRecord& record) {
        if (probe_enabled) { ++probe.paragraph_owner_visits; }
        const auto* rich = std::get_if<RichTextContent>(&record.content);
        if (!rich) return false;
        for (const auto& paragraph : rich->document.paragraphs)
            if (paragraph.id == id) return true;
        return false;
    };
    if (storage_->richTextOwners.size() == storage_->richTextCount) {
        for (const auto& owner : storage_->richTextOwners) {
            if (matches(storage_->records.at(owner))) return true;
        }
        return false;
    }
    // A missing reservation must never permit an ID collision.
    for (const auto& entry : storage_->records)
        if (matches(entry.second)) return true;
    return false;
}

std::vector<ObjectRecord> IndexedObjectStore::allObjects() const {
    if (probe_enabled) { ++probe.all_objects_calls; probe.all_objects_records_materialized += storage_->records.size(); }
    std::vector<ObjectRecord> result;
    result.reserve(storage_->records.size());
    for (const auto& [id, record] : storage_->records) {
        static_cast<void>(id);
        result.push_back(record);
    }
    return result;
}

std::vector<ObjectId> IndexedObjectStore::referencedTextFonts() const {
    std::set<ObjectId> result;
    for (const auto& [id, record] : storage_->records) {
        internal::visitFontReferences(record, [&](const auto& font) {
            if (font) result.insert(font->value);
        });
    }
    return {result.begin(), result.end()};
}

std::vector<std::uint8_t> IndexedObjectStore::lastChildOrderBytes(
    const std::optional<ObjectId>& parent_id) const {
    return object_index_->lastChildOrderBytes(parent_id);
}

std::vector<ObjectRecord> IndexedObjectStore::children(
    const std::optional<ObjectId>& parent_id) const {
    if (probe_enabled) { ++probe.children_calls; }
    std::vector<ObjectRecord> result;
    const std::vector<ObjectId> child_ids = object_index_->children(parent_id);
    result.reserve(child_ids.size());
    for (const ObjectId& child_id : child_ids) {
        const auto record_it = storage_->records.find(child_id);
        if (record_it != storage_->records.end()) {
            result.push_back(record_it->second);
            if (probe_enabled) { ++probe.children_records_materialized; }
        }
    }
    return result;
}

bool IndexedObjectStore::insertFreshInternal(ObjectRecord record) {
    if (probe_enabled) { ++probe.insert_fresh_calls; }
    std::set<ObjectId> reservedOwners;
    reserveDirectOwner(record, reservedOwners);
    const auto [record_it, inserted] = storage_->records.emplace(record.id, std::move(record));
    if (!inserted) {
        return false;
    }
    storage_->added(record_it->second, reservedOwners);
    object_index_->insert(record_it->second);
    return true;
}

bool IndexedObjectStore::replaceExistingInternal(ObjectRecord record) {
    if (probe_enabled) { ++probe.replace_existing_calls; }
    const auto record_it = storage_->records.find(record.id);
    if (record_it == storage_->records.end()) {
        return false;
    }

    std::set<ObjectId> reservedOwners;
    reserveDirectOwner(record, reservedOwners);
    object_index_->erase(record_it->second);
    storage_->removed(record_it->second);
    storage_->added(record, reservedOwners);
    record_it->second = std::move(record);
    object_index_->insert(record_it->second);
    return true;
}

bool IndexedObjectStore::eraseExistingInternal(const ObjectId& id) {
    if (probe_enabled) { ++probe.erase_existing_calls; }
    const auto record_it = storage_->records.find(id);
    if (record_it == storage_->records.end()) {
        return false;
    }

    object_index_->erase(record_it->second);
    storage_->removed(record_it->second);
    storage_->records.erase(record_it);
    return true;
}

bool IndexedObjectStore::indexMatchesRebuildInternal() const {
    if (probe_enabled) { ++probe.index_rebuild_check_calls; }
    internal::ObjectIndex rebuilt;
    for (const auto& [id, record] : storage_->records) {
        static_cast<void>(id);
        rebuilt.insert(record);
    }
    return object_index_->equals(rebuilt);
}

} // namespace canvas::semantic

namespace canvas::semantic::internal {

class PreparedIndexedContainerApply::State final {
  public:
    explicit State(IndexedObjectStore& value) : store(value) {}
    IndexedObjectStore& store;
    std::map<ObjectId, ObjectRecord> reserved_records;
    std::set<ObjectId> reservedTextOwners;
    std::vector<ObjectId> replacements;
    std::vector<ObjectId> deletes;
    ObjectIndex::ParentPatch parents;
    ObjectIndex::ConnectorPatch connectors;
    std::unique_ptr<ObjectIndex> stagedIndex;
};

PreparedIndexedContainerApply::PreparedIndexedContainerApply(std::unique_ptr<State> state) : state_(std::move(state)) {}
PreparedIndexedContainerApply::~PreparedIndexedContainerApply() = default;

void PreparedIndexedContainerApply::publish() noexcept {
    static_assert(std::is_nothrow_move_assignable_v<ObjectRecord>);
    auto& storage = *state_->store.storage_;
    auto& records = storage.records;
    for (const auto& id : state_->replacements) {
        auto prepared = state_->reserved_records.find(id);
        auto& current = records.find(id)->second;
        storage.removed(current);
        storage.added(prepared->second, state_->reservedTextOwners);
        current = std::move(prepared->second);
        state_->reserved_records.erase(prepared);
    }
    while (!state_->reserved_records.empty()) {
        auto inserted = records.insert(state_->reserved_records.extract(state_->reserved_records.begin()));
        if (inserted.inserted) storage.added(inserted.position->second, state_->reservedTextOwners);
    }
    for (const auto& id : state_->deletes) {
        const auto it = records.find(id);
        if (it == records.end()) continue;
        storage.removed(it->second);
        records.erase(it);
    }
    if (state_->stagedIndex) {
        state_->store.object_index_.swap(state_->stagedIndex);
    } else {
        state_->store.object_index_->publishParentChanges(std::move(state_->parents));
        state_->store.object_index_->publishConnectorChanges(std::move(state_->connectors));
    }
}

std::unique_ptr<PreparedIndexedContainerApply> ObjectStoreMutator::takeEraseReplacement(
    IndexedObjectStore& store, PreparedApplyPlan& plan) {
    const auto* add = std::get_if<AddEraseMasksOp>(&plan.operation.payload);
    if (!add || add->items.size() != 1 || plan.replacements.size() != 1 || plan.manifest ||
        !plan.creates.empty() || !plan.deletes.empty()) return {};
    auto& record = plan.replacements.front();
    const auto id = record.id;
    const auto* current = store.find(id);
    // Stateful validation has already copied the stroke and its prior masks.
    // An erase cannot edit parent or connector indexes. Keep the existing
    // atomic publish path, moving only the validated, unpublished copy.
    if (id != add->items.front().object_id || !current || !isInk(record) ||
        current->kind != record.kind || current->placement != record.placement) return {};
    auto state = std::make_unique<PreparedIndexedContainerApply::State>(store);
    state->replacements.push_back(id);
    state->reserved_records.emplace(id, std::move(record));
    plan.replacements.clear();
    return std::unique_ptr<PreparedIndexedContainerApply>(new PreparedIndexedContainerApply(std::move(state)));
}

std::unique_ptr<PreparedIndexedContainerApply> ObjectStoreMutator::prepareContainerPlan(
    IndexedObjectStore& store, const PreparedApplyPlan& plan, bool admitted,
    const ObjectStore* stagedBefore, std::size_t intentOperation) {
    const auto kind = plan.operation.kind();
    if (kind != OperationKind::kSetSectionContent && kind != OperationKind::kEditContainerTopology &&
        (!admitted || (kind != OperationKind::kInsertObjects && kind != OperationKind::kRestoreObjects &&
        kind != OperationKind::kDeleteObjects && kind != OperationKind::kSetTransforms &&
        kind != OperationKind::kPatchProperties && kind != OperationKind::kEditTable && kind != OperationKind::kSetShapeKind && kind != OperationKind::kAddEraseMasks))) return {};
    if (plan.manifest) return {};
    auto state = std::make_unique<PreparedIndexedContainerApply::State>(store);
    std::vector<ObjectIndex::ParentEntry> before, after;
    std::vector<ObjectRecord> connectorBefore, connectorAfter;
    for (const auto& record : plan.creates) {
        if (!admitted && record.kind != ObjectKind::kGroup && record.kind != ObjectKind::kSection) return {};
        if (stagedBefore) observeIntentPrepare(120U, intentOperation);
        if (!state->reserved_records.emplace(record.id, record).second) return {};
        if (std::holds_alternative<RichTextContent>(record.content)) state->reservedTextOwners.insert(record.id);
        if (stagedBefore) observeIntentPrepare(121U, intentOperation);
        after.push_back({record.id, record.placement});
        if (record.kind == ObjectKind::kConnector) connectorAfter.push_back(record);
    }
    for (const auto& record : plan.replacements) {
        const auto* current = stagedBefore ? stagedBefore->find(record.id) : store.find(record.id);
        if (!current || current->kind != record.kind ||
            (record.kind == ObjectKind::kConnector && current->content != record.content)) return {};
        if (stagedBefore) observeIntentPrepare(120U, intentOperation);
        if (!state->reserved_records.emplace(record.id, record).second) return {};
        if (std::holds_alternative<RichTextContent>(record.content)) state->reservedTextOwners.insert(record.id);
        if (stagedBefore) observeIntentPrepare(121U, intentOperation);
        state->replacements.push_back(record.id);
        if (current->placement != record.placement) {
            before.push_back({current->id, current->placement});
            after.push_back({record.id, record.placement});
        }
    }
    for (const auto& id : plan.deletes) {
        const auto* current = stagedBefore ? stagedBefore->find(id) : store.find(id);
        if (!current || (!admitted && current->kind != ObjectKind::kGroup && current->kind != ObjectKind::kSection)) return {};
        if (current->kind == ObjectKind::kConnector) connectorBefore.push_back(*current);
        before.push_back({id, current->placement});
        state->deletes.push_back(id);
    }
    if (stagedBefore) {
        StagedObjectView stagedAfter(*stagedBefore);
        for (const auto& record : plan.creates) if (!stagedAfter.stageCreate(record)) return {};
        for (const auto& record : plan.replacements) if (!stagedAfter.stageReplace(record)) return {};
        for (const auto& id : plan.deletes) if (!stagedAfter.stageDelete(id)) return {};
        observeIntentPrepare(122U, intentOperation);
        state->stagedIndex = std::make_unique<ObjectIndex>();
        for (const auto& record : stagedAfter.allObjects()) state->stagedIndex->insert(record);
        observeIntentPrepare(123U, intentOperation);
    } else {
        state->parents = store.object_index_->prepareParentChanges(before, after);
        state->connectors = store.object_index_->prepareConnectorChanges(connectorBefore, connectorAfter);
    }
    return std::unique_ptr<PreparedIndexedContainerApply>(new PreparedIndexedContainerApply(std::move(state)));
}

namespace {
struct StagedLookupState {
    const IndexedObjectStore* base = nullptr;
    std::map<ObjectId, ObjectRecord> overlays;
    std::set<ObjectId> deletes;
};
thread_local std::map<const StagedObjectView*, StagedLookupState> staged_states;
}

void noteStagedBase(const StagedObjectView& staged, const ObjectStore& store) {
    auto& state = staged_states[&staged];
    state.base = dynamic_cast<const IndexedObjectStore*>(&store);
}

void forgetStagedBase(const StagedObjectView& staged) noexcept {
    staged_states.erase(&staged);
}

void noteStagedCreate(const StagedObjectView& staged, const ObjectRecord& record) {
    staged_states[&staged].overlays[record.id] = record;
}

void noteStagedReplace(const StagedObjectView& staged, const ObjectRecord& record) {
    staged_states[&staged].overlays[record.id] = record;
    staged_states[&staged].deletes.erase(record.id);
}

void noteStagedDelete(const StagedObjectView& staged, const ObjectId& id) {
    staged_states[&staged].overlays.erase(id);
    staged_states[&staged].deletes.insert(id);
}

namespace {
bool references(const ObjectRecord& record, const ObjectId& target) {
    if (record.kind != ObjectKind::kConnector) return false;
    const auto* content = std::get_if<ConnectorContent>(&record.content);
    if (content == nullptr) return false;
    for (const ConnectorEndpoint* endpoint : {&content->start, &content->end}) {
        if (const auto* attached = std::get_if<AttachedEndpoint>(&endpoint->value);
            attached != nullptr && attached->target_object_id == target) return true;
    }
    return false;
}
}

bool stagedUsesIndexed(const StagedObjectView& staged) {
    const auto it = staged_states.find(&staged);
    return it != staged_states.end() && it->second.base != nullptr;
}

std::vector<ObjectId> stagedConnectorsReferencing(const StagedObjectView& staged,
                                                  const ObjectId& target) {
    const auto state_it = staged_states.find(&staged);
    if (state_it == staged_states.end() || state_it->second.base == nullptr) return {};
    const auto base_ids = ObjectStoreMutator::connectorsReferencing(*state_it->second.base, target);
    std::set<ObjectId> ids(base_ids.begin(), base_ids.end());
    for (const auto& [id, record] : state_it->second.overlays) {
        ids.erase(id);
        if (references(record, target)) ids.insert(id);
    }
    for (const auto& id : state_it->second.deletes) ids.erase(id);
    return {ids.begin(), ids.end()};
}

bool ObjectStoreMutator::insertFresh(IndexedObjectStore& store, ObjectRecord record) {
    return store.insertFreshInternal(std::move(record));
}

bool ObjectStoreMutator::replaceExisting(IndexedObjectStore& store, ObjectRecord record) {
    return store.replaceExistingInternal(std::move(record));
}

bool ObjectStoreMutator::eraseExisting(IndexedObjectStore& store, const ObjectId& id) {
    return store.eraseExistingInternal(id);
}

bool ObjectStoreMutator::indexMatchesRebuild(const IndexedObjectStore& store) {
    return store.indexMatchesRebuildInternal();
}

std::vector<ObjectId> ObjectStoreMutator::connectorsReferencing(
    const IndexedObjectStore& store, const ObjectId& target) {
    return store.object_index_->connectorsReferencing(target);
}

} // namespace canvas::semantic::internal

namespace canvas::semantic::internal {

void failTextOwnerReservationOn(std::size_t attempt) { failReservation = attempt; }
void resetIndexedAccessProbe() { probe = {}; failReservation = 0; }
void enableIndexedAccessProbe(bool enabled) { probe_enabled = enabled; }
IndexedAccessProbeSnapshot snapshotIndexedAccessProbe() { return probe; }

std::vector<ObjectId> indexedConnectorsReferencing(
    const IndexedObjectStore& store, const ObjectId& target) {
    return ObjectStoreMutator::connectorsReferencing(store, target);
}

} // namespace canvas::semantic::internal
