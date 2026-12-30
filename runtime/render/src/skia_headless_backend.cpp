#include "navigation_mask_observation.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/foundation/internal/reference_validation_metrics.hpp"
#include "skia_erase_mask.hpp"
#include "skia_dab_batch.hpp"
#include "skia_lru.hpp"
#include "transient_display_state.hpp"
#include "reference_validation_cache.hpp"
#include "canvas/render/skia_headless_backend.hpp"
#include "canvas/semantic/table_content.hpp"
#include "canvas/scene/sketch_geometry.hpp"
#include "canvas/scene/corner_geometry.hpp"
#include "skia_geometry_internal.hpp"
#include "connector_cap_geometry.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/image_crop_geometry.hpp"
#include "canvas/render/skia_text_resources.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkData.h"
#include "canvas/render/brush_outline_skia_path.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/ink/compact_geometry.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/scene/derived_geometry.hpp"

#include "include/core/SkBitmap.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRegion.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkRuntimeEffect.h"
#include "skia_render_cache_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace canvas::render {
namespace {

bool finite(double value) noexcept { return std::isfinite(value); }
void scaleToDevice(SkCanvas& canvas, const SurfaceMetrics& metrics) {
    const auto sx = metrics.logicalWidth > 0 && metrics.physicalWidth > 0
        ? metrics.physicalWidth / metrics.logicalWidth : 1.0F;
    const auto sy = metrics.logicalHeight > 0 && metrics.physicalHeight > 0
        ? metrics.physicalHeight / metrics.logicalHeight : 1.0F;
    canvas.scale(sx, sy);
}
bool integral(double value) noexcept {
    return finite(value) && std::floor(value) == value;
}

bool scalarRange(double value) noexcept {
    return finite(value) && value >= -std::numeric_limits<float>::max() &&
           value <= std::numeric_limits<float>::max();
}

bool pointInScalarRange(const semantic::Vec2& point) noexcept {
    return scalarRange(point.x) && scalarRange(point.y);
}

float skScalar(double value) noexcept { return static_cast<float>(value); }

bool validAffine(const WorldToViewAffine& affine) noexcept {
    return scalarRange(affine.a) && scalarRange(affine.b) &&
           scalarRange(affine.c) && scalarRange(affine.d) &&
           scalarRange(affine.tx) && scalarRange(affine.ty);
}

bool validRect(const foundation::WorldRect& rect) noexcept {
    return rect.isFiniteAndOrdered() && integral(rect.left) && integral(rect.top) &&
           integral(rect.right) && integral(rect.bottom);
}

bool validBrushRect(const foundation::WorldRect& value) noexcept {
    return value.isFiniteAndOrdered() && scalarRange(value.left) && scalarRange(value.top) &&
           scalarRange(value.right) && scalarRange(value.bottom);
}

// Production Skia targets render in logical coordinates and must accept the
// fractional bounds produced while a creation endpoint is held on a snap
// guide.  The headless backend keeps its stricter integral fixture contract
// in submit(); this predicate is only for the shared production draw path.
bool validProductionRect(const foundation::WorldRect& value) noexcept {
    return value.isFiniteAndOrdered() && scalarRange(value.left) &&
           scalarRange(value.top) && scalarRange(value.right) &&
           scalarRange(value.bottom);
}

bool validUtf8(const std::string& text) noexcept {
    for (std::size_t index = 0; index < text.size();) {
        const auto lead = static_cast<std::uint8_t>(text[index]);
        std::size_t width = 0U;
        if (lead <= 0x7fU) width = 1U;
        else if (lead >= 0xc2U && lead <= 0xdfU) width = 2U;
        else if (lead >= 0xe0U && lead <= 0xefU) width = 3U;
        else if (lead >= 0xf0U && lead <= 0xf4U) width = 4U;
        else return false;
        if (index + width > text.size()) return false;
        for (std::size_t offset = 1U; offset < width; ++offset) {
            if ((static_cast<std::uint8_t>(text[index + offset]) & 0xc0U) != 0x80U) return false;
        }
        if (width >= 3U) {
            const auto second = static_cast<std::uint8_t>(text[index + 1U]);
            if ((lead == 0xe0U && second < 0xa0U) ||
                (lead == 0xedU && second >= 0xa0U) ||
                (lead == 0xf0U && second < 0x90U) ||
                (lead == 0xf4U && second > 0x8fU)) return false;
        }
        index += width;
    }
    return true;
}

SkMatrix matrix(const WorldToViewAffine& affine) {
    return SkMatrix::MakeAll(static_cast<float>(affine.a), static_cast<float>(affine.c),
                             static_cast<float>(affine.tx), static_cast<float>(affine.b),
                             static_cast<float>(affine.d), static_cast<float>(affine.ty),
                             0.0F, 0.0F, 1.0F);
}

SkMatrix matrix(const semantic::Transform2D& transform) {
    return SkMatrix::MakeAll(static_cast<float>(transform.a), static_cast<float>(transform.c),
                             static_cast<float>(transform.tx), static_cast<float>(transform.b),
                             static_cast<float>(transform.d), static_cast<float>(transform.ty),
                             0.0F, 0.0F, 1.0F);
}

SkRect rect(const foundation::WorldRect& value) {
    return SkRect::MakeLTRB(value.left, value.top, value.right, value.bottom);
}

SkColor4f color(const semantic::ColorValue& value, foundation::BoardColorMode mode) {
    const auto rgba = foundation::boardColor(mode, std::array{value.r, value.g, value.b, value.a});
    return {rgba[0], rgba[1], rgba[2], rgba[3]};
}

semantic::ColorValue propertyColor(const RuntimeSceneRecord& record,
                                   std::uint32_t fieldId,
                                   semantic::ColorValue fallback) {
    for (const auto& property : record.properties.entries) {
        if (property.field_id != fieldId) continue;
        if (fieldId == 0x00000100U) {
            if (const auto* fill = std::get_if<semantic::FillStyleValue>(&property.value)) {
                if (const auto* solid = std::get_if<semantic::SolidFill>(fill)) return solid->color;
                if (std::holds_alternative<semantic::NoFill>(*fill)) return {0.0F, 0.0F, 0.0F, 0.0F};
            }
        }
        if (fieldId == 0x00000101U) {
            if (const auto* stroke = std::get_if<semantic::StrokeStyleValue>(&property.value)) {
                if (const auto* solid = std::get_if<semantic::SolidStroke>(stroke)) return solid->color;
            }
        }
    }
    return fallback;
}

void drawSolidRect(SkCanvas& canvas, const foundation::WorldRect& bounds,
                   const semantic::ColorValue& value, foundation::BoardColorMode mode) {
    SkPaint paint;
    paint.setAntiAlias(false);
    paint.setColor4f(color(value, mode));
    paint.setStyle(SkPaint::kFill_Style);
    canvas.drawRect(rect(bounds), paint);
}

bool validatePath(const semantic::VectorPathGeometry& geometry,
                  bool requireIntegral = true,int maskDomain=-1) noexcept {
    for (const auto& command : geometry.commands) {
        AXIOM_VALIDATION_ADD(maskPathCommands,1);
        if(maskDomain==0){AXIOM_VALIDATION_ADD(historyPathCommands,1);NM_ADD(upperScans,1);}
        if(maskDomain==1)AXIOM_VALIDATION_ADD(activePathCommands,1);
        bool ok = true;
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            auto pointOk = [requireIntegral](const semantic::Vec2& point) {
                return pointInScalarRange(point) &&
                    (!requireIntegral || (integral(point.x) && integral(point.y)));
            };
            if constexpr (std::is_same_v<T, semantic::MoveTo>) ok = pointOk(value.point);
            else if constexpr (std::is_same_v<T, semantic::LineTo>) ok = pointOk(value.end);
            else if constexpr (std::is_same_v<T, semantic::QuadTo>) ok = pointOk(value.control) && pointOk(value.end);
            else if constexpr (std::is_same_v<T, semantic::CubicTo>) ok = pointOk(value.control1) && pointOk(value.control2) && pointOk(value.end);
        }, command);
        if (!ok) return false;
    }
    return true;
}

bool validateSweptMask(const semantic::SweptCircleMask& mask,int maskDomain=-1) noexcept {
    for (const auto& segment : mask.segments) {
        AXIOM_VALIDATION_ADD(maskSegments,1);
        if(maskDomain==0){AXIOM_VALIDATION_ADD(historySegments,1);NM_ADD(upperScans,1);}
        if(maskDomain==1)AXIOM_VALIDATION_ADD(activeSegments,1);
        const auto finitePoint = [](const semantic::Vec2& p) {
            return pointInScalarRange(p);
        };
        if (!finitePoint(segment.p0.position) || !finitePoint(segment.p1.position) ||
            !finitePoint(segment.control1) || !finitePoint(segment.control2) ||
            !std::isfinite(segment.p0.radius) || !std::isfinite(segment.p1.radius) ||
            segment.p0.radius <= 0.0 || segment.p1.radius <= 0.0) return false;
    }
    return !mask.segments.empty();
}

bool pathInScalarRange(const semantic::VectorPathGeometry& geometry) noexcept {
    for (const auto& command : geometry.commands) {
        bool ok = true;
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, semantic::MoveTo>) ok = pointInScalarRange(value.point);
            else if constexpr (std::is_same_v<T, semantic::LineTo>) ok = pointInScalarRange(value.end);
            else if constexpr (std::is_same_v<T, semantic::QuadTo>) ok = pointInScalarRange(value.control) && pointInScalarRange(value.end);
            else if constexpr (std::is_same_v<T, semantic::CubicTo>) ok = pointInScalarRange(value.control1) && pointInScalarRange(value.control2) && pointInScalarRange(value.end);
        }, command);
        if (!ok) return false;
    }
    return true;
}

