#pragma once
#include "canvas/render/selection_region_geometry.hpp"

namespace canvas::render::internal {
// Private interaction query. Sample the stroke's visible material under one
// world-space eraser disc using the current device pixel grid.
[[nodiscard]] SelectionGeometryHit materialEraseHit(
    const RuntimeSceneRecord& record, foundation::WorldPoint point, double radius,
    const semantic::Transform2D& worldToDevice) noexcept;
}  // namespace canvas::render::internal
