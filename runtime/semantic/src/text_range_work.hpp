#pragma once

#include <cstddef>

namespace canvas::semantic::internal {
// Charge the existing n * ceil(log2(n)) estimate before a range sort. On
// failure leave the caller's cumulative budget untouched.
inline bool chargeTextRangeSortWork(std::size_t count, std::size_t& used, std::size_t limit) {
    if (used > limit) return false;
    std::size_t levels = 0;
    for (std::size_t n = count; n > 1; n = n / 2 + n % 2) ++levels;
    if (count != 0 && levels > (limit - used) / count) return false;
    used += count * levels;
    return true;
}

// One validation scans ranges, paragraphs and runs and may sort the ranges.
// Accumulate across containers; failure leaves the aggregate unchanged.
inline bool chargeTextRangeValidationWork(std::size_t count, std::size_t paragraphs, std::size_t runs,
                                          bool strict, std::size_t& used, std::size_t limit) {
    auto next = used;
    const auto add = [limit](std::size_t& total, std::size_t value) {
        if (total > limit || value > limit - total) return false;
        total += value;
        return true;
    };
    if (!add(next, count) || !add(next, paragraphs) || !add(next, runs) ||
        (strict && !chargeTextRangeSortWork(count, next, limit))) return false;
    used = next;
    return true;
}
} // namespace canvas::semantic::internal
