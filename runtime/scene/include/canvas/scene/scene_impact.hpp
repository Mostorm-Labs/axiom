#pragma once

#include "canvas/semantic/change_set.hpp"

namespace canvas::scene {

// Image metadata never participates in bounds or font resolution. Check both
// sides so changing a resource kind cannot bypass the layout refresh.
[[nodiscard]] inline bool imageManifestOnly(const semantic::ChangeSet& changes) noexcept {
    if (changes.resourceChanges().empty() || !changes.objects().empty() ||
        changes.documentBackgroundChanged()) return false;
    for (const auto& change : changes.resourceChanges()) {
        if ((!change.before.entry && !change.after.entry) ||
            (change.before.entry && change.before.entry->resource_kind != semantic::ResourceKind::kImage) ||
            (change.after.entry && change.after.entry->resource_kind != semantic::ResourceKind::kImage)) return false;
    }
    return true;
}

enum class DirtyState : unsigned char { kReuse, kDirty };

struct ImpactClassification final {
    DirtyState record = DirtyState::kReuse;
    DirtyState hierarchy = DirtyState::kReuse;
    DirtyState local_geometry = DirtyState::kReuse;
    DirtyState visual_bounds = DirtyState::kReuse;
    DirtyState world_bounds = DirtyState::kReuse;
    DirtyState spatial = DirtyState::kReuse;
    DirtyState relation = DirtyState::kReuse;
    DirtyState resource = DirtyState::kReuse;
    DirtyState visibility = DirtyState::kReuse;
    DirtyState ordinary_property = DirtyState::kReuse;
};

[[nodiscard]] ImpactClassification classifyImpact(const semantic::ObjectSemanticChange& change) noexcept;
[[nodiscard]] ImpactClassification classifyImpact(
    const semantic::ObjectSemanticChange& change,
    const semantic::ObjectRecord* current_record) noexcept;

} // namespace canvas::scene

namespace canvas { using scene::DirtyState; using scene::ImpactClassification; using scene::classifyImpact; }