HeadlessSubmissionIssue validateCommand(const ReferenceTraversalEntry& entry) noexcept {
    if(std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)||std::holds_alternative<VectorStrokeReferenceCommand>(entry.command)||std::holds_alternative<DabStrokeReferenceCommand>(entry.command)||std::holds_alternative<BrushStrokeReferenceCommand>(entry.command)||std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command))AXIOM_VALIDATION_ADD(bodyCalls,1);
    return std::visit([&](const auto& command) -> HeadlessSubmissionIssue {
        using T = std::decay_t<decltype(command)>;
        if constexpr (std::is_same_v<T, VectorPathReferenceCommand>) {
            if (!pathInScalarRange(command.content.get().geometry)) return HeadlessSubmissionIssue::kOverflow;
            if (!validatePath(command.content.get().geometry)) return HeadlessSubmissionIssue::kUnsupportedGeometry;
        } else if constexpr (std::is_same_v<T, RichTextReferenceCommand>) {
            for (const auto& paragraph : command.content.get().document.paragraphs) {
                for (const auto& run : paragraph.runs) {
                    if (!validUtf8(run.text) || !finite(run.style.font_size) ||
                        (!command.layout && !integral(run.style.font_size))) {
                        return HeadlessSubmissionIssue::kUnsupportedGeometry;
                    }
                }
            }
        } else if constexpr (std::is_same_v<T, VectorStrokeReferenceCommand>) {
            const auto* data = std::get_if<semantic::VectorStrokeData>(&command.content.get().stroke.data);
            if (data == nullptr || !integral(command.content.get().stroke.brush.nominal_size) ||
                !finite(command.content.get().stroke.brush.opacity)) {
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
            for (const auto& sample : data->samples) {
                if (!pointInScalarRange(sample.position)) return HeadlessSubmissionIssue::kOverflow;
                if (!integral(sample.position.x) || !integral(sample.position.y)) {
                    return HeadlessSubmissionIssue::kUnsupportedGeometry;
                }
            }
        } else if constexpr (std::is_same_v<T, DabStrokeReferenceCommand>) {
            const auto* data = std::get_if<semantic::DabStrokeData>(&command.content.get().stroke.data);
            if (data == nullptr || !finite(command.content.get().stroke.brush.opacity)) {
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
            for (const auto& dab : data->dabs) {
                const double half = dab.size / 2.0;
                if (!pointInScalarRange(dab.center) || !scalarRange(dab.size)) {
                    return HeadlessSubmissionIssue::kOverflow;
                }
                if (!integral(dab.center.x - half) || !integral(dab.center.y - half) ||
                    !integral(dab.center.x + half) || !integral(dab.center.y + half) ||
                    !finite(dab.opacity)) {
                    return HeadlessSubmissionIssue::kUnsupportedGeometry;
                }
            }
        } else if constexpr (std::is_same_v<T, CompactStrokeReferenceCommand>) {
            AXIOM_VALIDATION_ADD(compactRequestedKnots,command.content.get().stroke.knots.size());
            if(!semantic::validCompactStroke(command.content.get().stroke))return HeadlessSubmissionIssue::kUnsupportedGeometry;
        } else if constexpr (std::is_same_v<T, BrushStrokeReferenceCommand>) {
            if (command.content.get().stroke.vector_output.outline.empty()) {
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
            for (const auto& point : command.content.get().stroke.vector_output.outline) {
                if (!pointInScalarRange(point)) return HeadlessSubmissionIssue::kOverflow;
            }
        } else if constexpr (std::is_same_v<T, DabBrushStrokeReferenceCommand>) {
            if (command.content.get().stroke.dab_output.dabs.empty()) return HeadlessSubmissionIssue::kUnsupportedGeometry;
            for (const auto& dab : command.content.get().stroke.dab_output.dabs) {
                if (!pointInScalarRange(dab.center) || !scalarRange(dab.size)) return HeadlessSubmissionIssue::kOverflow;
                if (!finite(dab.rotation) || !finite(dab.opacity) || dab.size <= 0.0) return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
        } else if constexpr (std::is_same_v<T, ConnectorReferenceCommand>) {
            const auto* start = std::get_if<semantic::FreePointEndpoint>(&command.content.get().start.value);
            const auto* end = std::get_if<semantic::FreePointEndpoint>(&command.content.get().end.value);
            const auto* derived = std::get_if<scene::ConnectorGeometry>(&entry.record.derivedGeometry);
            if (derived != nullptr) {
                if (derived->route.size() < 2U) return HeadlessSubmissionIssue::kUnsupportedGeometry;
                for (const auto point : derived->route)
                    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
                        std::abs(point.x) > 100000000.0F || std::abs(point.y) > 100000000.0F)
                        return HeadlessSubmissionIssue::kOverflow;
                return HeadlessSubmissionIssue::kNone;
            }
            if (start == nullptr || end == nullptr) return HeadlessSubmissionIssue::kUnsupportedGeometry;
            if (!pointInScalarRange(start->point) || !pointInScalarRange(end->point)) {
                return HeadlessSubmissionIssue::kOverflow;
            }
            if (!integral(start->point.x) || !integral(start->point.y) ||
                !integral(end->point.x) || !integral(end->point.y)) {
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
        } else if constexpr (std::is_same_v<T, StickyReferenceCommand>) {
            if (!scalarRange(command.content.get().width) || !scalarRange(command.content.get().height)) {
                return HeadlessSubmissionIssue::kOverflow;
            }
            if (!integral(command.content.get().width) || !integral(command.content.get().height)) {
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            }
        }
        return HeadlessSubmissionIssue::kNone;
    }, entry.command);
}

HeadlessSubmissionIssue validateProductionCommand(const ReferenceTraversalEntry& entry) noexcept {
    return std::visit([&](const auto& command) -> HeadlessSubmissionIssue {
        using T = std::decay_t<decltype(command)>;
        if constexpr (std::is_same_v<T, ConnectorReferenceCommand>) {
            const auto* start = std::get_if<semantic::FreePointEndpoint>(&command.content.get().start.value);
            const auto* end = std::get_if<semantic::FreePointEndpoint>(&command.content.get().end.value);
            const auto* derived = std::get_if<scene::ConnectorGeometry>(&entry.record.derivedGeometry);
            if (derived != nullptr) {
                if (derived->route.size() < 2U) return HeadlessSubmissionIssue::kUnsupportedGeometry;
                for (const auto point : derived->route)
                    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
                        std::abs(point.x) > 100000000.0F || std::abs(point.y) > 100000000.0F)
                        return HeadlessSubmissionIssue::kOverflow;
                return HeadlessSubmissionIssue::kNone;
            }
            if (start == nullptr || end == nullptr) return HeadlessSubmissionIssue::kUnsupportedGeometry;
            if (!pointInScalarRange(start->point) || !pointInScalarRange(end->point))
                return HeadlessSubmissionIssue::kOverflow;
            return HeadlessSubmissionIssue::kNone;
        } else if constexpr (std::is_same_v<T, StickyReferenceCommand>) {
            // View-to-world mapping and snapping produce fractional sizes.
            // Only the legacy headless fixture contract requires integers.
            if (!scalarRange(command.content.get().width) || !scalarRange(command.content.get().height))
                return HeadlessSubmissionIssue::kOverflow;
            if (command.content.get().width <= 0.0 || command.content.get().height <= 0.0)
                return HeadlessSubmissionIssue::kUnsupportedGeometry;
            return HeadlessSubmissionIssue::kNone;
        }
        return validateCommand(entry);
    }, entry.command);
}

const semantic::SolidStroke* objectStroke(const RuntimeSceneRecord& record) {
    for (const auto& entry : record.properties.entries) {
        if (entry.field_id == 0x101U)
            if (const auto* style=std::get_if<semantic::StrokeStyleValue>(&entry.value))
                return std::get_if<semantic::SolidStroke>(style);
    }
    return nullptr;
}
float objectOpacity(const RuntimeSceneRecord& record) {
    for (const auto& entry : record.properties.entries)
        if (entry.field_id==3U) if (const auto* value=std::get_if<float>(&entry.value)) return *value;
    return 1.0F;
}
SkPaint strokePaint(const semantic::SolidStroke& stroke, foundation::BoardColorMode mode, bool antiAlias = true) {
    auto paint = internal::geometryStrokePaint(stroke,antiAlias);
    paint.setColor4f(color(stroke.color, mode));
    return paint;
}

// Scene visualBounds are local and already include brush support, sketch
// jitter, hatching, marker geometry and stroke expansion. Keep the original
// support even for a very small mask: clear can remove, never add, pixels.
SkRect entryLayerBounds(const ReferenceTraversalEntry& entry) {
    const auto& record = entry.record;
    SkRect bounds = rect(record.visualBounds);
    SkRect geometry = rect(record.geometryBounds);
    if (const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
        compact && &compact->content.get() != std::get_if<semantic::CompactStrokeContent>(&record.content.get())) {
        // Standalone commands may replace the stroke without reprojecting
        // its scene record. The canonical path aliases immutable content.
        const auto& stroke = compact->content.get().stroke;
        const auto radius = foundation::compactStrokeSupportRadius(stroke.config);
        SkRect support = SkRect::MakeEmpty();
        for (const auto& knot : stroke.knots)
            support.join(SkRect::MakeLTRB(skScalar(knot.x - radius), skScalar(knot.y - radius),
                                          skScalar(knot.x + radius), skScalar(knot.y + radius)));
        return support;
    }
    if (bounds.isEmpty()) {
        // A raw reference command need not have passed through SceneCompiler.
        semantic::ObjectRecord source;
        source.kind = record.kind;
        source.content = record.content.get();
        source.properties = record.properties;
        const auto derived = scene::computeBounds(source, record.textLayout.get(),
            std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry));
        bounds = rect(derived.visual);
        geometry = rect(derived.geometry);
    }
    if (const auto* section = std::get_if<SectionReferenceCommand>(&entry.command)) {
        // The unstyled boundary still draws a one-unit border.
        bounds.join(geometry.makeOutset(.5F, .5F));
        if (section->titleLayout) {
            const auto title = scene::sectionTitleBounds(section->content.get());
            bounds.join(SkRect::MakeXYWH(skScalar(title.x), skScalar(title.y),
                                         skScalar(title.width), skScalar(title.height)));
        }
    } else if (std::holds_alternative<ConnectorReferenceCommand>(entry.command) ||
               std::holds_alternative<ShapeReferenceCommand>(entry.command) ||
               std::holds_alternative<StickyReferenceCommand>(entry.command)) {
        const auto* route = std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry);
        // Plain curved shafts may have miter joins. A square dash cap can
        // project further than half the width on either axis.
        if (const auto* stroke = objectStroke(record)) {
            double factor = stroke->cap == semantic::StrokeCap::kSquare ? std::sqrt(2.) : 1.;
            if (const auto* join = std::get_if<semantic::MiterJoin>(&stroke->join); route && route->curved && join)
                factor = std::max(factor, join->limit);
            const float pad = skScalar(stroke->width * .5 * factor);
            bounds.join(geometry.makeOutset(pad, pad));
        }
    } else if (const auto* image = std::get_if<ImageReferenceCommand>(&entry.command)) {
        if (image->showCropSource) bounds.join(rect(imageCropSourceBounds(image->content)));
    } else if (const auto* brush = std::get_if<BrushStrokeReferenceCommand>(&entry.command)) {
        // Legacy vector chalk adds grain discs along the outline.
        if (brush->content.get().stroke.snapshot.material_mode == 3U) bounds.outset(2.8F, 2.8F);
    } else if (const auto* dabBrush = std::get_if<DabBrushStrokeReferenceCommand>(&entry.command)) {
        const auto& stroke = dabBrush->content.get().stroke;
        const auto& dabs = stroke.dab_output.dabs;
        if (!dabs.empty() && (stroke.snapshot.material_mode == 4U || stroke.snapshot.package_revision >= 3U)) {
            // Rotated texture squares extend to half the diagonal. Continuous
            // chalk also jitters and enlarges overlay stamps around the spine.
            const bool continuous = stroke.snapshot.material_mode != 4U && stroke.snapshot.package_revision >= 4U;
            float width = 0;
            if (continuous) {
                for (const auto& dab : dabs) width += skScalar(dab.size);
                width = std::max(.5F, width / dabs.size());
            }
            for (const auto& dab : dabs) {
                float radius = skScalar(dab.size * .5 * std::sqrt(2.));
                if (continuous) radius = std::max(width * (dabs.size() == 1 ? 1.F : .5F),
                    radius * 1.5F * 1.18F + .24F * width);
                const float x = skScalar(dab.center.x), y = skScalar(dab.center.y);
                bounds.join(SkRect::MakeLTRB(x - radius, y - radius, x + radius, y + radius));
            }
        }
    }
    // Overflow buttons are drawn outside the label's clip. Include them if
    // the whole object is being faded for object-eraser feedback.
    if (entry.presentationOpacity < 1) {
        const auto expand = [&](const auto& layout, bool scale) {
            if (!layout || !layout->overflow) return;
            auto r = rect(layout->expandButton).makeOutset(.75F, .75F);
            if (scale) r = SkMatrix::Scale(layout->labelScaleX, layout->labelScaleY).mapRect(r);
            bounds.join(r);
        };
        if (const auto* shape = std::get_if<ShapeReferenceCommand>(&entry.command); shape && shape->showExpandButton)
            expand(shape->labelLayout, shape->labelLayout && shape->labelLayout->shapeLabel);
        if (const auto* sticky = std::get_if<StickyReferenceCommand>(&entry.command); sticky && sticky->showExpandButton)
            expand(sticky->labelLayout, true);
        if (const auto* text = std::get_if<RichTextReferenceCommand>(&entry.command); text && text->showExpandButton)
            expand(text->layout, text->applyLabelScale);
    }
    return bounds;
}

void saveBoundedLayer(SkCanvas& canvas, SkRect bounds, float opacity, bool alignCoverage = false) {
    const auto clip = canvas.getLocalClipBounds();
    SkMatrix inverse;
    if (bounds.isEmpty() || !bounds.isFinite() || !canvas.getTotalMatrix().invert(&inverse)) {
        bounds = clip;
    } else {
        // Pad by two physical pixels for AA and filtered coverage. Map the
        // whole device square back, including rotation and nonuniform scale.
        bounds.outset(2 * (std::abs(inverse.getScaleX()) + std::abs(inverse.getSkewX())),
                      2 * (std::abs(inverse.getScaleY()) + std::abs(inverse.getSkewY())));
        if (alignCoverage) {
            // Transformed CPU coverage must share the cache's device tile grid.
            // Rebasing at a fractional crop can change shader rounding and
            // the AA evaluator for a swept mask crossing a tile boundary.
            const auto device = canvas.getTotalMatrix().mapRect(bounds);
            const auto origin = canvas.getDeviceClipBounds().topLeft();
            constexpr float tile = internal::kCompactCoverageTileExtent;
            const auto down = [](float v, int base) { return base + tile * std::floor((v - base) / tile); };
            const auto up = [](float v, int base) { return base + tile * std::ceil((v - base) / tile); };
            bounds = inverse.mapRect(SkRect::MakeLTRB(down(device.left(), origin.x()), down(device.top(), origin.y()),
                                                        up(device.right(), origin.x()), up(device.bottom(), origin.y())));
        }
        if (!bounds.intersect(clip)) {
            canvas.save();
            canvas.clipRect(SkRect::MakeEmpty());
            return;
        }
    }
    if (opacity < 1) canvas.saveLayerAlphaf(&bounds, std::max(0.F, opacity));
    else canvas.saveLayer(&bounds, nullptr);
}

void saveEntryLayer(SkCanvas& canvas, const ReferenceTraversalEntry& entry, float opacity,
                    const SkMatrix& localToCanvas = SkMatrix::I()) {
    const bool alignCoverage = !canvas.recordingContext() && !localToCanvas.isTranslate() &&
        std::holds_alternative<CompactStrokeReferenceCommand>(entry.command);
    saveBoundedLayer(canvas, localToCanvas.mapRect(entryLayerBounds(entry)), opacity, alignCoverage);
}

// Paths are immutable local geometry. Paint, camera and object transforms
// remain on the canvas. Weak owners prevent both address-reuse hits and
// retention of the document or its labels by the renderer.
struct ObjectPaths {
    std::weak_ptr<const semantic::ObjectContent> content;
    std::weak_ptr<const void> command;
    semantic::PropertyBag style;
    std::optional<scene::ConnectorGeometry> route;
    SkPath body, outline, hatches, arrow, plain, lip, cutout, fold, shaft;
    SkPath markers[2];
    bool filled[2]{};
    bool sketch = false;
    double outlineScale = 1;
    sk_sp<SkShader> lightShader;

