#include "design_text_range_impact.hpp"
#include "rich_text_state_plan.hpp"
#include "text_range_work.hpp"
#include "canvas/semantic/validator.hpp"

#include <new>

namespace canvas::semantic::internal {
namespace {
constexpr std::size_t kMaxRanges = 65535, kMaxSteps = 4096, kMaxParagraphsRuns = 65536;
constexpr std::size_t kMaxBytes = 8U * 1024U * 1024U, kMaxByteWork = 64U * 1024U * 1024U;
constexpr std::size_t kMaxWork = 2000000;
TextImpactResult fail(TextImpactError e) { return {e, std::nullopt}; }
bool addBounded(std::size_t& total, std::size_t amount, std::size_t limit) {
    if (total > limit || amount > limit - total) return false;
    total += amount; return true;
}
bool addProduct(std::size_t& total, std::size_t a, std::size_t b, std::size_t limit) {
    if (total > limit || (a != 0 && b > (limit - total) / a)) return false;
    total += a * b; return true;
}
TextImpactError map(RangeTransformError error) {
    switch (error) {
        case RangeTransformError::limit: return TextImpactError::limit;
        case RangeTransformError::invalid_text: return TextImpactError::invalid_text;
        case RangeTransformError::invalid_range: return TextImpactError::invalid_range;
        case RangeTransformError::unsupported_restore: return TextImpactError::unsupported_restore;
        case RangeTransformError::invalid_delta: return TextImpactError::invalid_delta;
        case RangeTransformError::intersecting_deletion: return TextImpactError::invalid_delta;
        case RangeTransformError::none: return TextImpactError::inconsistent_result;
    }
    return TextImpactError::inconsistent_result;
}
} // namespace

TextImpactResult analyzeDesignTextRangeImpact(const RichTextContent& before, const RichTextDelta& delta,
                                               std::span<const TextRange> ranges, const TextImpactBudget& budget,
                                               bool rejectOverlaps) try {
    if (delta.steps.size() != 1) return fail(TextImpactError::invalid_delta);
    if (std::holds_alternative<RestoreRichTextStateStep>(delta.steps.front()))
        return fail(TextImpactError::unsupported_restore);
    if (ranges.size() > kMaxRanges || before.document.paragraphs.size() > kMaxParagraphsRuns ||
        budget.steps >= kMaxSteps || budget.original_and_inserted_bytes > kMaxBytes ||
        budget.byte_work > kMaxByteWork || budget.structural_work > kMaxWork ||
        (budget.steps == 0 && budget != TextImpactBudget{})) return fail(TextImpactError::limit);

    std::size_t bytes = 0, runs = 0, inserted = 0;
    for (const auto& paragraph : before.document.paragraphs) {
        if (!addBounded(runs, paragraph.runs.size(), kMaxParagraphsRuns)) return fail(TextImpactError::limit);
        for (const auto& run : paragraph.runs)
            if (!addBounded(bytes, run.text.size(), kMaxBytes)) return fail(TextImpactError::limit);
    }
    if (const auto* step = std::get_if<InsertTextStep>(&delta.steps.front())) inserted = step->text.size();
    if (inserted > kMaxBytes || bytes > kMaxBytes - inserted) return fail(TextImpactError::limit);
    if (budget.steps != 0 && (budget.structural_work == 0 || bytes > budget.original_and_inserted_bytes))
        return fail(TextImpactError::invalid_budget);
    auto next = budget;
    if (next.steps == 0) next.original_and_inserted_bytes = bytes;
    if (!addBounded(next.original_and_inserted_bytes, inserted, kMaxBytes)) return fail(TextImpactError::limit);
    ++next.steps;
    // The baseline validation, planner, and each single-range reuse scan/copy
    // the whole text. Charge this work cumulatively rather than reset per step.
    const auto passes = ranges.size() + 2;
    if (!addProduct(next.byte_work, bytes + inserted, passes * 2, kMaxByteWork) ||
        !addProduct(next.structural_work, before.document.paragraphs.size() + runs + 1, passes * 2, kMaxWork) ||
        !addBounded(next.structural_work, ranges.size(), kMaxWork)) return fail(TextImpactError::limit);
    if (rejectOverlaps) {
        if (!chargeTextRangeSortWork(ranges.size(), next.structural_work, kMaxWork)) return fail(TextImpactError::limit);
    }

    // Structural validation only: this private placeholder is never persisted
    // or allocated as document identity. The actual document guard is checked
    // by the calling operation owner against the real object and document.
    const auto placeholder = ObjectId::fromUint64(1);
    Operation structural{};
    structural.payload = EditRichTextOp{placeholder, delta};
    if (!validatePayloadStructure(structural).ok()) return fail(TextImpactError::invalid_delta);
    const auto rangeError = validateDesignTextRanges(before, ranges, rejectOverlaps);
    if (rangeError != RangeTransformError::none) return fail(map(rangeError));
    RichTextContent after;
    if (!prepareRichTextDeltaState(before, delta, &after).ok()) return fail(TextImpactError::planner_failure);

    TextImpactOutput result; result.text = std::move(after); result.budget = next;
    result.affected_preimages.reserve(ranges.size()); result.unaffected_afterimages.reserve(ranges.size());
    for (const auto& range : ranges) {
        const auto transformed = prepareDesignTextRangeTransform(before, delta, std::span{&range, 1});
        if (!transformed.output) {
            if (transformed.error == RangeTransformError::intersecting_deletion ||
                transformed.error == RangeTransformError::invalid_range) {
                // The entire original set has already passed validation and
                // the text planner succeeded: invalid_range here is a newly
                // invalid endpoint/range after this step, not malformed input.
                result.affected_preimages.push_back(range);
                continue;
            }
            return fail(map(transformed.error));
        }
        if (transformed.output->text != result.text || transformed.output->ranges.size() != 1)
            return fail(TextImpactError::inconsistent_result);
        result.unaffected_afterimages.push_back(transformed.output->ranges.front());
    }
    return {TextImpactError::none, std::move(result)};
} catch (const std::bad_alloc&) {
    return fail(TextImpactError::resource_failure);
} catch (...) {
    return fail(TextImpactError::internal_failure);
}
} // namespace canvas::semantic::internal
