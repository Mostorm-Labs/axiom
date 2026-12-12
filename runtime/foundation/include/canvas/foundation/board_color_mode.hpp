#pragma once

#include "canvas/foundation/document_background.hpp"

#include <algorithm>

namespace canvas::foundation {

// Per-view paint policy. Apply to the authored RGB before coverage, opacity
// and blending, never to the resulting framebuffer or encoded document.
enum class BoardColorMode : std::uint8_t { kLight, kDark };

template<class T>
[[nodiscard]] constexpr std::array<T, 4> boardColor(BoardColorMode mode, std::array<T, 4> rgba) noexcept {
    if (mode == BoardColorMode::kDark) {
        // HSL lightness is (min + max) / 2. Shifting all three channels by
        // 1 - 2L maps L to 1 - L without changing hue, saturation or alpha.
        const auto [lo, hi] = std::minmax({rgba[0], rgba[1], rgba[2]});
        const T shift = (T{1} - hi) - lo;
        for (unsigned i = 0; i < 3; ++i)
            rgba[i] = std::clamp(rgba[i] + shift, T{0}, T{1});
    }
    return rgba;
}

[[nodiscard]] constexpr DocumentBackground boardBackground(BoardColorMode mode, DocumentBackground bg) noexcept {
    bg.color = boardColor(mode, bg.color);
    bg.patternColor = boardColor(mode, bg.patternColor);
    return bg;
}

} // namespace canvas::foundation
