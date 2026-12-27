#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/interaction/editor_history.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <new>
#include <set>
#include <type_traits>
#include <utility>
#include "undoable_command.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/canonical_commit_record.hpp"
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include "qualification_checkpoint.hpp"
#endif

namespace canvas::interaction {
#if defined(AXIOM_MSE_OBSERVE_ALLOCATION)
thread_local void (*observeIntentHistoryAllocation)(bool) noexcept = nullptr;
#endif

bool historyExpectationsMatch(const semantic::ObjectStore& store,
                               std::span<const HistoryExpectation> expectations) noexcept {
    for (const auto& expected : expectations) {
        if (expected.aspect == HistoryAspect::kDocumentBackground) {
            if (store.documentBackground() != expected.background) return false;
            continue;
        }
        if (expected.aspect == HistoryAspect::kDesignState) {
            const auto& current = store.designState();
            if (current.has_value() != static_cast<bool>(expected.designState) ||
                (current && *current != *expected.designState)) return false;
            continue;
        }
        const auto* current = store.find(expected.objectId);
        if (!expected.record) { if (current != nullptr) return false; continue; }
        if (!current || current->kind != expected.record->kind ||
            current->kind_version != expected.record->kind_version) return false;
        const auto& record = *expected.record;
        switch (expected.aspect) {
            case HistoryAspect::kDocumentBackground: break;
            case HistoryAspect::kDesignState: break;
            case HistoryAspect::kTopology:
                if (current->placement != record.placement || current->transform != record.transform) return false;
                break;
            case HistoryAspect::kRichTextContent: if (current->content != record.content) return false; break;
            case HistoryAspect::kWholeRecord: if (*current != record) return false; break;
            case HistoryAspect::kTransform: if (current->transform != record.transform) return false; break;
            case HistoryAspect::kPlacement: if (current->placement != record.placement) return false; break;
            case HistoryAspect::kSize: {
                const auto* a=std::get_if<semantic::ShapeContent>(&current->content);
                const auto* b=std::get_if<semantic::ShapeContent>(&record.content);
                if (a != nullptr && b != nullptr) {
                    if (a->width != b->width || a->height != b->height) return false;
                    break;
                }
                const auto* imageA = std::get_if<semantic::ImageContent>(&current->content);
                const auto* imageB = std::get_if<semantic::ImageContent>(&record.content);
                if (imageA != nullptr && imageB != nullptr) {
                    if (imageA->width != imageB->width || imageA->height != imageB->height)
                        return false;
                    break;
                }
                const auto* stickyA = std::get_if<semantic::StickyContent>(&current->content);
                const auto* stickyB = std::get_if<semantic::StickyContent>(&record.content);
                if (stickyA == nullptr || stickyB == nullptr ||
                    stickyA->width != stickyB->width || stickyA->height != stickyB->height)
                    return false;
                break;
            }
            case HistoryAspect::kProperties:
                for (const auto field:expected.fields) {
                    const auto find=[field](const semantic::PropertyBag& bag)->const semantic::PropertyValue* {
                        for (const auto& entry:bag.entries) if(entry.field_id==field)return &entry.value;
                        return nullptr;
                    };
                    const auto* a=find(current->properties);const auto* b=find(record.properties);
                    if ((a==nullptr)!=(b==nullptr) || (a && *a!=*b)) return false;
                }
                break;
        }
    }
    return true;
}

namespace {
std::optional<std::vector<HistoryExpectation>> designRedoExpectations(
    std::span<const HistoryExpectation> before, const semantic::Operation& inverse) {
    const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&inverse.payload);
    // The actual compensation must retain a root; the original before may
    // still be absent. Never synthesize a before image for a first edit.
    if (!edit || !edit->after || edit->objects.size() > 65535U) return std::nullopt;
    // Normalized transitions are strictly ordered. Validate this before using
    // binary lookup so a large compensation cannot cause quadratic work.
    for (std::size_t i = 0; i < edit->objects.size(); ++i) {
        if (edit->objects[i].object_id.isZero() ||
            (i && !(edit->objects[i - 1U].object_id < edit->objects[i].object_id))) return std::nullopt;
    }
    std::vector<HistoryExpectation> result(before.begin(), before.end());
    std::set<semantic::ObjectId> objects;
    bool foundDesign = false;
    for (auto& expected : result) {
        if (expected.aspect == HistoryAspect::kDesignState) {
            if (foundDesign) return std::nullopt;
            foundDesign = true;
            expected.designState = std::make_shared<const semantic::DesignStateV1>(*edit->after);
            continue;
        }
        if (expected.aspect != HistoryAspect::kWholeRecord ||
            !objects.insert(expected.objectId).second) return std::nullopt;
        const auto it = std::lower_bound(edit->objects.begin(), edit->objects.end(), expected.objectId,
            [](const auto& item, const auto& id) { return item.object_id < id; });
        if (it == edit->objects.end() || it->object_id != expected.objectId ||
            it->after != expected.record) return std::nullopt;
    }
    if (!foundDesign || objects.size() != edit->objects.size()) return std::nullopt;
    return result;
}

bool acceptedOperationMatches(const semantic::AppliedOperationView& ledger,
                              const semantic::Operation& expected,
                              semantic::OperationId id, bool allowRestoredInsert = false) try {
    const auto entry = ledger.find(id);
    if (!entry) return false;
    const auto& actual = entry->canonical_operation;
    bool payloadMatches = actual.payload == expected.payload;
    if (!payloadMatches && allowRestoredInsert) {
        const auto* insert = std::get_if<semantic::InsertObjectsOp>(&expected.payload);
        const auto* restored = std::get_if<semantic::RestoreObjectsOp>(&actual.payload);
        payloadMatches = insert && restored && insert->objects == restored->objects &&
            std::all_of(insert->objects.begin(), insert->objects.end(), [](const auto& object) {
                return object.kind == semantic::ObjectKind::kRichText || object.kind == semantic::ObjectKind::kImage;
            });
    }
    return actual.id == id && actual.document_id == expected.document_id &&
        actual.schema_version == expected.schema_version &&
        actual.payload_version == expected.payload_version && payloadMatches;
} catch (const std::bad_alloc&) { return false; }

bool supportedForward(const semantic::Operation& operation) noexcept {
    using semantic::OperationKind;
    switch (operation.kind()) {
        case OperationKind::kAddStroke:
        case OperationKind::kInsertObjects:
        case OperationKind::kSetTransforms:
        case OperationKind::kDeleteObjects:
        case OperationKind::kSplitStrokes:
        case OperationKind::kAddEraseMasks:
        case OperationKind::kSetPlacements:
        case OperationKind::kPatchProperties:
        case OperationKind::kSetObjectSize:
        case OperationKind::kSetImageContent:
        case OperationKind::kEditTable:
        case OperationKind::kEditRichText:
        case OperationKind::kSetConnectorContent:
            return true;
        default:
            return false;
    }
}

bool supportedInverse(const semantic::Operation& operation) noexcept {
    using semantic::OperationKind;
    switch (operation.kind()) {
        case OperationKind::kDeleteObjects:
        case OperationKind::kRestoreObjects:
        case OperationKind::kSetTransforms:
        case OperationKind::kRemoveEraseMasks:
        case OperationKind::kSetPlacements:
        case OperationKind::kPatchProperties:
        case OperationKind::kSetObjectSize:
        case OperationKind::kSetImageContent:
        case OperationKind::kEditTable:
        case OperationKind::kEditRichText:
        case OperationKind::kSetConnectorContent:
            return true;
        default:
            return false;
    }
}
} // namespace

