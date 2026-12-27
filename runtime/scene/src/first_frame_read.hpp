#pragma once

#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/semantic/staged_object_view.hpp"

namespace canvas { class IncrementalRuntimeCoordinator; }
namespace canvas::interaction { class CanvasEditingRuntime; }

namespace canvas::scene::internal {
// Stack-scoped capability created solely by the Runtime owner. Neither the
// capability nor callback arguments may be retained beyond the callback.
// This is preparation data, not authorization or a published Scene proof.
class FirstFrameRead final {
    friend class canvas::interaction::CanvasEditingRuntime;
    friend class canvas::IncrementalRuntimeCoordinator;
    FirstFrameRead(const semantic::SemanticReadView& owner, const semantic::PreparedOperationIntent& intent,
        const semantic::CanonicalCommitClock& clock, bool& publicationActive) noexcept
        : owner_(owner), intent_(intent), clock_(clock), ordinal_(clock.lastCommittedOrdinal()),
          epoch_(clock.runtimeEpoch()), publicationActive_(publicationActive) {}
    FirstFrameRead(const FirstFrameRead&) = delete;
    FirstFrameRead& operator=(const FirstFrameRead&) = delete;
    FirstFrameRead(FirstFrameRead&&) = delete;
    FirstFrameRead& operator=(FirstFrameRead&&) = delete;

    [[nodiscard]] bool current() const noexcept {
        return owner_.isCurrent() && clock_.lastCommittedOrdinal() == ordinal_ && clock_.runtimeEpoch() == epoch_;
    }
    template<class Callback> [[nodiscard]] bool inspect(Callback&& callback) const {
        if (publicationActive_ || !current() || intent_.plans().size() != 1 || intent_.records().size() != 1) return false;
        const auto& plan = intent_.plans().front();
        const auto& record = intent_.records().front();
        const auto& post = intent_.postState();
        if (plan.creates.size() != 1 || !plan.design_state || !*plan.design_state || !post.designState() ||
            *post.designState() != **plan.design_state || post.size() != 1 ||
            record.before_generation != owner_.generation() || !record.change_set.designStateChanged() ||
            record.change_set.beforeGeneration() != record.before_generation ||
            record.change_set.afterGeneration() != record.after_generation) return false;
        const auto* object = post.find(plan.creates.front().id);
        if (!object || *object != plan.creates.front()) return false;
        struct Lane final {
            bool& active;
            explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
            ~Lane() { active = false; }
        };
        bool accepted = false;
        {
            Lane lane(publicationActive_);
            accepted = callback(*post.designState(), *object, record.change_set,
                                record.before_generation, record.after_generation);
        }
        return accepted && current();
    }
    // Separate from creation. Borrow the exact Engine transition and both
    // images while Runtime holds the History token and blocks reentry.
    template<class Callback> [[nodiscard]] bool inspectCompensation(Callback&& callback) const {
        using namespace semantic;
        if (publicationActive_ || !current() || intent_.plans().size() != 1 || intent_.records().size() != 1)
            return false;
        const auto& plan = intent_.plans().front();
        const auto& record = intent_.records().front();
        const auto& changes = record.change_set;
        const auto& post = intent_.postState();
        const auto* edit = std::get_if<EditDesignStateOpV1>(&plan.operation.payload);
        if (!edit || !edit->inverse_of_operation_id || !edit->before || !edit->after || edit->objects.size() != 1 ||
            !owner_.designState() || *owner_.designState() != *edit->before || !plan.design_state ||
            *plan.design_state != edit->after || post.designState() != edit->after || !plan.replacements.empty() ||
            record.source != ApplySource::kUndoRedo || record.operation_id != plan.operation.id ||
            record.before_generation != owner_.generation() || record.after_generation <= record.before_generation ||
            record.after_generation.value() != record.before_generation.value() + 1 ||
            record.commit_stamp.runtime_epoch != epoch_ || record.commit_stamp.ordinal <= ordinal_ ||
            record.commit_stamp.ordinal.value() != ordinal_.value() + 1 ||
            changes.beforeGeneration() != record.before_generation || changes.afterGeneration() != record.after_generation ||
            !changes.designStateChanged() || changes.documentBackgroundChanged() || !changes.resourceChanges().empty() ||
            changes.objects().size() != 1) return false;
        const auto& item = edit->objects.front();
        const auto& change = changes.objects().front();
        const auto* old = owner_.find(item.object_id);
        const auto* next = post.find(item.object_id);
        if (change.object_id != item.object_id || item.before.has_value() == item.after.has_value()) return false;
        if (item.before) {
            if (!old || *old != *item.before || owner_.size() != 1 || next || post.size() ||
                !plan.creates.empty() || plan.deletes.size() != 1 || plan.deletes.front() != item.object_id ||
                change.flags != SemanticChangeFlags::kDeleted) return false;
        } else if (old || owner_.size() || !next || *next != *item.after || post.size() != 1 ||
                   !plan.deletes.empty() || plan.creates.size() != 1 || plan.creates.front() != *next ||
                   change.flags != SemanticChangeFlags::kCreated) return false;
        // The owner read view deliberately expires inside the callback lane.
        const auto* manifest = owner_.manifest();
        const auto epoch = owner_.resourceEpoch();
        const auto revision = owner_.manifestRevision();
        if (owner_.documentId() != plan.operation.document_id || !manifest || !epoch || !revision) return false;
        bool accepted = false;
        {
            struct Reset { bool& active; ~Reset() { active = false; } } reset{publicationActive_};
            publicationActive_ = true;
            accepted = callback(old, next, *post.designState(), record.before_generation, record.after_generation,
                                *manifest, plan.operation.document_id, *epoch, *revision);
        }
        return accepted && current();
    }
    const semantic::SemanticReadView& owner_;
    const semantic::PreparedOperationIntent& intent_;
    const semantic::CanonicalCommitClock& clock_;
    const semantic::CommitOrdinal ordinal_;
    const semantic::RuntimeEpoch epoch_;
    bool& publicationActive_;
};
} // namespace canvas::scene::internal
