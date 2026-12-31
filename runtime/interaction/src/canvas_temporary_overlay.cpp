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
  temporaryOverlaysDirty_ = true;
  canonicalPresentationDirty_ = true;
  if (creationActive() || selectionTransformActive() || regionSelectionActive() ||
      objectEraseFeedbackActive() || partialEraseFeedbackActive()) transientOverlayDirty_ = true;
}
bool CanvasEditingRuntime::prepareTemporaryOverlays() noexcept {
  const auto revision = sceneRevision();
  if (!temporaryOverlaysDirty_ && temporaryOverlaySceneRevision_ == revision &&
      temporaryOverlayResourceEpoch_ == presentationResourceEpoch_) return true;
  try {
  render::TemporaryBoundsList values;
  for (const auto& [id, layer] : temporaryOverlays_.layers()) {
    (void)id;
    if (!layer.visible) continue;
    for (const auto& [key, mark] : layer.marks) {
      (void)key;
      std::shared_ptr<const text::TextLayoutSnapshot> label;
      if (mark.label && !mark.label->empty() && textLayoutService_) {
        auto& cached = temporaryLabels_[{id,key}];
        if (cached.text != *mark.label || cached.epoch != presentationResourceEpoch_ || !cached.layout) {
          semantic::SectionContent display;
          display.boundary.width = 240;
          display.title = *mark.label;
          cached = {*mark.label,presentationResourceEpoch_,textLayoutService_->resolveSectionTitle({},display)};
        }
        label = cached.layout;
      }
      if (const auto* range = std::get_if<OverlayRange>(&mark.content)) {
        const auto& b = range->bounds;
        values.push_back({b.left,b.top,b.right,b.bottom,mark.color,false,label});
      } else if (const auto* cursor = std::get_if<OverlayCursor>(&mark.content)) {
        values.push_back({cursor->position.x,cursor->position.y,0,0,mark.color,true,label});
      } else if (const auto* highlight = std::get_if<OverlayHighlight>(&mark.content); highlight && sceneCoordinator_) {
        auto& cached=temporaryHighlights_[{id,key}];
        if (cached.ids != highlight->ids || cached.revision != revision) {
          std::vector<foundation::WorldRect> bounds;
          for (const auto objectId : highlight->ids) {
            const auto* record = sceneCoordinator_->runtimeScene().find(objectId);
            if (!record) continue;
            bool visible = true;
            for (const auto& property : record->properties.entries)
              if (property.field_id == 1U) if (const auto* value = std::get_if<bool>(&property.value)) visible = *value;
            if (visible && record->worldBounds.isFiniteAndOrdered()) bounds.push_back(record->worldBounds);
          }
          cached={highlight->ids,revision,std::move(bounds)};
        }
        bool first = true;
        for (const auto& b : cached.bounds) {
          values.push_back({b.left,b.top,b.right,b.bottom,mark.color,false,first ? label : nullptr});
          first = false;
        }
      }
    }
  }
  std::erase_if(temporaryLabels_,[&](const auto& entry){
    const auto layer=temporaryOverlays_.layers().find(entry.first.first);
    return layer==temporaryOverlays_.layers().end() || !layer->second.marks.contains(entry.first.second) ||
           !layer->second.marks.at(entry.first.second).label;
  });
  std::erase_if(temporaryHighlights_,[&](const auto& entry){
    const auto layer=temporaryOverlays_.layers().find(entry.first.first);
    if (layer==temporaryOverlays_.layers().end()) return true;
    const auto mark=layer->second.marks.find(entry.first.second);
    return mark==layer->second.marks.end() || !std::holds_alternative<OverlayHighlight>(mark->second.content);
  });
  skiaRenderer_.setTemporaryBounds(values);
  {
    std::lock_guard lock(previewRenderMutex_);
    previewRenderer_.setTemporaryBounds(std::move(values));
  }
  temporaryOverlaySceneRevision_ = revision;
  temporaryOverlayResourceEpoch_ = presentationResourceEpoch_;
  temporaryOverlaysDirty_ = false;
  return true;
  } catch (...) { return false; }
}
} // namespace canvas::interaction