EditorHistory::PreparedDesignHistoryReservation::PreparedDesignHistoryReservation(
    EditorHistory* owner, PreparedEntry entry, semantic::SemanticGeneration generation,
    std::uint64_t revision, std::size_t cursor, std::size_t size,
    std::size_t bytes, std::size_t work) noexcept
    : owner_(owner), entry_(std::move(entry)), generation_(generation), revision_(revision),
      cursor_(cursor), size_(size), inverseWireBytes_(bytes), boundedWorkUnits_(work) {}

EditorHistory::PreparedDesignHistoryReservation::PreparedDesignHistoryReservation(
    PreparedDesignHistoryReservation&& other) noexcept
    : owner_(std::exchange(other.owner_, nullptr)), entry_(std::move(other.entry_)),
      generation_(other.generation_), revision_(other.revision_), cursor_(other.cursor_),
      size_(other.size_), inverseWireBytes_(other.inverseWireBytes_),
      boundedWorkUnits_(other.boundedWorkUnits_), checked_(other.checked_) {
    other.checked_ = false;
}

std::optional<EditorHistory::PreparedDesignHistoryReservation> EditorHistory::prepareDesignHistoryReservation(
    const semantic::PreparedApplyPlan& plan, const semantic::StatefulValidationContext& context,
    const semantic::StagedObjectView& after, semantic::SemanticGeneration generation, bool intent) try {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return std::nullopt;
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
    if (designCompensationActive_ || historyRevision_ == std::numeric_limits<std::uint64_t>::max() || cursor_ >= entries_.max_size() ||
        generation.value() == std::numeric_limits<std::uint64_t>::max()) return std::nullopt;
    auto prepared = prepareDesignHistory(plan, context, after);
    if (!prepared) return std::nullopt;
    PreparedEntry entry;
    entry.forward = plan.operation;
    // A forward template only selects the design compensation path; the real
    // inverse is constructed from the accepted ledger at undo with a fresh ID.
    entry.inverse.push_back(plan.operation);
    if (intent) entry.intentForwards.push_back(plan.operation);
    entry.before = std::move(prepared->before);
    entry.after = std::move(prepared->after);
    entry.admissionRequired = true;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::historyCheckpoint(fc08Qualification_, this,
        canvas::qualification::Point::kHistBeforeReserve, plan.operation, entries_.size(), cursor_)) return std::nullopt;
#endif
    entries_.reserve(cursor_ + 1U);
    auto reservation = PreparedDesignHistoryReservation(this, std::move(entry), generation, historyRevision_,
        cursor_, entries_.size(), prepared->inverseWireBytes, prepared->boundedWorkUnits);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::historyCheckpoint(fc08Qualification_, this,
        canvas::qualification::Point::kHistReady, plan.operation, entries_.size(), cursor_)) return std::nullopt;
#endif
    return std::optional<PreparedDesignHistoryReservation>(std::move(reservation));
} catch (const std::bad_alloc&) { return std::nullopt; }

