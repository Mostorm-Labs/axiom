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

    if (input.frameStyle == SelectionFrameStyle::kPadded) {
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
        const float outset = selectionGap / std::max(0.25F, sine);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const float dx = (i == 1 || i == 2) ? outset : -outset;
            const float dy = i >= 2 ? outset : -outset;
            corners[i].x += dx * across.x + dy * down.x;
            corners[i].y += dx * across.y + dy * down.y;
        }
    }
    const ScreenPoint top{(corners[0].x + corners[1].x) * 0.5F,
                          (corners[0].y + corners[1].y) * 0.5F};
    const ScreenPoint right{(corners[1].x + corners[2].x) * 0.5F,
                            (corners[1].y + corners[2].y) * 0.5F};
    const ScreenPoint bottom{(corners[2].x + corners[3].x) * 0.5F,
                             (corners[2].y + corners[3].y) * 0.5F};
    const ScreenPoint left{(corners[3].x + corners[0].x) * 0.5F,
                           (corners[3].y + corners[0].y) * 0.5F};
    // Invisible rotation zones lie beyond the four corners. Use the outside
    // bisector of the projected edges so a long, rotated, or reflected object
    // still has diagonal targets at a fixed distance in logical screen pixels.
    constexpr float offset = 22.0F;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto p = corners[i];
        const auto outward = [p](ScreenPoint neighbor) {
            const float dx=p.x-neighbor.x, dy=p.y-neighbor.y;
            const float length=std::hypot(dx,dy);
            return length > 1e-5F ? ScreenPoint{dx/length,dy/length} : ScreenPoint{};
        };
        const auto u = outward(corners[(i+1)%4]), v = outward(corners[(i+3)%4]);
        const float dx=u.x+v.x, dy=u.y+v.y, len=std::hypot(dx,dy);
        const float x=len>1e-5F ? dx/len : (i==0||i==3 ? -.7071F : .7071F);
        const float y=len>1e-5F ? dy/len : (i<2 ? -.7071F : .7071F);
        rotationCenters_[i]={p.x+offset*x,p.y+offset*y};
    }
    // Keep one representative anchor for the existing geometry inspector.
    const auto rotation = rotationCenters_[1];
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
                                               kind == HandleKind::kRotation ? 0.0F : 4.0F, 12.0F,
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
        if (handle.kind == HandleKind::kNone || handle.kind == HandleKind::kRotation) continue;
        const float radius = std::max(handle.hitRadius, hitSlop);
        const float distance = distanceSquared(point, handle.center);
        // Thin selections have overlapping hit areas. Keep the first handle on exact ties.
        if (distance <= radius * radius && (nearest == HandleKind::kNone || distance < nearestDistanceSquared)) {
            nearest = handle.kind;
            nearestDistanceSquared = distance;
        }
    }
    if (nearest != HandleKind::kNone) return nearest;
    const auto& rotation = handle(HandleKind::kRotation);
    if (rotation.kind == HandleKind::kNone || !outline_.visible) return HandleKind::kNone;
    for (const auto& port : attachmentPoints_)
        if (port.active && distanceSquared(point,port.center) <= 16.0F*16.0F) return HandleKind::kNone;
    const auto center = rotationCenters_[nearestRotation(point)];
    return distanceSquared(center,point) <= rotation.hitRadius*rotation.hitRadius
        ? HandleKind::kRotation : HandleKind::kNone;
}

std::size_t EditingOverlay::nearestRotation(ScreenPoint point) const noexcept {
    std::size_t best = 0;
    for (std::size_t i = 1; i < rotationCenters_.size(); ++i)
        if (distanceSquared(point,rotationCenters_[i]) < distanceSquared(point,rotationCenters_[best])) best=i;
    return best;
}

std::uint32_t EditingOverlay::cursorAt(ScreenPoint point) const noexcept {
    const auto hit = hitTest(point);
    std::size_t index;
    switch (hit) {
        case HandleKind::kTopLeft: index=0; break;
        case HandleKind::kTopRight: index=1; break;
        case HandleKind::kBottomRight: index=2; break;
        case HandleKind::kBottomLeft: index=3; break;
        case HandleKind::kRotation: index=nearestRotation(point); break;
        default: return 0;
    }
    const auto p=outline_.corners[index], q=rotationCenters_[index];
    const auto octant = static_cast<unsigned>(8 + std::lround(std::atan2(q.y-p.y,q.x-p.x) * (4.0 / 3.141592653589793)));
    return hit == HandleKind::kRotation ? 5 + octant%8 : 1 + octant%4;
}

} // namespace canvas::render