    void buildFold(const semantic::StickyContent& note, const semantic::SolidStroke* stroke) {
        const float w = skScalar(note.width);
        const float h = skScalar(note.height);
        const float run = std::min(23.0F, std::min(w, h) * 0.14F);
        const float rise = run * 0.68F;
        const float bleed = run + (stroke ? skScalar(stroke->width) : 0);
        SkPathBuilder edge;
        edge.moveTo(w, h - rise);
        edge.cubicTo(w, h - rise * 0.65F, w - run * 0.45F, h, w - run, h);
        lip = edge.detach();

        SkPathBuilder cut(lip);
        cut.lineTo(w - run, h + bleed);
        cut.lineTo(w + bleed, h + bleed);
        cut.lineTo(w + bleed, h - rise);
        cut.close();
        // A curved inner seam and a gradual change of light give the turned
        // corner thickness while retaining the colour and alpha of the paper.
        SkPathBuilder flap(lip);
        flap.cubicTo(w - run * 0.54F, h - rise * 0.07F,
                     w - run * 0.31F, h - rise * 0.70F, w - run * 0.38F, h - rise);
        flap.quadTo(w - run * 0.12F, h - rise * 0.78F, w, h - rise);
        flap.close();
        const SkColor4f tones[] = {{0.24F, 0.17F, 0.12F, 0.22F},
                                   {0.45F, 0.36F, 0.24F, 0.12F},
                                   {1, 1, 1, 0.48F}};
        const SkPoint light[] = {{w - run * 0.42F, h - rise * 0.80F},
                                 {w - run * 0.19F, h - rise * 0.40F}};
        cutout = cut.detach();
        fold = flap.detach();
        lightShader = SkShaders::LinearGradient(light, SkGradient{
            SkGradient::Colors{tones, SkTileMode::kClamp}, {}});
    }

    std::size_t cost() const {
        std::size_t bytes = sizeof(*this) + 512 + style.entries.capacity() * sizeof(semantic::PropertyEntry);
        for (const auto& property : style.entries) {
            if (const auto* value = std::get_if<semantic::StrokeStyleValue>(&property.value))
                if (const auto* stroke = std::get_if<semantic::SolidStroke>(value))
                    if (const auto* dash = std::get_if<semantic::DashPattern>(&stroke->dash))
                        bytes += dash->segments.capacity() * sizeof(double);
        }
        if (route) bytes += route->route.capacity() * sizeof(foundation::WorldPoint)
                          + route->sketchObstacles.capacity() * sizeof(foundation::WorldRect);
        for (const auto* path : {&body, &outline, &hatches, &arrow, &plain, &lip, &cutout, &fold,
                                 &shaft, &markers[0], &markers[1]}) bytes += path->approximateBytesUsed();
        return bytes;
    }
};

std::shared_ptr<const ObjectPaths> objectPaths(const ReferenceTraversalEntry& entry,
                                                const std::shared_ptr<const void>& command) {
    const auto& record = entry.record;
    const auto* route = std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry);
    const auto owner = record.content.shared();
    using Key = std::pair<foundation::ObjectId, std::size_t>;
    static thread_local internal::SkiaLru<Key, std::shared_ptr<const ObjectPaths>, 512, 4 * 1024 * 1024> cache;
    const Key key{record.objectId, entry.command.index()};
    if (owner && command) {
        if (auto* found = cache.find(key)) {
            const auto& hit = **found;
            if (hit.content.lock() == owner && hit.command.lock() == command && hit.style == record.properties &&
                (route ? hit.route && hit.route->sameRouteGeometry(*route) : !hit.route)) return *found;
        }
    }
    auto result = std::make_shared<ObjectPaths>();
    auto& paths = *result;
    paths.content = owner;
    paths.command = command;
    paths.style = record.properties;
    if (route) {
        paths.route = *route;
        for (bool start : {false, true}) {
            const auto marker = scene::connectorMarkerGeometry(*route, start);
            paths.markers[start] = internal::connectorMarkerPath(marker);
            paths.filled[start] = marker.filled;
        }
        if (route->curved && route->route.size() >= 2) {
            const auto shaft = scene::connectorShaft(*route);
            SkPathBuilder path;
            path.moveTo(shaft.front().x, shaft.front().y);
            for (const auto point : std::span(shaft).subspan(1)) path.lineTo(point.x, point.y);
            paths.shaft = path.detach();
        }
    }
    if (!route || !route->showsWarning()) {
        if (const auto sketch = scene::sketchGeometry(record.content, record.properties, route)) {
            paths.sketch = true;
            paths.body = internal::semanticPath(sketch->body);
            paths.outline = internal::semanticPath(sketch->outline);
            paths.hatches = internal::semanticPath(sketch->hatches);
            paths.arrow = internal::semanticPath(sketch->arrowFill);
            paths.outlineScale = sketch->outlineWidthScale;
        }
    }
    if (const auto* note = std::get_if<semantic::StickyContent>(&record.content.get())) {
        paths.buildFold(*note, objectStroke(record));
        if (!paths.sketch) paths.body = paths.outline =
            SkPath::Rect(SkRect::MakeWH(skScalar(note->width), skScalar(note->height)));
    } else if (const auto* shape = std::get_if<ShapeReferenceCommand>(&entry.command)) {
        const auto& data = shape->content.get();
        if (data.shape_kind >= 3)
            paths.plain = internal::semanticPath(scene::roundedPolyline(scene::shapePolygon(data), true, 0));
        else if (data.shape_kind == 2)
            paths.plain = SkPath::Oval(SkRect::MakeWH(skScalar(data.width), skScalar(data.height)));
    } else if (const auto* path = std::get_if<VectorPathReferenceCommand>(&entry.command); path && !paths.sketch) {
        paths.plain = internal::semanticPath(path->content.get().geometry);
    }
    if (owner && command) cache.insert(key, result, paths.cost());
    return result;
}

void foldStickyCorner(SkCanvas& canvas, const ObjectPaths& paths, const semantic::SolidStroke* stroke,
                      foundation::BoardColorMode mode) {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setBlendMode(SkBlendMode::kClear);
    canvas.drawPath(paths.cutout, paint);
    paint.setBlendMode(SkBlendMode::kSrcATop);
    paint.setShader(paths.lightShader);
    canvas.drawPath(paths.fold, paint);
    if (stroke && stroke->width > 0 && stroke->color.a > 0)
        canvas.drawPath(paths.lip, strokePaint(*stroke, mode));
}

void drawConnectorMarkers(SkCanvas& canvas, const ObjectPaths& paths, const scene::ConnectorGeometry& route,
                          SkPaint paint, bool skipFilledArrow = false) {
    paint.setPathEffect(nullptr);
    for (bool start : {false, true}) {
        if (skipFilledArrow && route.marker(start) == semantic::ConnectorDecorationValue::kArrow) continue;
        if (paths.markers[start].isEmpty()) continue;
        paint.setStyle(paths.filled[start] ? SkPaint::kFill_Style : SkPaint::kStroke_Style);
        if (!paths.filled[start]) paint.setStrokeJoin(SkPaint::kRound_Join);
        canvas.drawPath(paths.markers[start], paint);
    }
}

bool drawSketchAppearance(SkCanvas& canvas, const ReferenceTraversalEntry& entry, const ObjectPaths& paths) {
    const auto& record = entry.record;
    const auto mode = entry.colorMode;
    const auto* route=std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry);
    // Preserve the existing diagnostic renderer for terminal routing failures.
    // Pending remains a styled interactive route; failure is never disguised as ink.
    if(route && route->showsWarning()) return false;
    const bool sticky = record.kind == semantic::ObjectKind::kSticky;
    if (!paths.sketch && !sticky) return false;
    semantic::FillStyleValue fill=sticky?semantic::FillStyleValue{semantic::SolidFill{{1,1,.5F,1}}}:semantic::FillStyleValue{semantic::NoFill{}};
    for(const auto& e:record.properties.entries)if(e.field_id==0x100U)if(const auto* v=std::get_if<semantic::FillStyleValue>(&e.value))fill=*v;
    SkAutoCanvasRestore restoreLayer(&canvas, false);
    // A section already groups the boundary and caption. The sticky flap
    // uses Clear and SrcATop even when the paper itself is fully opaque.
    if (!std::holds_alternative<SectionReferenceCommand>(entry.command)) {
        const auto opacity = objectOpacity(record);
        if (sticky || opacity < 1) saveEntryLayer(canvas, entry, opacity);
    }
    if(const auto* solid=std::get_if<semantic::SolidFill>(&fill);solid&&solid->color.a>0){SkPaint p;p.setAntiAlias(true);p.setColor4f(color(solid->color, mode));canvas.drawPath(paths.body,p);}
    if(const auto* pattern=std::get_if<semantic::PatternFillV1>(&fill);pattern&&paths.sketch){canvas.save();canvas.clipPath(paths.body);SkPaint p;p.setAntiAlias(true);p.setColor4f(color(pattern->color, mode));p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(skScalar(pattern->width));canvas.drawPath(paths.hatches,p);canvas.restore();}
    const semantic::SolidStroke legacy{{1,128.F/255,0,1},4};
    const semantic::SolidStroke sectionBorder{{.4F,.45F,.5F,.65F},1,semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}};
    const auto* stroke=objectStroke(record);
    bool explicitStroke=false;for(const auto& e:record.properties.entries)explicitStroke=explicitStroke||e.field_id==0x101U;
    if(!stroke&&!explicitStroke&&record.kind==semantic::ObjectKind::kConnector)stroke=&legacy;
    if(!stroke&&!explicitStroke&&record.kind==semantic::ObjectKind::kSection)stroke=&sectionBorder;
    if(stroke && stroke->width>0 && stroke->color.a>0) {
        auto p=strokePaint(*stroke, mode);
        if(paths.sketch)p.setStrokeWidth(skScalar(stroke->width*paths.outlineScale));
        {
            const auto cap=route ? internal::connectorCapOverhang(*route,p,true,true) : SkPath{};
            SkAutoCanvasRestore restore(&canvas,!cap.isEmpty());
            if(!cap.isEmpty())canvas.clipPath(cap,SkClipOp::kDifference,true);
            canvas.drawPath(paths.outline,p);
        }
        if (route) drawConnectorMarkers(canvas, paths, *route, strokePaint(*stroke, mode),
                                        !paths.arrow.isEmpty());
        if(!paths.arrow.isEmpty()) {
            p.setStyle(SkPaint::kFill_Style);p.setPathEffect(nullptr);
            canvas.drawPath(paths.arrow,p);
        }
    }
    if (sticky) foldStickyCorner(canvas, paths, stroke, mode);
    return true;
}

