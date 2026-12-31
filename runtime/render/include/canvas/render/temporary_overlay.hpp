#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace canvas::text { struct TextLayoutSnapshot; }
namespace canvas::render {
// Viewport-only presentation values; never included in the canonical plan.
struct TemporaryBounds final {
    double left, top, right, bottom;
    std::uint32_t color;
    bool cursor = false;
    std::shared_ptr<const text::TextLayoutSnapshot> label;
};
using TemporaryBoundsList = std::vector<TemporaryBounds>;
} // namespace canvas::render
