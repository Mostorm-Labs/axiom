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
    static constexpr std::size_t maxOutstanding = 16;
    static std::shared_ptr<CpuCandidateExecutor> create(
        const std::shared_ptr<resources::ResourceBudgetManager>&, const RenderCacheOptions&) noexcept;
    ~CpuCandidateExecutor();

    std::shared_ptr<CpuCandidateDecision> submit(
        const RuntimeSceneRecord&, const semantic::EraseMaskGeometry&) noexcept;

private:
    struct State;
    CpuCandidateExecutor();
    std::unique_ptr<State> state_;
};
}
