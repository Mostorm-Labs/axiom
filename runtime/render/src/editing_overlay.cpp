#include "canvas/render/editing_overlay.hpp"

#include <algorithm>
#include <cmath>

namespace canvas::render {
namespace {

ScreenPoint mapWorld(const FrameState& frame, float x, float y) noexcept {
    const double zoom = static_cast<double>(frame.camera.zoom);
    const double cosine = std::cos(static_cast<double>(frame.camera.rotationRadians));
    const double sine = std::sin(static_cast<double>(frame.camera.rotationRadians));
    const double a = zoom * cosine;
    const double b = -zoom * sine;
    const double c = zoom * sine;
    const double d = zoom * cosine;
    const double centerX = static_cast<double>(frame.metrics.logicalWidth) / 2.0;
    const double centerY = static_cast<double>(frame.metrics.logicalHeight) / 2.0;
    return {static_cast<float>(centerX + a * (x - frame.camera.worldCenter.x) +
                               c * (y - frame.camera.worldCenter.y)),
            static_cast<float>(centerY + b * (x - frame.camera.worldCenter.x) +
                               d * (y - frame.camera.worldCenter.y))};
}

ScreenPoint applyTransform(const semantic::Transform2D& transform, ScreenPoint point) noexcept {
    return {static_cast<float>(transform.a * point.x + transform.c * point.y + transform.tx),
            static_cast<float>(transform.b * point.x + transform.d * point.y + transform.ty)};
}

float distanceSquared(ScreenPoint first, ScreenPoint second) noexcept {
    const float dx = first.x - second.x;
    const float dy = first.y - second.y;
    return dx * dx + dy * dy;
}

} // namespace

bool EditingOverlay::update(const EditingOverlayInput& input) noexcept {
    connectorGrips.reset();connectorMiddleGrip.reset();connectorTargetOutline.clear();connectorTargetPort.reset();connectorTargetPorts.reset();
    textBox.reset();
    creationHover_.reset();
    creationPreview_.reset();
    creationRoute_.reset();
    if (input.selectedObject.isZero() || !input.worldBounds.isFiniteAndOrdered()) {
        clear();
        return false;
    }
    input_ = input;
    guides_.assign(input.guides.begin(), input.guides.end());
    attachmentPoints_.assign(input.attachmentPoints.begin(), input.attachmentPoints.end());
    ++updateCount_;

    const ScreenPoint localTopLeft{input.worldBounds.left, input.worldBounds.top};
    const ScreenPoint localTopRight{input.worldBounds.right, input.worldBounds.top};
    const ScreenPoint localBottomRight{input.worldBounds.right, input.worldBounds.bottom};
    const ScreenPoint localBottomLeft{input.worldBounds.left, input.worldBounds.bottom};
    const auto map = [&](ScreenPoint point) {
        const ScreenPoint world = applyTransform(input.objectTransform, point);
        return mapWorld(frame_, world.x, world.y);
    };
    std::array<ScreenPoint, 4> corners{
        map(localTopLeft), map(localTopRight), map(localBottomRight), map(localBottomLeft)};
    ScreenPoint cornerDirection{};
    const bool padded = input.frameStyle == SelectionFrameStyle::kPadded ||
                        input.frameStyle == SelectionFrameStyle::kPaddedWithCornerRotation;
    const bool cornerRotation = input.frameStyle == SelectionFrameStyle::kPaddedWithCornerRotation ||
                                input.frameStyle == SelectionFrameStyle::kTightWithCornerRotation;
    if (padded || cornerRotation) {
        // Offset the projected sides in logical pixels. Correct for shear so
        // the perpendicular gap is constant, with a bounded miter at acute joins.
        const auto unit = [](ScreenPoint a, ScreenPoint b, ScreenPoint fallback) {
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float length = std::hypot(dx, dy);
            return length > 1e-5F ? ScreenPoint{dx / length, dy / length} : fallback;
        };
        const auto across = unit(corners[0], corners[1], {1, 0});
        const auto down = unit(corners[0], corners[3], {-across.y, across.x});
        const float sine = std::abs(across.x * down.y - across.y * down.x);
        constexpr float selectionGap = 3.0F;
        const float outset = padded ? selectionGap / std::max(0.25F, sine) : 0.0F;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const float dx = (i == 1 || i == 2) ? outset : -outset;
            const float dy = i >= 2 ? outset : -outset;
            corners[i].x += dx * across.x + dy * down.x;
            corners[i].y += dx * across.y + dy * down.y;
        }
        cornerDirection = unit(down, across, {across.y, -across.x});
    }
    const ScreenPoint top{(corners[0].x + corners[1].x) * 0.5F,
                          (corners[0].y + corners[1].y) * 0.5F};
    const ScreenPoint right{(corners[1].x + corners[2].x) * 0.5F,
                            (corners[1].y + corners[2].y) * 0.5F};
    const ScreenPoint bottom{(corners[2].x + corners[3].x) * 0.5F,
                             (corners[2].y + corners[3].y) * 0.5F};
    const ScreenPoint left{(corners[3].x + corners[0].x) * 0.5F,
                           (corners[3].y + corners[0].y) * 0.5F};
    // Screen-space outward normal keeps the rotation target above the local
    // top edge after object/camera rotation, at a fixed distance from the box.
    float nx = corners[1].y - corners[0].y;
    float ny = corners[0].x - corners[1].x;
    const float edgeLength = std::hypot(nx, ny);
    if (edgeLength > 1.0e-5F) {
        nx /= edgeLength;
        ny /= edgeLength;
        if (nx * (top.x - bottom.x) + ny * (top.y - bottom.y) < 0.0F) {
            nx = -nx;
            ny = -ny;
        }
    } else {
        nx = 0.0F;
        ny = -1.0F;
    }
    ScreenPoint rotation;
    if (cornerRotation) {
        constexpr float cornerClearance = 28.0F;
        rotation = {corners[1].x + cornerDirection.x * cornerClearance,
                    corners[1].y + cornerDirection.y * cornerClearance};
    } else {
        float rotationGap = input.rotationGap;
        // Connector ports have a 16px hit radius, rotation has 12px. Leave a
        // further 4px gap so neither visible affordance steals the other's drag.
        constexpr float kPortClearance = 32.0F;
        for (const auto& point : attachmentPoints_) {
            if (!point.active) continue;
            const float dx = point.center.x - top.x;
            const float dy = point.center.y - top.y;
            const float along = dx * nx + dy * ny;
            const float across = dx * ny - dy * nx;
            if (std::abs(across) < kPortClearance) {
                rotationGap = std::max(rotationGap, along +
                    std::sqrt(kPortClearance * kPortClearance - across * across));
            }
        }
        rotation = {top.x + nx * rotationGap, top.y + ny * rotationGap};
    }
    outline_ = SelectionOutline{corners, rotation, input.selected && input.frameStyle!=SelectionFrameStyle::kConnector};
    const std::array<std::pair<HandleKind, ScreenPoint>, kHandleCount> geometry{{
        {HandleKind::kTopLeft, corners[0]},
        {HandleKind::kTop, top},
        {HandleKind::kTopRight, corners[1]},
        {HandleKind::kRight, right},
        {HandleKind::kBottomRight, corners[2]},
        {HandleKind::kBottom, bottom},
        {HandleKind::kBottomLeft, corners[3]},
        {HandleKind::kLeft, left},
        {HandleKind::kRotation, rotation},
    }};
    for (std::size_t index = 0; index < handles_.size(); ++index) {
        const auto kind = geometry[index].first;
        const bool enabled =
            (kind == HandleKind::kRotation && input.capabilities.rotation) ||
            ((kind == HandleKind::kTopLeft || kind == HandleKind::kTopRight ||
              kind == HandleKind::kBottomLeft || kind == HandleKind::kBottomRight) &&
             input.capabilities.corners) ||
            ((kind == HandleKind::kTop || kind == HandleKind::kRight ||
              kind == HandleKind::kBottom || kind == HandleKind::kLeft) &&
             input.capabilities.sides);
        handles_[index] = enabled
                              ? HandleGeometry{kind, geometry[index].second,
                                               kind == HandleKind::kRotation ? 7.5F : 4.0F, 12.0F,
                                               input.active}
                              : HandleGeometry{};
    }
    return true;
}

