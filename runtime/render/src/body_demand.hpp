#pragma once

#include <cstddef>

namespace canvas::render::internal {

// The staging decision needs an exact count only while the demand could
// still fit, or could fall below the previous staging threshold.
template<class Entries, class NeedsBody>
std::size_t bodyDemandForAdmission(const Entries& entries, std::size_t capacity,
                                   bool staged, std::size_t stagedDemand, NeedsBody needsBody) {
    std::size_t demand = 0;
    for (const auto& entry : entries) {
        if (!needsBody(entry)) continue;
        ++demand;
        if (staged && demand > capacity && demand >= stagedDemand) break;
    }
    return demand;
}

}  // namespace canvas::render::internal