bool EditorHistory::checkDesignHistoryReservation(PreparedDesignHistoryReservation& reservation,
    const semantic::PreparedApplyPlan& plan, const semantic::StatefulValidationContext& context,
    const semantic::StagedObjectView& after, semantic::SemanticGeneration generation) const {
    reservation.checked_ = false;
    const auto& f = reservation.entry_.forward;
    if (reservation.owner_ != this || reservation.revision_ != historyRevision_ ||
        reservation.cursor_ != cursor_ || reservation.size_ != entries_.size() ||
        reservation.generation_ != generation || cursor_ >= entries_.capacity() ||
        plan.operation.id != f.id || plan.operation.document_id != f.document_id ||
        plan.operation.schema_version != f.schema_version || plan.operation.payload_version != f.payload_version ||
        plan.operation.payload != f.payload ||
        !historyExpectationsMatch(context.objects, reservation.entry_.before) ||
        !historyExpectationsMatch(after, reservation.entry_.after)) return false;
    const auto prepared = prepareDesignHistory(plan, context, after);
    if (!prepared || prepared->inverseWireBytes != reservation.inverseWireBytes_ ||
        prepared->boundedWorkUnits != reservation.boundedWorkUnits_) return false;
    reservation.checked_ = true;
    return true;
}

bool EditorHistory::designPublicationReady(const PreparedDesignHistoryReservation& reservation,
    const semantic::CanonicalCommitRecord& record, const semantic::Operation& published) const noexcept {
    const auto& f = reservation.entry_.forward;
    return !(!reservation.checked_ || reservation.owner_ != this || reservation.revision_ != historyRevision_ ||
        reservation.cursor_ != cursor_ || reservation.size_ != entries_.size() || cursor_ >= entries_.capacity() ||
        record.operation_id != f.id || record.before_generation != reservation.generation_ ||
        record.source != semantic::ApplySource::kLocalInteraction ||
        record.commit_stamp.runtime_epoch.value() == 0U || record.commit_stamp.ordinal.value() == 0U ||
        record.after_generation.value() != reservation.generation_.value() + 1U ||
        published.id != f.id || published.document_id != f.document_id ||
        published.schema_version != f.schema_version || published.payload_version != f.payload_version ||
        published.payload != f.payload);
}

void EditorHistory::commitDesignHistoryReservation(PreparedDesignHistoryReservation&& reservation,
    const semantic::CanonicalCommitRecord& record, const semantic::Operation& published) noexcept {
    if ((!designHandoff_ || !designHandoff_->sealed(record, published)) &&
        !designPublicationReady(reservation, record, published)) std::terminate();
    reservation.checked_ = false;
    reservation.owner_ = nullptr;
    commitPrepared(std::move(reservation.entry_));
}

bool EditorHistory::record(semantic::Operation forward,
                           std::vector<semantic::Operation> inverse) {
    return recordConditional(std::move(forward),std::move(inverse),{},{});
}

bool EditorHistory::recordConditional(semantic::Operation forward,
    std::vector<semantic::Operation> inverse, std::vector<HistoryExpectation> before,
    std::vector<HistoryExpectation> after) {
    if (designCompensationActive_ || designHandoff_) return false;
    auto prepared=prepareRecord(forward,inverse,std::move(before),std::move(after));
    if(!prepared) return false;
    commitPrepared(std::move(*prepared));return true;
}
std::optional<EditorHistory::PreparedEntry> EditorHistory::prepareRecord(
    const semantic::Operation& forward,const std::vector<semantic::Operation>& inverse,
    std::vector<HistoryExpectation> before,std::vector<HistoryExpectation> after) {
    if (designCompensationActive_) return std::nullopt;
    return prepareValidatedRecord(forward, inverse, std::move(before), std::move(after), false);
}
std::optional<EditorHistory::PreparedEntry> EditorHistory::prepareValidatedRecord(
    const semantic::Operation& forward, const std::vector<semantic::Operation>& inverse,
    std::vector<HistoryExpectation> before, std::vector<HistoryExpectation> after, bool admitted) {
    G5_SCOPE(g5History,g5::Tag::history_prepare,g5::Purpose::none);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return std::nullopt;
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
    if (!(admitted ? supportsUndoableCommand(forward.kind()) : supportedForward(forward)) || inverse.empty() || forward.id.isZero()) {
        return std::nullopt;
    }
    for (const auto& item : inverse) {
        if (!(admitted ? supportsUndoableCommand(item.kind()) : supportedInverse(item)) || item.document_id != forward.document_id || item.id.isZero()) {
            return std::nullopt;
        }
    }
    try {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
        if (canvas::qualification::historyCheckpoint(fc08Qualification_, this,
            canvas::qualification::Point::kHistBeforeReserve, forward, entries_.size(), cursor_)) return std::nullopt;
#endif
        entries_.reserve(cursor_+1);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
        PreparedEntry fc08Prepared{forward,inverse,std::move(before),std::move(after),admitted,{}};
        if (canvas::qualification::historyCheckpoint(fc08Qualification_, this,
            canvas::qualification::Point::kHistReady, forward, entries_.size(), cursor_)) return std::nullopt;
        return fc08Prepared;
#else
        return PreparedEntry{forward,inverse,std::move(before),std::move(after),admitted,{}};
#endif
    } catch(const std::bad_alloc&) { return std::nullopt; }
}
std::optional<EditorHistory::PreparedEntry> EditorHistory::prepareIntentRecord(
    std::vector<semantic::Operation> forwards, std::vector<semantic::Operation> inverses,
    std::vector<HistoryExpectation> before, std::vector<HistoryExpectation> after) try {
    if (designCompensationActive_ || forwards.empty() || inverses.empty()) return std::nullopt;
    for (const auto& op : forwards)
        if (!supportsUndoableCommand(op.kind()) || op.id.isZero() ||
            op.document_id != forwards.front().document_id) return std::nullopt;
    for (const auto& op : inverses)
        if (!supportsUndoableCommand(op.kind()) || op.id.isZero() ||
            op.document_id != forwards.front().document_id) return std::nullopt;
#if defined(AXIOM_MSE_OBSERVE_ALLOCATION)
    if (observeIntentHistoryAllocation) observeIntentHistoryAllocation(true);
#endif
    entries_.reserve(cursor_ + 1U);
    auto first = forwards.front();
#if defined(AXIOM_MSE_OBSERVE_ALLOCATION)
    if (observeIntentHistoryAllocation) observeIntentHistoryAllocation(false);
#endif
    return PreparedEntry{std::move(first), std::move(inverses), std::move(before),
                         std::move(after), true, std::move(forwards)};
} catch (const std::bad_alloc&) { return std::nullopt; }

