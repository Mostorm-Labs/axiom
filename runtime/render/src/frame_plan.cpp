#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/render/frame_plan.hpp"

namespace canvas::render {
namespace {

bool prepare(const FrameState& frame, ReferenceDrawList& list,
             const foundation::DocumentBackground& background, foundation::BoardColorMode mode) {
    AXIOM_FRAME_TIMING_ADD(plan_entries,list.entries.size());
    if (!(list.frame == frame) || !foundation::validDocumentBackground(background)) return false;
    for (auto& entry : list.entries) entry.colorMode = mode;
    return true;
}

foundation::Error invalidPlan() {
    return {foundation::ErrorCode::kInvalidArgument,
            "FrameState and ReferenceDrawList identity mismatch"};
}

} // namespace

foundation::Result<FramePlan> FramePlanBuilder::build(
    const FrameState& frame,
    ReferenceDrawList referenceDrawList,
    const foundation::DocumentBackground& background, bool transparentBackground, bool isolateEraseMasks,
    foundation::BoardColorMode colorMode) {
    AXIOM_FRAME_TIMING_SCOPE(planTiming,frame_plan);
    if (!prepare(frame, referenceDrawList, background, colorMode)) {
        return foundation::Result<FramePlan>::failure(invalidPlan());
    }
    return foundation::Result<FramePlan>::success(FramePlan{
        .frame = frame,
        .referenceDrawList = std::move(referenceDrawList),
        .background = foundation::boardBackground(colorMode, background),
        .transparentBackground = transparentBackground,
        .isolateEraseMasks = isolateEraseMasks,
        .colorMode = colorMode,
    });
}

foundation::Result<std::shared_ptr<const FramePlan>> FramePlanBuilder::buildShared(
    const FrameState& frame, ReferenceDrawList&& referenceDrawList,
    const foundation::DocumentBackground& background, bool transparentBackground,
    bool isolateEraseMasks, foundation::BoardColorMode colorMode) {
    AXIOM_FRAME_TIMING_SCOPE(planTiming,frame_plan);
    using Result = foundation::Result<std::shared_ptr<const FramePlan>>;
    if (!prepare(frame, referenceDrawList, background, colorMode)) {
        return Result::failure(invalidPlan());
    }
    return Result::success(std::make_shared<const FramePlan>(
        frame, std::move(referenceDrawList), foundation::boardBackground(colorMode, background),
        transparentBackground, isolateEraseMasks, colorMode));
}

} // namespace canvas::render
