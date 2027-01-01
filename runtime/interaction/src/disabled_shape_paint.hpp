#pragma once

#include "canvas/runtime/canvas_control_types.hpp"
#include "canvas/semantic/object_record.hpp"

namespace canvas::interaction {

// Old shapes without a paint property read back the CanvasAppearance defaults.
// Preserve that encoding when possible. Only shapes support retained paint.
inline semantic::NoFill disabledFill(semantic::ObjectKind kind, semantic::ColorValue color) {
    constexpr auto fallback = runtime::CanvasAppearance{}.fill;
    if (kind != semantic::ObjectKind::kShape ||
        color == semantic::ColorValue{fallback.r, fallback.g, fallback.b, fallback.a})
        return {};
    return {color};
}

inline semantic::NoStroke disabledStroke(semantic::ObjectKind kind, semantic::ColorValue color, double width) {
    constexpr auto fallback = runtime::CanvasAppearance{}.stroke;
    if (kind != semantic::ObjectKind::kShape ||
        (color == semantic::ColorValue{fallback.r, fallback.g, fallback.b, fallback.a} &&
         width == runtime::CanvasAppearance{}.strokeWidth))
        return {};
    return {semantic::NoStroke::Paint{color, width}};
}

} // namespace canvas::interaction
