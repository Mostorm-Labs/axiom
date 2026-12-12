#pragma once

#include "canvas/foundation/document_background.hpp"

namespace canvas::foundation {

// Per-view paint policy. Apply to the authored RGB before coverage, opacity
// and blending, never to the resulting framebuffer or encoded document.
enum class BoardColorMode : std::uint8_t { kLight, kDark };

template<class T>
[[nodiscard]] constexpr std::array<T, 4> boardColor(BoardColorMode mode, std::array<T, 4> rgba) noexcept {
    if (mode == BoardColorMode::kDark && rgba[0] == rgba[1] && rgba[1] == rgba[2] &&
        (rgba[0] == 0 || rgba[0] == 1)) {
        rgba[0] = rgba[1] = rgba[2] = T{1} - rgba[0];
    }
    return rgba;
}

[[nodiscard]] constexpr DocumentBackground boardBackground(BoardColorMode mode, DocumentBackground bg) noexcept {
    bg.color = boardColor(mode, bg.color);
    bg.patternColor = boardColor(mode, bg.patternColor);
    return bg;
}

} // namespace canvas::foundation
