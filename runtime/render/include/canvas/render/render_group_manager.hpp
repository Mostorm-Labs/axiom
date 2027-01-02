#pragma once
#include "canvas/render/render_group.hpp"
#include "canvas/render/reference_draw_list.hpp"
#include "canvas/render/damage_tracker.hpp"
#include <array>
#include <unordered_map>
#include <optional>
#include <vector>

namespace canvas::render {
namespace internal { struct DisplayedInkGroups; }
class RenderGroupManager final {
    friend struct internal::DisplayedInkGroups;
  public:
    struct EraseDamage final {
        bool active=false,continuous=false;
        std::optional<foundation::WorldRect> bounds;
    };
    // Conservative footprint on the last fully drawn plane. A missing
    // rectangle is a proof of identical pixels only when bounded is true.
    struct LocalDamage final {
        bool bounded=false;
        std::optional<foundation::WorldRect> bounds;
        // A single inserted/removed image identical to the immediately lower
        // surviving source. Reuse also requires an opaque decoded resource.
        std::optional<semantic::ResourceId> repeatedImage;
        bool imageOnly = false;
        // The same footprint limit used for local damage. Keep disjoint
        // old/new references separate so ink between them stays untouched.
        std::array<foundation::WorldRect, 64> imageBounds{};
        std::size_t imageCount = 0;
    };
    struct Update final {
        std::vector<VisualContributionDelta> contributions;
        EraseDamage erase;
        LocalDamage local;
        // All prior groups retain their exact paint inputs and order. There
        // may be one new trailing entry, never an insertion or a removal.
        bool unchangedPrefix=false;
        // All prior groups are unchanged, followed by one or more new groups.
        bool appendedOnly=false;
        // Ordinals whose only paint change was permanent ink masks. The
        // caller may reuse a prior plane only if these cover every delta.
        static constexpr std::size_t maxMaskEdits=256;
        std::vector<std::size_t> maskEdits;
    };
    [[nodiscard]] Update update(std::span<const ReferenceTraversalEntry> entries,
        const foundation::WorldRect& clip, std::uint64_t resourceEpoch, bool trackLocalDamage = false);
    [[nodiscard]] const RenderGroup* find(foundation::ObjectId id) const noexcept;
    [[nodiscard]] bool invalidateImages(std::span<const foundation::ObjectId>) noexcept;
    void clear() noexcept {entries_.clear();}
  private:
    struct Entry {RenderGroup group;ReferenceTraversalEntry source;std::size_t ordinal=0;std::uint64_t resourceEpoch=0;bool resourceInvalid=false;};
    std::unordered_map<foundation::ObjectId,Entry,foundation::ObjectIdHash> entries_;
    foundation::WorldRect clip_{};
};
}