std::optional<EditorHistory::PreparedEntry> EditorHistory::prepareGroupedIntentRecord(
    semantic::ObjectId groupId, std::vector<semantic::Operation> forwards,
    std::vector<semantic::Operation> inverses, std::vector<HistoryExpectation> before,
    std::vector<HistoryExpectation> after, const semantic::ObjectStore& current,
    const semantic::ObjectStore& finalState) try {
    if (designCompensationActive_ || groupId.isZero() || forwards.empty() || forwards.size() > 4096U ||
        !historyExpectationsMatch(current, before))
        return std::nullopt;
    auto found = entries_.size();
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].groupId == groupId) { found = i; break; }
    if (found == entries_.size()) {
        auto entry = prepareIntentRecord(std::move(forwards), std::move(inverses),
                                         std::move(before), std::move(after));
        if (entry) entry->groupId = groupId;
        return entry;
    }
    if (found >= cursor_ || !historyExpectationsMatch(current, entries_[found].after))
        return std::nullopt;
    const auto& prior = entries_[found];
    if (prior.intentForwards.size() + forwards.size() > 4096U) return std::nullopt;
    const auto touchesSameObject = [](const HistoryExpectation& a, const HistoryExpectation& b) {
        const auto domain = [](HistoryAspect aspect) {
            if (aspect == HistoryAspect::kDocumentBackground) return 1;
            if (aspect == HistoryAspect::kDesignState) return 2;
            return 0;
        };
        return domain(a.aspect) == domain(b.aspect) && a.objectId == b.objectId;
    };
    // Moving the group to the newest history position must not reorder an
    // intervening local edit on one of the group's targets.
    for (std::size_t i = found + 1U; i < cursor_; ++i) {
        if (entries_[i].before.empty()) return std::nullopt;
        for (const auto& other : entries_[i].before) {
            for (const auto& item : prior.before) if (touchesSameObject(other, item)) return std::nullopt;
            for (const auto& item : before) if (touchesSameObject(other, item)) return std::nullopt;
        }
    }

    auto combinedBefore = prior.before;
    auto combinedAfter = prior.after;
    for (auto& item : combinedAfter) {
        if (item.aspect == HistoryAspect::kDocumentBackground) {
            item.background = finalState.documentBackground();
        } else if (item.aspect == HistoryAspect::kDesignState) {
            const auto& state = finalState.designState();
            item.designState = state ? std::make_shared<const semantic::DesignStateV1>(*state) : nullptr;
        } else {
            const auto* record = finalState.find(item.objectId);
            item.record = record ? std::optional<semantic::ObjectRecord>(*record) : std::nullopt;
        }
    }
    for (const auto& item : before) {
        bool covered = false;
        for (const auto& old : combinedBefore) {
            if (!touchesSameObject(old, item)) continue;
            if (old.aspect == HistoryAspect::kWholeRecord) { covered = true; break; }
            if (item.aspect == HistoryAspect::kWholeRecord) return std::nullopt;
            if (old.aspect != item.aspect) continue;
            if (item.aspect != HistoryAspect::kProperties || old.fields == item.fields) {
                covered = true; break;
            }
            for (const auto field : item.fields)
                if (std::find(old.fields.begin(), old.fields.end(), field) != old.fields.end())
                    return std::nullopt;
        }
        if (covered) continue;
        combinedBefore.push_back(item);
        const auto matching = std::find_if(after.begin(), after.end(), [&](const auto& value) {
            return value.objectId == item.objectId && value.aspect == item.aspect && value.fields == item.fields;
        });
        if (matching == after.end()) return std::nullopt;
        combinedAfter.push_back(*matching);
    }
    auto combinedForwards = prior.intentForwards;
    combinedForwards.insert(combinedForwards.end(), forwards.begin(), forwards.end());
    inverses.insert(inverses.end(), prior.inverse.begin(), prior.inverse.end());
    auto entry = prepareIntentRecord(std::move(combinedForwards), std::move(inverses),
                                     std::move(combinedBefore), std::move(combinedAfter));
    if (entry) { entry->groupId = groupId; entry->replacedGroupIndex = found; }
    return entry;
} catch (const std::bad_alloc&) { return std::nullopt; }

void EditorHistory::commitPrepared(PreparedEntry&& entry) noexcept {
    G5_SCOPE(g5History,g5::Tag::history_finalize,g5::Purpose::none);
    static_assert(std::is_nothrow_move_constructible_v<PreparedEntry>);
    static_assert(std::is_nothrow_move_assignable_v<PreparedEntry>);
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return;
#endif
    entries_.resize(cursor_);
    if (entry.replacedGroupIndex) {
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(*entry.replacedGroupIndex));
        --cursor_;
        entry.replacedGroupIndex.reset();
    }
    entries_.push_back(std::move(entry));
    cursor_ = entries_.size();
    if (historyRevision_ != std::numeric_limits<std::uint64_t>::max()) ++historyRevision_;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    canvas::qualification::historyTransition(fc08Qualification_, this,
        entries_.back().forward.id, entries_.back().forward.document_id, entries_.size(), cursor_);