void drawCommand(SkCanvas& canvas, const ReferenceTraversalEntry& entry, ImageResourceResolver* images,
                 SkiaTextResources* textResources, bool antiAliasConnectors = false,
                 bool legacyHeadlessGolden = false, const SkPicture* coverage = nullptr, const internal::CompactDeviceGrid* grid = nullptr, internal::CompactRasterWork* rasterWork = nullptr, bool compatibleCoverage = false, internal::CompactCoverageTargets* targets = nullptr, const internal::CompactStrokeRange* range = nullptr, const SkPath* preparedVectorPath = nullptr,bool yieldOnAllocation = false,const internal::PreparedNavigationGeometry* preparedBody = nullptr,internal::V1Coverage* round = nullptr) {
    const auto& record = entry.record;
    const auto mode = entry.colorMode;
    std::visit([&](const auto& command) {
        using T = std::decay_t<decltype(command)>;
        std::shared_ptr<const ObjectPaths> paths;
        if constexpr (std::is_same_v<T, TableReferenceCommand> || std::is_same_v<T, ConnectorReferenceCommand> ||
                      std::is_same_v<T, ShapeReferenceCommand> || std::is_same_v<T, StickyReferenceCommand> ||
                      std::is_same_v<T, VectorPathReferenceCommand> || std::is_same_v<T, SectionReferenceCommand>)
            paths = objectPaths(entry, command.content.shared());
        if constexpr (std::is_same_v<T, TableReferenceCommand>) {
            const auto& table=command.content.get();
            SkAutoCanvasRestore restore(&canvas, false);
            if (const float opacity = objectOpacity(record); opacity < 1)
                saveEntryLayer(canvas, entry, opacity);
            for(std::size_t i=0;i<table.cells.size();++i){const auto r=semantic::tableCellRect(table,i);SkPaint fill;fill.setColor4f(color(table.cells[i].fill, mode));canvas.drawRect(SkRect::MakeLTRB(skScalar(r[0]),skScalar(r[1]),skScalar(r[2]),skScalar(r[3])),fill);}
            if(table.grid.width>0){SkPaint gridPaint;gridPaint.setAntiAlias(true);gridPaint.setColor4f(color(table.grid.color, mode));gridPaint.setStyle(SkPaint::kStroke_Style);
                gridPaint.setStrokeWidth(skScalar(table.grid.width * paths->outlineScale));
                if(paths->sketch)canvas.drawPath(paths->outline, gridPaint);
                else {double x=0,y=0;const auto width=semantic::tableWidth(table),height=semantic::tableHeight(table);
                    canvas.drawLine(0,0,0,skScalar(height),gridPaint);for(const auto& col:table.columns){x+=col.size;canvas.drawLine(skScalar(x),0,skScalar(x),skScalar(height),gridPaint);}
                    canvas.drawLine(0,0,skScalar(width),0,gridPaint);for(const auto& row:table.rows){y+=row.size;canvas.drawLine(0,skScalar(y),skScalar(width),skScalar(y),gridPaint);}}}
            for(std::size_t i=0;i<table.cells.size();++i)if(textResources&&command.layout&&i<command.layout->tableCells.size()&&command.layout->tableCells[i]){
                const auto r=semantic::tableCellRect(table,i);canvas.save();canvas.clipRect(SkRect::MakeLTRB(skScalar(r[0]),skScalar(r[1]),skScalar(r[2]),skScalar(r[3])));canvas.translate(skScalar(r[0]+6),skScalar(r[1]+6));textResources->draw(canvas,*command.layout->tableCells[i],mode);canvas.restore();}
            if(command.activeCell&&*command.activeCell<table.cells.size()){const auto r=semantic::tableCellRect(table,*command.activeCell);SkPaint outline;outline.setAntiAlias(true);outline.setStyle(SkPaint::kStroke_Style);outline.setColor(SkColorSetRGB(45,109,218));outline.setStrokeWidth(2);canvas.drawRect(SkRect::MakeLTRB(skScalar(r[0]+1),skScalar(r[1]+1),skScalar(r[2]-1),skScalar(r[3]-1)),outline);}
        } else if constexpr (std::is_same_v<T, ShapeReferenceCommand>) {
            const auto drawLabel = [&] {
                if (textResources == nullptr || !command.labelLayout) return;
                canvas.save();
                if (paths->sketch && std::any_of(record.properties.entries.begin(), record.properties.entries.end(),
                        [](const auto& e){return e.field_id == 0x103U;})) canvas.clipPath(paths->body);
                else if (command.content.get().shape_kind >= 2U) {
                    canvas.clipPath(paths->plain);
                } else {
                    canvas.clipRect(SkRect::MakeXYWH(
                        0.0F, 0.0F, skScalar(command.content.get().width),
                        skScalar(command.content.get().height)));
                }
                if (command.labelLayout->shapeLabel) {
                    canvas.scale(command.labelLayout->labelScaleX,
                                 command.labelLayout->labelScaleY);
                }
                textResources->draw(canvas, *command.labelLayout, mode);
                canvas.restore();
                if (command.showExpandButton && command.labelLayout->overflow) {
                    canvas.save();
                    if (command.labelLayout->shapeLabel)
                        canvas.scale(command.labelLayout->labelScaleX,
                                     command.labelLayout->labelScaleY);
                    const auto& r = command.labelLayout->expandButton;
                    SkPaint button; button.setAntiAlias(true); button.setColor(SK_ColorWHITE);
                    button.setStyle(SkPaint::kFill_Style);
                    canvas.drawRect(SkRect::MakeLTRB(r.left,r.top,r.right,r.bottom),button);
                    button.setColor(SK_ColorBLACK); button.setStyle(SkPaint::kStroke_Style); button.setStrokeWidth(1.5F);
                    canvas.drawRect(SkRect::MakeLTRB(r.left,r.top,r.right,r.bottom),button);
                    button.setStyle(SkPaint::kFill_Style);
                    canvas.drawRect(SkRect::MakeLTRB(r.left+3,r.top+7,r.right-3,r.top+9),button);
                    canvas.drawRect(SkRect::MakeLTRB(r.left+7,r.top+3,r.left+9,r.bottom-3),button);
                    canvas.restore();
                }
            };
            if(drawSketchAppearance(canvas, entry, *paths)){drawLabel();return;}
            // Canonical normalization omits NoFill, whose semantic default is transparent.
            // Preserve the historical headless golden only in its dedicated legacy path.
            const auto fallback = legacyHeadlessGolden ? semantic::ColorValue{1, 0, 0, 1}
                                                      : semantic::ColorValue{0, 0, 0, 0};
            const auto fill = propertyColor(record, 0x00000100U, fallback);
            const auto drawShape = [&](semantic::ColorValue fillColor, const auto& drawGeometry) {
                // Fill and outline use SrcOver. Only group opacity requires an
                // intermediate target for these primitives.
                SkAutoCanvasRestore restore(&canvas, false);
                if (const float opacity = objectOpacity(record); opacity < 1)
                    saveEntryLayer(canvas, entry, opacity);
                if (fillColor.a > 0.0F) {
                    SkPaint paint;
                    paint.setAntiAlias(true);
                    paint.setColor4f(color(fillColor, mode));
                    drawGeometry(paint);
                }
                if (const auto* stroke = objectStroke(record);
                    stroke && stroke->width > 0.0 && stroke->color.a > 0.0F) {
                    drawGeometry(strokePaint(*stroke, mode));
                }
            };
            if (command.content.get().shape_kind >= 3U) {
                drawShape(propertyColor(record, 0x100U, {0, 0, 0, 0}),
                          [&](const SkPaint& paint) { canvas.drawPath(paths->plain, paint); });
            } else if (command.content.get().shape_kind == 2U) {
                // Shape geometry is local to the record transform.  Using
                // visualBounds here turns an ellipse into a transformed
                // rectangle (and also bakes stroke expansion into its fill),
                // which is why the Windows host previously displayed a box.
                const auto oval = SkRect::MakeXYWH(
                    0.0F, 0.0F, skScalar(command.content.get().width),
                    skScalar(command.content.get().height));
                drawShape(fill, [&](const SkPaint& paint) { canvas.drawOval(oval, paint); });
            } else if (command.content.get().shape_kind == 1U && !legacyHeadlessGolden) {
                const auto rectangle = SkRect::MakeXYWH(
                    0.0F, 0.0F, skScalar(command.content.get().width),
                    skScalar(command.content.get().height));
                drawShape(fill, [&](const SkPaint& paint) { canvas.drawRect(rectangle, paint); });
            } else if (fill.a > 0.0F) {
                drawSolidRect(canvas, record.visualBounds, fill, mode);
            }
            drawLabel();
        } else if constexpr (std::is_same_v<T, ImageReferenceCommand>) {
            if (images == nullptr) return;
            const auto image = images->resolveSkImage(command.content.get().resource_id);
            if (!image) return;
            if (command.showCropSource) {
                const auto fullSource = SkRect::MakeWH(static_cast<float>(image->width()),
                                                       static_cast<float>(image->height()));
                const auto fullDestination = rect(imageCropSourceBounds(command.content));
                const auto trim = SkRect::MakeWH(skScalar(command.content.get().width), skScalar(command.content.get().height));
                // A single full-source draw keeps inside/outside pixels aligned.
                // Darken only the part excluded by the current trim frame.
                canvas.drawImageRect(image, fullSource, fullDestination,
                    SkSamplingOptions(SkFilterMode::kNearest), nullptr, SkCanvas::kStrict_SrcRectConstraint);
                canvas.save();
                canvas.clipRect(trim, SkClipOp::kDifference);
                SkPaint dim; dim.setColor4f({0, 0, 0, .5F});
                canvas.drawRect(fullDestination, dim);
                canvas.restore();
                return;
            }
            SkRect source = SkRect::MakeWH(static_cast<float>(image->width()), static_cast<float>(image->height()));
            if (command.content.get().source_rect) {
                const auto& r = *command.content.get().source_rect;
                source = SkRect::MakeXYWH(static_cast<float>(r.x * image->width()),
                    static_cast<float>(r.y * image->height()), static_cast<float>(r.width * image->width()),
                    static_cast<float>(r.height * image->height()));
            }
            SkRect destination = rect(record.visualBounds);
            if (source.isEmpty() || destination.isEmpty()) return;
            const auto imageMode = command.content.get().content_mode;
            if (imageMode == semantic::ImageContentMode::kFit || imageMode == semantic::ImageContentMode::kFill) {
                const float sx = destination.width() / source.width(), sy = destination.height() / source.height();
                const float scale = imageMode == semantic::ImageContentMode::kFit ? std::min(sx, sy) : std::max(sx, sy);
                const float w = source.width() * scale, h = source.height() * scale;
                destination = SkRect::MakeXYWH(destination.centerX() - w/2, destination.centerY() - h/2, w, h);
            }
            canvas.save(); canvas.clipRect(rect(record.visualBounds));
            canvas.drawImageRect(image, source, destination, SkSamplingOptions(SkFilterMode::kNearest),
                nullptr, SkCanvas::kStrict_SrcRectConstraint);
            canvas.restore();
        } else if constexpr (std::is_same_v<T, VectorPathReferenceCommand>) {
            if(drawSketchAppearance(canvas, entry, *paths))return;
            SkPaint paint; paint.setAntiAlias(false); paint.setColor4f(color(propertyColor(record, 0x00000100U, {0.0F, 0.0F, 1.0F, 1.0F}), mode)); canvas.drawPath(paths->plain, paint);
        } else if constexpr (std::is_same_v<T, RichTextReferenceCommand>) {
            if (command.layout && textResources) {
                canvas.save();
                if (command.applyLabelScale) {
                    canvas.scale(command.layout->labelScaleX,
                                 command.layout->labelScaleY);
                }
                textResources->draw(canvas,*command.layout,mode);
                canvas.restore();
            }
            if (command.showExpandButton && command.layout && command.layout->overflow) {
                canvas.save();
                if (command.applyLabelScale) {
                    canvas.scale(command.layout->labelScaleX,
                                 command.layout->labelScaleY);
                }
                const auto& r = command.layout->expandButton;
                SkPaint button; button.setAntiAlias(true); button.setColor(SK_ColorWHITE);
                button.setStyle(SkPaint::kFill_Style); canvas.drawRect(SkRect::MakeLTRB(r.left, r.top, r.right, r.bottom), button);
                button.setColor(SK_ColorBLACK); button.setStyle(SkPaint::kStroke_Style); button.setStrokeWidth(1.5F);
                canvas.drawRect(SkRect::MakeLTRB(r.left, r.top, r.right, r.bottom), button);
                button.setStyle(SkPaint::kFill_Style);
                canvas.drawRect(SkRect::MakeLTRB(r.left + 3, r.top + 7, r.right - 3, r.top + 9), button);
                canvas.drawRect(SkRect::MakeLTRB(r.left + 7, r.top + 3, r.left + 9, r.bottom - 3), button);
                canvas.restore();
            }
        } else if constexpr (std::is_same_v<T, VectorStrokeReferenceCommand>) {
            const auto& stroke = command.content.get().stroke;
            const auto* data = std::get_if<semantic::VectorStrokeData>(&stroke.data);
            if (data == nullptr) return;
            auto strokeColor = stroke.brush.color;
            strokeColor.a *= stroke.brush.opacity;
            SkPaint paint; paint.setAntiAlias(false); paint.setColor4f(color(strokeColor, mode)); paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(static_cast<float>(stroke.brush.nominal_size)); paint.setStrokeCap(SkPaint::kButt_Cap);
            // Lines, not a polyline: butt caps and overlapping alpha are
            // part of the legacy sample-pair representation.
            std::array<SkPoint, 256> points;
            std::size_t used = 0;
            for (std::size_t i = 1; i < data->samples.size(); ++i) {
                const auto a = data->samples[i - 1].position, b = data->samples[i].position;
                points[used++] = {skScalar(a.x), skScalar(a.y)};
                points[used++] = {skScalar(b.x), skScalar(b.y)};
                if (used == points.size() || i + 1 == data->samples.size()) {
                    canvas.drawPoints(SkCanvas::kLines_PointMode, {points.data(), used}, paint);
                    used = 0;
                }
            }
        } else if constexpr (std::is_same_v<T, DabStrokeReferenceCommand>) {
            const auto& stroke = command.content.get().stroke;
            const auto* data = std::get_if<semantic::DabStrokeData>(&stroke.data);
            if (data == nullptr) return;
            internal::DabBatch batch(canvas);
            for (const auto& dab : data->dabs) {
                auto pigment = stroke.brush.color;
                pigment.a *= stroke.brush.opacity * dab.opacity;
                batch.quad(float(dab.center.x), float(dab.center.y), float(dab.size), 0,
                           color(pigment, mode).toSkColor());
            }
            batch.flush();
        } else if constexpr (std::is_same_v<T, CompactStrokeReferenceCommand>) {
            internal::drawCompactStrokeToSkCanvas(canvas,command.content.get().stroke.config,command.content.get().stroke.knots,command.content.get().stroke.seed,rasterWork,coverage,grid,compatibleCoverage,targets,range,preparedBody,yieldOnAllocation,mode,round);
        } else if constexpr (std::is_same_v<T, BrushStrokeReferenceCommand>) {
            const auto& stroke = command.content.get().stroke;
            if (stroke.vector_output.outline.empty()) return;
            const auto& paintState = stroke.snapshot.paint;
            SkPaint paint;
            paint.setAntiAlias(true);
            const auto rgba = foundation::boardColor(mode, std::array{paintState.red, paintState.green, paintState.blue, paintState.alpha});
            paint.setColor4f({static_cast<float>(rgba[0]), static_cast<float>(rgba[1]),
                              static_cast<float>(rgba[2]), static_cast<float>(rgba[3] * paintState.opacity)});
            paint.setStyle(SkPaint::kFill_Style);
            const auto path=preparedVectorPath?*preparedVectorPath:buildVectorBrushOutlineSkPath(
                std::span<const semantic::Vec2>(stroke.vector_output.outline.data(),
                                                 stroke.vector_output.outline.size()),
                stroke.vector_output.fill_rule, stroke.vector_output.closed);
            canvas.drawPath(path, paint);
            // Chalk is still driven by the same canonical outline, but its
            // package material adds deterministic translucent grain marks at
            // render time. This keeps BrushEngine geometry identical while
            // making the chalk profile visibly different from solid vector.
            if (stroke.snapshot.material_mode == 3U) {
                SkPaint grain = paint;
                grain.setAlpha(static_cast<U8CPU>(
                    std::clamp(paintState.alpha * paintState.opacity * 0.28, 0.0, 1.0) * 255.0));
                const auto& outline = stroke.vector_output.outline;
                internal::DabBatch batch(canvas);
                for (std::size_t index = 0; index < outline.size(); index += 3U) {
                    const auto& point = outline[index];
                    const float radius = 1.0F + static_cast<float>((index % 5U)) * 0.45F;
                    batch.disk(float(point.x), float(point.y), radius, grain.getColor());
                }
                batch.flush();
            }
        } else if constexpr (std::is_same_v<T, DabBrushStrokeReferenceCommand>) {
            const auto& stroke = command.content.get().stroke;
            const auto& paint = stroke.snapshot.paint;
            const auto rgba = foundation::boardColor(mode, std::array{paint.red, paint.green, paint.blue, paint.alpha});
            const semantic::ColorValue color{static_cast<float>(rgba[0]), static_cast<float>(rgba[1]),
                static_cast<float>(rgba[2]), static_cast<float>(rgba[3] * paint.opacity)};
            if (stroke.snapshot.material_mode == 4U) {
                internal::drawMembraneDabsToSkCanvas(canvas, stroke.dab_output.dabs, color);
            } else if (stroke.snapshot.package_revision >= 3U) {
                internal::drawChalkDabsToSkCanvas(canvas, stroke.dab_output.dabs,
                                                   color, stroke.snapshot.package_revision);
            } else {
                internal::drawDabInstancesToSkCanvas(canvas, stroke.dab_output.dabs, color);
            }
        } else if constexpr (std::is_same_v<T, ConnectorReferenceCommand>) {
            if(drawSketchAppearance(canvas, entry, *paths))return;
            const auto* start = std::get_if<semantic::FreePointEndpoint>(&command.content.get().start.value);
            const auto* end = std::get_if<semantic::FreePointEndpoint>(&command.content.get().end.value);
            const auto* derived = std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry);
            if ((start == nullptr || end == nullptr) &&
                (derived == nullptr || derived->route.size() < 2U)) return;
            const bool hasStroke=std::any_of(record.properties.entries.begin(),record.properties.entries.end(),
                [](const auto& entry){return entry.field_id==0x101U;});
            const auto* stroke=objectStroke(record);
            if(hasStroke && (!stroke || stroke->width<=0 || stroke->color.a<=0)) return;
            // Keep the historical unstyled Connector fixture's draw bytes.
            // Explicit styles always use the same Field Registry values as Preview.
            const semantic::SolidStroke legacy{{1.0F,128.0F/255.0F,0.0F,1.0F},4.0};
            auto paint=strokePaint(stroke ? *stroke : legacy, mode, antiAliasConnectors);
            // Pending is an interactive connection, not a routing failure.
            // Keep its authored solid/dash style while the readback remains
            // Pending; only terminal failures use the diagnostic treatment.
            if(derived && derived->showsWarning()) internal::applyConnectorWarningPaint(paint);
            SkAutoCanvasRestore restoreLayer(&canvas, false);
            if (const auto opacity = objectOpacity(record); opacity < 1)
                saveEntryLayer(canvas, entry, opacity);
            if (derived != nullptr && derived->route.size() >= 2U) {
                if (derived->curved) {
                    // One path keeps dashes and stroke joins continuous through the curve.
                    const auto cap = internal::connectorCapOverhang(*derived, paint, true, true);
                    SkAutoCanvasRestore restore(&canvas, !cap.isEmpty());
                    if (!cap.isEmpty()) canvas.clipPath(cap, SkClipOp::kDifference, true);
                    canvas.drawPath(paths->shaft, paint);
                } else {
                    const auto shaft = scene::connectorShaft(*derived);
                    for (std::size_t i = 1; i < shaft.size(); ++i) {
                        const auto cap = internal::connectorCapOverhang(*derived, paint, i == 1, i + 1 == shaft.size());
                        SkAutoCanvasRestore restore(&canvas, !cap.isEmpty());
                        if (!cap.isEmpty()) canvas.clipPath(cap, SkClipOp::kDifference, true);
                        canvas.drawLine(shaft[i - 1].x, shaft[i - 1].y, shaft[i].x, shaft[i].y, paint);
                    }
                }
            } else if (command.content.get().routing == semantic::ConnectorRouting::kOrthogonal) {
                canvas.drawLine(skScalar(start->point.x), skScalar(start->point.y), skScalar(end->point.x),
                                skScalar(start->point.y), paint);
                canvas.drawLine(skScalar(end->point.x), skScalar(start->point.y), skScalar(end->point.x),
                                skScalar(end->point.y), paint);
            } else {
                canvas.drawLine(skScalar(start->point.x), skScalar(start->point.y), skScalar(end->point.x),
                                skScalar(end->point.y), paint);
            }
            if (derived) drawConnectorMarkers(canvas, *paths, *derived, paint);
        } else if constexpr (std::is_same_v<T, StickyReferenceCommand>) {
            const auto width = static_cast<float>(command.content.get().width);
            const auto height = static_cast<float>(command.content.get().height);
            const bool identity = record.transform.a == 1.0 && record.transform.b == 0.0 &&
                record.transform.c == 0.0 && record.transform.d == 1.0 &&
                record.transform.tx == 0.0 && record.transform.ty == 0.0;
            const auto bounds = identity
                ? foundation::WorldRect{record.visualBounds.left, record.visualBounds.top,
                                        record.visualBounds.left + width, record.visualBounds.top + height}
                : foundation::WorldRect{0.0F, 0.0F, width, height};
            if(legacyHeadlessGolden&&record.properties.entries.empty())drawSolidRect(canvas,bounds,{1,1,.5F,1},mode);
            else (void)drawSketchAppearance(canvas, entry, *paths);
            if (command.labelLayout && textResources) {
                canvas.save();
                canvas.clipRect(SkRect::MakeXYWH(0.0F, 0.0F, width, height));
                canvas.scale(command.labelLayout->labelScaleX,
                             command.labelLayout->labelScaleY);
                textResources->draw(canvas, *command.labelLayout, mode);
                canvas.restore();
                if (command.showExpandButton && command.labelLayout->overflow) {
                    canvas.save();
                    canvas.scale(command.labelLayout->labelScaleX,
                                 command.labelLayout->labelScaleY);
                    const auto& r = command.labelLayout->expandButton;
                    SkPaint button; button.setAntiAlias(true); button.setColor(SK_ColorWHITE);
                    button.setStyle(SkPaint::kFill_Style);
                    canvas.drawRect(SkRect::MakeLTRB(r.left, r.top, r.right, r.bottom), button);
                    button.setColor(SK_ColorBLACK); button.setStyle(SkPaint::kStroke_Style);
                    button.setStrokeWidth(1.5F);
                    canvas.drawRect(SkRect::MakeLTRB(r.left, r.top, r.right, r.bottom), button);
                    button.setStyle(SkPaint::kFill_Style);
                    canvas.drawRect(SkRect::MakeLTRB(r.left + 3, r.top + 7, r.right - 3, r.top + 9), button);
                    canvas.drawRect(SkRect::MakeLTRB(r.left + 7, r.top + 3, r.left + 9, r.bottom - 3), button);
                    canvas.restore();
                }
            }
        } else if constexpr (std::is_same_v<T, SectionReferenceCommand>) {
            const auto& b=command.content.get().boundary;
            const auto area=SkRect::MakeXYWH(skScalar(b.x),skScalar(b.y),skScalar(b.width),skScalar(b.height));
            SkAutoCanvasRestore restoreLayer(&canvas, false);
            if (const auto opacity = objectOpacity(record); opacity < 1)
                saveEntryLayer(canvas, entry, opacity);
            if(!drawSketchAppearance(canvas, entry, *paths)) {
                const auto fill=propertyColor(record,0x100U,{0,0,0,0});
                if(fill.a>0)drawSolidRect(canvas,{skScalar(b.x),skScalar(b.y),skScalar(b.x+b.width),skScalar(b.y+b.height)},fill,mode);
                // Unstyled legacy boundary presentation; versioned document appearance is above.
                SkPaint border;border.setAntiAlias(true);border.setColor4f(color({.4F,.45F,.5F,.65F},mode));border.setStyle(SkPaint::kStroke_Style);border.setStrokeWidth(1);canvas.drawRect(area,border);
            }
            if(command.titleLayout&&textResources) {
                canvas.save();
                const auto title = scene::sectionTitleBounds(command.content.get());
                canvas.translate(skScalar(title.x), skScalar(title.y));
                textResources->drawSectionTitle(canvas,*command.titleLayout,skScalar(title.width),skScalar(title.height),mode);
                canvas.restore();
            }
        } else if constexpr (std::is_same_v<T, GroupReferenceCommand>) {
            // Group is an ordered traversal entry with no pixel contribution.
        }
    }, entry.command);
}

