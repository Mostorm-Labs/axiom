#pragma once

#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "../src/mask_residency_policy.hpp"
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

namespace canvas::render::test {

inline RenderCacheOptions desktopEraseProfile() {
    RenderCacheOptions options;
    options.maxBytes = 256U << 20;
    options.sharedMaxBytes = 512U << 20;
    options.maxEntryBytes = 64U << 20;
    return options;
}

// A fixed number of polls can run out before the worker even gets scheduled.
inline void settleErase(runtime::RuntimeCompositionCore& core, const auto& frame) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(30);
    for (;;) {
        const auto status = core.cpuPendingStatus();
        if (status.failed || steady_clock::now() >= deadline) {
            const auto facts = core.cpuPendingFacts();
            throw std::runtime_error("native erase failed to settle, head=" + std::to_string(status.head) +
                " phase=" + status.state + " reserved=" + std::to_string(status.reserved) +
                " committed=" + std::to_string(facts.committed) + " error=" + status.error);
        }
        if (!status.reserved && !core.canonicalPresentationDirty() && !core.previewActive()) return;
        frame();
        if (status.pending) std::this_thread::sleep_for(milliseconds(1));
    }
}

inline void verifyEraseReplay(runtime::RuntimeCompositionCore& core, std::uint64_t generation,
                              unsigned rounds, std::size_t retainedBytes) {
    const auto facts = core.cpuPendingFacts();
    const auto count = 2ULL * rounds;
    if (facts.failed || facts.reserved || facts.admitted != count || facts.committed == 0 ||
        facts.committed + facts.noops != count || facts.terminals.size() != count)
        throw std::runtime_error("missing or duplicate native erase terminal");
    std::uint64_t ordinal = 0, serial = 0;
    for (const auto& terminal : facts.terminals) {
        if (terminal.status == "Committed") {
            ++generation;
            if (terminal.operationOrdinal <= ordinal) throw std::runtime_error("erase commit order");
            ordinal = terminal.operationOrdinal;
        } else if (terminal.status != "NoOp" || terminal.operationOrdinal) {
            throw std::runtime_error("unexpected native erase terminal");
        }
        if (terminal.serial != ++serial || terminal.generation != generation)
            throw std::runtime_error("erase order or generation changed");
    }
    if (core.qualificationRuntime().semanticGeneration().value() != generation)
        throw std::runtime_error("erase publication generation mismatch");
    // retainedBytes covers the aggregate drawing cache, not a single plan.
    if (retainedBytes > internal::maskResidencyPolicy(desktopEraseProfile()).drawing)
        throw std::runtime_error("aggregate drawing history quota exceeded");
}

} // namespace canvas::render::test
