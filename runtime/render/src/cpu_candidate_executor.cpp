#include "canvas/render/cpu_candidate_executor.hpp"
#include "cpu_local_exact.hpp"

#if defined(__EMSCRIPTEN_PTHREADS__) || defined(__APPLE__) || defined(AXIOM_TEST_CPU_CANDIDATE_EXECUTOR)
#include <condition_variable>
#include <deque>
#include <optional>
#include <thread>

namespace canvas::render::internal {
namespace {
constexpr std::size_t laneCount = 2;
constexpr std::size_t queueBytes = 4U << 20;
constexpr std::size_t cacheBytesPerLane = 8U << 20;
// One bounded 32-segment kernel, serialized path and transport copies per lane.
// Retained paths, contours and indices are admitted separately by the private
// cache manager. Native reserves the second lane separately on demand.
constexpr std::size_t scratchBytesPerLane = 3U << 20;
constexpr std::size_t laneBytes = cacheBytesPerLane + scratchBytesPerLane;

struct Target {
    RuntimeSceneRecord record;
    std::shared_ptr<CpuCandidateDecision> decision;
    CpuCandidateExecutor::Evaluation evaluation;
};

struct Task {
    semantic::EraseMaskGeometry query;
    std::vector<Target> targets;
    std::size_t bytes;
};

std::size_t taskBytes(std::size_t count, const semantic::EraseMaskGeometry& query) {
    // Charge the entire frozen range and decision allocations, including
    // running tasks, until the lane has released its last target.
    const auto fixed = sizeof(Task) + 256 + count * (sizeof(Target) + sizeof(CpuCandidateDecision) + 64);
    return std::visit([fixed](const auto& g) {
        const auto& values = [&]() -> const auto& {
            if constexpr (requires { g.segments; }) return g.segments;
            else return g.path.commands;
        }();
        using Value = typename std::decay_t<decltype(values)>::value_type;
        if (values.size() > (queueBytes-fixed)/sizeof(Value)) return queueBytes+1;
        return fixed + values.size()*sizeof(Value);
    }, query);
}

// Keep the same 32-segment quotient, double transport, PathOps order, and
// serialized SkPath round trip as the sidecar. A nearly erased sliver can
// change hit/miss when even one apparently redundant difference is omitted.
bool completePiece(LocalExactJob& decision, std::uint64_t serial,
                   const std::atomic<bool>& stopping) {
    // This packet never leaves this decision. Cross-task identity lives in
    // the distinct decision handles retained by the interaction owner.
    const std::array<std::uint64_t,8> token{1,1,1,0,1,serial,1,1};
    const auto bytes = decision.encode(token);
    auto request = cpuDecodeRequest(bytes);
    if (!request || !request->piece) return false;
    CpuExactPathJob kernel(std::move(request->geometry));
    while (!kernel.ready()) {
        if (stopping.load(std::memory_order_relaxed) || !kernel.advance(8, 2000)) return false;
    }
    std::vector<std::uint8_t> result;
    return cpuEncodeResult(std::span(bytes).first(cpuHeaderSize), kernel.path(), result)
        && decision.import(result, token, nullptr);
}

// One private workspace per CPU lane. LocalExactCache compares full local
// geometry, and the prepared body cache verifies stroke contents. A hit/miss
// still belongs only to the task whose complete history was evaluated.
struct CandidateWorkspace {
    std::shared_ptr<resources::ResourceBudgetManager> budget = std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{cacheBytesPerLane, cacheBytesPerLane});
    LocalExactCache masks;
    PreparedGeometryCache bodies;
};

LocalExactStatus evaluateLocal(const Task& task, const Target& target, const RenderCacheOptions& options,
                              const std::atomic<bool>& stopping, CandidateWorkspace& workspace) {
    auto query = workspace.masks.request(task.query, workspace.budget, options.maxEntryBytes);
    if (!query) return LocalExactStatus::kNeedFull;
    LocalExactJob job(target.record, std::move(query), workspace.masks, workspace.bodies,
                      options, workspace.budget);
    std::uint64_t serial = 0;
    while (!stopping.load(std::memory_order_relaxed)) {
        PreparationAllowance allowance;
        const auto status = job.advance(allowance);
        if (status == LocalExactStatus::kNeedPiece) {
            if (!completePiece(job, ++serial, stopping)) return LocalExactStatus::kNeedFull;
        } else if (status != LocalExactStatus::kPending) {
            return status;
        } else if (allowance.steps == 0) {
            // Private scratch has no future GPU releases: waiting here cannot
            // free memory. Let the owner's existing budgeted path retry.
            return LocalExactStatus::kNeedFull;
        }
    }
    return LocalExactStatus::kNeedFull;
}

LocalExactStatus evaluateFull(const Task& task, const Target& target) {
    switch (intersectEraseGeometry(target.record, task.query)) {
    case SelectionGeometryHit::kMiss: return LocalExactStatus::kMiss;
    case SelectionGeometryHit::kInvalid: return LocalExactStatus::kInvalid;
    // The immediate eraser also admits a conservative mask for ink with no
    // exact pigment coverage oracle. Rendering clips it to the ink.
    case SelectionGeometryHit::kUnsupported:
    case SelectionGeometryHit::kHit: return LocalExactStatus::kHit;
    }
    return LocalExactStatus::kInvalid;
}
}