#endif
}

class HistoryCommandAdmission final : public semantic::OperationAdmission {
  public:
    explicit HistoryCommandAdmission(EditorHistory* history, const semantic::Operation& requested,
        std::span<const HistoryExpectation> expected = {})
        : history_(history), requested_(requested), expected_(expected) {}
    bool admit(const semantic::PreparedApplyPlan& plan,
        const semantic::StatefulValidationContext& context,
        const semantic::StagedObjectView& after) override {
        if (called_) return false;
        called_ = true;
        const auto normalized = semantic::normalizeOperation(requested_);
        if (!normalized.ok() || plan.operation.id != normalized.value.id ||
            plan.operation.document_id != normalized.value.document_id ||
            plan.operation.schema_version != normalized.value.schema_version ||
            plan.operation.payload_version != normalized.value.payload_version ||
            plan.operation.payload != normalized.value.payload || (!expected_.empty() &&
            (!historyExpectationsMatch(context.objects, expected_) || !historyFootprintMatches(plan, expected_)))) return false;
        if (plan.operation.kind() == semantic::OperationKind::kEditDesignState) {
            if (!history_ || !expected_.empty()) return false;
            const auto generation = history_->submit_.historyAdmissionGeneration();
            if (!generation) return false;
            auto prepared = history_->prepareDesignHistoryReservation(plan, context, after, *generation, false);
            if (!prepared) return false;
            designEntry.emplace(std::move(*prepared));
            const auto current = history_->submit_.historyAdmissionGeneration();
            if (!current || !history_->checkDesignHistoryReservation(*designEntry, plan, context, after, *current)) {
                designEntry.reset();
                return false;
            }
            admitted_ = true;
            return true;
        }
        auto command = prepareUndoableCommand(plan, context, after);
        if (!command) return false;
        if (history_) {
            entry = history_->prepareValidatedRecord(command->forward, {command->inverse},
                std::move(command->before), std::move(command->after), true);
            admitted_ = entry.has_value();
            return admitted_;
        }
        admitted_ = true;
        return admitted_;
    }
    [[nodiscard]] bool admitted() const noexcept { return admitted_; }
    static bool ready(void* context, const semantic::CanonicalCommitRecord& record,
                      const semantic::Operation& operation) noexcept {
        auto& self = *static_cast<HistoryCommandAdmission*>(context);
        return self.history_ && self.admitted_ && self.designEntry && !self.designCommitted_ &&
            self.history_->designPublicationReady(*self.designEntry, record, operation);
    }
    static void commitDesign(void* context, const semantic::CanonicalCommitRecord& record,
                             const semantic::Operation& published) noexcept {
        auto& self = *static_cast<HistoryCommandAdmission*>(context);
        self.ownerPublishes = self.history_ && self.history_->designHandoff_ &&
            self.history_->designHandoff_->sealed(record, published);
        if (!self.ownerPublishes && !ready(context, record, published))
            std::terminate();
        self.history_->commitDesignHistoryReservation(std::move(*self.designEntry), record, published);
        self.designEntry.reset();
        self.designCommitted_ = true;
    }
    bool ownerPublishes = false;
    [[nodiscard]] bool designCommitted() const noexcept { return designCommitted_; }
    std::optional<EditorHistory::PreparedEntry> entry;
  private:
    std::optional<EditorHistory::PreparedDesignHistoryReservation> designEntry;
    EditorHistory* history_;
    const semantic::Operation& requested_;
    std::span<const HistoryExpectation> expected_;
    bool called_ = false;
    bool admitted_ = false;
    bool designCommitted_ = false;
};
bool EditorHistory::executeUndoable(const semantic::Operation& forward) try {
    if (designCompensationActive_ || designHandoff_) return false;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return false;
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
    HistoryCommandAdmission admission(this, forward);
    if (forward.kind() == semantic::OperationKind::kEditDesignState) {
        DesignHandoff handoff{*this, forward, &HistoryCommandAdmission::ready, &HistoryCommandAdmission::commitDesign, &admission, nullptr};
        const auto result = submit_.submitDesignAdmitted(forward, admission,
            &HistoryCommandAdmission::commitDesign, &admission);
        using Disposition = HistorySubmitPort::DesignSubmitDisposition;
        // The sealed owner has already delivered Scene and Session synchronously.
        // Only independent submit ports need the generic publication handshake.
        if (admission.ownerPublishes) return true;
        if (result == Disposition::kApplied) {
            if (!admission.designCommitted()) std::terminate();
            submit_.publishAdmitted();
            return true;
        }
        if (admission.designCommitted()) std::terminate();
        return result == Disposition::kAlreadyApplied;
    }
    if (!submit_.submitAdmitted(forward, semantic::ApplySource::kLocalInteraction, admission).accepted) return false;
    if (admission.entry) commitPrepared(std::move(*admission.entry));
    submit_.publishAdmitted();
    return true;
} catch (const std::bad_alloc&) { return false; }

bool EditorHistory::containsAppliedGroup(semantic::ObjectId id) const noexcept {
    for (std::size_t i=0; i<cursor_; ++i) if (entries_[i].groupId==id) return true;
    return false;
}

bool EditorHistory::identityKnown(const semantic::OperationId& id) const noexcept {
    if (std::find(emittedOperationIds_.begin(), emittedOperationIds_.end(), id) !=
        emittedOperationIds_.end()) {
        return true;
    }
    for (const auto& entry : entries_) {
        if (entry.forward.id == id) return true;
        for (const auto& forward : entry.intentForwards) {
            if (forward.id == id) return true;
        }
        for (const auto& inverse : entry.inverse) {
            if (inverse.id == id) return true;
        }
    }
    return false;
}

