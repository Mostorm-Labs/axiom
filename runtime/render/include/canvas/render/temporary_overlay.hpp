#pragma once
#include <cstdint>
#include <vector>

namespace canvas::render {
// Viewport-only presentation values; never included in the canonical plan.
struct TemporaryBounds final {
    double left, top, right, bottom;
    std::uint32_t color;
};
using TemporaryBoundsList = std::vector<TemporaryBounds>;
} // namespace canvas::render
