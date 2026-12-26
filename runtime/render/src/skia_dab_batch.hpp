#pragma once

#include "include/core/SkCanvas.h"
#include "include/core/SkPath.h"
#include "include/core/SkRSXform.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/core/SkShader.h"
#include "include/core/SkVertices.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace canvas::render::internal {
// Quads and disks stay in stamp order. Vertex colors carry opacity, so
// overlapping translucent dabs retain their individual SrcOver operations.
class DabBatch final {
public:
    explicit DabBatch(SkCanvas& canvas, sk_sp<SkShader> texture = {}) : canvas_(canvas) {
        paint_.setColor(SK_ColorWHITE);
        paint_.setShader(std::move(texture));
        const auto scale = canvas.getTotalMatrix().getMaxScale();
        scale_ = scale > 0 ? scale : 1;
        nativeDisks_ = !canvas.getTotalMatrix().isSimilarity() ||
            (!canvas.recordingContext() && canvas.imageInfo().colorType() != kUnknown_SkColorType);
    }
    void flush() {
        if (indices_.empty()) return;
        const auto mesh = SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode,
            int(points_.size()), points_.data(), uv_.empty() ? nullptr : uv_.data(),
            colors_.data(), int(indices_.size()), indices_.data());
        canvas_.drawVertices(mesh, SkBlendMode::kModulate, paint_);
        points_.clear();
        uv_.clear();
        colors_.clear();
        indices_.clear();
    }

    void quad(float x, float y, float size, float radians, SkColor color, float pixels = 0) {
        const auto first = reserve(4);
        SkPoint corners[4];
        SkRSXform::MakeFromRadians(1, radians, x, y, size * .5F, size * .5F).toQuad(size, size, corners);
        points_.insert(points_.end(), corners, corners + 4);
        colors_.insert(colors_.end(), 4, color);
        if (pixels > 0) uv_.insert(uv_.end(), {{0, 0}, {pixels, 0}, {pixels, pixels}, {0, pixels}});
        triangle(first, first + 1, first + 2);
        triangle(first, first + 2, first + 3);
    }

    void disk(float x, float y, float radius, SkColor color, float aspect = 1, float radians = 0) {
        // Raster has a fast native AA blitter. Also keep native precision
        // for subpixel dots, extreme zooms and unusual transformations.
        const auto r = radius * scale_;
        if (nativeDisks_ || r * aspect < 1 || r > 256 || !diskShader()) {
            flush();
            SkPaint paint;
            paint.setColor(color);
            paint.setAntiAlias(true);
            if (aspect == 1) canvas_.drawCircle(x, y, radius, paint);
            else {
                auto matrix = SkMatrix::RotateRad(radians);
                matrix.postTranslate(x, y);
                canvas_.drawPath(SkPath::Oval(SkRect::MakeLTRB(-radius, -radius * aspect,
                                                              radius, radius * aspect))
                                     .makeTransform(matrix), paint);
            }
            return;
        }
        if (points_.empty()) paint_.setShader(diskShader());
        // Each integral UV cell identifies the device radii in half
        // pixels. Its central 3/4 holds the ellipse and a one-pixel guard.
        // This leaves RGBA free for the original per-dab pigment.
        const float u = std::round(2 * r), v = std::round(2 * r * aspect);
        const float w = 2 * radius * (1 + 2 / u), h = 2 * radius * aspect * (1 + 2 / v);
        const auto first = reserve(4);
        SkPoint corners[4];
        SkRSXform::MakeFromRadians(1, radians, x, y, w * .5F, h * .5F).toQuad(w, h, corners);
        points_.insert(points_.end(), corners, corners + 4);
        colors_.insert(colors_.end(), 4, color);
        uv_.insert(uv_.end(), {{u + .125F, v + .125F}, {u + .875F, v + .125F},
                               {u + .875F, v + .875F}, {u + .125F, v + .875F}});
        triangle(first, first + 1, first + 2);
        triangle(first, first + 2, first + 3);
    }
private:
    static const sk_sp<SkShader>& diskShader() {
        static const auto shader = []() -> sk_sp<SkShader> {
            auto effect = SkRuntimeEffect::MakeForShader(SkString(R"sksl(
                half4 main(float2 p) {
                    float2 radii = max(floor(p) * .5, float2(1));
                    float2 q = (fract(p) - .5) * (8.0/3.0) * (1.0 + 1.0/radii);
                    float d = length(q);
                    float coverage = (1.0-d) * d / max(length(q/radii), .00001);
                    return half4(d < .001 ? 1.0 : clamp(.5 + coverage, 0.0, 1.0));
                }
            )sksl")).effect;
            return effect ? SkRuntimeShaderBuilder(effect).makeShader() : nullptr;
        }();
        return shader;
    }
    unsigned reserve(unsigned vertices) {
        if (points_.size() + vertices > 2048) flush();
        return unsigned(points_.size());
    }
    void triangle(unsigned a, unsigned b, unsigned c) {
        indices_.push_back(std::uint16_t(a));
        indices_.push_back(std::uint16_t(b));
        indices_.push_back(std::uint16_t(c));
    }
    SkCanvas& canvas_;
    SkPaint paint_;
    float scale_;
    bool nativeDisks_;
    std::vector<SkPoint> points_, uv_;
    std::vector<SkColor> colors_;
    std::vector<std::uint16_t> indices_;
};
} // namespace canvas::render::internal
