#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/render/frame_plan.hpp"

namespace canvas::render {

foundation::Result<FramePlan> FramePlanBuilder::build(
    const FrameState& frame,
    ReferenceDrawList referenceDrawList,
    const foundation::DocumentBackground& background, bool transparentBackground, bool isolateEraseMasks,
    foundation::BoardColorMode colorMode) {
    AXIOM_FRAME_TIMING_SCOPE(planTiming,frame_plan);
    AXIOM_FRAME_TIMING_ADD(plan_entries,referenceDrawList.entries.size());
    if (!(referenceDrawList.frame == frame) || !foundation::validDocumentBackground(background)) {
        return foundation::Result<FramePlan>::failure(foundation::Error{
            foundation::ErrorCode::kInvalidArgument,
            "FrameState and ReferenceDrawList identity mismatch",
        });
    }
    for (auto& entry : referenceDrawList.entries) entry.colorMode = colorMode;
    return foundation::Result<FramePlan>::success(FramePlan{
        .frame = frame,
        .referenceDrawList = std::move(referenceDrawList),
        .background = foundation::boardBackground(colorMode, background),
        .transparentBackground = transparentBackground,
        .isolateEraseMasks = isolateEraseMasks,
        .colorMode = colorMode,
    });
}

} // namespace canvas::render
