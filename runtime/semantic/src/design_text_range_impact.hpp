#pragma once

#include "design_text_range_transform.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace canvas::semantic::internal {

// Value carried forward by the caller for every step of one transition. The
// first call requires all-zero state. Callers must not reset or combine budgets
// across transitions; the operation owner enforces that lifecycle.
struct TextImpactBudget final {
    std::size_t steps = 0;
    std::size_t original_and_inserted_bytes = 0;
    std::size_t byte_work = 0;
    std::size_t structural_work = 0;
    bool operator==(const TextImpactBudget&) const = default;
};
enum class TextImpactError {
    none, limit, invalid_budget, invalid_delta, invalid_text, invalid_range, unsupported_restore,
    planner_failure, inconsistent_result, resource_failure, internal_failure
};
struct TextImpactOutput final {
    RichTextContent text;
    std::vector<TextRange> affected_preimages;
    std::vector<TextRange> unaffected_afterimages;
    TextImpactBudget budget;
};
struct TextImpactResult final {
    TextImpactError error = TextImpactError::none;
    std::optional<TextImpactOutput> output;
};

// Calculates one ordered step for all ranges of one caller-resolved container.
// At most 65535 ranges, 4096 cumulative steps, 8 MiB initial-plus-inserted
// bytes, 64 MiB estimated byte work and 2 million structural work units.
// Reusing the existing transformer once per range is charged against these same
// limits, so this analysis may reject earlier than the bulk transform. Returns
// complete values or no output; arguments including budget are never mutated.
// Caller establishes container ownership, complete range set, document identity,
// stateful digest/guard, repair authorization, and atomic operation admission.
[[nodiscard]] TextImpactResult analyzeDesignTextRangeImpact(
    const RichTextContent&, const RichTextDelta&, std::span<const TextRange>,
    const TextImpactBudget&, bool rejectOverlaps = false);

} // namespace canvas::semantic::internal
