#pragma once

#include <cstdint>

namespace canvas::scene::detail {
// The scene has one of two ordering modes for a projection: flat sibling keys
// or hierarchy traversal ordinals. Defining a deterministic cross-mode order
// also makes the relation strict when stale/mixed records are inspected.
// Ink remains the existing presentation overlay in both modes.
template <typename OrderKey, typename ObjectId>
bool paintOrderLess(bool leftInk, std::uint64_t leftHierarchy, const OrderKey& leftKey,
                    const ObjectId& leftId, bool rightInk, std::uint64_t rightHierarchy,
                    const OrderKey& rightKey, const ObjectId& rightId) noexcept {
    if (leftInk != rightInk) return !leftInk;
    const bool leftHierarchical = leftHierarchy != 0;
    const bool rightHierarchical = rightHierarchy != 0;
    if (leftHierarchical != rightHierarchical) return !leftHierarchical;
    if (leftHierarchical && leftHierarchy != rightHierarchy) return leftHierarchy < rightHierarchy;
    if (!leftHierarchical && leftKey != rightKey) return leftKey < rightKey;
    return leftId < rightId;
}
} // namespace canvas::scene::detail
