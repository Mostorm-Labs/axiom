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
        if (!current() || intent_.plans().size() != 1 || intent_.records().size() != 1) return false;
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
    const semantic::SemanticReadView& owner_;
    const semantic::PreparedOperationIntent& intent_;
    const semantic::CanonicalCommitClock& clock_;
    const semantic::CommitOrdinal ordinal_;
    const semantic::RuntimeEpoch epoch_;
    bool& publicationActive_;
};
} // namespace canvas::scene::internal