std::optional<semantic::Operation> EditorHistory::constructDesignCompensation(
    const Entry& entry, bool redo, const HistorySubmitPort::DesignOperationIdReservation& reservation) {
    const auto* ledger = submit_.acceptedOperations();
    if (!ledger || entry.forward.kind() != semantic::OperationKind::kEditDesignState ||
        !acceptedOperationMatches(*ledger, entry.forward, entry.forward.id)) return std::nullopt;
    semantic::OperationId originId = entry.forward.id;
    if (redo) {
        if (entry.latestCommitted.size() != 1U) return std::nullopt;
        originId = entry.latestCommitted.front();
    } else if (!entry.latestCommitted.empty()) {
        // The identity owner currently supports only one inverse and one redo.
        return std::nullopt;
    }
    const auto original = ledger->find(originId);
    if (!original || original->canonical_operation.id != originId ||
        original->canonical_operation.document_id != entry.forward.document_id) return std::nullopt;
    const auto* originalEdit = std::get_if<semantic::EditDesignStateOpV1>(&original->canonical_operation.payload);
    if (!originalEdit || (redo && originalEdit->inverse_of_operation_id != entry.forward.id) ||
        (!redo && originalEdit->inverse_of_operation_id)) return std::nullopt;
    const auto freshId = reservation.id();
    auto candidate = submit_.constructReservedDesignHistoryInverse(original->canonical_operation, reservation);
    if (!candidate || candidate->id != freshId || candidate->document_id != entry.forward.document_id ||
        candidate->schema_version != entry.forward.schema_version ||
        candidate->payload_version != entry.forward.payload_version) return std::nullopt;
    const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&candidate->payload);
    if (!edit || edit->inverse_of_operation_id != originId) return std::nullopt;
    return candidate;
}

bool EditorHistory::submitDesignCompensation(bool redo) try {
    if (designCompensationActive_ || designHandoff_) return false;
    struct ActiveGuard final {
        bool& active;
        explicit ActiveGuard(bool& value) noexcept : active(value) { active = true; }
        ~ActiveGuard() { active = false; }
    } activeGuard{designCompensationActive_};
    if (redo ? !canRedo() : !canUndo()) return false;
    auto& entry = entries_[redo ? cursor_ : cursor_ - 1U];
    if (entry.forward.kind() != semantic::OperationKind::kEditDesignState ||
        !entry.admissionRequired || entry.inverse.size() != 1U ||
        entry.intentForwards.size() > 1U || entry.groupId ||
        historyRevision_ == std::numeric_limits<std::uint64_t>::max()) return false;
    const auto generation = submit_.historyAdmissionGeneration();
    if (!generation || generation->value() == std::numeric_limits<std::uint64_t>::max()) return false;
    const auto revision = historyRevision_;
    const auto cursor = cursor_;
    const auto size = entries_.size();
    auto reservation = submit_.reserveDesignCompensationId();
    if (!reservation) return false;
    const auto id = reservation->id();
    if (id.isZero() || identityKnown(id)) return false;
    auto candidate = constructDesignCompensation(entry, redo, *reservation);
    if (!candidate || !semantic::SemanticCodec::measureProtobufOperation(*candidate).ok()) return false;
    std::optional<std::vector<HistoryExpectation>> redoExpectations;
    if (!redo) {
        redoExpectations = designRedoExpectations(entry.before, *candidate);
        if (!redoExpectations) return false;
    }
    if (emittedOperationIds_.size() == emittedOperationIds_.max_size()) return false;
    std::vector<semantic::OperationId> latest;
    latest.push_back(id);
    emittedOperationIds_.reserve(emittedOperationIds_.size() + 1U);
    const auto currentGeneration = submit_.historyAdmissionGeneration();
    if (!currentGeneration || *currentGeneration != *generation || reservation->id() != id ||
        historyRevision_ != revision || cursor_ != cursor || entries_.size() != size) return false;
    struct Commit final {
        EditorHistory* history;
        const semantic::Operation* candidate;
        semantic::SemanticGeneration generation;
        std::uint64_t revision;
        std::size_t cursor, size;
        std::vector<semantic::OperationId>* latest;
        std::optional<std::vector<HistoryExpectation>>* redoExpectations;
        const HistorySubmitPort::DesignOperationIdReservation* reservation;
        bool redo, committed = false, ownerPublishes = false;
        static bool ready(void* context, const semantic::CanonicalCommitRecord& record,
                          const semantic::Operation& published) noexcept {
            auto& self = *static_cast<Commit*>(context);
            const auto& expected = *self.candidate;
            auto& history = *self.history;
            return !(self.committed || !history.designCompensationActive_ || self.reservation->id() != expected.id ||
                history.historyRevision_ != self.revision ||
                history.cursor_ != self.cursor || history.entries_.size() != self.size ||
                history.emittedOperationIds_.size() == history.emittedOperationIds_.capacity() ||
                record.source != semantic::ApplySource::kUndoRedo || record.operation_id != expected.id ||
                record.before_generation != self.generation ||
                record.after_generation.value() != self.generation.value() + 1U ||
                record.commit_stamp.runtime_epoch.value() == 0U || record.commit_stamp.ordinal.value() == 0U ||
                published.id != expected.id || published.document_id != expected.document_id ||
                published.schema_version != expected.schema_version || published.payload_version != expected.payload_version ||
                published.payload != expected.payload);
        }
        static void apply(void* context, const semantic::CanonicalCommitRecord& record,
                          const semantic::Operation& published) noexcept {
            auto& self = *static_cast<Commit*>(context);
            const auto& expected = *self.candidate;
            auto& history = *self.history;
            self.ownerPublishes = history.designHandoff_ && history.designHandoff_->sealed(record, published);
            if (!self.ownerPublishes && !ready(context, record, published)) std::terminate();
            auto& item = history.entries_[self.redo ? self.cursor : self.cursor - 1U];
            history.emittedOperationIds_.push_back(expected.id);
            if (*self.redoExpectations) item.before.swap(**self.redoExpectations);
            item.latestCommitted.swap(*self.latest);
            if (self.redo) { item.acceptedUndoId.reset(); ++history.cursor_; }
            else { item.acceptedUndoId = expected.id; --history.cursor_; }
            ++history.historyRevision_;
            self.committed = true;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
            canvas::qualification::historyTransition(history.fc08Qualification_, &history,
                expected.id, expected.document_id, history.entries_.size(), history.cursor_);
#endif
        }
    } commit{this, &*candidate, *generation, revision, cursor, size, &latest,
             &redoExpectations, reservation.get(), redo};
    const auto& expectations = redo ? entry.before : entry.after;
    DesignHandoff handoff{*this, *candidate, &Commit::ready, &Commit::apply, &commit, reservation.get()};
    const auto result = submit_.submitReservedDesignCompensation(*candidate, expectations, *reservation,
                                                                  &Commit::apply, &commit);
    using Disposition = HistorySubmitPort::DesignSubmitDisposition;
    if (commit.ownerPublishes) return true;
    if (result == Disposition::kApplied) {
        if (!commit.committed) std::terminate();
        submit_.publishAdmitted();
        return true;
    }
    if (commit.committed) std::terminate();
    return false;
} catch (...) { return false; }

