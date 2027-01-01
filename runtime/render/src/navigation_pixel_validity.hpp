#pragma once
#include "canvas/render/reference_draw_list.hpp"
#include <array>
#include <optional>
#include <span>

namespace canvas::render::internal {
// Derived feedback validity only. Exhaustion drops validity, never fills holes.
struct NavigationRegions final {
    std::array<foundation::WorldRect,8> areas{};
    std::size_t count=0;
    void reset(foundation::WorldRect r){areas[0]=r;count=1;}
    bool full(foundation::WorldRect r)const{return count==1&&areas[0]==r;}
    bool add(foundation::WorldRect);
    bool subtract(foundation::WorldRect);
};
// Local hull for one committed mask on an identity-transformed source.
std::optional<foundation::WorldRect> maskBounds(const semantic::EraseMaskRecord&) noexcept;
// Conservative affine hull of current transient masks, capped to bound a frame opportunity.
std::optional<foundation::WorldRect> presentationMaskBounds(std::span<const ReferenceTraversalEntry>) noexcept;
// The input hull covers the controls and radius of one world-space gesture
// before conversion into translated stroke-local masks.
std::optional<foundation::WorldRect> translatedSweepBounds(
    foundation::WorldRect worldHull, std::span<const ReferenceTraversalEntry> previous,
    std::span<const ReferenceTraversalEntry> current) noexcept;
// Every target in this verified commit received the same frozen world sweep.
std::optional<foundation::WorldRect> translatedSweepBounds(
    foundation::WorldRect worldHull, std::span<const RuntimeSceneRecord> targets) noexcept;
struct MaskPixelDifference final {
    bool compatible=false;
    std::optional<foundation::WorldRect> damage;
};
// Both lists must have passed production reference validation and describe the
// same queried world region. Full body/effect/order equality is required; only
// permanent mask deltas on whole-geometry v4/outline sources may be localized.
// The isolatedRound caller additionally proves a direct masked V1 plane,
// identical sampling grid and unchanged per-entry isolation before replay.
// Material replay requires the caller to prove independent ink isolation,
// no chunking, and identical canonical device sampling on both planes.
enum class MaskReplaySource { Default, IsolatedRound, IsolatedMaterial };
// No geometry/raster algorithm is implemented here: bounds are conservative
// affine images of mask control hulls. Any failed/bounded proof invalidates.
MaskPixelDifference maskPixelDifference(std::span<const ReferenceTraversalEntry> before,
                                       std::span<const ReferenceTraversalEntry> after,
                                       bool canonicalPlane=false, MaskReplaySource extra=MaskReplaySource::Default) noexcept;
// Both lists describe the same queried world region. Reuse is bounded to
// proven mask edits, a single inserted root contour stroke and localized
// shape/connector edits with the prior sources in the same draw order.
inline constexpr std::size_t kMaxAppendWitnessEntries = 2048;
std::optional<NavigationRegions> navigationPixelDamage(std::span<const ReferenceTraversalEntry> before,
                                                       std::span<const ReferenceTraversalEntry> after,
                                                       bool canonicalPlane = false) noexcept;
std::optional<foundation::WorldRect> maskSamplingDamage(foundation::WorldRect,double density,foundation::WorldRect rasterWorld={}) noexcept;
}