void eraseMasks(SkCanvas& canvas, std::span<const semantic::EraseMaskRecord> masks,
                bool committed = true, std::size_t* culled = nullptr) {
    for (const auto& mask : masks) {
        if (const auto* filled = std::get_if<semantic::FilledPathMask>(&mask.geometry)) {
            internal::drawErasePrimitive(canvas,*filled);
        } else if (const auto* swept = std::get_if<semantic::SweptCircleMask>(&mask.geometry)) {
            // A live prefix may already be composited into retained pixels.
            // Extending a joined path would also change AA outside the damage.
            if (culled) {
                const auto clip = SkRect::Make(canvas.getDeviceClipBounds()).makeOutset(2, 2);
                internal::EraseSweepBatch batch(canvas, &clip);
                for (const auto& segment : swept->segments) batch.append(segment);
                batch.flush();
                *culled += batch.culled();
            } else if (committed) internal::drawEraseSweep(canvas, swept->segments);
            else for (const auto& segment : swept->segments) internal::drawErasePrimitive(canvas, segment);
        }
    }
}

bool isInkReferenceEntry(const ReferenceTraversalEntry& entry) noexcept {
    // Compact ink is always a destination-independent source, including
    // translated copies. Its permanent/transient masks clear only that source.
    return std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<VectorStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<DabStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<BrushStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command);
}

bool isBrushReferenceEntry(const ReferenceTraversalEntry& entry) noexcept {
    // Compact ink is always a destination-independent source, including
    // translated copies. Its permanent/transient masks clear only that source.
    return std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<BrushStrokeReferenceCommand>(entry.command) ||
           std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command);
}

bool hasNonIdentityTransform(const ReferenceTraversalEntry& entry) noexcept {
    const auto& transform = entry.record.transform;
    return transform.a != 1.0 || transform.b != 0.0 || transform.c != 0.0 ||
           transform.d != 1.0 || transform.tx != 0.0 || transform.ty != 0.0;
}

bool shouldIsolateInkEntry(const ReferenceTraversalEntry& entry,
                           bool hasBackdrop) noexcept {
    // Legacy standalone VectorStroke/DabStroke content uses direct Clear.
    // A backdrop (including another stroke) needs object-local clearing.
    // V4 contours and V5/V6 materials apply masks to their isolated stroke,
    // including after a transform.
    const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
    if (compact && compact->content.get().stroke.config.algorithmVersion >= 4 &&
        !entry.record.eraseMasks.empty()) return true;
    return (hasBackdrop && isInkReferenceEntry(entry)) ||
           (isBrushReferenceEntry(entry) && !hasNonIdentityTransform(entry));
}

constexpr unsigned kPaperTileSize = 512;

float paperSample(std::uint32_t x, std::uint32_t y) noexcept {
    std::uint32_t value = x * 0x9e3779b9U ^ y * 0x85ebca77U;
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    value ^= value >> 16;
    return static_cast<float>(value & 0xffffU) / 65535.0F;
}

float paperNoise(unsigned x, unsigned y, unsigned pitch) noexcept {
    const unsigned period = kPaperTileSize / pitch;
    const unsigned left = x / pitch, top = y / pitch;
    const unsigned right = (left + 1) % period, bottom = (top + 1) % period;
    const auto smooth = [](float t) { return t * t * (3 - 2 * t); };
    const auto pitchFloat = static_cast<float>(pitch);
    const float u = smooth(static_cast<float>(x % pitch) / pitchFloat);
    const float v = smooth(static_cast<float>(y % pitch) / pitchFloat);
    return std::lerp(std::lerp(paperSample(left + pitch, top), paperSample(right + pitch, top), u),
        std::lerp(paperSample(left + pitch, bottom), paperSample(right + pitch, bottom), u), v);
}

sk_sp<SkImage> makePaperGrain(bool parchment) {
    SkBitmap tile;
    if (!tile.tryAllocPixels(SkImageInfo::MakeA8(kPaperTileSize, kPaperTileSize))) return nullptr;
    for (unsigned y = 0; y < kPaperTileSize; ++y) {
        auto* row = tile.getAddr8(0, y);
        for (unsigned x = 0; x < kPaperTileSize; ++x) {
            const float grain = paperSample(x + kPaperTileSize, y);
            const float fiber = paperNoise(x, y, 8);
            float alpha = .012F + .07F * grain + .04F * fiber;
            if (parchment) {
                const float wash = .56F * paperNoise(x, y, 128) + .30F * paperNoise(x, y, 32) + .14F * fiber;
                alpha = .022F + .58F * std::max(0.0F, wash - .20F) + .075F * grain;
            }
            row[x] = static_cast<std::uint8_t>(alpha * 255 + .5F);
        }
    }
    tile.setImmutable();
    auto image = tile.asImage();
    return image ? image->withDefaultMipmaps() : nullptr;
}

const sk_sp<SkImage>& paperGrain(foundation::BackgroundMode mode) {
    // The paper-background-v1 textures stay fixed in world space across hosts.
    if (mode == foundation::BackgroundMode::kParchment) {
        static const auto parchment = makePaperGrain(true);
        return parchment;
    }
    static const auto notebook = makePaperGrain(false);
    return notebook;
}

