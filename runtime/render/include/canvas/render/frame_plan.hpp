#pragma once

#include "canvas/foundation/result.hpp"
#include "canvas/foundation/document_background.hpp"
#include "canvas/render/frame_state.hpp"
#include "canvas/render/reference_draw_list.hpp"

#include <memory>

namespace canvas::render {

// Gate-local immutable-by-contract orchestration value. This is neither a
// FrameGraph ABI nor a platform surface contract.
struct FramePlan final {
    const FrameState frame;
    const ReferenceDrawList referenceDrawList;
    const foundation::DocumentBackground background{};
    const bool transparentBackground = false;
    // Image export composites per-object erase masks over its chosen background.
    const bool isolateEraseMasks = false;
    const foundation::BoardColorMode colorMode = foundation::BoardColorMode::kLight;

    bool operator==(const FramePlan&) const = default;
};

class FramePlanBuilder final {
  public:
    [[nodiscard]] static foundation::Result<FramePlan> build(
        const FrameState& frame,
        ReferenceDrawList referenceDrawList,
        const foundation::DocumentBackground& background = {},
        bool transparentBackground = false, bool isolateEraseMasks = false,
        foundation::BoardColorMode colorMode = foundation::BoardColorMode::kLight);

    // Construct immutable plans in their final storage. Moving a completed
    // FramePlan would copy its const traversal and canonical byte buffers.
    [[nodiscard]] static foundation::Result<std::shared_ptr<const FramePlan>> buildShared(
        const FrameState& frame,
        ReferenceDrawList&& referenceDrawList,
        const foundation::DocumentBackground& background = {},
        bool transparentBackground = false, bool isolateEraseMasks = false,
        foundation::BoardColorMode colorMode = foundation::BoardColorMode::kLight);
};

} // namespace canvas::render
