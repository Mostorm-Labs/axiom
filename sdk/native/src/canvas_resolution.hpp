#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace canvas::sdk {
struct CanvasPixels {
    long width, height;
    bool operator==(const CanvasPixels&) const = default;
};

// A p-limit bounds both sides of a 16:9 box, transposed for portrait.
// Keep the host's logical coordinates and density independent of this raster.
inline CanvasPixels fitCanvasRaster(CanvasPixels window, std::uint32_t limit) noexcept {
    if (!limit || window.width <= 0 || window.height <= 0) return window;
    const bool landscape = window.width >= window.height;
    const double longSide = limit * (16.0 / 9.0);
    const double scale = (std::min)({1.0, (landscape ? longSide : limit) / window.width,
                                          (landscape ? limit : longSide) / window.height});
    return {(std::max)(1L, std::lround(window.width * scale)),
            (std::max)(1L, std::lround(window.height * scale))};
}
}