void EditingOverlay::clear() noexcept {
    connectorGrips.reset();connectorMiddleGrip.reset();connectorTargetOutline.clear();connectorTargetPort.reset();connectorTargetPorts.reset();
    textBox.reset();
    readOnlyOutlines.clear();candidateOutlines.clear();acquisitionOutline.clear();
    creationHover_.reset();
    creationPreview_.reset();
    creationRoute_.reset();
    input_ = {};
    outline_ = {};
    guides_.clear();
    attachmentPoints_.clear();
    for (auto& handle : handles_) handle = {};
}

const HandleGeometry& EditingOverlay::handle(HandleKind kind) const noexcept {
    for (const auto& handle : handles_) {
        if (handle.kind == kind) return handle;
    }
    static const HandleGeometry empty{};
    return empty;
}

HandleKind EditingOverlay::hitTest(ScreenPoint point, float hitSlop) const noexcept {
    HandleKind nearest = HandleKind::kNone;
    float nearestDistanceSquared = 0.0F;
    for (const auto& handle : handles_) {
        if (handle.kind == HandleKind::kNone) continue;
        const float radius = std::max(handle.hitRadius, hitSlop);
        const float distance = distanceSquared(point, handle.center);
        // Thin selections have overlapping hit areas. Keep the first handle on exact ties.
        if (distance <= radius * radius && (nearest == HandleKind::kNone || distance < nearestDistanceSquared)) {
            nearest = handle.kind;
            nearestDistanceSquared = distance;
        }
    }
    return nearest;
}

} // namespace canvas::render