sk_sp<SkShader> paperShader(foundation::BackgroundMode mode, const SkMatrix& local) {
    const auto& grain = paperGrain(mode);
    return grain ? grain->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
        SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear), local) : nullptr;
}

const sk_sp<SkRuntimeEffect>& backgroundPatternEffect() {
    static const auto effect = [] {
        auto result = SkRuntimeEffect::MakeForShader(SkString(R"sksl(
            layout(color) uniform float4 ink;
            uniform float period;
            uniform float2 phase;
            uniform float2 density;
            uniform int dots;
            uniform int grid;
            uniform float4 dotAxes;
            uniform float dotCorner;

            half4 main(float2 p) {
                // Distances in zoomed world axes, in logical pixels. Keep the
                // repeat arithmetic at full precision even on mobile GPUs.
                float2 q = p + phase;
                float2 d = q - period * floor(q / period + 0.5);
                float alpha;
                if (dots != 0) {
                    float radius = length(d);
                    float pixels = density.x;
                    if (density.x != density.y && radius > 0.0) {
                        pixels = radius / length(d / density);
                    }
                    float edge = (1.2 - radius) * pixels + 0.5;
                    if (dotCorner > 0.) {
                        // Ganesh covers more of a corner pixel than the linear
                        // radial ramp. Measure the normal in device axes so the
                        // coverage stays symmetric when the camera rotates.
                        float2 n = float2(dot(d, dotAxes.xy), dot(d, dotAxes.zw));
                        float diagonal = 2. * n.x * n.y / max(dot(n, n), 0.000001);
                        edge += dotCorner * diagonal * diagonal;
                    }
                    alpha = ink.a * saturate(edge);
                } else {
                    float2 lines = clamp((0.5 - abs(d)) * density + 0.5, float2(0), min(density, float2(1)));
                    // Match source-over at grid intersections.
                    float under = grid != 0 ? ink.a * lines.x : 0.0;
                    alpha = under + (1.0 - under) * ink.a * lines.y;
                }
                return half4(ink.rgb * alpha, alpha);
            }
        )sksl"));
        if (!result.effect) throw std::runtime_error(result.errorText.c_str());
        return result.effect;
    }();
    return effect;
}

// On raster, evaluating SkSL across a mostly empty viewport costs more than
// the original primitives. Shade one bounded repeat with the same effect.
sk_sp<SkShader> rasterPatternTile(const sk_sp<SkShader>& pattern, float period,
                                  SkV2 density, bool ruled) {
    const float dx = ruled ? 1.0F : period * density.x;
    const float dy = period * density.y;
    const bool exact = integral(dx) && integral(dy);
    // Integral repeats already sample at device pixel centers. For a fractional
    // pitch oversample the AA ramp, then restore the unrounded logical period.
    const float samples = exact ? 1.0F : 4.0F;
    const int limit = ruled ? 4096 : 256; // Notebook rules only need a single column.
    if (!(dx >= 1 && dy >= 1 && dx * samples <= limit && dy * samples <= limit)) return nullptr;
    const int w = ruled ? 1 : static_cast<int>(std::ceil(dx * samples));
    const int h = static_cast<int>(std::ceil(dy * samples));
    SkBitmap tile;
    if (!tile.tryAllocPixels(SkImageInfo::MakeN32Premul(w, h))) return nullptr;
    {
        SkCanvas raster(tile);
        raster.scale(float(w) / period, float(h) / period);
        SkPaint paint;
        paint.setBlendMode(SkBlendMode::kSrc);
        paint.setShader(pattern);
        raster.drawPaint(paint);
    }
    tile.setImmutable();
    auto image = tile.asImage();
    return image ? image->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
        SkSamplingOptions(exact ? SkFilterMode::kNearest : SkFilterMode::kLinear),
        SkMatrix::Scale(period / float(w), period / float(h))) : nullptr;
}

// Skip empty spans on CPU without issuing any per-mark canvas draws. Only
// build row bands for dots. Grid lines also need the column bands.
void clipRasterPattern(SkCanvas& canvas, bool dots, SkV2 phase, SkV2 density, float period) {
    const auto bounds = canvas.getDeviceClipBounds();
    const auto bands = [&](bool vertical, float dpr, float offset) {
        const int low = vertical ? bounds.left() : bounds.top();
        const int high = vertical ? bounds.right() : bounds.bottom();
        const double radius = (dots ? 1.2 : 0.5) * dpr;
        const double pitch = double(period) * dpr;
        if (pitch < 1 || !std::isfinite(pitch)) return SkRegion(bounds);
        const double first = low - std::remainder(low + double(offset) * dpr, pitch);
        std::vector<SkIRect> strips;
        for (double center = first; center - radius < high; center += pitch) {
            if (center + radius <= low) continue;
            const int lo = static_cast<int>(std::max<double>(low, std::floor(center - radius)));
            const int hi = static_cast<int>(std::min<double>(high, std::ceil(center + radius)));
            strips.push_back(vertical ? SkIRect::MakeLTRB(lo, bounds.top(), hi, bounds.bottom())
                                      : SkIRect::MakeLTRB(bounds.left(), lo, bounds.right(), hi));
        }
        SkRegion region;
        region.setRects(strips);
        return region;
    };
    auto region = bands(false, density.y, phase.y);
    if (!dots) region.op(bands(true, density.x, phase.x), SkRegion::kUnion_Op);
    canvas.clipRegion(region);
}

void drawDocumentBackground(SkCanvas& canvas, const FramePlan& plan) {
    if (plan.transparentBackground) { canvas.clear(SK_ColorTRANSPARENT); return; }
    const auto& background = plan.background;
    const auto color = [](const std::array<float,4>& value) {
        return SkColor4f{value[0],value[1],value[2],value[3]};
    };
    canvas.clear(color(background.color).toSkColor());
    if (background.mode == foundation::BackgroundMode::kPlain || background.patternColor[3] == 0) return;
    const auto& view = plan.referenceDrawList.worldToView;
    const auto transform = matrix(view);
    SkMatrix inverse;
    if (!transform.invert(&inverse)) return;
    const auto clip = rect(plan.referenceDrawList.viewportClip);
    using foundation::BackgroundMode;
    // Density depends only on extent. Dropping a large translation here keeps
    // the 512-cell threshold stable even when float world bounds lose precision.
    if (background.mode != BackgroundMode::kParchment) inverse.setTranslateX(0).setTranslateY(0);
    SkRect world;
    inverse.mapRect(&world, clip);
    const double scale = std::hypot(view.a, view.b);
    if (!world.isFinite() || !std::isfinite(scale) || scale <= 0) return;
    SkAutoCanvasRestore restore(&canvas, true);
    scaleToDevice(canvas, plan.frame.metrics);
    canvas.clipRect(clip);
    if (canvas.isClipEmpty()) return;
    const auto ink = color(background.patternColor);
    if (background.mode == BackgroundMode::kParchment) {
        canvas.concat(transform);
        if (auto shader = paperShader(background.mode, SkMatrix::Scale(1.5F, 1.5F))) {
            SkPaint paper;
            paper.setColor4f(ink, nullptr);
            paper.setShader(std::move(shader));
            canvas.drawRect(world, paper);
        }
        return;
    }
    double step = 24;
    // Density is view-derived. The document retains the same world origin and
    // pattern at every zoom; skip subdivisions rather than moving the grid.
    while (step * scale < 12 || world.width()/step > 512 || world.height()/step > 512) {
        step *= 2;
        if (!std::isfinite(step)) return;
    }
    // Fold the world position of view (0,0) into each repeat in double
    // precision. The shader only sees viewport-sized local coordinates.
    const double det = view.a * view.d - view.b * view.c;
    if (det == 0 || !scalarRange(step * scale)) return;
    const double x = (view.c * view.ty - view.d * view.tx) / det;
    const double y = (view.b * view.tx - view.a * view.ty) / det;
    const auto axes = matrix(WorldToViewAffine{view.a / scale, view.b / scale,
                                               view.c / scale, view.d / scale});
    // Use the actual device footprint for a one-physical-pixel AA ramp.
    // SkSL derivatives are unavailable on the raster backend.
    SkMatrix deviceToPattern;
    if (!SkMatrix::Concat(canvas.getTotalMatrix(), axes).invert(&deviceToPattern)) return;
    const float period = skScalar(step * scale);
    const SkV2 phase{skScalar(std::remainder(x, step) * scale),
                     skScalar(std::remainder(y, step) * scale)};
    const SkV2 density{
        1 / std::hypot(deviceToPattern.getScaleX(), deviceToPattern.getSkewX()),
        1 / std::hypot(deviceToPattern.getScaleY(), deviceToPattern.getSkewY())};
    const bool dots = background.mode == BackgroundMode::kDots;
    const bool ruled = background.mode == BackgroundMode::kNotebook;
    SkRuntimeShaderBuilder builder(backgroundPatternEffect());
    builder.uniform("ink") = ink;
    builder.uniform("period") = period;
    builder.uniform("phase") = phase;
    builder.uniform("density") = density;
    builder.uniform("dots") = int(dots);
    builder.uniform("grid") = int(background.mode == BackgroundMode::kGrid);
    builder.uniform("dotAxes") = SkV4{deviceToPattern.getScaleX(), deviceToPattern.getSkewY(),
                                     deviceToPattern.getSkewX(), deviceToPattern.getScaleY()};
    // Fit to native GPU circle coverage at 1x. Reduce the correction from
    // 1/5 pixel at 1x to 1/40 at 2x. Raster circles already match the ramp.
    const float dpr = std::max(1.F, std::min(density.x, density.y));
    // Keep recorded dots analytic for playback at the destination resolution.
    const bool raster = !canvas.recordingContext() &&
                        (!dots || canvas.imageInfo().colorType() != kUnknown_SkColorType);
    builder.uniform("dotCorner") = dots && !raster ? .2F / (dpr * dpr * dpr) : 0.F;
    auto pattern = builder.makeShader();
    if (!pattern) return;
    if (raster && deviceToPattern.isScaleTranslate() &&
        deviceToPattern.getScaleX() > 0 && deviceToPattern.getScaleY() > 0 &&
        deviceToPattern.getTranslateX() == 0 && deviceToPattern.getTranslateY() == 0) {
        if (auto tile = rasterPatternTile(pattern, period, density, ruled)) pattern = std::move(tile);
        if (!ruled) clipRasterPattern(canvas, dots, phase, density, period);
    }
    if (ruled) {
        // The notebook has two independent repeats. Combine its original
        // mipmapped grain and horizontal rules in the same destination draw.
        auto local = SkMatrix::Scale(skScalar(scale), skScalar(scale));
        local.preTranslate(skScalar(-std::remainder(x, kPaperTileSize)),
                           skScalar(-std::remainder(y, kPaperTileSize)));
        if (auto paper = paperShader(background.mode, local)) {
            auto tinted = SkShaders::Blend(SkBlendMode::kSrcIn, std::move(paper),
                                           SkShaders::Color(ink, nullptr));
            pattern = SkShaders::Blend(SkBlendMode::kSrcOver, std::move(tinted), std::move(pattern));
        }
    }
    SkPaint paint;
    paint.setShader(pattern->makeWithLocalMatrix(axes));
    canvas.drawRect(clip, paint);
}

std::string digest(const std::vector<std::uint8_t>& bytes) {
    std::uint64_t value = 0xcbf29ce484222325ULL;
    for (std::uint8_t byte : bytes) { value ^= byte; value *= 0x100000001b3ULL; }
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "fnv1a64:";
    for (int shift = 60; shift >= 0; shift -= 4) result.push_back(digits[(value >> shift) & 0x0fU]);
    return result;
}

} // namespace

