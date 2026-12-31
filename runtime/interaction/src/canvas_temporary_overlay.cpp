#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include <limits>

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
  const bool transforming = !transformOverrides_.empty();
  if (!transforming && !temporaryOverlaysDirty_ && temporaryOverlaySceneRevision_ == revision &&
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
        if (transforming || cached.ids != highlight->ids || cached.revision != revision) {
          std::vector<foundation::WorldRect> bounds;
          for (const auto objectId : highlight->ids) {
            const auto* record = sceneCoordinator_->runtimeScene().find(objectId);
            if (!record) continue;
            bool visible = true;
            for (const auto& property : record->properties.entries)
              if (property.field_id == 1U) if (const auto* value = std::get_if<bool>(&property.value)) visible = *value;
            auto world=record->worldBounds;
            const semantic::Transform2D* pose=transformOverrides_.find(objectId);
            semantic::Transform2D inherited;
            auto parent=record->placement.parent_id;
            for (std::size_t depth=0; !pose && parent && depth<=semanticObjects_.size(); ++depth) {
              const auto* ancestor=sceneCoordinator_->runtimeScene().find(*parent);
              if (!ancestor) break;
              if (const auto* overridePose=transformOverrides_.find(*parent)) {
                semantic::Transform2D inverse;
                if (scene::inverseTransform(ancestor->transform,inverse)) {
                  inherited=scene::composeTransform(scene::composeTransform(*overridePose,inverse),record->transform);
                  pose=&inherited;
                }
                break;
              }
              parent=ancestor->placement.parent_id;
            }
            if (pose) {
              const auto& b=record->visualBounds;
              const auto point=[&](double x,double y){return foundation::WorldPoint{
                static_cast<float>(pose->a*x+pose->c*y+pose->tx),static_cast<float>(pose->b*x+pose->d*y+pose->ty)};};
              const auto a=point(b.left,b.top),c=point(b.right,b.bottom),d=point(b.left,b.bottom),e=point(b.right,b.top);
              world={std::min({a.x,c.x,d.x,e.x}),std::min({a.y,c.y,d.y,e.y}),
                     std::max({a.x,c.x,d.x,e.x}),std::max({a.y,c.y,d.y,e.y})};
            }
            if (visible && world.isFiniteAndOrdered()) bounds.push_back(world);
          }
          cached={highlight->ids,transforming ? std::numeric_limits<std::uint64_t>::max() : revision,std::move(bounds)};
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
  temporaryOverlaySceneRevision_ = transforming ? std::numeric_limits<std::uint64_t>::max() : revision;
  temporaryOverlayResourceEpoch_ = presentationResourceEpoch_;
  temporaryOverlaysDirty_ = false;
  return true;
  } catch (...) { return false; }
}
} // namespace canvas::interaction
