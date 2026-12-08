#pragma once

#include "canvas/render/skia_renderer.hpp"
#include <atomic>

namespace canvas::render::internal {

// Each handle belongs to one immutable target and one frozen query. Only the
// interaction owner may consume its verdict against a still-current target.
class CpuCandidateDecision final {
public:
    LocalExactStatus status() const noexcept { return status_.load(std::memory_order_acquire); }

private:
    friend class CpuCandidateExecutor;
    std::atomic<LocalExactStatus> status_{LocalExactStatus::kPending};
};

class CpuCandidateExecutor final {
public:
    enum class Evaluation { kLocal, kLocalWithFullFallback, kFull };
    static constexpr std::size_t maxOutstanding = 16;
    static std::size_t reservationBytes(bool native) noexcept;
    static std::shared_ptr<CpuCandidateExecutor> create(
        const std::shared_ptr<resources::ResourceBudgetManager>&, const RenderCacheOptions&,
        bool native = false) noexcept;
    ~CpuCandidateExecutor();

    std::shared_ptr<CpuCandidateDecision> submit(
        const RuntimeSceneRecord&, const semantic::EraseMaskGeometry&, Evaluation = Evaluation::kLocal) noexcept;

private:
    struct State;
    CpuCandidateExecutor();
    std::shared_ptr<State> state_;
};
}
