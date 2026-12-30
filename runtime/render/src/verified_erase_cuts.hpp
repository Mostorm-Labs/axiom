#pragma once

#include "canvas/resources/resource_budget_manager.hpp"
#include "canvas/semantic/operation_payload.hpp"
#include <array>
#include <cstdint>
#include <memory>

namespace canvas::render::internal {

// A transient projection of a previously verified all-ink navigation plane.
// No live input or per-object mask container is retained here.
struct VerifiedEraseCuts {
    std::weak_ptr<const void> owner;
    std::uint64_t generation = 0, scene = 0;
    using Budget = std::shared_ptr<resources::ResourceBudgetManager>;

    // Capture exactly one immutable representative for each projected cut.
    // Leases live with the geometry, including pins held across reclamation.
    bool retain(const semantic::SweptCircleMask& sweep, const Budget& budget) noexcept {
        for (std::size_t i = 0; i < count; ++i)
            if ((*this)[i] == sweep) return true;
        const auto n = sweep.segments.size();
        if (!budget || !n || n > remaining || count == committed.size()) return false;
        for (const auto& part : sweep.segments)
            if (part.p0.radius != part.p1.radius) return false;
        struct Held {
            resources::ResourceLease lease;
            semantic::EraseMaskRecord mask;
        };
        try {
            auto token = budget->reserve(resources::ResourceClass::kRecorded,
                sizeof(Held) + 64 + n * sizeof(semantic::EraseCubicSegment), false);
            if (!token) return false;
            resources::ResourceLease lease(budget, *token);
            auto held = std::make_shared<Held>();
            held->lease = std::move(lease);
            held->mask.geometry.emplace<semantic::SweptCircleMask>(sweep);
            committed[count++] = {held, &held->mask};
            remaining -= n;
            return true;
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    // Called only after Scene has verified a local mask-only commit. All
    // entries in the original proof had identity transforms. A heterogeneous
    // edit or a missed revision must go back through the full traversal.
    bool advance(const std::shared_ptr<const void>& source, std::uint64_t before,
                 std::uint64_t beforeScene, std::uint64_t after, std::uint64_t afterScene,
                 const semantic::AddEraseMasksOp& op, const Budget& budget) noexcept {
        if (!source || owner.lock() != source || generation != before || scene != beforeScene ||
            after <= before || after != before + 1 || afterScene <= beforeScene ||
            op.items.empty() || op.items.front().masks.size() != 1) return false;
        const auto& geometry = op.items.front().masks.front().geometry;
        const auto* sweep = std::get_if<semantic::SweptCircleMask>(&geometry);
        if (!sweep) return false;
        for (const auto& item : op.items)
            if (item.masks.size() != 1 || item.masks.front().geometry != geometry) return false;
        if (!retain(*sweep, budget)) return false;
        generation = after;
        scene = afterScene;
        return true;
    }

    const semantic::SweptCircleMask& operator[](std::size_t i) const {
        return std::get<semantic::SweptCircleMask>(committed[i]->geometry);
    }
    std::array<std::shared_ptr<const semantic::EraseMaskRecord>, 64> committed;
    std::size_t count = 0, remaining = 2048;
};

}  // namespace canvas::render::internal
