#pragma once
#include "source_retention.hpp"
#include "skia_erase_mask.hpp"
#include <array>
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

namespace canvas::render::internal {
struct MaskHistorySourceCharge;
struct MaskHistoryUsage {
    std::size_t bytes=0;
    // Private fixed-size storage keeps identical layout across test/library
    // translation units. Ordinary builds compile out all category updates.
    std::array<std::size_t,7> categories{};
    std::map<const SourceRetention*,std::weak_ptr<MaskHistorySourceCharge>> sources;
};
// One local charge for a source allocation shared by draw and exact views.
// The existing SourceRetention owns its single global reservation.
struct MaskHistorySourceCharge final {
    std::shared_ptr<const SourceRetention> source;
    resources::ResourceLease metadata;
    std::shared_ptr<MaskHistoryUsage> usage;
    std::size_t bytes=0;
    ~MaskHistorySourceCharge(){if(usage){usage->bytes-=bytes;usage->sources.erase(source.get());
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[0]-=bytes;
#endif
    }}
};
struct PreparedMaskPrimitive final {
    SkPath path;
    SkRect bounds{};
    float width=0;
    bool swept=false;
    resources::ResourceLease lease;
    std::shared_ptr<MaskHistoryUsage> usage;
    std::size_t bytes=0;
    // A reverse canonical borrow retains this original navigation charge.
    std::shared_ptr<const void> derivedCharge;
    ~PreparedMaskPrimitive(){if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[1]-=bytes;
#endif
    }}
    void draw(SkCanvas& canvas)const {
        if (swept) return drawEraseStroke(canvas, path, width, SkBlendMode::kClear);
        SkPaint paint;
        paint.setBlendMode(SkBlendMode::kClear);
        canvas.drawPath(path,paint);
    }
};
std::shared_ptr<PreparedMaskPrimitive> makePreparedMaskPrimitive();
struct MaskHistoryPlan final {
    scene::SharedVector<semantic::EraseMaskRecord> records;
    std::vector<std::shared_ptr<const PreparedMaskPrimitive>> primitives;
    std::vector<std::size_t> primitiveEnds;
    std::vector<std::shared_ptr<const void>> exactPaths;
    std::shared_ptr<const SourceRetention> source;
    std::shared_ptr<MaskHistorySourceCharge> localSource;
    resources::ResourceLease metadata;
    std::shared_ptr<MaskHistoryUsage> usage;
    std::size_t bytes=0,prefixPrimitives=0;
    std::uint64_t identity=0,prefixIdentity=0,used=0;
    std::function<void()> retireIdentity;
    // Keep primitive indices, per-segment culling and work accounting
    // independent of submission size. Prefix reuse may start inside a run.
    std::size_t draw(SkCanvas& canvas, std::size_t first, const SkMatrix& matrix,
                     const SkIRect* damage, bool countSubmissions = false,
                     const SkIRect* patch = nullptr) const {
        std::size_t drawn = 0;
        const auto start = std::upper_bound(primitiveEnds.begin(), primitiveEnds.end(), first);
        for (std::size_t i = start - primitiveEnds.begin(); i < primitiveEnds.size(); ++i) {
            const auto begin = i ? primitiveEnds[i - 1] : 0;
            const auto* sweep = std::get_if<semantic::SweptCircleMask>(&records[i].geometry);
            // A partial material consumes only the patch. Skip a disjoint
            // sweep as a unit. Splitting a touching sweep at the patch edge
            // would change the original batch and its antialiased caps.
            if (patch && sweep) {
                bool touches = false;
                for (auto j = std::max(first, begin); j < primitiveEnds[i]; ++j) {
                    auto bounds = matrix.mapRect(primitives[j]->bounds);
                    bounds.outset(3, 3);
                    if (!bounds.isFinite() || SkRect::Intersects(bounds, SkRect::Make(*patch))) {
                        touches = true;
                        break;
                    }
                }
                if (!touches) continue;
            }
            EraseSweepBatch batch(canvas);
            for (auto j = std::max(first, begin); j < primitiveEnds[i]; ++j) {
                const auto& primitive = *primitives[j];
                if (damage && primitive.swept) {
                    auto bounds = matrix.mapRect(primitive.bounds);
                    bounds.outset(3, 3);
                    if (bounds.isFinite() && !SkRect::Intersects(bounds, SkRect::Make(*damage))) {
                        batch.flush();
                        continue;
                    }
                }
                if (sweep) batch.append(sweep->segments[j - begin], &primitive.path);
                else primitive.draw(canvas);
                if (!sweep || !countSubmissions) ++drawn;
            }
            batch.flush();
            if (countSubmissions) drawn += batch.submissions();
        }
        return drawn;
    }
    ~MaskHistoryPlan(){if(retireIdentity)retireIdentity();if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[2]-=bytes;
#endif
    }}
};
}
