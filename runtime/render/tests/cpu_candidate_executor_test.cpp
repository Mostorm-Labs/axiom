#include "canvas/render/native_erase_target.hpp"
#include "canvas/render/cpu_candidate_executor.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace canvas;
using namespace canvas::render;
using namespace canvas::render::internal;

namespace {
using Kind = RenderTargetKind;
using Backend = RenderTargetBackend;
static_assert(!supportsNativeErase(Kind::kCpuRaster, Backend::kRaster));
static_assert(!supportsNativeErase(Kind::kGpuWindow, Backend::kWebGL2));
static_assert(!supportsNativeErase(Kind::kGpuOffscreen, Backend::kOpenGL));
static_assert(!supportsNativeErase(Kind::kGpuOffscreen, Backend::kD3D12));
#if defined(_WIN32)
static_assert(supportsNativeErase(Kind::kGpuWindow, Backend::kD3D12));
static_assert(!supportsNativeErase(Kind::kGpuWindow, Backend::kOpenGL));
#elif defined(__ANDROID__)
static_assert(supportsNativeErase(Kind::kGpuWindow, Backend::kOpenGL));
static_assert(!supportsNativeErase(Kind::kGpuWindow, Backend::kD3D12));
#elif defined(__APPLE__)
static_assert(supportsNativeErase(Kind::kGpuWindow, Backend::kMetal));
static_assert(supportsNativeErase(Kind::kGpuOffscreen, Backend::kMetal));
#endif

void require(bool result, const char* detail) {
    if (!result) throw std::runtime_error(detail);
}
RuntimeSceneRecord stroke() {
    semantic::CompactStrokeContent ink;
    ink.stroke.config.version = 2;
    ink.stroke.config.algorithmVersion = 4;
    ink.stroke.config.signalVersion = 3;
    ink.stroke.config.size = 18;
    ink.stroke.config.thinning = 0;
    ink.stroke.knots = {{10, 20, 32768}, {80, 20, 32768}};
    RuntimeSceneRecord record;
    record.objectId = ObjectId::fromUint64(1);
    record.kind = semantic::ObjectKind::kVectorStroke;
    record.kindVersion = 3;
    record.content = std::move(ink);
    return record;
}
semantic::EraseMaskGeometry sweep(float y) {
    std::vector<foundation::WorldPoint> trace;
    for (unsigned i = 0; i <= 152; ++i) trace.push_back({10 + 0.5F * i, y});
    return *interaction::partialEraseGeometry(trace, {}, 3);
}
LocalExactStatus waitFor(const std::shared_ptr<CpuCandidateDecision>& decision) {
    require(bool(decision), "admit candidate");
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (decision->status() == LocalExactStatus::kPending) {
        require(std::chrono::steady_clock::now() < timeout, "candidate must complete");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return decision->status();
}

RuntimeSceneRecord coveredStroke(semantic::EraseMaskGeometry wider) {
    for (auto& segment : std::get<semantic::SweptCircleMask>(wider).segments)
        segment.p0.radius = segment.p1.radius = 10;
    auto covered = stroke();
    covered.eraseMasks.push_back({ObjectId::fromUint64(12), std::move(wider)});
    return covered;
}

void nativeBurst(bool spareCapacity) {
    const auto single = CpuCandidateExecutor::reservationBytes(true);
    const auto parallel = CpuCandidateExecutor::reservationBytes(false);
    // Spare workers must never draw from the headroom for mandatory work.
    const auto soft = spareCapacity ? parallel : single;
    auto budget = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{soft, parallel});
    auto executor = CpuCandidateExecutor::create(budget, RenderCacheOptions{}, true);
    require(executor && budget->used() == single, "native starts with one funded lane");

    const auto query = sweep(20);
    const auto covered = coveredStroke(query);
    const auto visible = stroke();
    std::vector<std::shared_ptr<CpuCandidateDecision>> pending;
    for (std::size_t i = 0; i < CpuCandidateExecutor::maxOutstanding; ++i) {
        auto decision = executor->submit(i % 2 ? visible : covered, query,
                                         CpuCandidateExecutor::Evaluation::kLocalWithFullFallback);
        require(bool(decision), "native burst rejected a funded candidate");
        pending.push_back(std::move(decision));
        if (i == 0) require(budget->used() == single, "a single target started a spare lane");
    }
    require(budget->used() == soft, "native burst must use and charge the available lanes");
    for (std::size_t i = 0; i < pending.size(); ++i) {
        require(waitFor(pending[i]) == (i % 2 ? LocalExactStatus::kHit : LocalExactStatus::kMiss),
                "native decision crossed targets or histories");
    }
    executor.reset();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (budget->used() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    require(!budget->used(), "detached native lanes leaked quota");
}
}
int main() try {
    nativeBurst(false);
    nativeBurst(true);
    auto budget = std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{128U << 20, 128U << 20});
    auto executor = CpuCandidateExecutor::create(budget, RenderCacheOptions{});
    require(bool(executor), "admit candidate executor");
    const auto query = sweep(20);
    auto record = stroke();
    auto hit = executor->submit(record, query);
    record.eraseMasks.push_back({ObjectId::fromUint64(11), query});
    auto erased = executor->submit(record, query);
    auto miss = executor->submit(record, sweep(90));
    auto covered = executor->submit(record, sweep(20.25F));
    const auto coveredRecord = coveredStroke(query);
    auto removed = executor->submit(coveredRecord, query);
    auto invalidGeometry = query;
    std::get<semantic::SweptCircleMask>(invalidGeometry).segments.back().p1.radius = -1;
    auto invalid = executor->submit(record, invalidGeometry);
    require(waitFor(hit) == LocalExactStatus::kHit, "frozen candidate survives later changes");
    require(waitFor(erased) == LocalExactStatus::kMiss, "fully erased stroke is a miss");
    require(waitFor(miss) == LocalExactStatus::kMiss, "spatially disjoint stroke is a miss");
    require(waitFor(covered) == LocalExactStatus::kHit, "partly uncovered sliver is a hit");
    require(waitFor(removed) == LocalExactStatus::kMiss, "wider historic mask covers the query");
    require(waitFor(invalid) == LocalExactStatus::kInvalid, "invalid query is not a miss");
    // Teardown must publish a terminal result even for queued or interrupted work.
    std::vector<std::shared_ptr<CpuCandidateDecision>> unfinished;
    for (std::size_t i = 0; i < CpuCandidateExecutor::maxOutstanding; ++i) {
        auto item = executor->submit(coveredRecord, query);
        require(bool(item), "admit bounded burst");
        unfinished.push_back(std::move(item));
    }
    executor.reset();
    for (const auto& item : unfinished) {
        require(item->status() == LocalExactStatus::kMiss || item->status() == LocalExactStatus::kNeedFull,
                "cancelled decision is terminal and never a false hit");
    }
    require(budget->used() == 0, "release executor quota");
    RenderCacheOptions smallEntries;
    smallEntries.maxEntryBytes = 512;
    auto restricted = CpuCandidateExecutor::create(budget, smallEntries);
    require(bool(restricted), "admit otherwise funded executor");
    require(waitFor(restricted->submit(record, query)) == LocalExactStatus::kNeedFull,
            "private cache denial returns candidate to owner");
    restricted.reset();
    require(budget->used() == 0, "release quota after fallback");
    auto tiny = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512, 512});
    require(!CpuCandidateExecutor::create(tiny, RenderCacheOptions{}), "underfunded executor must decline");
    return 0;
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
