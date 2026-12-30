#pragma once

#include "canvas/scene/scene_types.hpp"
#include "canvas/semantic/geometry_accounting_v1.hpp"
#include "partial_erase_geometry.hpp"

namespace canvas::interaction {

// Each cubic has independent round caps. Keep their order and multiplicity,
// including reversals and repeated points. Never reconnect separated runs.
// Only use this projection for an oversized fan-out, after the full-trace
// hit decision. The same predicate must price and build the retained copy.
class EraseSweepProjection {
public:
    EraseSweepProjection(std::span<const foundation::WorldPoint> trace,
                         double radius, std::size_t candidates) noexcept
        : trace_(trace), radius_(radius) {
        using namespace semantic::geometry_accounting_v1;
        enabled_ = trace.size() > 1 && candidates > (kLimit / kEraseCubicSegment) / (trace.size() - 1);
    }

    bool enabled() const noexcept { return enabled_; }

    std::size_t count(const RuntimeSceneRecord& record) const noexcept {
        const auto total = trace_.size() > 1 ? trace_.size() - 1 : 1;
        if (!enabled_ || record.transform != semantic::Transform2D{} ||
            !record.worldBounds.isFiniteAndOrdered()) return total;
        const auto* v = std::get_if<semantic::CompactStrokeContent>(&record.content.get());
        if (!v || v->stroke.config.algorithmVersion < 4 || v->stroke.config.algorithmVersion > 6)
            return total;
        std::size_t kept = 0;
        for (std::size_t i = 1; i < trace_.size(); ++i)
            kept += overlaps(record.worldBounds, i);
        // An unsupported exact oracle can accept a conservative hit. Never
        // turn that into empty geometry or change the target set here.
        return kept == 0 ? total : kept;
    }

    semantic::EraseMaskAddItem hit(const RuntimeSceneRecord& record,
                                    const semantic::EraseMaskGeometry& query) const {
        const auto* full = std::get_if<semantic::SweptCircleMask>(&query);
        if (enabled_ && full && full->segments.size() + 1 == trace_.size()) {
            const auto n = count(record);
            if (n < full->segments.size()) {
                semantic::SweptCircleMask kept;
                kept.segments.reserve(n);
                for (std::size_t i = 1; i < trace_.size(); ++i)
                    if (overlaps(record.worldBounds, i)) kept.segments.push_back(full->segments[i-1]);
                return singleEraseHit(record.objectId, std::move(kept));
            }
        }
        return singleEraseHit(record.objectId, query);
    }

private:
    bool overlaps(const foundation::WorldRect& b, std::size_t i) const noexcept {
        // Input cubics are straight. Both controls lie within their endpoints'
        // extent. Scene bounds include compact brush support. Leave an extra
        // guard at the support boundary without consulting the live camera.
        const auto p = trace_[i-1], q = trace_[i];
        const double reach = radius_ + 3.0;
        return !(std::max(p.x, q.x) < b.left - reach || std::min(p.x, q.x) > b.right + reach ||
                 std::max(p.y, q.y) < b.top - reach || std::min(p.y, q.y) > b.bottom + reach);
    }

    std::span<const foundation::WorldPoint> trace_;
    double radius_;
    bool enabled_;
};
}  // namespace canvas::interaction
