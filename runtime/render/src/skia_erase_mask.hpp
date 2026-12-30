#pragma once
#include "skia_geometry_internal.hpp"
#include "canvas/semantic/erase_mask.hpp"
#include "include/core/SkCanvas.h"
#include <algorithm>
#include <span>
#include <vector>

namespace canvas::render::internal {
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
struct EraseFeedbackDrawWork {std::uint64_t sweptDraws=0,filledDraws=0;};
inline thread_local EraseFeedbackDrawWork eraseFeedbackDrawWork;
#endif
inline void drawEraseStroke(SkCanvas& canvas, const SkPath& path, float width, SkBlendMode blend) {
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
    ++eraseFeedbackDrawWork.sweptDraws;
#endif
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setBlendMode(blend);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setStrokeWidth(width);
    canvas.drawPath(path, paint);
}

inline void appendEraseCubic(SkPathBuilder& path, const semantic::EraseCubicSegment& s) {
    path.moveTo(float(s.p0.position.x), float(s.p0.position.y));
    path.cubicTo(float(s.control1.x), float(s.control1.y), float(s.control2.x),
                 float(s.control2.y), float(s.p1.position.x), float(s.p1.position.y));
}
inline void drawErasePrimitive(SkCanvas& canvas, const semantic::EraseCubicSegment& s,
                               SkBlendMode blend = SkBlendMode::kClear) {
    SkPathBuilder path;
    appendEraseCubic(path, s);
    drawEraseStroke(canvas, path.detach(), float(2 * std::max(s.p0.radius, s.p1.radius)), blend);
}

// Preserve each cubic's round caps. Simply joining adjacent segments
// loses the repeated AA contribution of their overlapping endpoint disks.
// Partition a constant-width run into a few paths with disjoint support.
class EraseSweepBatch {
public:
    explicit EraseSweepBatch(SkCanvas& canvas, const SkRect* clip = nullptr)
        : canvas_(canvas), matrix_(canvas.getTotalMatrix()), clip_(clip) {}

    void append(const semantic::EraseCubicSegment& s, const SkPath* prepared = nullptr) {
        const float width = float(2 * std::max(s.p0.radius, s.p1.radius));
        if (count_ && (count_ == 64 || width != width_ || end_ != s.p0.position)) flush();
        auto bounds = SkRect::MakeLTRB(
            float(std::min({s.p0.position.x, s.p1.position.x, s.control1.x, s.control2.x})),
            float(std::min({s.p0.position.y, s.p1.position.y, s.control1.y, s.control2.y})),
            float(std::max({s.p0.position.x, s.p1.position.x, s.control1.x, s.control2.x})),
            float(std::max({s.p0.position.y, s.p1.position.y, s.control1.y, s.control2.y})));
        bounds = matrix_.mapRect(bounds.makeOutset(width * .5F, width * .5F));
        bounds.outset(1, 1);
        if (!bounds.isFinite() || matrix_.hasPerspective()) {
            flush();
            drawErasePrimitive(canvas_, s);
            ++submissions_;
            return;
        }
        unsigned slot = 0;
        while (slot < used_ && SkRect::Intersects(runs_[slot].bounds, bounds)) ++slot;
        // A thick nib can overlap many short segments. Allocate slots
        // on demand, bounded by the same 64-source window as navigation.
        if (slot == runs_.size()) runs_.emplace_back();
        if (slot == used_) ++used_;
        auto& run = runs_[slot];
        // Decide the slot before culling. Even an invisible contour participates
        // in partitioning the original sweep into disjoint round-capped paths.
        if (clip_ && !SkRect::Intersects(bounds, *clip_)) ++culled_;
        else if (run.bounds.isEmpty() && prepared) run.single = *prepared;
        else {
            if (!run.single.isEmpty()) { run.path.addPath(run.single); run.single.reset(); }
            appendEraseCubic(run.path, s);
        }
        run.bounds.join(bounds);
        width_ = width;
        end_ = s.p1.position;
        ++count_;
    }
    std::size_t culled() const noexcept { return culled_; }
    std::size_t submissions() const noexcept { return submissions_; }
    void flush() {
        for (unsigned i = 0; i < used_; ++i) {
            auto& run = runs_[i];
            run.bounds = SkRect::MakeEmpty();
            if (run.single.isEmpty() && run.path.countPoints() == 0) continue;
            ++submissions_;
            if (run.single.isEmpty()) drawEraseStroke(canvas_, run.path.detach(), width_, SkBlendMode::kClear);
            else {
                drawEraseStroke(canvas_, run.single, width_, SkBlendMode::kClear);
                run.single.reset();
            }
        }
        count_ = used_ = 0;
    }
private:
    struct Run {
        SkPathBuilder path;
        SkPath single;
        SkRect bounds = SkRect::MakeEmpty();
    };
    SkCanvas& canvas_;
    SkMatrix matrix_;
    const SkRect* clip_;
    std::size_t culled_ = 0;
    std::vector<Run> runs_;
    semantic::Vec2 end_{};
    float width_ = 0;
    unsigned count_ = 0, used_ = 0;
    std::size_t submissions_ = 0;
};

inline void drawEraseSweep(SkCanvas& canvas, std::span<const semantic::EraseCubicSegment> segments) {
    EraseSweepBatch batch(canvas);
    for (const auto& segment : segments) batch.append(segment);
    batch.flush();
}
inline void drawErasePrimitive(SkCanvas& canvas,const semantic::FilledPathMask& mask){
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
    ++eraseFeedbackDrawWork.filledDraws;
#endif
    SkPaint paint;paint.setAntiAlias(false);paint.setBlendMode(SkBlendMode::kClear);canvas.drawPath(semanticPath(mask.path),paint);
}
}
