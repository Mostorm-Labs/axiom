#include "canvas/interaction/touch_policy.hpp"
#include <cmath>
namespace canvas::interaction {
TouchContactKind classifyTouchContact(const input::PointerSample& sample, const TouchPolicy& policy) noexcept {
  if (sample.capabilities.tool == input::PointerTool::kPen || sample.capabilities.tool == input::PointerTool::kEraser)
    return TouchContactKind::kPen;
  if (sample.capabilities.tool != input::PointerTool::kFinger) return TouchContactKind::kOther;
  const auto& box = sample.contact;
  if (!box.available || !std::isfinite(box.width) || !std::isfinite(box.height) || box.width <= 0 || box.height <= 0)
    return TouchContactKind::kFinger;
  if (box.width < policy.stylusWidth && box.height < policy.stylusHeight) return TouchContactKind::kPen;
  if (policy.palmMode != PalmMode::kOff && box.width >= policy.palmWidth && box.height >= policy.palmHeight)
    return TouchContactKind::kPalm;
  return TouchContactKind::kFinger;
}
}  // namespace canvas::interaction
