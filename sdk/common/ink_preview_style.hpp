#pragma once

#include <canvas/foundation/board_color_mode.hpp>
#include <canvas/runtime/ink_brush.hpp>

#include <array>
#include <string_view>

namespace canvas::sdk {

// Host preview eligibility depends on the selected preset, never its size
// or paint. Other brushes (including the fountain pen) share the round family.
enum class InkPreviewKind { excluded, round, other };

inline InkPreviewKind inkPreviewKind(std::string_view preset, foundation::InkFamily family) noexcept {
    using Family = foundation::InkFamily;
    if (family == Family::kLaser || preset == "laser-transient") return InkPreviewKind::excluded;
    if (family == Family::kRound && (preset == "round-regular" || preset == "round-handdrawn"))
        return InkPreviewKind::round;
    return InkPreviewKind::other;
}

struct InkPreviewPaint {
    double width; // Logical view units. The platform applies density once.
    std::array<double, 4> color;
};

inline InkPreviewPaint inkPreviewPaint(const foundation::InkBrushConfig& brush, double scale,
                                       foundation::BoardColorMode mode) noexcept {
    auto color = foundation::boardColor(mode, brush.color);
    color[3] *= brush.opacity;
    return {brush.size * scale, color};
}

} // namespace canvas::sdk
