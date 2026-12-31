#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/scene/corner_geometry.hpp"
#include "canvas/scene/sketch_geometry.hpp"
#include <limits>
#if defined(AXIOM_ENABLE_FRAME_TIMING)
#include <cstdio>
#endif

namespace canvas::interaction {
namespace {
// Return no contour when this object cannot be represented exactly; callers retain
// its own world bounds as the fallback without affecting other objects.
std::shared_ptr<const render::TemporaryContour> objectContour(
    const RuntimeSceneRecord& record, const semantic::Transform2D& pose) {
  std::shared_ptr<render::TemporaryContour> contour;
  if (record.kind == semantic::ObjectKind::kVectorPath ||
      record.kind == semantic::ObjectKind::kVectorStroke ||
      record.kind == semantic::ObjectKind::kDabStroke ||
      record.kind == semantic::ObjectKind::kConnector) {
    auto native = render::internal::makeTemporaryNativeOutline(record);
    if (native) {
      contour = std::make_shared<render::TemporaryContour>();
      contour->transform = pose;
      contour->nativeOutline = std::move(native);
    }
    return contour;
  }
  // Match the existing native selection boundary for content whose outline is
  // represented by its local visual bounds rather than a geometric path.
  if ((record.kind == semantic::ObjectKind::kRichText || record.kind == semantic::ObjectKind::kImage ||
       record.kind == semantic::ObjectKind::kTable) && record.visualBounds.isFiniteAndOrdered()) {
    const auto& b = record.visualBounds;
    contour = std::make_shared<render::TemporaryContour>();
    contour->transform = pose;
    contour->path.commands = {semantic::MoveTo{{b.left,b.top}},semantic::LineTo{{b.right,b.top}},
      semantic::LineTo{{b.right,b.bottom}},semantic::LineTo{{b.left,b.bottom}},semantic::ClosePath{}};
    return contour;
  }
  if (!record.eraseMasks.empty()) return contour;
  for (const auto& property : record.properties.entries)
    if (const auto* sketch = std::get_if<semantic::SketchStyleV1>(&property.value); sketch && sketch->enabled)
      return contour;
  if (const auto* shape = std::get_if<semantic::ShapeContent>(&record.content.get());
      shape && shape->shape_kind >= 1 && shape->shape_kind <= 5 &&
      shape->width > 0 && shape->height > 0) {
    contour = std::make_shared<render::TemporaryContour>();
    contour->transform = pose;
    const bool rounded = std::any_of(record.properties.entries.begin(), record.properties.entries.end(),
        [](const auto& property) {
          const auto* corner = std::get_if<semantic::CornerStyleV1>(&property.value);
          return corner && corner->radius > 0;
        });
    const auto derived = rounded ? scene::sketchGeometry(record.content, record.properties) : nullptr;
    if (derived && !derived->body.commands.empty()) contour->path = derived->body;
    else if (rounded) contour.reset();
    else if (shape->shape_kind == 2) {
      contour->ovalWidth = shape->width; contour->ovalHeight = shape->height;
    } else {
      const auto polygon = scene::shapePolygon(*shape);
      const auto count = shape->shape_kind == 3 ? 3U : 4U;
      contour->path.commands.push_back(semantic::MoveTo{polygon[0]});
      for (std::size_t i = 1; i < count; ++i)
        contour->path.commands.push_back(semantic::LineTo{polygon[i]});
      contour->path.commands.push_back(semantic::ClosePath{});
    }
  }
  return contour;
}
} // namespace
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
  if (result == OverlayResult::accepted) {
    temporaryLabels_.erase({id,key}); temporaryHighlights_.erase({id,key});
    refreshTemporaryBounds();
  }
  return result;
}
OverlayResult CanvasEditingRuntime::clearTemporaryLayer(TemporaryOverlays::LayerId id) {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return OverlayResult::inactive;
  const auto result = temporaryOverlays_.clear(id);
  if (result == OverlayResult::accepted) {
    std::erase_if(temporaryLabels_,[id](const auto& entry){return entry.first.first==id;});
    std::erase_if(temporaryHighlights_,[id](const auto& entry){return entry.first.first==id;});
    refreshTemporaryBounds();
  }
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
  std::erase_if(temporaryLabels_,[id](const auto& entry){return entry.first.first==id;});
  std::erase_if(temporaryHighlights_,[id](const auto& entry){return entry.first.first==id;});
  refreshTemporaryBounds();
}
bool CanvasEditingRuntime::temporaryHighlightTargets(foundation::ObjectId id) const noexcept {
  for (const auto& [key, cached] : temporaryHighlights_) {
    (void)key;
    for (const auto& bound : cached.bounds)
      if (bound.target && *bound.target == id) return true;
  }
  return false;
}
void CanvasEditingRuntime::refreshTemporaryBounds() {
  temporaryOverlaysDirty_ = true;
  canonicalPresentationDirty_ = true;
  if (creationActive() || selectionTransformActive() || regionSelectionActive() ||
      objectEraseFeedbackActive() || partialEraseFeedbackActive()) transientOverlayDirty_ = true;
}
bool CanvasEditingRuntime::prepareTemporaryOverlays(
    const std::map<foundation::ObjectId,RuntimeSceneRecord>* previewConnectors, bool previewLocked) noexcept {
  const auto revision = sceneRevision();
  const bool transforming = !transformOverrides_.empty();
  const float labelWidth=std::max(1.0F,std::min(220.0F,surface_.logicalWidth-16.0F));
  if (!transforming && !temporaryOverlaysDirty_ && temporaryOverlaySceneRevision_ == revision &&
      temporaryOverlayResourceEpoch_ == presentationResourceEpoch_ && temporaryOverlayLabelWidth_ == labelWidth) return true;
  try {
  render::TemporaryBoundsList values;
#if defined(AXIOM_ENABLE_FRAME_TIMING)
  const auto started=std::chrono::steady_clock::now();
  std::size_t lookups=0, transformed=0, vectorAllocations=0, vectorBytes=0, marks=0, outlineBuilds=0, outlineReuses=0;
#endif
  const auto append = [&](render::TemporaryBounds item) {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    const auto oldCapacity=values.capacity();
#endif
    values.push_back(std::move(item));
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    if(values.capacity()!=oldCapacity){++vectorAllocations;vectorBytes+=values.capacity()*sizeof(render::TemporaryBounds);}
#endif
  };
  for (const auto& [id, layer] : temporaryOverlays_.layers()) {
    (void)id;
    if (!layer.visible) continue;
    for (const auto& [key, mark] : layer.marks) {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
      ++marks;
#endif
      (void)key;
      std::shared_ptr<const text::TextLayoutSnapshot> label;
      if (mark.label && !mark.label->empty() && textLayoutService_) {
        auto& cached = temporaryLabels_[{id,key}];
        if (cached.text != *mark.label || cached.epoch != presentationResourceEpoch_ || cached.width != labelWidth || !cached.layout) {
          cached = {*mark.label,presentationResourceEpoch_,labelWidth,
                    textLayoutService_->resolveTemporaryOverlayLabel(*mark.label,labelWidth)};
        }
        label = cached.layout;
      }
      if (const auto* range = std::get_if<OverlayRange>(&mark.content)) {
        const auto& b = range->bounds;
        append({b.left,b.top,b.right,b.bottom,mark.color,false,label});
      } else if (const auto* cursor = std::get_if<OverlayCursor>(&mark.content)) {
        append({cursor->position.x,cursor->position.y,0,0,mark.color,true,label});
      } else if (const auto* highlight = std::get_if<OverlayHighlight>(&mark.content); highlight && sceneCoordinator_) {
        auto& cached=temporaryHighlights_[{id,key}];
        if (transforming || cached.ids != highlight->ids || cached.revision != revision) {
          std::vector<render::TemporaryBounds> bounds;
          std::vector<foundation::ObjectId> pending(highlight->ids.rbegin(), highlight->ids.rend());
          std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> visited;
          while (!pending.empty()) {
            const auto objectId = pending.back(); pending.pop_back();
            if (!visited.insert(objectId).second) continue;
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            ++lookups;
#endif
            const auto* record = sceneCoordinator_->runtimeScene().find(objectId);
            if (!record) continue;
            if (previewConnectors) {
              const auto preview=previewConnectors->find(objectId);
              if (preview!=previewConnectors->end()) record=&preview->second;
            }
            bool visible = true;
            for (const auto& property : record->properties.entries)
              if (property.field_id == 1U) if (const auto* value = std::get_if<bool>(&property.value)) visible = *value;
            auto world=record->worldBounds;
            const semantic::Transform2D* pose=transformOverrides_.find(objectId);
            semantic::Transform2D inherited;
            auto parent=record->placement.parent_id;
            for (std::size_t depth=0; parent && depth<=semanticObjects_.size(); ++depth) {
              const auto* ancestor=sceneCoordinator_->runtimeScene().find(*parent);
              if (!ancestor) { visible = false; break; }
              for (const auto& property : ancestor->properties.entries)
                if (property.field_id == 1U) if (const auto* value = std::get_if<bool>(&property.value); value && !*value) visible = false;
              if (!pose) if (const auto* overridePose=transformOverrides_.find(*parent)) {
                semantic::Transform2D inverse;
                if (scene::inverseTransform(ancestor->transform,inverse)) {
                  inherited=scene::composeTransform(scene::composeTransform(*overridePose,inverse),record->transform);
                  pose=&inherited;
                }
              }
              parent=ancestor->placement.parent_id;
            }
            if (parent) visible = false;
            if (!visible) continue;
            if (record->kind == semantic::ObjectKind::kGroup) {
              const auto children = semanticObjects_.children(objectId);
              for (auto child = children.rbegin(); child != children.rend(); ++child)
                pending.push_back(child->id);
              continue;
            }
            if (pose) {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
              ++transformed;
#endif
              const auto& b=record->visualBounds;
              const auto point=[&](double x,double y){return foundation::WorldPoint{
                static_cast<float>(pose->a*x+pose->c*y+pose->tx),static_cast<float>(pose->b*x+pose->d*y+pose->ty)};};
              const auto a=point(b.left,b.top),c=point(b.right,b.bottom),d=point(b.left,b.bottom),e=point(b.right,b.top);
              world={std::min({a.x,c.x,d.x,e.x}),std::min({a.y,c.y,d.y,e.y}),
                     std::max({a.x,c.x,d.x,e.x}),std::max({a.y,c.y,d.y,e.y})};
            }
            if (visible && world.isFiniteAndOrdered()) {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
              const auto oldCapacity=bounds.capacity();
#endif
              const auto& worldPose = pose ? *pose : record->transform;
              const auto content = record->content.shared();
              const auto masks = record->eraseMasks.storage();
              auto& previous = temporaryObjectContours_[objectId];
              auto contour = previous.contour.lock();
              const bool sameGeometry = contour && content && previous.content.lock() == content &&
                  previous.hasMaskStorage == static_cast<bool>(masks) && (!masks || previous.masks.lock() == masks) &&
                  previous.kind == record->kind && previous.properties == record->properties &&
                  previous.derived == record->derivedGeometry && previous.visualBounds == record->visualBounds;
              if (sameGeometry) {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
                ++outlineReuses;
#endif
                if (previous.pose != worldPose) {
                  auto moved = std::make_shared<render::TemporaryContour>(*contour);
                  moved->transform = worldPose;
                  contour = std::move(moved);
                }
              } else {
#if defined(AXIOM_ENABLE_FRAME_TIMING)
                ++outlineBuilds;
#endif
                contour = objectContour(*record, worldPose);
              }
              if (contour) previous = {content,masks,static_cast<bool>(masks),record->kind,record->properties,
                                       record->derivedGeometry,record->visualBounds,worldPose,contour};
              bounds.push_back({world.left,world.top,world.right,world.bottom,0,false,nullptr,std::move(contour),objectId});
#if defined(AXIOM_ENABLE_FRAME_TIMING)
              if(bounds.capacity()!=oldCapacity){++vectorAllocations;vectorBytes+=bounds.capacity()*sizeof(render::TemporaryBounds);}
#endif
            }
          }
          cached={highlight->ids,transforming ? std::numeric_limits<std::uint64_t>::max() : revision,std::move(bounds)};
        }
        bool first = true;
        for (const auto& b : cached.bounds) {
          auto item = b;
          item.color = mark.color;
          item.label = first ? label : nullptr;
          append(std::move(item));
          first = false;
        }
      }
    }
  }
  std::erase_if(temporaryLabels_,[&](const auto& entry){
    const auto layer=temporaryOverlays_.layers().find(entry.first.first);
    if (layer==temporaryOverlays_.layers().end()) return true;
    const auto mark=layer->second.marks.find(entry.first.second);
    return mark==layer->second.marks.end() || !mark->second.label || mark->second.label->empty() ||
           *mark->second.label!=entry.second.text;
  });
  std::erase_if(temporaryHighlights_,[&](const auto& entry){
    const auto layer=temporaryOverlays_.layers().find(entry.first.first);
    if (layer==temporaryOverlays_.layers().end()) return true;
    const auto mark=layer->second.marks.find(entry.first.second);
    const auto* highlight=mark==layer->second.marks.end()?nullptr:std::get_if<OverlayHighlight>(&mark->second.content);
    return !highlight || highlight->ids!=entry.second.ids;
  });
  std::map<foundation::ObjectId,std::uint32_t> lanes;
  for (auto& item : values) if (item.target) item.lane = lanes[*item.target]++;
  skiaRenderer_.setTemporaryBounds(values);
  if (previewLocked) previewRenderer_.setTemporaryBounds(std::move(values));
  else {
    std::lock_guard lock(previewRenderMutex_);
    previewRenderer_.setTemporaryBounds(std::move(values));
  }
  std::erase_if(temporaryObjectContours_,[](const auto& entry){return entry.second.contour.expired();});
  temporaryOverlaySceneRevision_ = transforming ? std::numeric_limits<std::uint64_t>::max() : revision;
  temporaryOverlayResourceEpoch_ = presentationResourceEpoch_;
  temporaryOverlayLabelWidth_ = labelWidth;
  temporaryOverlaysDirty_ = false;
#if defined(AXIOM_ENABLE_FRAME_TIMING)
  const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
  std::fprintf(stderr,"AXIOM_OVERLAY_DIAGNOSTIC {\"layers\":%zu,\"marks\":%zu,\"highlight_cache\":%zu,\"label_cache\":%zu,\"lookups\":%zu,\"transformed_bounds\":%zu,\"vector_allocations\":%zu,\"vector_bytes\":%zu,\"outline_cache\":%zu,\"outline_builds\":%zu,\"outline_reuses\":%zu,\"elapsed_ns\":%lld}\n",
               temporaryOverlays_.layers().size(),marks,temporaryHighlights_.size(),temporaryLabels_.size(),lookups,transformed,vectorAllocations,vectorBytes,temporaryObjectContours_.size(),outlineBuilds,outlineReuses,static_cast<long long>(elapsed));
#endif
  return true;
  } catch (...) { return false; }
}
} // namespace canvas::interaction