struct CpuCandidateExecutor::State {
    State(resources::ResourceLease grant, const RenderCacheOptions& profile)
        : lease(std::move(grant)), options(profile) {}

    // Share the bounded queue, never a mutable workspace. A spare lane must
    // not consume the critical reserve or reject an already queued task.
    static void tryStartSpareLane(const std::shared_ptr<State>& state,
                                  const std::shared_ptr<resources::ResourceBudgetManager>& budget) noexcept {
        try {
            const auto token = budget->reserve(resources::ResourceClass::kRecorded, laneBytes, false);
            if (!token) return;
            resources::ResourceLease grant(budget, *token);
            auto& lane = state->threads.back();
            lane = std::thread([state, grant = std::move(grant)] { state->service(); });
            lane.detach();
        } catch (...) {
            // The original lane can drain the queue on its own.
        }
    }

    LocalExactStatus evaluate(const Task& task, const Target& target,
                              std::optional<CandidateWorkspace>& workspace) {
        auto status = LocalExactStatus::kNeedFull;
        try {
            using Evaluation = CpuCandidateExecutor::Evaluation;
            if (target.evaluation != Evaluation::kFull) {
                const bool warm = workspace.has_value();
                if (!warm) workspace.emplace();
                status = evaluateLocal(task, target, options, stopping, *workspace);
                // Optional reuse must not displace a feasible cold query.
                if (warm && status == LocalExactStatus::kNeedFull && !stopping.load())
                    status = evaluateLocal(task, target, options, stopping, workspace.emplace());
                if (target.evaluation == Evaluation::kLocal ||
                    (status != LocalExactStatus::kHit && status != LocalExactStatus::kMiss))
                    workspace.reset();
            }
            if (status == LocalExactStatus::kNeedFull && target.evaluation != Evaluation::kLocal &&
                !stopping.load(std::memory_order_relaxed))
                status = evaluateFull(task, target);
        }
        catch (...) {
            workspace.reset();
            status = LocalExactStatus::kNeedFull;
        }
        return status;
    }

    void service() {
        std::optional<CandidateWorkspace> workspace;
        for (;;) {
            std::optional<Task> task;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [&] { return stopping.load() || !queue.empty(); });
                if (stopping.load()) return;
                task.emplace(std::move(queue.front()));
                queue.pop_front();
            }
            LocalExactStatus status = LocalExactStatus::kNeedFull;
            for (auto& target : task->targets) {
                status = stopping.load() ? LocalExactStatus::kNeedFull : evaluate(*task, target, workspace);
                if (&target == &task->targets.back()) break;
                target.decision->status_.store(status, std::memory_order_release);
            }
            std::lock_guard lock(mutex);
            const auto bytes = task->bytes;
            // Publish the final verdict only when the owner can reuse the slot.
            auto last = std::move(task->targets.back().decision);
            task.reset();
            occupiedBytes -= bytes;
            --outstanding;
            last->status_.store(status, std::memory_order_release);
        }
    }

    void stop() {
        {
            std::lock_guard lock(mutex);
            stopping.store(true);
            for (const auto& task : queue)
                for (const auto& target : task.targets)
                    target.decision->status_.store(LocalExactStatus::kNeedFull);
            queue.clear();
        }
        ready.notify_all();
        // Web lanes always run the bounded kernel. Native full PathOps can
        // finish on detached CPU lanes, each retaining its funding.
        for (auto& thread : threads) if (thread.joinable()) thread.join();
    }

    resources::ResourceLease lease;
    // Native starts with one lane. Consume this option once, when a second
    // candidate arrives before the first has finished.
    std::shared_ptr<resources::ResourceBudgetManager> spareLaneBudget;
    RenderCacheOptions options;
    std::mutex mutex;
    std::condition_variable ready;
    std::atomic<bool> stopping{false};
    std::deque<Task> queue;
    std::size_t occupiedBytes = 0, outstanding = 0;
    std::array<std::thread, laneCount> threads;
};

