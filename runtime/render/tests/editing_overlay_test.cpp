#include "canvas/render/editing_overlay.hpp"
#include "canvas/render/render_view_runtime.hpp"

#include "canvas/foundation/object_id.hpp"

#include <cassert>
#include <cmath>

namespace {
using canvas::foundation::ObjectId;
using canvas::foundation::WorldPoint;
using canvas::foundation::WorldRect;
using canvas::render::CameraGeneration;
using canvas::render::CameraState;
using canvas::render::EditingOverlay;
using canvas::render::EditingOverlayInput;
using canvas::render::FrameState;
using canvas::render::HandleKind;
using canvas::render::HandleCapabilities;
using canvas::render::MetricsGeneration;
using canvas::render::RenderViewRuntime;
using canvas::render::SurfaceGeneration;
using canvas::render::SurfaceMetrics;
using canvas::render::SnapGuideGeometry;
using canvas::render::SnapGuideAxis;
using canvas::render::ViewId;

ObjectId id(std::uint64_t value) { return ObjectId::fromUint64(value); }

FrameState frame(ViewId view, CameraGeneration camera, float zoom, float dpr = 1.0F,
                 std::uint32_t physicalWidth = 800, std::uint32_t physicalHeight = 600) {
    return FrameState{view,
                      CameraState{WorldPoint{0.0F, 0.0F}, zoom, 0.0F, camera},
                      WorldRect{-100.0F, -100.0F, 100.0F, 100.0F},
                      SurfaceMetrics{800.0F, 600.0F, physicalWidth, physicalHeight, dpr, dpr},
                      canvas::semantic::SemanticGeneration(4),
                      canvas::foundation::SceneRevision(4),
                      SurfaceGeneration(5),
                      MetricsGeneration(6),
                      canvas::render::FrameId(7)};
}

void two_views_keep_overlay_state_independent() {
    RenderViewRuntime first(frame(ViewId(1), CameraGeneration(10), 1.0F));
    RenderViewRuntime second(frame(ViewId(2), CameraGeneration(20), 2.0F));
    const EditingOverlayInput input{id(11), WorldRect{-10.0F, -5.0F, 10.0F, 5.0F}, {}, true,
                                    true, true};
    assert(first.editingOverlay().update(input));
    assert(first.editingOverlay().selectedObject() == id(11));
    assert(second.editingOverlay().selectedObject().isZero());
    assert(first.editingOverlay().updateCount() == 1);
    assert(second.editingOverlay().updateCount() == 0);
}

void chrome_is_screen_space_stable_and_hit_slop_is_larger() {
    RenderViewRuntime normal(frame(ViewId(1), CameraGeneration(10), 1.0F));
    RenderViewRuntime zoomed(frame(ViewId(1), CameraGeneration(11), 4.0F));
    const EditingOverlayInput input{id(12), WorldRect{-10.0F, -10.0F, 10.0F, 10.0F}, {}, true,
                                    true, true};
    assert(normal.editingOverlay().update(input));
    assert(zoomed.editingOverlay().update(input));
    const auto normalHandle = normal.editingOverlay().handle(HandleKind::kTopLeft);
    const auto zoomedHandle = zoomed.editingOverlay().handle(HandleKind::kTopLeft);
    assert(normalHandle.visualRadius == zoomedHandle.visualRadius);
    assert(normalHandle.hitRadius > normalHandle.visualRadius);
    assert(normal.editingOverlay().selectionOutline().visible);
    assert(zoomed.editingOverlay().selectionOutline().visible);
    assert(normal.editingOverlay().selectionOutline().corners !=
           zoomed.editingOverlay().selectionOutline().corners);
    assert(normal.editingOverlay().hitTest(normalHandle.center, normalHandle.hitRadius - 0.5F) ==
           HandleKind::kTopLeft);
}

void chrome_is_stable_across_device_pixel_ratios() {
    RenderViewRuntime low(frame(ViewId(4), CameraGeneration(13), 1.0F, 1.0F, 800, 600));
    RenderViewRuntime high(frame(ViewId(5), CameraGeneration(14), 1.0F, 2.0F, 1600, 1200));
    const EditingOverlayInput input{id(14), WorldRect{-10.0F, -10.0F, 10.0F, 10.0F}, {}, true,
                                    false, false};
    assert(low.editingOverlay().update(input));
    assert(high.editingOverlay().update(input));
    assert(low.editingOverlay().handle(HandleKind::kRight).visualRadius ==
           high.editingOverlay().handle(HandleKind::kRight).visualRadius);
    assert(low.editingOverlay().handle(HandleKind::kRight).hitRadius ==
           high.editingOverlay().handle(HandleKind::kRight).hitRadius);
}

void overlapping_handles_use_the_nearest_enabled_center() {
    RenderViewRuntime view(frame(ViewId(6), CameraGeneration(15), 1.0F));
    auto& overlay = view.editingOverlay();
    EditingOverlayInput input{id(19), {-80, -8, 80, 8}, {}, true};
    // The side center can be inside, exactly on, or outside the corner's
    // 12 logical pixel hit radius. Every visible center must win its own hit.
    for (float halfHeight : {8.0F, 12.0F, 16.0F}) {
        input.worldBounds = {-80, -halfHeight, 80, halfHeight};
        assert(overlay.update(input));
        for (const auto kind : {HandleKind::kRight, HandleKind::kBottomRight,
                                HandleKind::kLeft, HandleKind::kBottomLeft}) {
            assert(overlay.hitTest(overlay.handle(kind).center) == kind);
        }
    }

    input.worldBounds = {-80, -8, 80, 8};
    assert(overlay.update(input));
    const auto right = overlay.handle(HandleKind::kRight).center;
    assert(overlay.hitTest({right.x, right.y - 3}) == HandleKind::kRight);
    assert(overlay.hitTest({right.x, right.y + 5}) == HandleKind::kBottomRight);
    // Exact ties retain the existing handle order.
    assert(overlay.hitTest({right.x, right.y - 4}) == HandleKind::kTopRight);
    assert(overlay.hitTest({right.x, right.y + 4}) == HandleKind::kRight);
    assert(overlay.hitTest({right.x + 13, right.y}) == HandleKind::kNone);
    assert(overlay.hitTest({right.x + 13, right.y}, 16) == HandleKind::kRight);

    input.capabilities.sides = false;
    assert(overlay.update(input));
    assert(overlay.hitTest({right.x, right.y + 1}) == HandleKind::kBottomRight);
    input.capabilities.sides = true;
    input.objectTransform = {0, 1, -1, 0, 0, 0};
    assert(overlay.update(input));
    assert(overlay.hitTest(overlay.handle(HandleKind::kRight).center) == HandleKind::kRight);
}

void unsupported_handle_capabilities_do_not_create_hit_targets() {
    RenderViewRuntime view(frame(ViewId(3), CameraGeneration(12), 1.0F));
    EditingOverlayInput input{id(13), WorldRect{-10.0F, -10.0F, 10.0F, 10.0F}, {}, true,
                              false, false, HandleCapabilities{false, true, false}};
    assert(view.editingOverlay().update(input));
    assert(view.editingOverlay().handle(HandleKind::kTopLeft).kind == HandleKind::kNone);
    assert(view.editingOverlay().handle(HandleKind::kTop).kind == HandleKind::kTop);
    assert(view.editingOverlay().handle(HandleKind::kRotation).kind == HandleKind::kNone);
}

void guides_are_transient_screen_space_overlay_geometry() {
    RenderViewRuntime view(frame(ViewId(6), CameraGeneration(15), 1.0F));
    const std::array guides{
        SnapGuideGeometry{SnapGuideAxis::kVertical, {120.0F, 10.0F}, {120.0F, 240.0F}},
        SnapGuideGeometry{SnapGuideAxis::kHorizontal, {20.0F, 90.0F}, {220.0F, 90.0F}}};
    EditingOverlayInput input{id(15), WorldRect{-10.0F, -10.0F, 10.0F, 10.0F}, {}, true,
                              false, true, HandleCapabilities{}, guides};
    assert(view.editingOverlay().update(input));
    assert(view.editingOverlay().guides().size() == 2U);
    assert(view.editingOverlay().guides()[0].axis == SnapGuideAxis::kVertical);
    assert(view.editingOverlay().guides()[1].start.y == 90.0F);
    view.editingOverlay().clear();
    assert(view.editingOverlay().guides().empty());
}

void attachment_points_are_offset_from_selection_outline() {
    RenderViewRuntime view(frame(ViewId(7), CameraGeneration(16), 1.0F));
    const std::array points{
        canvas::render::AttachmentPointGeometry{{400.0F, 170.0F}, true},
        canvas::render::AttachmentPointGeometry{{630.0F, 300.0F}, true},
        canvas::render::AttachmentPointGeometry{{400.0F, 430.0F}, true},
        canvas::render::AttachmentPointGeometry{{270.0F, 300.0F}, true}};
    EditingOverlayInput input{id(16), WorldRect{-100.0F, -100.0F, 100.0F, 100.0F}, {}, true,
                              false, false, HandleCapabilities{}, {}, points};
    assert(view.editingOverlay().update(input));
    const auto& outline = view.editingOverlay().selectionOutline();
    const auto& ports = view.editingOverlay().attachmentPoints();
    assert(ports.size() == 4U);
    assert(ports[0].center.y < outline.corners[0].y);
    assert(ports[1].center.x > outline.corners[1].x);
    assert(ports[2].center.y > outline.corners[2].y);
    assert(ports[3].center.x < outline.corners[3].x);
    const auto rotation = view.editingOverlay().handle(HandleKind::kRotation).center;
    const auto topX = (outline.corners[0].x + outline.corners[1].x) * 0.5F;
    assert(rotation.x > outline.corners[1].x);
    assert(rotation.y < outline.corners[1].y);
    assert(view.editingOverlay().cursorAt({topX,ports[0].center.y}) == 0);
    assert(view.editingOverlay().hitTest(rotation) == HandleKind::kRotation);
    input.attachmentPoints = {};
    input.active = true;
    assert(view.editingOverlay().update(input));
    assert(view.editingOverlay().handle(HandleKind::kRotation).center == rotation);
}
void rotation_follows_all_corners_and_preserves_edge_hit_targets() {
    RenderViewRuntime view(frame(ViewId(8), CameraGeneration(17), 1.0F));
    EditingOverlayInput input{id(17), WorldRect{-100.0F, -50.0F, 100.0F, 50.0F}, {}, true};
    assert(view.editingOverlay().update(input));
    const auto& overlay = view.editingOverlay();
    assert(overlay.hitTest({400,218}) == HandleKind::kNone);
    const auto side = overlay.handle(HandleKind::kRight).center;
    assert(overlay.hitTest(side) == HandleKind::kRight);
    const auto check = [&] {
        for (const auto& corner : overlay.selectionOutline().corners) {
            const float dx = corner.x < 400 ? -16.0F : 16.0F;
            const float dy = corner.y < 300 ? -16.0F : 16.0F;
            const canvas::render::ScreenPoint turn{corner.x+dx,corner.y+dy};
            assert(overlay.cursorAt(corner) == (dx==dy ? 2U : 4U));
            assert(overlay.hitTest(turn) == HandleKind::kRotation);
            assert(overlay.cursorAt(turn) >= 5U);
            assert(overlay.cursorAt({corner.x-dx,corner.y-dy}) == 0);
            assert(overlay.cursorAt({corner.x+2*dx,corner.y+2*dy}) == 0);
        }
    };
    check();
    input.objectTransform = {0, 1, -1, 0, 0, 0};
    assert(view.editingOverlay().update(input));
    check();
    input.objectTransform = {-1, 0, 0, 1, 0, 0};
    assert(view.editingOverlay().update(input));
    check();
}
void padded_shape_handles_follow_local_corner_at_constant_screen_distance() {
    for (float zoom : {0.5F, 1.0F, 3.0F}) {
        RenderViewRuntime view(frame(ViewId(1), CameraGeneration(1), zoom));
        EditingOverlayInput input{id(18), {-50,-25,50,25}, {}, true};
        input.frameStyle = canvas::render::SelectionFrameStyle::kPadded;
        auto& overlay = view.editingOverlay();
        assert(overlay.update(input));
        const auto corner = overlay.handle(HandleKind::kTopRight).center;
        assert(corner.x == 400 + 50 * zoom + 3 && corner.y == 300 - 25 * zoom - 3);
        const auto rotation = overlay.handle(HandleKind::kRotation).center;
        assert(rotation.x > corner.x && rotation.y < corner.y);
        assert(overlay.hitTest(rotation) == HandleKind::kRotation);
        assert(overlay.hitTest(corner) == HandleKind::kTopRight);
        input.frameStyle = canvas::render::SelectionFrameStyle::kTight;
        assert(overlay.update(input));
        const auto imageCorner = overlay.handle(HandleKind::kTopRight).center;
        const auto imageRotation = overlay.handle(HandleKind::kRotation).center;
        assert(imageCorner.x == corner.x - 3 && imageCorner.y == corner.y + 3);
        assert(imageRotation.x > imageCorner.x && imageRotation.y < imageCorner.y);
        assert(overlay.hitTest(imageRotation) == HandleKind::kRotation);
        input.frameStyle = canvas::render::SelectionFrameStyle::kPadded;
        input.capabilities.rotation = false;
        assert(overlay.update(input));
        assert(overlay.handle(HandleKind::kTopRight).center == corner);
        assert(overlay.handle(HandleKind::kRotation).kind == HandleKind::kNone);
        assert(overlay.hitTest({400, corner.y - 32.0F}) == HandleKind::kNone);
        input.capabilities.rotation = true;
        input.frameStyle = canvas::render::SelectionFrameStyle::kPadded;
        input.objectTransform = {0,1,-1,0,0,0};
        assert(overlay.update(input));
        const auto turned = overlay.handle(HandleKind::kRotation).center;
        assert(std::abs(turned.x - (400 + 300 - rotation.y)) < 0.001F);
        assert(std::abs(turned.y - (300 + rotation.x - 400)) < 0.001F);
    }
}
} // namespace

int main() {
    padded_shape_handles_follow_local_corner_at_constant_screen_distance();
    two_views_keep_overlay_state_independent();
    chrome_is_screen_space_stable_and_hit_slop_is_larger();
    chrome_is_stable_across_device_pixel_ratios();
    overlapping_handles_use_the_nearest_enabled_center();
    unsupported_handle_capabilities_do_not_create_hit_targets();
    guides_are_transient_screen_space_overlay_geometry();
    attachment_points_are_offset_from_selection_outline();
    rotation_follows_all_corners_and_preserves_edge_hit_targets();
    return 0;
}