namespace internal {

bool requiresInkIsolation(const FramePlan& plan) {
    if (plan.transparentBackground || plan.background != foundation::DocumentBackground{}) return true;
    // Preserve the standalone legacy destination-clear contract. A second
    // stroke is also a backdrop when a legacy mask can reach it.
    bool haveInk = false, masked = false;
    for (const auto& entry : plan.referenceDrawList.entries) {
        if (!entry.contributesPixels || std::holds_alternative<GroupReferenceCommand>(entry.command)) continue;
        if (!isInkReferenceEntry(entry)) return true;
        masked = masked || !entry.record.eraseMasks.empty();
        if (haveInk && masked) return true;
        haveInk = true;
    }
    return false;
}

bool isInkReference(const ReferenceTraversalEntry& entry){return isInkReferenceEntry(entry);}
bool requiresInkEntryIsolation(const ReferenceTraversalEntry& entry,bool hasNonInk) {
    return shouldIsolateInkEntry(entry,hasNonInk);
}
void drawEraseMasksToSkCanvas(SkCanvas& canvas, const ReferenceTraversalEntry& entry) {
    eraseMasks(canvas, entry.record.eraseMasks);
}
void drawInkBodyToSkCanvas(SkCanvas& canvas,const ReferenceTraversalEntry& entry,
    ImageResourceResolver* images,SkiaTextResources* text,const CompactDeviceGrid* grid,
    CompactRasterWork* work,bool compatibleCoverage,CompactCoverageTargets* targets,bool yieldOnAllocation,const PreparedNavigationGeometry* preparedBody,V1Coverage* round) {
    drawCommand(canvas,entry,images,text,true,false,nullptr,grid,work,compatibleCoverage,targets,nullptr,nullptr,yieldOnAllocation,preparedBody,round);
}
void drawPresentationEraseMasksToSkCanvas(SkCanvas& canvas,const ReferenceTraversalEntry& entry) {
    eraseMasks(canvas,entry.presentationEraseMasks,false);
}

static std::optional<ReferenceTraversalEntry> transientEntry(const semantic::ObjectRecord& object,
                                                              const scene::ConnectorGeometry* route) {
    RuntimeSceneRecord record{};
    record.objectId = object.id; record.kind = object.kind; record.kindVersion = object.kind_version;
    record.transform = object.transform; record.properties = object.properties; record.content = object.content;
    // Transient creation records are not compiled through RuntimeScene yet.
    // Populate the same derived bounds that canonical records carry; without
    // this, rectangle/ellipse previews reach the renderer with a zero visual
    // rect and appear only after pointer-up commits them.
    const auto bounds = canvas::scene::computeBounds(object, nullptr, route);
    if(route)record.derivedGeometry=*route;
    record.geometryBounds = bounds.geometry;
    record.visualBounds = bounds.visual;
    record.worldBounds = bounds.world;
    ReferenceTraversalEntry entry{}; entry.record = std::move(record);
    if (const auto* shape = std::get_if<semantic::ShapeContent>(&object.content))
        entry.command = ShapeReferenceCommand{*shape};
    else if (const auto* connector = std::get_if<semantic::ConnectorContent>(&object.content))
        entry.command = ConnectorReferenceCommand{*connector};
    else if (const auto* sticky = std::get_if<semantic::StickyContent>(&object.content))
        entry.command = StickyReferenceCommand{*sticky, nullptr, false};
    else if (const auto* table = std::get_if<semantic::TableContent>(&object.content))
        entry.command = TableReferenceCommand{*table, nullptr};
    else if (const auto* section = std::get_if<semantic::SectionContent>(&object.content))
        entry.command = SectionReferenceCommand{*section, nullptr};
    else return std::nullopt;
    return entry;
}

void drawTransientObjectToSkCanvas(SkCanvas& canvas, const FramePlan& plan,
                                  const semantic::ObjectRecord& object,
                                  const scene::ConnectorGeometry* route) {
    if (auto entry = transientEntry(object, route)) {
        entry->colorMode = plan.colorMode;
        drawTransientEntryToSkCanvas(canvas, plan, *entry);
    }
}

void drawTransientChrome(SkCanvas& canvas, const FramePlan& plan, const EditingOverlay& overlay) {
    if (const auto& hover = overlay.creationHover()) {
        SkAutoCanvasRestore restore(&canvas, true);
        scaleToDevice(canvas, plan.frame.metrics);
        canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
        const auto world = matrix(plan.referenceDrawList.worldToView);
        std::array entries{hover->sibling ? transientEntry(*hover->sibling, nullptr) : std::nullopt,
                           transientEntry(hover->primary, hover->route ? &*hover->route : nullptr)};
        // Siblings share one ghost opacity even where their geometry overlaps.
        SkRect bounds = SkRect::MakeEmpty();
        for (auto& entry : entries) {
            if (!entry) continue;
            entry->colorMode = plan.colorMode;
            const auto transform = SkMatrix::Concat(world, matrix(entry->record.transform));
            bounds.join(transform.mapRect(entryLayerBounds(*entry)));
        }
        if (!bounds.isEmpty()) {
            saveBoundedLayer(canvas, bounds, hover->opacity);
            for (const auto& entry : entries) {
                if (!entry) continue;
                SkAutoCanvasRestore object(&canvas, true);
                canvas.concat(SkMatrix::Concat(world, matrix(entry->record.transform)));
                drawCommand(canvas, *entry, nullptr, nullptr, true);
            }
        }
    }
    drawEditingOverlayToSkCanvas(canvas, plan.frame.metrics, overlay);
}

void drawTransientEntryToSkCanvas(SkCanvas& canvas, const FramePlan& plan,
                                  const ReferenceTraversalEntry& entry) {
    canvas.save(); scaleToDevice(canvas, plan.frame.metrics);
    canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
    const WorldToViewAffine transform{entry.record.transform.a, entry.record.transform.b,
                                      entry.record.transform.c, entry.record.transform.d,
                                      entry.record.transform.tx, entry.record.transform.ty};
    canvas.concat(SkMatrix::Concat(matrix(plan.referenceDrawList.worldToView), matrix(transform)));
    drawCommand(canvas, entry, nullptr, nullptr, true);
    canvas.restore();
}

BackendSubmissionResult validateReferencePlan(const FramePlan& plan) {
    return validateReferencePlan(plan,nullptr,HistoryValidationPolicy::kUntrusted);
}
static BackendSubmissionResult validateReferencePlanImpl(const FramePlan& plan,ReferenceValidationCache* proofs,HistoryValidationPolicy historyPolicy,bool committedHistory) {
    AXIOM_FRAME_TIMING_SCOPE(validationTiming,validation);
    if (!(plan.referenceDrawList.frame == plan.frame) || !foundation::validDocumentBackground(plan.background)) {
        return BackendSubmissionResult::rejected("frame identity mismatch");
    }
    // An empty visibility result is a valid canonical frame: the scene may be
    // non-empty while every object is outside the current world viewport.
    // The renderer still clears the target and presents that frame.  The
    // headless backend keeps its stricter fixture contract in submit(), while
    // the shared provider path must not turn an off-screen stroke into a
    // failed canonical handoff.
    if (!validAffine(plan.referenceDrawList.worldToView) ||
        !validProductionRect(plan.referenceDrawList.viewportClip)) {
        return BackendSubmissionResult::rejected("invalid transform or clip");
    }
    for (const auto& entry : plan.referenceDrawList.entries) {
        const bool brushEntry = std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) || std::holds_alternative<BrushStrokeReferenceCommand>(entry.command) ||
                                std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command) ||
                                std::holds_alternative<RichTextReferenceCommand>(entry.command);
        if (!(brushEntry ? validBrushRect(entry.record.visualBounds)
                         : validProductionRect(entry.record.visualBounds))) {
            return BackendSubmissionResult::rejected("non-integral visual bounds");
        }
        const WorldToViewAffine transform{entry.record.transform.a, entry.record.transform.b,
                                          entry.record.transform.c, entry.record.transform.d,
                                          entry.record.transform.tx, entry.record.transform.ty};
        if (!validAffine(transform))return BackendSubmissionResult::rejected("unsupported command geometry");
        if (!(proofs&&proofs->bodyHit(entry))) {
          if(validateProductionCommand(entry) != HeadlessSubmissionIssue::kNone)
            return BackendSubmissionResult::rejected("unsupported command geometry");
          if(proofs)proofs->admitBody(entry);
        }
        for(unsigned domain=0;domain<2;++domain){
        if(domain==0&&(!committedHistory||(proofs&&proofs->historyHit(entry.record.eraseMasks,historyPolicy))))continue;
        const auto masks=domain==0?std::span(entry.record.eraseMasks):std::span(entry.presentationEraseMasks);
        if(domain==0&&!masks.empty())AXIOM_VALIDATION_ADD(maskArrays,1);
        for (const auto& mask : masks) {
            AXIOM_FRAME_TIMING_ADD(validation_mask_primitives,std::holds_alternative<semantic::SweptCircleMask>(mask.geometry)?std::get<semantic::SweptCircleMask>(mask.geometry).segments.size():1);
            const bool valid = std::visit([domain](const auto& geometry) {
                using T = std::decay_t<decltype(geometry)>;
                // Object-local erase geometry can be fractional after inverse
                // affine mapping, independently of headless object fixtures.
                if constexpr (std::is_same_v<T, semantic::FilledPathMask>) return validatePath(geometry.path, false,int(domain));
                else return validateSweptMask(geometry,int(domain));
            }, mask.geometry);
            if (!valid) {
                return BackendSubmissionResult::rejected("unsupported erase mask");
            }
        }
        if(domain==0&&proofs)proofs->admitHistory(entry.record.eraseMasks,historyPolicy);
        }
    }
    return BackendSubmissionResult::accepted();
}

BackendSubmissionResult validateReferencePlan(const FramePlan& plan,ReferenceValidationCache* proofs,HistoryValidationPolicy policy){
    return validateReferencePlanImpl(plan,proofs,policy,true);
}
BackendSubmissionResult validateNavigationReferencePlan(const FramePlan& plan,ReferenceValidationCache* proofs){
    // Navigation validates committed history cooperatively in the existing
    // mask owner before a source can authorize any retained or new pixels.
    return validateReferencePlanImpl(plan,proofs,HistoryValidationPolicy::kPublishedImmutable,false);
}

BackendSubmissionResult drawReferencePlanToSkCanvas(
    SkCanvas& canvas, const FramePlan& plan, ImageResourceResolver* images,
    SkiaTextResources* textResources, bool includeInk, SkiaRenderCache* cache, const CompactDeviceGrid* grid,ReferenceValidationCache* proofs) {
    const auto validation=validateReferencePlan(plan,proofs,HistoryValidationPolicy::kPublishedImmutable);
    if(validation.code!=BackendSubmissionCode::kAccepted)return validation;
    drawReferenceBackgroundToSkCanvas(canvas,plan);
    drawValidatedReferenceRangeToSkCanvas(canvas,plan,0,plan.referenceDrawList.entries.size(),
                                         images,textResources,includeInk,cache,grid);
    return BackendSubmissionResult::accepted();
}

void drawReferenceBackgroundToSkCanvas(SkCanvas& canvas,const FramePlan& plan) {
    drawDocumentBackground(canvas,plan);
}

// Cache admission still depends on whether an entry can be represented
// as an independent source. Direct SrcOver painting needs no such allocation
// until a clear or a presentation effect actually consumes the source.
static void drawReferenceEntry(SkCanvas& canvas, const FramePlan& plan,
    const ReferenceTraversalEntry& entry, const SkMatrix& world, bool hasBackdrop,
    ImageResourceResolver* images, SkiaTextResources* text, SkiaRenderCache* cache,
    const CompactDeviceGrid* grid, bool legacyHeadless = false, bool coverageOnly = false,
    std::size_t* culled = nullptr) {
    const auto transform = SkMatrix::Concat(world, matrix(entry.record.transform));
    const bool isolate = shouldIsolateInkEntry(entry, hasBackdrop) || entry.presentationEraseActive ||
                         (plan.isolateEraseMasks && !entry.record.eraseMasks.empty());
    const bool previewMask = !entry.presentationEraseMasks.empty();
    const bool feedback = previewMask || entry.presentationOpacity < 1;
    const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
    // Raster cache hits round the material to premultiplied bytes before
    // SrcOver. Even an opaque brush has fractional coverage at the edge.
    const bool roundMaterial = compact && !canvas.recordingContext();
    const bool directLayer = isolate && (roundMaterial || !entry.record.eraseMasks.empty());
    SkAutoCanvasRestore restore(&canvas, false);

    // A bounded layer changes the device clip. Preserve the old tile origin
    // for compact coverage and its procedural material across mask edits.
    CompactDeviceGrid originalGrid;
    if (!grid && (feedback || directLayer) && compact) {
        const auto clip = canvas.getDeviceClipBounds();
        originalGrid = {clip.left(), clip.top(), clip.right(), clip.bottom()};
        grid = &originalGrid;
    }
    const auto saveInkLayer = [&](float opacity) {
        saveEntryLayer(canvas, entry, opacity, transform);
        if (cache && compact && (previewMask || !entry.record.eraseMasks.empty()))
            cache->beginMaskLayer(canvas, compact->content.get().stroke.config);
    };
    if (feedback) saveInkLayer(entry.presentationOpacity);
    bool cached = false;
    // The ordered stream is owned by prepare(). Re-entering draw() would
    // reset suspended work and release the very canvas we are drawing on.
    if (cache && !coverageOnly) {
        try { cached = cache->draw(canvas, plan, entry, isolate || previewMask || cache->canRetainCompact(canvas, entry)); }
        catch (const std::bad_alloc&) { cache->clear(); }
    }
    if (!cached) {
        G5_ROUTE(g5DirectRoute,entry.record.eraseMasks.empty()?g5::Route::canonical_direct:g5::Route::edit_mask_direct);
        G5_CANVAS(canvas,false);
        if (cache) cache->noteDirect();
        // Permanent and transient Clear affect only this entry. Applying
        // feedback opacity on restore avoids nesting two more layers.
        if (!feedback) {
            if (directLayer) saveInkLayer(1);
            else canvas.save();
        }
        canvas.concat(transform);
        if (legacyHeadless) {
            drawCommand(canvas, entry, images, text, false, true, nullptr, grid);
        } else {
            const auto body = cache ? cache->readyBody(entry, PreparedConsumer::kDirect) : nullptr;
            auto* round = cache && compact && (!entry.record.eraseMasks.empty() || entry.presentationEraseActive || cache->previewCoverage)
                ? cache->roundCoverage(canvas,entry,true) : nullptr;
            drawInkBodyToSkCanvas(canvas, entry, images, text, grid, nullptr, false, nullptr, false, body.get(), round);
        }
        if (culled && directLayer && compact && compact->content.get().stroke.config.algorithmVersion >= 5) {
            // Only the isolated material layer is cleared. Use its actual device
            // clip, preserving the original grid, paint and presentation order.
            eraseMasks(canvas, entry.record.eraseMasks, true, culled);
        } else drawEraseMasksToSkCanvas(canvas, entry);
    } else if (previewMask) {
        canvas.concat(transform);
    }
    if (previewMask) drawPresentationEraseMasksToSkCanvas(canvas, entry);
}