std::shared_ptr<CpuCandidateExecutor> CpuCandidateExecutor::create(
    const std::shared_ptr<resources::ResourceBudgetManager>& budget, const RenderCacheOptions& options,
    bool native) noexcept {
    try {
        if (!budget) return {};
        const auto token = budget->reserve(resources::ResourceClass::kRecorded, reservationBytes(native), true);
        if (!token) return {};
        resources::ResourceLease lease(budget, *token);
        auto executor = std::shared_ptr<CpuCandidateExecutor>(new CpuCandidateExecutor);
        executor->state_ = std::make_shared<State>(std::move(lease), options);
        if (native) {
            executor->state_->spareLaneBudget = budget;
            std::thread([state = executor->state_] { state->service(); }).detach();
        } else {
            auto* state = executor->state_.get();
            for (auto& thread : state->threads) thread = std::thread([state] { state->service(); });
        }
        return executor;
    } catch (...) { return {}; }
}

std::size_t CpuCandidateExecutor::reservationBytes(bool native) noexcept {
    return queueBytes + (native ? 1 : laneCount) * laneBytes;
}

std::shared_ptr<CpuCandidateDecision> CpuCandidateExecutor::submit(
    const RuntimeSceneRecord& record, const semantic::EraseMaskGeometry& query, Evaluation evaluation) noexcept {
    Candidate single{&record, evaluation, {}};
    submitQuery({&single, 1}, query);
    return single.decision;
}

bool CpuCandidateExecutor::submitQuery(std::span<Candidate> candidates,
                                       const semantic::EraseMaskGeometry& query) noexcept {
    if (candidates.empty() || candidates.size() > maxTargetsPerQuery) return false;
    for (const auto& candidate : candidates) {
        if (!candidate.record || candidate.decision ||
            (candidate.evaluation != Evaluation::kFull &&
             !std::holds_alternative<semantic::CompactStrokeContent>(candidate.record->content.get())))
            return false;
    }
    try {
        const auto bytes = taskBytes(candidates.size(), query);
        std::unique_lock lock(state_->mutex);
        if (state_->outstanding >= maxOutstanding || bytes > queueBytes - state_->occupiedBytes)
            return false;
        Task task{query, {}, bytes};
        task.targets.reserve(candidates.size());
        for (const auto& candidate : candidates) {
            const auto& record = *candidate.record;
            RuntimeSceneRecord target;
            target.objectId = record.objectId;
            target.kind = record.kind;
            target.kindVersion = record.kindVersion;
            target.transform = record.transform;
            target.content = record.content;
            target.eraseMasks = record.eraseMasks;
            task.targets.push_back({std::move(target), std::make_shared<CpuCandidateDecision>(),
                                    candidate.evaluation});
        }
        state_->queue.push_back(std::move(task));
        // Publish handles only after the whole query has been admitted.
        for (std::size_t i = 0; i < candidates.size(); ++i)
            candidates[i].decision = state_->queue.back().targets[i].decision;
        state_->occupiedBytes += bytes;
        ++state_->outstanding;
        auto spare = state_->outstanding > 1 ? std::move(state_->spareLaneBudget) : nullptr;
        lock.unlock();
        state_->ready.notify_one();
        if (spare) State::tryStartSpareLane(state_, spare);
        return true;
    } catch (...) { return false; }
}

CpuCandidateExecutor::~CpuCandidateExecutor() {
    if (state_) state_->stop();
}
#else
namespace canvas::render::internal {
struct CpuCandidateExecutor::State {};
bool CpuCandidateExecutor::submitQuery(std::span<Candidate>, const semantic::EraseMaskGeometry&) noexcept {
    return false;
}
std::size_t CpuCandidateExecutor::reservationBytes(bool) noexcept { return 0; }
std::shared_ptr<CpuCandidateExecutor> CpuCandidateExecutor::create(
    const std::shared_ptr<resources::ResourceBudgetManager>&, const RenderCacheOptions&, bool) noexcept { return {}; }
std::shared_ptr<CpuCandidateDecision> CpuCandidateExecutor::submit(
    const RuntimeSceneRecord&, const semantic::EraseMaskGeometry&, Evaluation) noexcept { return {}; }
CpuCandidateExecutor::~CpuCandidateExecutor() = default;
#endif
CpuCandidateExecutor::CpuCandidateExecutor() = default;
}
