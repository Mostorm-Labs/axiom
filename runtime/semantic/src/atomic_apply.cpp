#include "atomic_apply.hpp"

#include "object_store_mutator.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"

#include <exception>
#include <new>
#include <type_traits>
#include <set>
#include <utility>

namespace canvas::semantic::internal {
namespace {

template <typename Store>
bool preflight(const Store& store, const PreparedApplyPlan& plan) {
    std::set<ObjectId> create_ids;
    std::set<ObjectId> replacement_ids;
    std::set<ObjectId> delete_ids;

    for (const ObjectRecord& record : plan.creates) {
        if (!create_ids.insert(record.id).second || store.contains(record.id)) {
            return false;
        }
    }
    for (const ObjectRecord& record : plan.replacements) {
        if (!replacement_ids.insert(record.id).second || !store.contains(record.id)) {
            return false;
        }
    }
    for (const ObjectId& object_id : plan.deletes) {
        if (!delete_ids.insert(object_id).second || !store.contains(object_id)) {
            return false;
        }
    }

    for (const ObjectId& object_id : create_ids) {
        if (replacement_ids.contains(object_id) || delete_ids.contains(object_id)) {
            return false;
        }
    }
    for (const ObjectId& object_id : replacement_ids) {
        if (delete_ids.contains(object_id)) {
            return false;
        }
    }
    return true;
}

template <typename Store>
AtomicApplyResult applyPreparedPlanInternal(Store& store, const PreparedApplyPlan& plan, bool reserved) {
    G5_SCOPE(g5Atomic,foundation::internal::g5::Tag::wa_atomic_apply,foundation::internal::g5::Purpose::none);
    if (!preflight(store, plan)) {
        return {};
    }

    if (plan.background) {
        if (!foundation::validDocumentBackground(*plan.background) || !plan.creates.empty() ||
            !plan.replacements.empty() || !plan.deletes.empty() || plan.manifest) return {};
        ObjectStoreMutator::setDocumentBackground(store, *plan.background);
        return {AtomicApplyStatus::kApplied};
    }

    if (reserved || plan.operation.kind() == OperationKind::kSetSectionContent || plan.operation.kind() == OperationKind::kEditContainerTopology) {
        try {
            if constexpr (std::is_same_v<Store, IndexedObjectStore>) {
                auto storage = ObjectStoreMutator::prepareContainerPlan(store, plan, reserved);
                if (!storage) return {};
                storage->publish();
            } else {
                // Independent reference storage remains correctness-first.
                Store next = store;
                for (const auto& record : plan.creates)
                    if (!ObjectStoreMutator::insertFresh(next, record)) return {};
                for (const auto& record : plan.replacements)
                    if (!ObjectStoreMutator::replaceExisting(next, record)) return {};
                for (const auto& id : plan.deletes)
                    if (!ObjectStoreMutator::eraseExisting(next, id)) return {};
                ObjectStoreMutator::swapContents(store, next);
            }
            return {AtomicApplyStatus::kApplied};
        } catch (const std::bad_alloc&) {
            return {};
        }
    }

    for (const ObjectRecord& record : plan.creates) {
        if (!ObjectStoreMutator::insertFresh(store, record)) {
            std::terminate();
        }
    }
    for (const ObjectRecord& record : plan.replacements) {
        if (!ObjectStoreMutator::replaceExisting(store, record)) {
            std::terminate();
        }
    }
    for (const ObjectId& object_id : plan.deletes) {
        if (!ObjectStoreMutator::eraseExisting(store, object_id)) {
            std::terminate();
        }
    }
    return {AtomicApplyStatus::kApplied};
}

} // namespace

AtomicApplyResult applyPreparedPlan(ReferenceObjectStore& store, const PreparedApplyPlan& plan, bool reserved) {
    return applyPreparedPlanInternal(store, plan, reserved);
}

AtomicApplyResult applyPreparedPlan(IndexedObjectStore& store, const PreparedApplyPlan& plan, bool reserved) {
    return applyPreparedPlanInternal(store, plan, reserved);
}

AtomicApplyResult applyPreparedPlan(ReferenceObjectStore& store, ResourceManifest& manifest, const PreparedApplyPlan& plan, bool reserved) {
    auto result = applyPreparedPlan(store, plan, reserved);
    if (result.status == AtomicApplyStatus::kApplied && plan.manifest.has_value()) manifest = *plan.manifest;
    return result;
}
AtomicApplyResult applyPreparedPlan(IndexedObjectStore& store, ResourceManifest& manifest, const PreparedApplyPlan& plan, bool reserved) {
    auto result = applyPreparedPlan(store, plan, reserved);
    if (result.status == AtomicApplyStatus::kApplied && plan.manifest.has_value()) manifest = *plan.manifest;
    return result;
}

} // namespace canvas::semantic::internal