SkRect objectDeviceBounds(const ReferenceTraversalEntry& entry, const SkMatrix& world,
                          const SkMatrix& device) {
    auto bounds = entryLayerBounds(entry);
    if (const auto* rich = std::get_if<RichTextReferenceCommand>(&entry.command); rich && rich->layout) {
        // Free text has no object clip. Reserve room for glyph overhang,
        // combining marks and synthetic italics outside the layout box.
        auto box = rect(rich->layout->localBounds);
        float em = 0;
        for (const auto& run : rich->layout->runs) em = std::max(em, run.fontSize);
        box.outset(2 * em, 2 * em);
        if (rich->applyLabelScale)
            box = SkMatrix::Scale(rich->layout->labelScaleX, rich->layout->labelScaleY).mapRect(box);
        bounds.join(box);
    }
    if (const auto* table = std::get_if<TableReferenceCommand>(&entry.command)) {
        const auto& data = table->content.get();
        const auto pad = skScalar(data.grid.width);
        bounds.join(SkRect::MakeWH(skScalar(semantic::tableWidth(data)), skScalar(semantic::tableHeight(data)))
                        .makeOutset(pad, pad));
    }
    if (bounds.isEmpty() || !bounds.isFinite()) return SkRect::MakeEmpty();
    // Match drawReferenceEntry's multiplication order. In particular, a
    // large world offset can cancel the camera translation before DPR.
    const auto local = SkMatrix::Concat(world, matrix(entry.record.transform));
    return SkMatrix::Concat(device, local).mapRect(bounds).makeOutset(2, 2);
}

SkIRect SkiaRenderCache::roundLayerClip(const FramePlan& plan,const ReferenceTraversalEntry& entry){
    const auto& metrics=plan.frame.metrics;
    const auto device=SkMatrix::Scale(float(metrics.physicalWidth)/metrics.logicalWidth,
                                      float(metrics.physicalHeight)/metrics.logicalHeight);
    const auto local=SkMatrix::Concat(matrix(plan.referenceDrawList.worldToView),matrix(entry.record.transform));
    const auto bounds=device.mapRect(local.mapRect(entryLayerBounds(entry)));
    return bounds.isFinite()&&!bounds.isEmpty()?bounds.makeOutset(4,4).roundOut():SkIRect::MakeEmpty();
}

std::size_t SkiaRenderCache::drawStreamedSource(SkCanvas& canvas, const FramePlan& plan,
    const ReferenceTraversalEntry& entry, ImageResourceResolver* images, SkiaTextResources* text) {
    SkAutoCanvasRestore restore(&canvas, true);
    scaleToDevice(canvas, plan.frame.metrics);
    canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
    std::size_t culled = 0;
    drawReferenceEntry(canvas, plan, entry, matrix(plan.referenceDrawList.worldToView),
        requiresInkIsolation(plan), images, text, nullptr, nullptr, false, false, &culled);
    return culled;
}

void SkiaRenderCache::drawStreamedRound(SkCanvas& canvas,const FramePlan& plan,
    const ReferenceTraversalEntry& entry,ImageResourceResolver* images,SkiaTextResources* text) {
    SkAutoCanvasRestore restore(&canvas,true);
    scaleToDevice(canvas,plan.frame.metrics);
    canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
    const CompactDeviceGrid grid{0,0,surface_->width(),surface_->height()};
    drawReferenceEntry(canvas,plan,entry,matrix(plan.referenceDrawList.worldToView),
        requiresInkIsolation(plan),images,text,this,&grid,false,true);
}

void drawValidatedReferenceRangeToSkCanvas(SkCanvas& canvas,const FramePlan& plan,
    std::size_t begin,std::size_t end,ImageResourceResolver* images,SkiaTextResources* textResources,
    bool includeInk,SkiaRenderCache* cache,const CompactDeviceGrid* grid) {
    canvas.save();
    scaleToDevice(canvas, plan.frame.metrics);
    canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
    const SkMatrix worldMatrix = matrix(plan.referenceDrawList.worldToView);
    const bool hasBackdrop = internal::requiresInkIsolation(plan);
    for (std::size_t index=begin;index<end;++index) {
        const auto& entry=plan.referenceDrawList.entries[index];
        if (!includeInk && isInkReferenceEntry(entry)) continue;
        if (cache && !isInkReferenceEntry(entry) &&
            cache->drawObjectRun(canvas, plan, index, end, worldMatrix, images, textResources)) continue;
        if(cache&&std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)){
            const auto ink=cache->drawDamagedInk(canvas,plan,entry,images,textResources,grid);
            if(ink==SkiaRenderCache::InkDraw::kRetry)break;
            if(ink==SkiaRenderCache::InkDraw::kDrawn)continue;
        }
        drawReferenceEntry(canvas, plan, entry, worldMatrix, hasBackdrop, images, textResources, cache, grid);
    }
    canvas.restore();
}

void drawValidatedIsolatedEntryToSkCanvas(SkCanvas& canvas,const ReferenceTraversalEntry& entry,const SkPicture* coverage,const CompactDeviceGrid* grid,CompactRasterWork* work,bool compatibleCoverage,CompactCoverageTargets* targets, ImageResourceResolver* images, SkiaTextResources* textResources, const SkPath* preparedVectorPath,const PreparedNavigationGeometry* preparedBody) {
    std::optional<internal::CompactStrokeRange> range;
    if (entry.geometryChunked) {
        if (const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
            compact && compact->content.get().stroke.config.algorithmVersion == 3 &&
            entry.record.eraseMasks.empty() && entry.record.transform.a == 1.0 &&
            entry.record.transform.b == 0.0 && entry.record.transform.c == 0.0 &&
            entry.record.transform.d == 1.0 && entry.record.transform.tx == 0.0 &&
            entry.record.transform.ty == 0.0 && !entry.geometryChunkIndices.empty()) {
            const auto firstIndex = *std::min_element(entry.geometryChunkIndices.begin(), entry.geometryChunkIndices.end());
            const auto lastIndex = *std::max_element(entry.geometryChunkIndices.begin(), entry.geometryChunkIndices.end());
            if (firstIndex < entry.record.geometryChunks.size() &&
                lastIndex < entry.record.geometryChunks.size()) {
                const auto& first = entry.record.geometryChunks[firstIndex];
                const auto& last = entry.record.geometryChunks[lastIndex];
                const auto begin = static_cast<std::size_t>(first.pointOffset);
                const auto end = std::min<std::size_t>(compact->content.get().stroke.knots.size(),
                    static_cast<std::size_t>(last.pointOffset) + last.pointCount);
                if (begin < end && end <= compact->content.get().stroke.knots.size()) {
                    range = internal::CompactStrokeRange{
                        begin,end,
                        ink::compactLength(std::span(compact->content.get().stroke.knots).first(begin)),
                        ink::compactLength(compact->content.get().stroke.knots),
                        begin == 0,end == compact->content.get().stroke.knots.size()};
                }
            }
        }
    }
    drawCommand(canvas,entry,images,textResources,true,false,coverage,grid,work,compatibleCoverage,targets,
                range ? &*range : nullptr,preparedVectorPath,false,preparedBody);
    drawEraseMasksToSkCanvas(canvas,entry);
}

void drawInkEntriesToSkCanvas(SkCanvas& canvas, const FramePlan& plan,
                              ImageResourceResolver* images,
                              SkiaTextResources* textResources, SkiaRenderCache* cache, bool approximateRetainedRuns) {
    canvas.save();
    scaleToDevice(canvas, plan.frame.metrics);
    canvas.clipRect(rect(plan.referenceDrawList.viewportClip));
    const SkMatrix worldMatrix = matrix(plan.referenceDrawList.worldToView);
    const bool hasBackdrop = internal::requiresInkIsolation(plan);
    for (std::size_t index=0;index<plan.referenceDrawList.entries.size();++index) {
        if(approximateRetainedRuns&&cache&&cache->compositeRetainedRun(canvas,plan,index,true))continue;
        const auto& entry=plan.referenceDrawList.entries[index];
        if (!isInkReferenceEntry(entry)) continue;
        drawReferenceEntry(canvas, plan, entry, worldMatrix, hasBackdrop, images, textResources, cache, nullptr);
    }
    canvas.restore();
}

} // namespace internal

SkiaHeadlessBackend::SkiaHeadlessBackend(HeadlessRasterConfig config, ImageResourceResolver* images) : _config(config), _images(images) {}

BackendSubmissionResult SkiaHeadlessBackend::submit(const FramePlan& plan) {
    _lastIssue = HeadlessSubmissionIssue::kNone;
    auto reject = [&](HeadlessSubmissionIssue issue, std::string message) {
        _lastIssue = issue;
        return BackendSubmissionResult::rejected(std::move(message));
    };
    if (_config.width == 0U || _config.height == 0U || !foundation::validDocumentBackground(plan.background)) return reject(HeadlessSubmissionIssue::kInvalidConfiguration, "invalid raster configuration");
    const std::uint64_t byteCount = static_cast<std::uint64_t>(_config.width) * _config.height * 4U;
    if (byteCount > std::numeric_limits<std::size_t>::max() || byteCount > 512ULL * 1024ULL * 1024ULL) return reject(HeadlessSubmissionIssue::kOverflow, "raster allocation overflow");
    if (_config.width != 256U || _config.height != 256U) return reject(HeadlessSubmissionIssue::kInvalidConfiguration, "headless raster must be 256x256");
    if (!(plan.referenceDrawList.frame == plan.frame)) return reject(HeadlessSubmissionIssue::kPlanIdentityMismatch, "frame identity mismatch");
    if (plan.referenceDrawList.entries.empty()) return reject(HeadlessSubmissionIssue::kEmptyPlan, "empty reference draw list");
    if (!validAffine(plan.referenceDrawList.worldToView) || !validRect(plan.referenceDrawList.viewportClip)) return reject(HeadlessSubmissionIssue::kUnsupportedGeometry, "invalid transform or clip");
    for (const auto& entry : plan.referenceDrawList.entries) {
        const bool brushEntry = std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) || std::holds_alternative<BrushStrokeReferenceCommand>(entry.command) ||
                                std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command) ||
                                std::holds_alternative<RichTextReferenceCommand>(entry.command);
        if (!(brushEntry ? validBrushRect(entry.record.visualBounds)
                         : validRect(entry.record.visualBounds))) return reject(HeadlessSubmissionIssue::kUnsupportedGeometry, "invalid visual bounds");
        const WorldToViewAffine recordTransform{entry.record.transform.a, entry.record.transform.b, entry.record.transform.c, entry.record.transform.d, entry.record.transform.tx, entry.record.transform.ty};
        if (!scalarRange(recordTransform.a) || !scalarRange(recordTransform.b) ||
            !scalarRange(recordTransform.c) || !scalarRange(recordTransform.d) ||
            !scalarRange(recordTransform.tx) || !scalarRange(recordTransform.ty)) {
            return reject(HeadlessSubmissionIssue::kOverflow, "record transform exceeds raster scalar range");
        }
        if (!validAffine(recordTransform)) return reject(HeadlessSubmissionIssue::kUnsupportedGeometry, "non-integral record transform");
        const auto commandIssue = validateCommand(entry);
        if (commandIssue != HeadlessSubmissionIssue::kNone) {
            return reject(commandIssue, commandIssue == HeadlessSubmissionIssue::kOverflow
                ? "command geometry exceeds raster scalar range"
                : "unsupported command geometry");
        }
        for (const auto& mask : entry.record.eraseMasks) {
            const bool valid = std::visit([](const auto& geometry) {
                using T = std::decay_t<decltype(geometry)>;
                if constexpr (std::is_same_v<T, semantic::FilledPathMask>) return validatePath(geometry.path, false);
                else return validateSweptMask(geometry);
            }, mask.geometry);
            if (!valid) return reject(HeadlessSubmissionIssue::kUnsupportedEraseMask, "unsupported erase mask");
        }
    }
    const SkImageInfo info = SkImageInfo::Make(_config.width, _config.height, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    auto surface = SkSurfaces::Raster(info);
    if (!surface) return reject(HeadlessSubmissionIssue::kRasterFailure, "unable to create raster surface");
    SkCanvas* canvas = surface->getCanvas();
    const auto background=_config.backgroundRgba;
    if (plan.transparentBackground || plan.background != foundation::DocumentBackground{}) drawDocumentBackground(*canvas, plan);
    else canvas->clear(SkColorSetARGB(background&255U,background>>24U,(background>>16U)&255U,(background>>8U)&255U));
    canvas->save();
    scaleToDevice(*canvas, plan.frame.metrics);
    canvas->clipRect(rect(plan.referenceDrawList.viewportClip));
    const SkMatrix worldMatrix = matrix(plan.referenceDrawList.worldToView);
    const bool hasBackdrop = internal::requiresInkIsolation(plan);
    std::vector<semantic::ObjectKind> kinds;
    kinds.reserve(plan.referenceDrawList.entries.size());
    for (const auto& entry : plan.referenceDrawList.entries) {
        internal::drawReferenceEntry(*canvas, plan, entry, worldMatrix, hasBackdrop, _images,
                                     &_textResources, nullptr, nullptr, true);
        kinds.push_back(entry.record.kind);
    }
    canvas->restore();
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(byteCount));
    if (!surface->readPixels(info, rgba.data(), _config.width * 4U, 0, 0)) return reject(HeadlessSubmissionIssue::kRasterFailure, "unable to read raster surface");
    const std::string rgbaDigest = digest(rgba);
    HeadlessRasterObservation next{_config.width, _config.height, std::move(rgba), rgbaDigest, plan.referenceDrawList.digest, std::move(kinds)};
    _observation = std::move(next);
    return BackendSubmissionResult::accepted();
}

} // namespace canvas::render