bool EditorHistory::submitFresh(std::span<const semantic::Operation> operations,
                               std::span<const HistoryExpectation> expectations, bool admissionRequired,
                               std::vector<semantic::OperationId>* committed,
                               Entry* designEntry, bool redo) try {
    (void)redo;
    std::vector<semantic::Operation> fresh(operations.begin(), operations.end());
    if (std::any_of(fresh.begin(), fresh.end(), [](const auto& operation) {
            return operation.kind() == semantic::OperationKind::kEditDesignState;
        })) return false;
    std::optional<std::vector<HistoryExpectation>> redoExpectations;
    if (designEntry && designEntry->forward.kind() == semantic::OperationKind::kEditDesignState &&
        (fresh.size() != 1U || fresh.front().kind() != semantic::OperationKind::kEditDesignState ||
         !admissionRequired)) return false;
    std::vector<semantic::OperationId> allocated;
    allocated.reserve(fresh.size());
    for (auto& operation : fresh) {
        const auto id = submit_.allocateOperationId();
        if (id.isZero() || identityKnown(id) ||
            std::find(allocated.begin(), allocated.end(), id) != allocated.end()) {
            return false;
        }
        operation.id = id;
        allocated.push_back(id);
    }
    emittedOperationIds_.reserve(emittedOperationIds_.size()+allocated.size());
    if (admissionRequired) {
        if (fresh.size() != 1U) return false;
        HistoryCommandAdmission admission(nullptr, fresh.front(), expectations);
        if (!submit_.submitAdmitted(fresh.front(), semantic::ApplySource::kUndoRedo, admission).accepted ||
            !admission.admitted()) return false;
    } else if (!submit_.submitConditional(fresh, semantic::ApplySource::kUndoRedo, expectations).accepted) return false;
    emittedOperationIds_.insert(emittedOperationIds_.end(), allocated.begin(), allocated.end());
    if (redoExpectations) designEntry->before.swap(*redoExpectations);
    if (committed) committed->swap(allocated);
    return true;
} catch (const std::bad_alloc&) { return false; }

bool EditorHistory::submitFreshIntent(std::span<const semantic::Operation> operations,
                                      std::span<const HistoryExpectation> expectations,
                                      bool redo) try {
    if (!intentSubmit_ || operations.empty()) return false;
    auto& entry = entries_[redo ? cursor_ : cursor_ - 1U];
    const bool design = entry.forward.kind() == semantic::OperationKind::kEditDesignState ||
        std::any_of(operations.begin(), operations.end(), [](const auto& op) {
        return op.kind() == semantic::OperationKind::kEditDesignState;
    });
    if (design) return false;
    if (!design) {
        if (const auto* ledger = submit_.acceptedOperations()) {
            for (const auto& original : entry.intentForwards)
                if (!acceptedOperationMatches(*ledger, original, original.id)) return false;
            if (redo && entry.latestCommitted.empty()) return false;
            const auto& expected = redo ? entry.inverse : entry.intentForwards;
            if (!entry.latestCommitted.empty() && entry.latestCommitted.size() != expected.size()) return false;
            for (std::size_t i = 0; i < entry.latestCommitted.size(); ++i)
                if (!acceptedOperationMatches(*ledger, expected[i], entry.latestCommitted[i])) return false;
        }
    }
    std::vector<semantic::Operation> fresh(operations.begin(), operations.end());
    std::optional<std::vector<HistoryExpectation>> redoExpectations;
    std::vector<semantic::OperationId> allocated;
    allocated.reserve(fresh.size());
    for (auto& operation : fresh) {
        const auto id = submit_.allocateOperationId();
        if (id.isZero() || identityKnown(id) ||
            std::find(allocated.begin(), allocated.end(), id) != allocated.end()) return false;
        operation.id = id;
        allocated.push_back(id);
    }
    emittedOperationIds_.reserve(emittedOperationIds_.size() + allocated.size());
    struct Commit final {
        EditorHistory* history;
        std::vector<semantic::OperationId>* ids;
        std::optional<std::vector<HistoryExpectation>>* redoExpectations;
        bool redo;
        static void apply(void* context) noexcept {
            auto& self = *static_cast<Commit*>(context);
            self.history->emittedOperationIds_.insert(self.history->emittedOperationIds_.end(),
                                                       self.ids->begin(), self.ids->end());
            auto& entry = self.history->entries_[self.redo ? self.history->cursor_ : self.history->cursor_ - 1U];
            if (*self.redoExpectations) entry.before.swap(**self.redoExpectations);
            entry.latestCommitted.swap(*self.ids);
            if (self.redo) ++self.history->cursor_; else --self.history->cursor_;
            if (self.history->historyRevision_ != std::numeric_limits<std::uint64_t>::max())
                ++self.history->historyRevision_;
        }
    } commit{this, &allocated, &redoExpectations, redo};
    return intentSubmit_(intentContext_, fresh, expectations, &Commit::apply, &commit);
} catch (const std::bad_alloc&) { return false; }

