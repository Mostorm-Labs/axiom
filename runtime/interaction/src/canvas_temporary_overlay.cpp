#include "canvas/interaction/canvas_editing_runtime.hpp"

namespace canvas::interaction {
std::optional<TemporaryOverlays::LayerId> CanvasEditingRuntime::createTemporaryLayer() {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return std::nullopt;
  return temporaryOverlays_.createLayer();
}
OverlayResult CanvasEditingRuntime::setTemporaryOverlay(TemporaryOverlays::LayerId id, OverlayValue value) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return OverlayResult::inactive;
  const auto result = temporaryOverlays_.set(id, std::move(value));
  if (result == OverlayResult::accepted) refreshTemporaryBounds();
  return result;
}
OverlayResult CanvasEditingRuntime::removeTemporaryOverlay(TemporaryOverlays::LayerId id, const std::string& key) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return OverlayResult::inactive;
  const auto result = temporaryOverlays_.remove(id, key);
  if (result == OverlayResult::accepted) refreshTemporaryBounds();
  return result;
}
OverlayResult CanvasEditingRuntime::clearTemporaryLayer(TemporaryOverlays::LayerId id) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return OverlayResult::inactive;
  const auto result = temporaryOverlays_.clear(id);
  if (result == OverlayResult::accepted) refreshTemporaryBounds();
  return result;
}
OverlayResult CanvasEditingRuntime::setTemporaryLayerVisible(TemporaryOverlays::LayerId id, bool visible) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return OverlayResult::inactive;
  const auto result = temporaryOverlays_.setVisible(id, visible);
  if (result == OverlayResult::accepted) refreshTemporaryBounds();
  return result;
}
void CanvasEditingRuntime::disposeTemporaryLayer(TemporaryOverlays::LayerId id) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return;
  temporaryOverlays_.dispose(id);
  refreshTemporaryBounds();
}
void CanvasEditingRuntime::refreshTemporaryBounds() {
  render::TemporaryBoundsList values;
  for (const auto& [id, layer] : temporaryOverlays_.layers()) {
    (void)id;
    if (!layer.visible) continue;
    for (const auto& [key, mark] : layer.marks) {
      (void)key;
      if (const auto* range = std::get_if<OverlayRange>(&mark.content)) {
        const auto& b = range->bounds;
        values.push_back({b.left,b.top,b.right,b.bottom,mark.color});
      }
    }
  }
  skiaRenderer_.setTemporaryBounds(values);
  {
    std::lock_guard lock(previewRenderMutex_);
    previewRenderer_.setTemporaryBounds(std::move(values));
  }
  canonicalPresentationDirty_ = true;
  // An active edit owns presentation until it completes; request a fresh
  // transient frame as well so a removed mark does not remain on that frame.
  if (creationActive() || selectionTransformActive() || regionSelectionActive() ||
      objectEraseFeedbackActive() || partialEraseFeedbackActive())
    transientOverlayDirty_ = true;
}
} // namespace canvas::interaction
