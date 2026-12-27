#include "canvas/interaction/internal/frame_layout_document.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"

namespace canvas::interaction::internal {
FrameDocumentLayout layoutFrameFromOwner(const CanvasEditingRuntime& owner, semantic::ObjectId id,
                                        text::RichTextLayoutService& service, const FrameReadBasis& basis) {
  const auto view = owner.captureSemanticReadView();
  if (!view || !view->isCurrent() || !owner.ownsSemanticReadView(*view)) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  auto result = layoutFrameDocument(owner, *view, id, service, basis);
  if (!view->isCurrent() || !owner.ownsSemanticReadView(*view)) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  return result;
}
} // namespace canvas::interaction::internal