bool EditorHistory::undo() {
    if (designCompensationActive_ || designHandoff_) return false;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return false;
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
    if (!canUndo()) return false;
    if (entries_[cursor_ - 1U].forward.kind() == semantic::OperationKind::kEditDesignState)
        return submitDesignCompensation(false);
    if (!entries_[cursor_ - 1].intentForwards.empty())
        return submitFreshIntent(entries_[cursor_ - 1].inverse, entries_[cursor_ - 1].after, false);
    const auto& entry = entries_[cursor_ - 1];
    if (entry.admissionRequired && entry.forward.kind() != semantic::OperationKind::kEditDesignState) {
        if (const auto* ledger = submit_.acceptedOperations(); ledger &&
            (!acceptedOperationMatches(*ledger, entry.forward, entry.forward.id) ||
             (!entry.latestCommitted.empty() &&
              (entry.latestCommitted.size() != 1U ||
               !acceptedOperationMatches(*ledger, entry.forward, entry.latestCommitted.front(), true))))) return false;
    }
    if (!submitFresh(entries_[cursor_ - 1].inverse, entries_[cursor_ - 1].after,
                     entries_[cursor_ - 1].admissionRequired, &entries_[cursor_ - 1].latestCommitted,
                     &entries_[cursor_ - 1], false)) return false;
    if (entries_[cursor_ - 1].admissionRequired)
        entries_[cursor_ - 1].acceptedUndoId = emittedOperationIds_.back();
    --cursor_;
    if (historyRevision_ != std::numeric_limits<std::uint64_t>::max()) ++historyRevision_;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    canvas::qualification::historyTransition(fc08Qualification_, this,
        emittedOperationIds_.back(), entries_[cursor_].forward.document_id, entries_.size(), cursor_);
#endif
    if (entries_[cursor_].admissionRequired) submit_.publishAdmitted();
    return true;
}

bool EditorHistory::redo() try {
    if (designCompensationActive_ || designHandoff_) return false;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    if (canvas::qualification::observing(fc08Qualification_)) return false;
    canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
    if (!canRedo()) return false;
    if (entries_[cursor_].forward.kind() == semantic::OperationKind::kEditDesignState)
        return submitDesignCompensation(true);
    if (!entries_[cursor_].intentForwards.empty())
        return submitFreshIntent(entries_[cursor_].intentForwards, entries_[cursor_].before, true);
    const auto& entry = entries_[cursor_];
    if (entry.admissionRequired && entry.forward.kind() != semantic::OperationKind::kEditDesignState) {
        if (const auto* ledger = submit_.acceptedOperations(); ledger &&
            (!entry.acceptedUndoId || entry.inverse.size() != 1U ||
             entry.latestCommitted.size() != 1U || entry.latestCommitted.front() != *entry.acceptedUndoId ||
             !acceptedOperationMatches(*ledger, entry.forward, entry.forward.id) ||
             !acceptedOperationMatches(*ledger, entry.inverse.front(), *entry.acceptedUndoId))) return false;
    }
    auto forward = entries_[cursor_].forward;
    if (const auto* insert=std::get_if<semantic::InsertObjectsOp>(&forward.payload); insert &&
        std::all_of(insert->objects.begin(),insert->objects.end(),[](const auto& object){return object.kind==semantic::ObjectKind::kRichText || object.kind==semantic::ObjectKind::kImage;}))
        forward.payload=semantic::RestoreObjectsOp{insert->objects};
    if (!submitFresh(std::span<const semantic::Operation>(&forward, 1), entries_[cursor_].before,
                     entries_[cursor_].admissionRequired, &entries_[cursor_].latestCommitted,
                     &entries_[cursor_], true)) return false;
    entries_[cursor_].acceptedUndoId.reset();
    ++cursor_;
    if (historyRevision_ != std::numeric_limits<std::uint64_t>::max()) ++historyRevision_;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
    canvas::qualification::historyTransition(fc08Qualification_, this,
        emittedOperationIds_.back(), entries_[cursor_ - 1].forward.document_id, entries_.size(), cursor_);
#endif
    if (entries_[cursor_ - 1].admissionRequired) submit_.publishAdmitted();
    return true;
} catch (const std::bad_alloc&) { return false; }

} // namespace canvas::interaction
