#include "canvas/render/skia_brush_renderer.hpp"

#include "skia_dab_batch.hpp"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cmath>

namespace canvas::render::internal {

void drawBrushPrimitivesToSkCanvas(
    SkCanvas& canvas,
    std::span<const canvas::ink::BrushPrimitive> primitives) {
    DabBatch batch(canvas);
    for (const auto& dab : primitives) {
        if (!std::isfinite(dab.x) || !std::isfinite(dab.y) ||
            !std::isfinite(dab.size) || !std::isfinite(dab.rotation) ||
            !std::isfinite(dab.opacity) || dab.size <= 0.0F) {
            continue;
        }
        const float opacity = std::clamp(dab.opacity, 0.0F, 1.0F);
        const auto color = SkColor4f{0.10F, 0.36F, 0.95F, opacity}.toSkColor();
        const float radius = std::max(0.5F, dab.size * 0.5F);
        const bool vector = dab.representation == ink::BrushRepresentation::kVector;
        const float aspect = !vector && dab.shapeResource.valid() && (dab.shapeResource.value & 1U) ? .72F : 1.F;
        batch.disk(dab.x, dab.y, radius, color, aspect, dab.rotation);
        if (!vector && dab.grainResource.valid()) {
            const auto grain = SkColorSetA(color, static_cast<U8CPU>(opacity * 72));
            const int bands = 3 + static_cast<int>(dab.grainResource.value % 3U);
            const float c = std::cos(dab.rotation), s = std::sin(dab.rotation);
            for (int i = 0; i < bands; ++i) {
                const float offset = (float(i) - (bands - 1) * .5F) * radius * .24F;
                batch.disk(dab.x + offset * (c + .3F * s), dab.y + offset * (s - .3F * c),
                           std::max(.5F, radius * .24F), grain);
            }
        }
    }
    batch.flush();
}

}  // namespace canvas::render::internal
