#include "canvas/interaction/sibling_order.hpp"
#include "canvas/runtime/canvas_runtime_facade.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/scene/derived_geometry.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/semantic/validator.hpp"

#include <cmath>
#include <unordered_set>

namespace canvas::runtime {
ProgrammaticConnectorSnapshot CanvasRuntimeFacade::readProgrammaticConnector(foundation::ObjectId id) const {
  ProgrammaticConnectorSnapshot result;
  if(!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) {result.reason=ConnectorFailureReason::kNotReady;return result;}
  if(id.isZero()) {result.reason=ConnectorFailureReason::kInvalidRequest;return result;}
  const auto* object=runtime_.semanticObjects_.find(id);
  if(!object) {result.reason=ConnectorFailureReason::kStale;return result;}
  if(object->kind!=semantic::ObjectKind::kConnector || object->placement.parent_id || !object->erase_masks.empty())return result;
  const auto* content=std::get_if<semantic::ConnectorContent>(&object->content);if(!content)return result;
  for(const auto& entry:object->properties.entries) {
    if(entry.field_id==3U) {const auto* value=std::get_if<float>(&entry.value);if(!value)return {};result.style.opacity=*value;}
    else if(entry.field_id==0x101U) {
      const auto* style=std::get_if<semantic::StrokeStyleValue>(&entry.value);if(!style)return {};
      const auto* stroke=std::get_if<semantic::SolidStroke>(style);if(!stroke)return {};
      const auto* join=std::get_if<semantic::MiterJoin>(&stroke->join);
      if(stroke->cap!=semantic::StrokeCap::kButt||!join||join->limit!=4||!std::holds_alternative<semantic::SolidDash>(stroke->dash))return {};
      result.style.stroke=*stroke;
    } else if(entry.field_id!=0x200U && entry.field_id!=0x201U) return {};
  }
  result.available=true;result.reason=ConnectorFailureReason::kNone;result.objectId=id;result.generation=runtime_.semanticGeneration().value();
  result.content=*content;result.transform=object->transform;
  result.startMarker=semantic::connectorMarker(object->properties,true);result.endMarker=semantic::connectorMarker(object->properties,false);
  return result;
}
ProgrammaticSceneIndex CanvasRuntimeFacade::readProgrammaticSceneIndex() const {
  ProgrammaticSceneIndex result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) {result.error=ProgrammaticInkError::kBusy;return result;}
  const auto roots=runtime_.semanticObjects_.children(std::nullopt);
  if (roots.size()!=runtime_.semanticObjects_.size() || roots.size()>4096) return result;
  result.generation=runtime_.semanticGeneration().value();
  result.objects.reserve(roots.size());
  for(const auto& object:roots) result.objects.emplace_back(object.id,static_cast<std::uint32_t>(object.kind));
  result.error=ProgrammaticInkError::kNone;return result;
}
ProgrammaticHierarchy CanvasRuntimeFacade::readProgrammaticHierarchy() const {
  ProgrammaticHierarchy result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady() || runtime_.pendingSelectionCreated()) {
    result.error=ProgrammaticInkError::kBusy; return result;
  }
  if (runtime_.semanticObjects_.size()>4096) return result;
  result.generation=runtime_.semanticGeneration().value();
  result.selectionRevision=runtime_.selection_.revision();
  const auto selected=runtime_.selection_.selected();
  const auto objects=runtime_.semanticObjects_.allObjects();
  result.objects.reserve(objects.size());
  for (const auto& object:objects) {
    const auto& t=object.transform;
    result.objects.push_back({object.id,object.placement.parent_id,static_cast<std::uint32_t>(object.kind),
      {t.a,t.b,t.c,t.d,t.tx,t.ty},std::find(selected.begin(),selected.end(),object.id)!=selected.end()});
  }
  result.error=ProgrammaticInkError::kNone; return result;
}
ProgrammaticPlainTextSnapshot CanvasRuntimeFacade::readProgrammaticPlainText(foundation::ObjectId id) const {
  ProgrammaticPlainTextSnapshot result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (id.isZero()) {result.error=ProgrammaticInkError::kInvalid;return result;}
  const auto* object=runtime_.semanticObjects_.find(id);
  if (!object) {result.error=ProgrammaticInkError::kStale;return result;}
  const auto* text=std::get_if<semantic::RichTextContent>(&object->content);
  const auto font=runtime_.initialTextFont();
  if(object->kind!=semantic::ObjectKind::kRichText || object->kind_version!=2 || !text || !font || !text->layout ||
     object->placement.parent_id || !object->erase_masks.empty() || !object->properties.entries.empty()) return result;
  const semantic::TextStyle style{*font,16,400,false,false,{0,0,0,1}};
  const semantic::ParagraphStyle paragraphStyle{semantic::ParagraphAlignment::kLeft,1,0,0};
  for(std::size_t i=0;i<text->document.paragraphs.size();++i) {
    const auto& p=text->document.paragraphs[i]; if(p.style!=paragraphStyle) return result;
    if(i)result.content.push_back('\n');
    for(const auto& run:p.runs) {if(run.style!=style || run.text.find('\n')!=std::string::npos) return {};result.content+=run.text;}
  }
  if(result.content.empty() || result.content.size()>65536) return {};
  const auto& t=object->transform;
  result.error=ProgrammaticInkError::kNone;result.objectId=id;result.fontId=font->value;
  result.generation=runtime_.semanticGeneration().value();result.width=text->layout->wrap_width;
  result.transform={t.a,t.b,t.c,t.d,t.tx,t.ty};return result;
}
ProgrammaticShapeSnapshot CanvasRuntimeFacade::readProgrammaticShape(foundation::ObjectId id) const {
  ProgrammaticShapeSnapshot result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if(id.isZero()) {result.error=ProgrammaticInkError::kInvalid; return result;}
  const auto* object=runtime_.semanticObjects_.find(id);
  if(!object) {result.error=ProgrammaticInkError::kStale; return result;}
  const auto* shape=std::get_if<semantic::ShapeContent>(&object->content);
  if(object->kind!=semantic::ObjectKind::kShape || !shape || shape->label || shape->shape_kind<1 || shape->shape_kind>5 ||
     object->placement.parent_id || !object->erase_masks.empty()) return result;
  result.appearance.opacity=1; result.appearance.fillEnabled=false; result.appearance.strokeEnabled=false;
  bool opacity=false,fill=false,stroke=false;
  for(const auto& entry:object->properties.entries) {
    if(entry.field_id==3 && !opacity) {
      const auto* value=std::get_if<float>(&entry.value); if(!value)return result;
      result.appearance.opacity=*value;opacity=true;
    } else if(entry.field_id==0x100U && !fill) {
      const auto* value=std::get_if<semantic::FillStyleValue>(&entry.value);if(!value)return result;
      if(const auto* solid=std::get_if<semantic::SolidFill>(value)) {const auto c=solid->color; result.appearance.fill={c.r,c.g,c.b,c.a};result.appearance.fillEnabled=true;}
      else if(std::holds_alternative<semantic::NoFill>(*value)) result.appearance.fillEnabled=false; else return result;
      fill=true;
    } else if(entry.field_id==0x101U && !stroke) {
      const auto* value=std::get_if<semantic::StrokeStyleValue>(&entry.value);if(!value)return result;
      if(const auto* solid=std::get_if<semantic::SolidStroke>(value)) {
        const auto* join=std::get_if<semantic::MiterJoin>(&solid->join);
        if(solid->cap!=semantic::StrokeCap::kButt || !join || join->limit!=4 || !std::holds_alternative<semantic::SolidDash>(solid->dash)) return result;
        const auto c=solid->color;result.appearance.stroke={c.r,c.g,c.b,c.a};result.appearance.strokeWidth=static_cast<float>(solid->width);result.appearance.strokeEnabled=true;
        if(static_cast<double>(result.appearance.strokeWidth)!=solid->width) return result;
      } else if(std::holds_alternative<semantic::NoStroke>(*value)) result.appearance.strokeEnabled=false; else return result;
      stroke=true;
    } else return result;
  }
  const auto& t=object->transform;
  result.error=ProgrammaticInkError::kNone;result.objectId=id;result.generation=runtime_.semanticGeneration().value();
  result.kind=shape->shape_kind;result.width=shape->width;result.height=shape->height;result.transform={t.a,t.b,t.c,t.d,t.tx,t.ty};return result;
}
ProgrammaticStrokeResult CanvasRuntimeFacade::insertProgrammaticRoundStroke(const ProgrammaticRoundStrokeInsert& request) {
  ProgrammaticStrokeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission; return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (request.generation!=runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale; return result; }
  foundation::InkBrushConfig supported; supported.size=request.brush.size; supported.color=request.brush.color;
  supported.opacity=request.brush.opacity; supported.roundMode=request.brush.roundMode; supported.pressureSource=request.brush.pressureSource;
  if (request.objectId.isZero() || supported!=request.brush || !foundation::validInkBrushConfig(request.brush,true) || request.knots.empty() || request.knots.size()>262144 ||
      !std::all_of(request.transform.begin(),request.transform.end(),[](double x){return std::isfinite(x)&&std::abs(x)<=1e7;}) ||
      !std::all_of(request.knots.begin(),request.knots.end(),[](const auto& k){return std::isfinite(k.x)&&std::isfinite(k.y)&&std::abs(k.x)<=1e7&&std::abs(k.y)<=1e7;})) { result.error=ProgrammaticInkError::kInvalid; return result; }
  if (!runtime_.insertProgrammaticRoundStroke(request)) return result;
  const auto outcome=runtime_.operationOutcome(); if (!outcome.applied) return result;
  result.error=ProgrammaticInkError::kNone; result.objectId=request.objectId;
  result.operationId=outcome.applied->operation_id.value(); result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
  result.ordinal=outcome.applied->commit_stamp.ordinal.value(); return result;
}
ProgrammaticRoundStrokeSnapshot CanvasRuntimeFacade::readProgrammaticRoundStroke(foundation::ObjectId id) const {
  ProgrammaticRoundStrokeSnapshot result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (id.isZero()) { result.error=ProgrammaticInkError::kInvalid; return result; }
  const auto* object=runtime_.semanticObjects_.find(id);
  if (!object) { result.error=ProgrammaticInkError::kStale; return result; }
  const auto* content=std::get_if<semantic::CompactStrokeContent>(&object->content);
  if (object->kind!=semantic::ObjectKind::kVectorStroke || !content || object->placement.parent_id ||
      !object->erase_masks.empty() || !object->properties.entries.empty()) return result;
  const auto& config=content->stroke.config;
  foundation::InkBrushConfig supported;
  supported.size=config.size; supported.color=config.color; supported.opacity=config.opacity;
  supported.roundMode=config.roundMode; supported.pressureSource=config.pressureSource;
  if (supported!=config) return result;
  const auto& t=object->transform;
  result.error=ProgrammaticInkError::kNone; result.objectId=id;
  result.generation=runtime_.semanticGeneration().value(); result.seed=content->stroke.seed;
  result.transform={t.a,t.b,t.c,t.d,t.tx,t.ty}; result.brush=config; result.knots=content->stroke.knots;
  return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::styleProgrammaticObjects(const ProgrammaticAppearanceRequest& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (!runtime_.multiSelectionPermissionAllowed_) {result.error=ProgrammaticInkError::kPermission;return result;}
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->active())) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (request.generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if (request.objectIds.empty() || request.objectIds.size()>65535) {result.error=ProgrammaticInkError::kInvalid;return result;}
  std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> ids;
  for(const auto id:request.objectIds){
    if(id.isZero()||!ids.insert(id).second){result.error=ProgrammaticInkError::kInvalid;return result;}
    if(!runtime_.semanticObjects_.find(id)){result.error=ProgrammaticInkError::kStale;return result;}
    if(!runtime_.textWritable(id)){result.error=ProgrammaticInkError::kPermission;return result;}
  }
  const auto changed=runtime_.styleProgrammaticObjects(request.objectIds,request.patch);if(!changed)return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  if(result.changed){const auto outcome=runtime_.operationOutcome();if(outcome.applied){
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();}}
  return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::orderProgrammaticObjects(const ProgrammaticOrderRequest& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (!runtime_.multiSelectionPermissionAllowed_) {result.error=ProgrammaticInkError::kPermission;return result;}
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->active())) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (request.generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if (request.objectIds.empty() || request.objectIds.size()>65535) {result.error=ProgrammaticInkError::kInvalid;return result;}
  std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> ids;
  for(const auto id:request.objectIds){
    if(id.isZero()||!ids.insert(id).second){result.error=ProgrammaticInkError::kInvalid;return result;}
    if(!runtime_.semanticObjects_.find(id)){result.error=ProgrammaticInkError::kStale;return result;}
    if(!runtime_.textWritable(id)){result.error=ProgrammaticInkError::kPermission;return result;}
  }
  const auto changed=runtime_.orderProgrammaticObjects(request.objectIds,request.front);if(!changed)return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  if(result.changed){const auto outcome=runtime_.operationOutcome();if(outcome.applied){
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();}}
  return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::updateProgrammaticCell(const ProgrammaticCellUpdate& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (!runtime_.multiSelectionPermissionAllowed_) {result.error=ProgrammaticInkError::kPermission;return result;}
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->editingObject(request.objectId))) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (request.generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if (request.objectId.isZero() || request.rowId.isZero() || request.columnId.isZero() || request.content.size()>65536) {result.error=ProgrammaticInkError::kInvalid;return result;}
  const auto* object=runtime_.semanticObjects_.find(request.objectId);
  if (!object || object->kind!=semantic::ObjectKind::kTable) {result.error=ProgrammaticInkError::kStale;return result;}
  if (!runtime_.textWritable(request.objectId)) {result.error=ProgrammaticInkError::kPermission;return result;}
  const auto changed=runtime_.updateProgrammaticCell(request.objectId,request.rowId,request.columnId,request.content);
  if (!changed) return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  if (result.changed) {const auto outcome=runtime_.operationOutcome();if(outcome.applied) {
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();}}
  return result;
}
ProgrammaticStrokeResult CanvasRuntimeFacade::groupProgrammaticObjects(const ProgrammaticGroupRequest& request) {
  ProgrammaticStrokeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (!runtime_.multiSelectionPermissionAllowed_) {result.error=ProgrammaticInkError::kPermission;return result;}
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->active())) {result.error=ProgrammaticInkError::kBusy;return result;}
  if (request.generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if (request.objectIds.size()<2 || request.objectIds.size()>65535) {result.error=ProgrammaticInkError::kInvalid;return result;}
  std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> seen;
  for(const auto id:request.objectIds) {
    if(id.isZero() || !seen.insert(id).second) {result.error=ProgrammaticInkError::kInvalid;return result;}
    if(!runtime_.semanticObjects_.find(id)) {result.error=ProgrammaticInkError::kStale;return result;}
    if(!runtime_.textWritable(id)) {result.error=ProgrammaticInkError::kPermission;return result;}
  }
  for(const auto id:request.objectIds) {
    auto parent=runtime_.semanticObjects_.find(id)->placement.parent_id;
    for(std::size_t depth=0;parent && depth<=runtime_.semanticObjects_.size();++depth) {
      if(seen.contains(*parent)) {result.error=ProgrammaticInkError::kInvalid;return result;}
      const auto* object=runtime_.semanticObjects_.find(*parent);if(!object)return result;
      parent=object->placement.parent_id;
    }
    if(parent)return result;
  }
  SectionIntent intent;intent.action=SectionAction::kGroup;intent.objects=request.objectIds;
  intent.expectedSemanticGeneration=request.generation;
  const auto grouped=runtime_.executeProgrammaticGroup(intent);
  if(grouped.failure!=SectionFailure::kNone) {if(grouped.failure==SectionFailure::kBusy)result.error=ProgrammaticInkError::kBusy;return result;}
  result.error=ProgrammaticInkError::kNone;result.objectId=grouped.objectId;result.operationId=grouped.operationId;
  result.runtimeEpoch=grouped.commitEpoch;result.ordinal=grouped.commitOrdinal;return result;
}
ProgrammaticObjectQueryResult CanvasRuntimeFacade::queryProgrammaticObjects(const ProgrammaticObjectQuery& request) const {
  ProgrammaticObjectQueryResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.historySceneReady()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (request.kinds.size()>11 || std::any_of(request.kinds.begin(),request.kinds.end(),[](auto k){return k<1 || k>11;})) { result.error=ProgrammaticInkError::kInvalid;return result; }
  if (request.bounds) {
    const auto& b=*request.bounds;
    if (!std::all_of(b.begin(),b.end(),[](double v){return std::isfinite(v) && std::abs(v)<=1e7;}) || b[0]>b[2] || b[1]>b[3]) {
      result.error=ProgrammaticInkError::kInvalid;return result;
    }
  }
  result.generation=runtime_.semanticGeneration().value();
  for (const auto& record:runtime_.sceneCoordinator_->runtimeScene().records()) {
    const auto* canonical=runtime_.semanticObjects_.find(record.objectId);
    if (!canonical || !record.worldBounds.isFiniteAndOrdered()) return result;
    const auto kind=static_cast<std::uint32_t>(canonical->kind);
    if (!request.kinds.empty() && std::find(request.kinds.begin(),request.kinds.end(),kind)==request.kinds.end()) continue;
    const auto& b=record.worldBounds;
    if (request.bounds && (b.right<(*request.bounds)[0] || b.left>(*request.bounds)[2] || b.bottom<(*request.bounds)[1] || b.top>(*request.bounds)[3])) continue;
    if (result.objects.size()>=4096) {result.objects.clear();return result;}
    const auto& t=record.transform;
    result.objects.push_back({record.objectId,kind,{b.left,b.top,b.right,b.bottom},{t.a,t.b,t.c,t.d,t.tx,t.ty}});
  }
  result.error=ProgrammaticInkError::kNone;return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::deleteProgrammaticObjects(const ProgrammaticDeleteRequest& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->active())) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (request.generation!=runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale;return result; }
  if (request.objectIds.empty() || request.objectIds.size()>65535) { result.error=ProgrammaticInkError::kInvalid;return result; }
  std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> seen;
  for (const auto id:request.objectIds) {
    if (id.isZero() || !seen.insert(id).second) { result.error=ProgrammaticInkError::kInvalid;return result; }
    if (!runtime_.semanticObjects_.find(id)) { result.error=ProgrammaticInkError::kStale;return result; }
    if (!runtime_.textWritable(id)) { result.error=ProgrammaticInkError::kPermission;return result; }
    const auto selected=runtime_.selection_.selected();
    if (std::find(selected.begin(),selected.end(),id)!=selected.end()) { result.error=ProgrammaticInkError::kBusy;return result; }
  }
  const auto changed=runtime_.deleteProgrammaticObjects(request.objectIds,request.generation);
  if (!changed) return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  const auto outcome=runtime_.operationOutcome();if (outcome.applied) {
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value(); }
  return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::transformProgrammaticObjects(const ProgrammaticTransformRequest& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->active())) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (request.generation!=runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale;return result; }
  if (request.objectIds.empty() || request.objectIds.size()>65535 ||
      request.intentGroupId.has_value()!=request.intentBatchId.has_value() ||
      (request.intentGroupId && (request.intentGroupId->isZero() || request.intentBatchId->isZero())) ||
      (request.preview && !request.intentGroupId) ||
      !std::all_of(request.matrix.begin(),request.matrix.end(),[](double n){return std::isfinite(n);})) { result.error=ProgrammaticInkError::kInvalid;return result; }
  std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> seen;
  for (const auto id:request.objectIds) {
    if (id.isZero() || !seen.insert(id).second) { result.error=ProgrammaticInkError::kInvalid;return result; }
    if (!runtime_.semanticObjects_.find(id)) { result.error=ProgrammaticInkError::kStale;return result; }
    if (!runtime_.textWritable(id)) { result.error=ProgrammaticInkError::kPermission;return result; }
  }
  const auto& m=request.matrix;
  const semantic::Transform2D delta{m[0],m[1],m[2],m[3],m[4],m[5]};
  const auto changed=runtime_.transformProgrammaticObjects(request.objectIds,delta,request.generation,
                                                           request.intentGroupId,request.intentBatchId,
                                                           request.preview,&result.preview);
  if (!changed) return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  if (result.changed && !request.preview) { const auto outcome=runtime_.operationOutcome();if(outcome.applied) {
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();} }
  return result;
}
ProgrammaticInkError CanvasRuntimeFacade::beginProgrammaticIntentGroup(foundation::ObjectId group, std::uint64_t generation) noexcept {
  if(!ownerThread() || !composition_ || !composition_->canMutate())return ProgrammaticInkError::kBusy;
  if(!runtime_.multiSelectionPermissionAllowed_)return ProgrammaticInkError::kPermission;
  if(group.isZero())return ProgrammaticInkError::kInvalid;
  if(generation!=runtime_.semanticGeneration().value())return ProgrammaticInkError::kStale;
  return runtime_.beginIntentGroup(group)?ProgrammaticInkError::kNone:ProgrammaticInkError::kRejected;
}
std::optional<ProgrammaticIntentGroup> CanvasRuntimeFacade::readProgrammaticIntentGroup(foundation::ObjectId group) const {
  if (!ownerThread() || !composition_ || !composition_->canMutate() || group.isZero()) return std::nullopt;
  return runtime_.readIntentGroup(group);
}
ProgrammaticInkError CanvasRuntimeFacade::finishProgrammaticIntentGroup(foundation::ObjectId group) noexcept {
  if(!ownerThread() || !composition_ || !composition_->canMutate())return ProgrammaticInkError::kBusy;
  if(!runtime_.multiSelectionPermissionAllowed_)return ProgrammaticInkError::kPermission;
  if(group.isZero())return ProgrammaticInkError::kInvalid;
  return runtime_.finishIntentGroup(group)?ProgrammaticInkError::kNone:ProgrammaticInkError::kRejected;
}
ProgrammaticStrokeResult CanvasRuntimeFacade::createProgrammaticText(const ProgrammaticTextRequest& request) {
  ProgrammaticStrokeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_) { result.error=ProgrammaticInkError::kBusy;return result; }
  if(request.objectId.has_value()!=request.generation.has_value() || (request.objectId && request.objectId->isZero())) {result.error=ProgrammaticInkError::kInvalid;return result;}
  if(request.generation && *request.generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if(request.expectedFont && (!runtime_.initialTextFont() || runtime_.initialTextFont()->value!=*request.expectedFont)) return result;
  if (!std::isfinite(request.x) || !std::isfinite(request.y) || !std::isfinite(request.width) ||
      std::abs(request.x)>1e7 || std::abs(request.y)>1e7 || request.width<=0 || request.width>1e7 ||
      request.content.empty() || request.content.size()>65536) { result.error=ProgrammaticInkError::kInvalid;return result; }
  const auto objectId=runtime_.createProgrammaticText(request.x,request.y,request.width,request.content,std::nullopt,request.objectId);
  if (!objectId) return result;
  const auto outcome=runtime_.operationOutcome();if (!outcome.applied) return result;
  result.error=ProgrammaticInkError::kNone;result.objectId=*objectId;
  result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
  result.ordinal=outcome.applied->commit_stamp.ordinal.value();return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::updateProgrammaticText(const ProgrammaticTextUpdate& request) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      (runtime_.interaction_->textSession() && runtime_.interaction_->textSession()->editingObject(request.objectId))) {
    result.error=ProgrammaticInkError::kBusy;return result;
  }
  if (request.generation!=runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale;return result; }
  if (request.objectId.isZero() || request.content.size()>65536) { result.error=ProgrammaticInkError::kInvalid;return result; }
  const auto* object=runtime_.semanticObjects_.find(request.objectId);
  if (!object || object->kind!=semantic::ObjectKind::kRichText) { result.error=ProgrammaticInkError::kStale;return result; }
  if (!runtime_.textWritable(request.objectId)) { result.error=ProgrammaticInkError::kPermission;return result; }
  const auto changed=runtime_.updateProgrammaticText(request.objectId,request.content);
  if (!changed) return result;
  result.error=ProgrammaticInkError::kNone;result.changed=*changed;
  if (result.changed) { const auto outcome=runtime_.operationOutcome();if(outcome.applied) {
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();} }
  return result;
}
ProgrammaticTextResult CanvasRuntimeFacade::updateProgrammaticStickyText(const ProgrammaticTextUpdate& request) {
  ProgrammaticTextResult result;
  if(!ownerThread()||!composition_||!composition_->canMutate()){result.error=ProgrammaticInkError::kBusy;return result;}
  if(!runtime_.multiSelectionPermissionAllowed_){result.error=ProgrammaticInkError::kPermission;return result;}
  if(!runtime_.textReady()||runtime_.explicitIntentActive_||runtime_.appearanceSession_ ||
     (runtime_.interaction_->textSession()&&runtime_.interaction_->textSession()->editingObjectOrParent(request.objectId))) {
    result.error=ProgrammaticInkError::kBusy;return result;
  }
  if(request.generation!=runtime_.semanticGeneration().value()){result.error=ProgrammaticInkError::kStale;return result;}
  if(request.objectId.isZero()||request.content.size()>65536){result.error=ProgrammaticInkError::kInvalid;return result;}
  const auto* sticky=runtime_.semanticObjects_.find(request.objectId);
  if(!sticky||sticky->kind!=semantic::ObjectKind::kSticky){result.error=ProgrammaticInkError::kStale;return result;}
  if(!runtime_.textWritable(request.objectId)){result.error=ProgrammaticInkError::kPermission;return result;}
  foundation::ObjectId child{};
  for(const auto& object:runtime_.semanticObjects_.children(request.objectId))if(object.kind==semantic::ObjectKind::kRichText){
    if(!child.isZero())return result;child=object.id;
  }
  bool changed=false;
  if(child.isZero()){
    if(!request.content.empty()) {
      const auto width=std::max(1.0,std::get<semantic::StickyContent>(sticky->content).width-24.0);
      const auto created=runtime_.createProgrammaticText(0,0,width,request.content,request.objectId);
      if(!created)return result;child=*created;changed=true;
    }
  }else {
    if(!runtime_.textWritable(child)){result.error=ProgrammaticInkError::kPermission;return result;}
    const auto updated=runtime_.updateProgrammaticText(child,request.content);if(!updated)return result;changed=*updated;
  }
  result.error=ProgrammaticInkError::kNone;result.changed=changed;result.objectId=child;
  if(changed){const auto outcome=runtime_.operationOutcome();if(outcome.applied){
    result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
    result.ordinal=outcome.applied->commit_stamp.ordinal.value();}}
  return result;
}
std::optional<std::string> CanvasRuntimeFacade::readProgrammaticText(foundation::ObjectId id) const {
  if (!ownerThread() || !composition_ || !composition_->canMutate() || id.isZero()) return std::nullopt;
  return runtime_.readProgrammaticText(id);
}
ProgrammaticShapeResult CanvasRuntimeFacade::insertProgrammaticShapesAtomic(
    const std::vector<ProgrammaticShapeRequest>& requests, std::uint64_t generation) {
  ProgrammaticShapeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.canonicalWriteAdmission() ||
      !runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      runtime_.creationActive() || runtime_.selectionTransformActive() || runtime_.dispatchRuntime_.activeCount() != 0) {
    result.error = ProgrammaticInkError::kBusy; return result;
  }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error = ProgrammaticInkError::kPermission; return result; }
  if (generation != runtime_.semanticGeneration().value()) { result.error = ProgrammaticInkError::kStale; return result; }
  if (requests.empty() || requests.size() > 4096) { result.error = ProgrammaticInkError::kInvalid; return result; }
  if (!runtime_.insertProgrammaticShapesAtomic(requests, generation)) return result;
  const auto outcome = runtime_.operationOutcome();
  if (!outcome.applied) return result;
  result.error = ProgrammaticInkError::kNone;
  result.operationId = outcome.applied->operation_id.value();
  result.runtimeEpoch = outcome.applied->commit_stamp.runtime_epoch.value();
  result.ordinal = outcome.applied->commit_stamp.ordinal.value();
  return result;
}
ProgrammaticShapeResult CanvasRuntimeFacade::insertProgrammaticShapesGrouped(
    const std::vector<ProgrammaticShapeRequest>& requests, std::uint64_t generation,
    foundation::ObjectId group, foundation::ObjectId batch) {
  ProgrammaticShapeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.canonicalWriteAdmission() ||
      !runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_ ||
      runtime_.creationActive() || runtime_.selectionTransformActive() || runtime_.dispatchRuntime_.activeCount()!=0) {
    result.error=ProgrammaticInkError::kBusy;return result;
  }
  if (!runtime_.multiSelectionPermissionAllowed_) {result.error=ProgrammaticInkError::kPermission;return result;}
  if (generation!=runtime_.semanticGeneration().value()) {result.error=ProgrammaticInkError::kStale;return result;}
  if (group.isZero() || batch.isZero() || requests.empty() || requests.size()>4096U) {
    result.error=ProgrammaticInkError::kInvalid;return result;
  }
  if (!runtime_.insertProgrammaticShapesGrouped(requests,generation,group,batch)) return result;
  const auto outcome=runtime_.operationOutcome();if(!outcome.applied)return result;
  result.error=ProgrammaticInkError::kNone;result.operationId=outcome.applied->operation_id.value();
  result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();result.ordinal=outcome.applied->commit_stamp.ordinal.value();
  return result;
}
ProgrammaticShapeResult CanvasRuntimeFacade::createProgrammaticShape(const ProgrammaticShapeRequest& request) {
  ProgrammaticShapeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission; return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (request.objectId.has_value() != request.generation.has_value() || (request.objectId && request.objectId->isZero())) { result.error=ProgrammaticInkError::kInvalid; return result; }
  if (request.generation && *request.generation != runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale; return result; }
  const auto validColor=[](RgbaColor c){return std::isfinite(c.r)&&c.r>=0&&c.r<=1&&std::isfinite(c.g)&&c.g>=0&&c.g<=1&&
    std::isfinite(c.b)&&c.b>=0&&c.b<=1&&std::isfinite(c.a)&&c.a>=0&&c.a<=1;};
  const auto& style=request.appearance;
  if (request.kind<1 || request.kind>5 || !std::isfinite(request.x) || !std::isfinite(request.y) ||
      !std::isfinite(request.width) || !std::isfinite(request.height) || std::abs(request.x)>1e7 || std::abs(request.y)>1e7 ||
      request.width<=0 || request.height<=0 || request.width>1e7 || request.height>1e7 ||
      !validColor(style.fill) || !validColor(style.stroke) || !std::isfinite(style.strokeWidth) || style.strokeWidth<=0 ||
      !std::isfinite(style.opacity) || style.opacity<0 || style.opacity>1) { result.error=ProgrammaticInkError::kInvalid; return result; }
  const auto objectId=runtime_.createProgrammaticShape(request.kind,request.x,request.y,request.width,request.height,style,request.objectId);
  if (!objectId) return result;
  const auto outcome=runtime_.operationOutcome();
  if (!outcome.applied) return result;
  result.error=ProgrammaticInkError::kNone; result.objectId=*objectId;
  result.operationId=outcome.applied->operation_id.value();
  result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value(); result.ordinal=outcome.applied->commit_stamp.ordinal.value();
  return result;
}
ProgrammaticEraseResult CanvasRuntimeFacade::applyProgrammaticErase(const ProgrammaticEraseRequest& request) {
  ProgrammaticEraseResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission; return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (request.points.empty() || request.points.size()>8192 || !std::isfinite(request.diameter) ||
      request.diameter<=0 || request.diameter>4096) { result.error=ProgrammaticInkError::kInvalid; return result; }
  std::vector<foundation::WorldPoint> points;
  points.reserve(request.points.size());
  for (const auto point : request.points) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x)>1e7 || std::abs(point.y)>1e7) {
      result.error=ProgrammaticInkError::kInvalid; return result;
    }
    points.push_back({static_cast<float>(point.x),static_cast<float>(point.y)});
  }
  bool locked=false;
  auto affected=runtime_.applyProgrammaticErasePath(points,request.diameter,&locked);
  if (!affected) { if (locked) result.error=ProgrammaticInkError::kPermission; return result; }
  result.error=ProgrammaticInkError::kNone;
  result.affected=std::move(*affected);
  if (!result.affected.empty()) {
    const auto outcome=runtime_.operationOutcome();
    if (outcome.applied) {
      result.operationId=outcome.applied->operation_id.value();
      result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
      result.ordinal=outcome.applied->commit_stamp.ordinal.value();
    }
  }
  return result;
}
ProgrammaticStrokeResult CanvasRuntimeFacade::submitProgrammaticStroke(const ProgrammaticStrokeRequest& request) {
  ProgrammaticStrokeResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission; return result; }
  if (!runtime_.textReady() || runtime_.explicitIntentActive_ || runtime_.appearanceSession_) { result.error=ProgrammaticInkError::kBusy; return result; }
  if (request.objectId.has_value() != request.generation.has_value() || (request.objectId && request.objectId->isZero())) { result.error=ProgrammaticInkError::kInvalid; return result; }
  if (request.generation && *request.generation != runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale; return result; }
  if (!foundation::validInkBrushConfig(request.brush, true) || request.brush.family != foundation::InkFamily::kRound ||
      request.samples.empty() || request.samples.size() > 262144) { result.error=ProgrammaticInkError::kInvalid; return result; }
  std::vector<ink::BrushSample> samples;
  samples.reserve(request.samples.size());
  std::uint64_t previousTime = 0;
  for (std::size_t i=0; i<request.samples.size(); ++i) {
    const auto& sample=request.samples[i];
    if (!std::isfinite(sample.x) || !std::isfinite(sample.y) || std::abs(sample.x)>1e7 || std::abs(sample.y)>1e7 ||
        (i && sample.timestampNs < previousTime) ||
        (sample.pressure && (!std::isfinite(*sample.pressure) || *sample.pressure < 0 || *sample.pressure > 1)) ||
        (request.brush.pressureSource == foundation::InkPressureSource::kDevice && !sample.pressure)) {
      result.error=ProgrammaticInkError::kInvalid; return result;
    }
    previousTime=sample.timestampNs;
    samples.push_back({sample.x,sample.y,sample.pressure.value_or(0),sample.pressure.has_value(),i+1,
                       sample.timestampNs,sample.pressure.has_value(),i+1==request.samples.size()});
  }
  const auto objectId=runtime_.submitProgrammaticStroke(request.brush, samples, request.objectId);
  if (!objectId) return result;
  const auto outcome=runtime_.operationOutcome();
  if (!outcome.applied) return result;
  result.error=ProgrammaticInkError::kNone;
  result.objectId=*objectId;
  result.operationId=outcome.applied->operation_id.value();
  result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
  result.ordinal=outcome.applied->commit_stamp.ordinal.value();
  return result;
}
namespace {
ConnectorCommandReceipt rejectConnector(ConnectorFailureReason reason) { ConnectorCommandReceipt r{}; r.reason=reason; return r; }
bool validMarker(std::optional<ConnectorMarker> marker) {
  return !marker || (*marker >= ConnectorMarker::kNone && *marker <= ConnectorMarker::kDiamond);
}
ConnectorFailureReason routeFailure(ConnectorRouteStatus s) {
  switch(s) {
    case ConnectorRouteStatus::kReady: return ConnectorFailureReason::kNone;
    case ConnectorRouteStatus::kBudgetExceeded: return ConnectorFailureReason::kBudgetExceeded;
    case ConnectorRouteStatus::kNoRouteInDomain: return ConnectorFailureReason::kNoRouteInDomain;
    case ConnectorRouteStatus::kCancelled: return ConnectorFailureReason::kCancelled;
    default: return ConnectorFailureReason::kInvalidEndpoint;
  }
}
StickyCommandReceipt rejectSticky(ConnectorFailureReason reason) { StickyCommandReceipt r{}; r.reason=reason; return r; }

// Public object creation must allocate the same canonical root ordering key
// used by the existing text/image/shape creation paths.  Leaving the key
// empty makes the semantic insert fail validation even though the request is
// otherwise valid.
bool assignSiblingOrderKey(const semantic::IndexedObjectStore& objects,
                           semantic::Placement& placement) {
  if (!placement.order_key.bytes().empty()) return placement.order_key.isValid();
  auto order = objects.lastChildOrderBytes(placement.parent_id);
  if (!canvas::interaction::nextSiblingOrderKey(order)) return false;
  placement.order_key = semantic::OrderKey(std::move(order));
  return true;
}
}

ConnectorCommandReceipt CanvasRuntimeFacade::createConnector(const ConnectorCreateRequest& request) {
  if (!ownerThread()) return rejectConnector(ConnectorFailureReason::kWrongThread);
  if (!composition_ || !composition_->canMutate()) return rejectConnector(ConnectorFailureReason::kNotReady);
  if(request.expectedSemanticGeneration && request.objectId.isZero()) return rejectConnector(ConnectorFailureReason::kInvalidRequest);
  if(request.expectedSemanticGeneration && *request.expectedSemanticGeneration!=runtime_.semanticGeneration().value()) return rejectConnector(ConnectorFailureReason::kStale);
  semantic::ObjectRecord object{}; object.id=request.objectId.isZero()?runtime_.allocateTextIdentity():request.objectId; if(object.id.isZero())return rejectConnector(ConnectorFailureReason::kObjectRejected); object.kind=semantic::ObjectKind::kConnector; object.kind_version=semantic::connectorKindVersion(request.content.routing); object.placement=request.placement; object.transform=request.transform; object.content=request.content;
  if(request.simpleStyle) {
    const auto& simple=*request.simpleStyle;
    if(!std::isfinite(simple.opacity)||simple.opacity<0||simple.opacity>1) return rejectConnector(ConnectorFailureReason::kInvalidRequest);
    object.properties.entries.push_back({3U,simple.opacity});
    if(simple.stroke) object.properties.entries.push_back({0x101U,semantic::StrokeStyleValue{*simple.stroke}});
  } else runtime_.materializeAppearance(object,false);
  const auto style = runtime_.resolvedConnectorDefaults(true);
  if (!validMarker(request.startMarker) || !validMarker(request.endMarker) ||
      (request.startMarker && request.startArrow) || (request.endMarker && request.endArrow))
    return rejectConnector(ConnectorFailureReason::kInvalidRequest);
  const auto marker = [](auto typed, auto legacy, ConnectorMarker fallback) {
    return typed.value_or(legacy ? connectorMarkerFromArrow(*legacy) : fallback);
  };
  const auto start = marker(request.startMarker, request.startArrow, style.startMarker);
  const auto end = marker(request.endMarker, request.endArrow, style.endMarker);
  if (start != ConnectorMarker::kNone) object.properties.entries.push_back({0x200U, start});
  if (end != ConnectorMarker::kNone) object.properties.entries.push_back({0x201U, end});
  if(!object.placement.parent_id)runtime_.placeNewConnector(object);
  if (!assignSiblingOrderKey(runtime_.semanticObjects_, object.placement)) return rejectConnector(ConnectorFailureReason::kInvalidRequest);
  const auto f=runtime_.allocateOperationId(), i=runtime_.allocateOperationId();
  if(f.isZero()||i.isZero()) return rejectConnector(ConnectorFailureReason::kObjectRejected);
  semantic::Operation forward{f,runtime_.textDocument(),1,1,semantic::InsertObjectsOp{{object}}};
  if(runtime_.prepareTextOperation(forward).disposition!=semantic::PrepareDisposition::kPrepared || !runtime_.historySceneReady()) return rejectConnector(ConnectorFailureReason::kObjectRejected);
  {
    const auto route=scene::stagedConnectorRoute(object,runtime_.textObjects());
    const auto failure=route?routeFailure(route->status):ConnectorFailureReason::kInvalidEndpoint;
    if(failure!=ConnectorFailureReason::kNone)return rejectConnector(failure);
  }
  if(!runtime_.applyLocalHistoryOperation(forward,{i,runtime_.textDocument(),1,1,semantic::DeleteObjectsOp{{object.id}}})) return rejectConnector(ConnectorFailureReason::kObjectRejected);
  ConnectorCommandReceipt r{}; r.state=ConnectorCommandState::kApplied; r.reason=ConnectorFailureReason::kNone; r.objectId=object.id; r.semanticGeneration=runtime_.semanticGeneration().value(); r.historyChanged=true;
  if(const auto outcome=runtime_.operationOutcome();outcome.applied) {r.operationId=outcome.applied->operation_id.value();r.commitEpoch=outcome.applied->commit_stamp.runtime_epoch.value();r.commitOrdinal=outcome.applied->commit_stamp.ordinal.value();}
  return r;
}

StickyCommandReceipt CanvasRuntimeFacade::createSticky(const StickyCreateRequest& request) {
  if (!ownerThread()) return rejectSticky(ConnectorFailureReason::kWrongThread);
  if (!composition_ || !composition_->canMutate()) return rejectSticky(ConnectorFailureReason::kNotReady);
  if (request.preserveSelection && (!runtime_.multiSelectionPermissionAllowed_ || !runtime_.textReady() ||
      runtime_.explicitIntentActive_ || runtime_.appearanceSession_)) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  semantic::ObjectRecord object{}; object.id=request.objectId.isZero()?runtime_.allocateTextIdentity():request.objectId; if(object.id.isZero())return rejectSticky(ConnectorFailureReason::kObjectRejected); object.kind=semantic::ObjectKind::kSticky; object.kind_version=1; object.placement=request.placement; object.transform=request.transform; object.content=request.content;
  runtime_.materializeAppearance(object,true);
  if (!assignSiblingOrderKey(runtime_.semanticObjects_, object.placement)) return rejectSticky(ConnectorFailureReason::kInvalidRequest);
  if(runtime_.pendingLocalEnabled()&&!request.preserveSelection){if(!runtime_.enqueuePendingCreate({object},true))return rejectSticky(ConnectorFailureReason::kObjectRejected);StickyCommandReceipt r;r.state=ConnectorCommandState::kPending;r.pendingSerial=runtime_.lastPendingLocalSerial();r.reason=ConnectorFailureReason::kNone;r.objectId=object.id;return r;}
  const auto f=runtime_.allocateOperationId(), i=runtime_.allocateOperationId();
  if(f.isZero()||i.isZero()) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  semantic::Operation forward{f,runtime_.textDocument(),1,1,semantic::InsertObjectsOp{{object}}};
  if(runtime_.prepareTextOperation(forward).disposition!=semantic::PrepareDisposition::kPrepared || !runtime_.historySceneReady()) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  if(!runtime_.applyLocalHistoryOperation(forward,{i,runtime_.textDocument(),1,1,semantic::DeleteObjectsOp{{object.id}}})) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  StickyCommandReceipt r{}; r.state=ConnectorCommandState::kApplied; r.reason=ConnectorFailureReason::kNone; r.objectId=object.id; r.semanticGeneration=runtime_.semanticGeneration().value(); r.historyChanged=true; return r;
}

ShapeCommandReceipt CanvasRuntimeFacade::createShape(const ShapeCreateRequest& request) {
  if (!ownerThread()) return rejectSticky(ConnectorFailureReason::kWrongThread);
  if (!composition_ || !composition_->canMutate() || !runtime_.canonicalWriteAdmission() ||
      runtime_.appearanceSession_ || runtime_.creationActive() || runtime_.selectionTransformActive() ||
      runtime_.dispatchRuntime_.activeCount() != 0) return rejectSticky(ConnectorFailureReason::kNotReady);
  const auto& content = request.content;
  if ((content.shape_kind != 1U && content.shape_kind != 2U && content.shape_kind != 4U) ||
      !std::isfinite(content.width) || !std::isfinite(content.height) ||
      content.width <= 0 || content.height <= 0 || content.label)
    return rejectSticky(ConnectorFailureReason::kInvalidRequest);
  semantic::ObjectRecord object{};
  object.id = request.objectId.isZero() ? runtime_.allocateTextIdentity() : request.objectId;
  if (object.id.isZero()) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  object.kind = semantic::ObjectKind::kShape;
  object.kind_version = content.shape_kind == 4U ? 4U : 1U;
  object.placement = request.placement;
  object.transform = request.transform;
  object.content = content;
  runtime_.materializeCreationAppearance(object, true);
  if (!assignSiblingOrderKey(runtime_.semanticObjects_, object.placement))
    return rejectSticky(ConnectorFailureReason::kInvalidRequest);
  if (runtime_.pendingLocalEnabled()) {
    if (!runtime_.enqueuePendingCreate({object}, false)) return rejectSticky(ConnectorFailureReason::kObjectRejected);
    ShapeCommandReceipt result{};
    result.state = ConnectorCommandState::kPending; result.pendingSerial = runtime_.lastPendingLocalSerial();
    result.reason = ConnectorFailureReason::kNone; result.objectId = object.id; return result;
  }
  const auto forwardId = runtime_.allocateOperationId(), inverseId = runtime_.allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  semantic::Operation forward{forwardId, runtime_.textDocument(), 1, 1, semantic::InsertObjectsOp{{object}}};
  if (runtime_.prepareTextOperation(forward).disposition != semantic::PrepareDisposition::kPrepared ||
      !runtime_.historySceneReady()) return rejectSticky(ConnectorFailureReason::kObjectRejected);
  if (!runtime_.applyLocalHistoryOperation(forward, {inverseId, runtime_.textDocument(), 1, 1,
                                                     semantic::DeleteObjectsOp{{object.id}}}))
    return rejectSticky(ConnectorFailureReason::kObjectRejected);
  ShapeCommandReceipt result{}; result.state = ConnectorCommandState::kApplied;
  result.reason = ConnectorFailureReason::kNone; result.objectId = object.id;
  result.semanticGeneration = runtime_.semanticGeneration().value(); result.historyChanged = true; return result;
}

#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
NearHubShapeBatchReceipt CanvasRuntimeFacade::createNearHubShapeBatch(
    std::span<const ShapeCreateRequest> requests) {
  NearHubShapeBatchReceipt out{};
  if (!ownerThread()) { out.reason = ConnectorFailureReason::kWrongThread; return out; }
  if (!composition_ || !composition_->canMutate() || !runtime_.canonicalWriteAdmission() ||
      runtime_.appearanceSession_ || runtime_.creationActive() || runtime_.selectionTransformActive() ||
      runtime_.dispatchRuntime_.activeCount() != 0) {
    out.reason = ConnectorFailureReason::kNotReady; return out;
  }
  if (requests.empty() || requests.size() > 32) {
    out.reason = ConnectorFailureReason::kInvalidRequest; return out;
  }
  std::vector<semantic::ObjectRecord> objects;
  objects.reserve(requests.size());
  out.objectIds.reserve(requests.size());
  auto order = runtime_.semanticObjects_.lastChildOrderBytes(std::nullopt);
  for (const auto& request : requests) {
    const auto& content = request.content;
    if (!request.objectId.isZero() || request.placement.parent_id ||
        !request.placement.order_key.bytes().empty() ||
        (content.shape_kind != 1U && content.shape_kind != 2U && content.shape_kind != 4U) ||
        !std::isfinite(content.width) || !std::isfinite(content.height) ||
        content.width <= 0 || content.height <= 0 || content.label ||
        !canvas::interaction::nextSiblingOrderKey(order)) {
      out.reason = ConnectorFailureReason::kInvalidRequest; out.objectIds.clear(); return out;
    }
    semantic::ObjectRecord object{};
    object.id = runtime_.allocateTextIdentity();
    if (object.id.isZero()) { out.objectIds.clear(); return out; }
    object.kind = semantic::ObjectKind::kShape;
    object.kind_version = content.shape_kind == 4U ? 4U : 1U;
    object.placement = request.placement;
    object.placement.order_key = semantic::OrderKey(order);
    object.transform = request.transform;
    object.content = content;
    runtime_.materializeCreationAppearance(object, true);
    out.objectIds.push_back(object.id);
    objects.push_back(std::move(object));
  }
  if (runtime_.pendingLocalEnabled()) {
    if (!runtime_.enqueuePendingCreate(std::move(objects), false)) { out.objectIds.clear(); return out; }
    out.state = ConnectorCommandState::kPending;
    out.pendingSerial = runtime_.lastPendingLocalSerial();
    out.reason = ConnectorFailureReason::kNone;
    return out;
  }
  const auto forwardId = runtime_.allocateOperationId(), inverseId = runtime_.allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) { out.objectIds.clear(); return out; }
  semantic::Operation forward{forwardId, runtime_.textDocument(), 1, 1,
                              semantic::InsertObjectsOp{std::move(objects)}};
  if (runtime_.prepareTextOperation(forward).disposition != semantic::PrepareDisposition::kPrepared ||
      !runtime_.historySceneReady() ||
      !runtime_.applyLocalHistoryOperation(forward, {inverseId, runtime_.textDocument(), 1, 1,
                                                     semantic::DeleteObjectsOp{out.objectIds}})) {
    out.objectIds.clear(); return out;
  }
  out.state = ConnectorCommandState::kApplied;
  out.reason = ConnectorFailureReason::kNone;
  return out;
}
#endif

ConnectorCommandReceipt CanvasRuntimeFacade::setConnectorRouting(const ConnectorRoutingRequest& request) {
  if(!ownerThread())return rejectConnector(ConnectorFailureReason::kWrongThread);
  if(!composition_||!composition_->canMutate())return rejectConnector(ConnectorFailureReason::kNotReady);
  using Route = semantic::ConnectorRouting;
  if (request.routing < Route::kStraight || request.routing > Route::kCurved ||
      (request.bend && (request.routing != Route::kCurved || !std::isfinite(*request.bend) ||
                       std::abs(*request.bend) > semantic::kConnectorMaxBend)))
    return rejectConnector(ConnectorFailureReason::kInvalidRequest);
  const auto bend = [&](Route previous, double oldBend) {
    return request.routing == Route::kCurved
        ? request.bend.value_or(previous == Route::kCurved ? oldBend : semantic::kConnectorDefaultBend)
        : 0.0;
  };
  if(request.expectedSemanticGeneration!=0&&request.expectedSemanticGeneration!=runtime_.semanticGeneration().value())
    return rejectConnector(ConnectorFailureReason::kStale);
  ConnectorCommandReceipt receipt{};receipt.objectId=request.objectId;
  if(request.objectId.isZero()) {
    auto& defaults = runtime_.activeConnectorDefaults();
    defaults.bend = bend(defaults.routing, defaults.bend);
    defaults.routing = request.routing;
    (void)runtime_.clearCreationHover();
  } else {
    const auto* current=runtime_.textRecord(request.objectId);
    if(!current||current->kind!=semantic::ObjectKind::kConnector)return rejectConnector(ConnectorFailureReason::kInvalidTarget);
    if(runtime_.selectionTransformActive())return rejectConnector(ConnectorFailureReason::kNotReady);
    auto content=std::get<semantic::ConnectorContent>(current->content);
    content.bend = bend(content.routing, content.bend);
    content.routing = request.routing;
    return runtime_.commitConnectorContent(request.objectId,content,request.expectedSemanticGeneration);
  }
  receipt.state=ConnectorCommandState::kApplied;receipt.reason=ConnectorFailureReason::kNone;
  receipt.semanticGeneration=runtime_.semanticGeneration().value();return receipt;
}
semantic::ConnectorRouting CanvasRuntimeFacade::readConnectorRoutingPreset() const {
  return runtime_.activeConnectorDefaults().routing;
}
ConnectorToolDefaults CanvasRuntimeFacade::readConnectorDefaults(bool connectionTool) const {
    return runtime_.resolvedConnectorDefaults(connectionTool);
}
ConnectorCommandReceipt
CanvasRuntimeFacade::setConnectorEndpoint(const ConnectorEndpointRequest& r) {
    if (!ownerThread())
        return rejectConnector(ConnectorFailureReason::kWrongThread);
    if (!composition_ || !composition_->canMutate() || !runtime_.textReady() ||
        runtime_.appearanceSession_)
        return rejectConnector(ConnectorFailureReason::kNotReady);
    auto result=runtime_.editConnectorEndpoint(r);
    if(result.historyChanged) if(const auto outcome=runtime_.operationOutcome();outcome.applied) {
      result.operationId=outcome.applied->operation_id.value();result.commitEpoch=outcome.applied->commit_stamp.runtime_epoch.value();result.commitOrdinal=outcome.applied->commit_stamp.ordinal.value();
    }
    return result;
}
ConnectorCommandReceipt
CanvasRuntimeFacade::setConnectorDecoration(const ConnectorDecorationRequest& r) {
    if (!ownerThread())
        return rejectConnector(ConnectorFailureReason::kWrongThread);
    if (!composition_ || !composition_->canMutate() || !runtime_.textReady() ||
        runtime_.appearanceSession_)
        return rejectConnector(ConnectorFailureReason::kNotReady);
    ConnectorCommandReceipt result;
    result.objectId = r.objectId;
    if (r.expectedSemanticGeneration &&
        r.expectedSemanticGeneration != runtime_.semanticGeneration().value())
        return rejectConnector(ConnectorFailureReason::kStale);
    if (!validMarker(r.startMarker) || !validMarker(r.endMarker))
        return rejectConnector(ConnectorFailureReason::kInvalidRequest);
    const bool typed = r.startMarker || r.endMarker;
    const auto start = typed ? r.startMarker : std::optional{connectorMarkerFromArrow(r.startArrow)};
    const auto end = typed ? r.endMarker : std::optional{connectorMarkerFromArrow(r.endArrow)};
    if (r.objectId.isZero()) {
        auto& d = runtime_.activeConnectorDefaults();
        if (start) d.startMarker = *start;
        if (end) {
            d.endMarker = *end;
            if (&d == &runtime_.connectorDefaults_) runtime_.connectorEndMarkerExplicit_ = true;
        }
        d.startArrow = semantic::isConnectorArrow(d.startMarker);
        d.endArrow = semantic::isConnectorArrow(d.endMarker);
        (void)runtime_.clearCreationHover();
    } else {
        const auto* o = runtime_.textRecord(r.objectId);
        if (!o || o->kind != semantic::ObjectKind::kConnector)
            return rejectConnector(ConnectorFailureReason::kInvalidTarget);
        if (!runtime_.textWritable(o->id)) return rejectConnector(ConnectorFailureReason::kLocked);
        semantic::PatchPropertiesOp forward, inverse;
        for (const auto& [field, next] : {std::pair{0x200U, start}, std::pair{0x201U, end}}) {
            if (!next) continue;
            const auto previous = semantic::connectorMarker(o->properties, field == 0x200U);
            if (previous == *next) continue;
            const auto patch = [&](ConnectorMarker marker) {
                semantic::PropertyPatch value{o->id, field, semantic::PropertyPatchAction::kClear, {}};
                if (marker != ConnectorMarker::kNone) {
                    value.action = semantic::PropertyPatchAction::kSet;
                    value.value = semantic::PropertyValue{marker};
                }
                return value;
            };
            forward.patches.push_back(patch(*next));
            inverse.patches.push_back(patch(previous));
        }
        if (!forward.patches.empty()) {
            const auto f = runtime_.allocateOperationId(), i = runtime_.allocateOperationId();
            if (f.isZero() || i.isZero() ||
                !runtime_.applyLocalHistoryOperation(
                    {f, runtime_.textDocument(), 1, 1, std::move(forward)},
                    {i, runtime_.textDocument(), 1, 1, std::move(inverse)}))
                return rejectConnector(ConnectorFailureReason::kObjectRejected);
            result.historyChanged = true;
        }
    }
    result.state = ConnectorCommandState::kApplied;
    result.reason = ConnectorFailureReason::kNone;
    result.semanticGeneration = runtime_.semanticGeneration().value();
    return result;
}
ConnectorSnapshot CanvasRuntimeFacade::readSelectedConnector() const {
  if(runtime_.selectedObjectCount()!=1U)return {};
  return readConnectorState(runtime_.selection_.primary());
}
ConnectorSnapshot CanvasRuntimeFacade::readConnectorState(semantic::ObjectId id) const {
  ConnectorSnapshot snapshot{};
  const auto* object=runtime_.textRecord(id);
  if(!object||object->kind!=semantic::ObjectKind::kConnector)return snapshot;
  snapshot.available=true;snapshot.objectId=object->id;snapshot.content=std::get<semantic::ConnectorContent>(object->content);
  snapshot.startMarker = semantic::connectorMarker(object->properties, true);
  snapshot.endMarker = semantic::connectorMarker(object->properties, false);
  snapshot.startArrow = semantic::isConnectorArrow(snapshot.startMarker);
  snapshot.endArrow = semantic::isConnectorArrow(snapshot.endMarker);
  snapshot.editingEndpoint=runtime_.endpointEditCurrent() && runtime_.endpointDrag_->id==id;
  if(runtime_.lastEndpointEdit_ && runtime_.lastEndpointEdit_->objectId==id)snapshot.lastEndpointEdit=runtime_.lastEndpointEdit_;
  snapshot.semanticGeneration=runtime_.semanticGeneration().value();snapshot.sceneRevision=runtime_.sceneRevision();
  if(const auto* record=runtime_.sceneCoordinator_->runtimeScene().find(object->id)) {
    snapshot.worldTransform=record->transform;
    if(const auto* geometry=std::get_if<scene::ConnectorGeometry>(&record->derivedGeometry)) {
      snapshot.routeStatus=geometry->status;snapshot.work=geometry->work;
      snapshot.algorithmRevision=geometry->algorithmRevision;
      for(const auto p:geometry->route)snapshot.displayRoute.push_back({p.x,p.y});
      snapshot.route=snapshot.displayRoute;
      if(snapshot.route.size()>=2){snapshot.route.front()={geometry->start.x,geometry->start.y};snapshot.route.back()={geometry->end.x,geometry->end.y};}
    }
  }
  return snapshot;
}
ClipboardResult CanvasRuntimeFacade::clipboardCommand(const ClipboardRequest& request) {
 if(!ownerThread()||!composition_||!composition_->canMutate())return {};
 return runtime_.clipboardCommand(request,readMultiSelection());
}
AppearanceSnapshot CanvasRuntimeFacade::readAppearance(bool defaults) const {
 if(!ownerThread())return {};return runtime_.appearanceSnapshot(readMultiSelection(),defaults);
}
AppearanceResult CanvasRuntimeFacade::appearanceCommand(const AppearanceRequest& request) {
 if(!ownerThread()||!composition_||!composition_->canMutate())return {};
 return runtime_.appearanceCommand(request,readMultiSelection());
}
TableResult CanvasRuntimeFacade::tableCommand(const TableRequest& request) {
  if(!ownerThread()||!composition_||!composition_->canMutate())return {};
  return runtime_.tableCommand(request);
}
TableSnapshot CanvasRuntimeFacade::readTable(foundation::ObjectId id) const {
  return ownerThread()?runtime_.tableSnapshot(id):TableSnapshot{};
}
StickySnapshot CanvasRuntimeFacade::readSelectedSticky() const { if(runtime_.selectedObjectCount()!=1U)return {}; StickySnapshot r{}; const auto* o=runtime_.textRecord(runtime_.selection_.primary()); if(o&&o->kind==semantic::ObjectKind::kSticky){r.available=true;r.objectId=o->id;r.content=std::get<semantic::StickyContent>(o->content);} return r; }
VectorPathResult CanvasRuntimeFacade::createVectorPath(const VectorPathCreateRequest& request) {
  VectorPathResult out;out.objectId=request.objectId;
  if(!ownerThread()){out.error=VectorPathError::kWrongThread;return out;}
  if(!composition_||!composition_->canMutate()){out.error=VectorPathError::kNotReady;return out;}
  if(!runtime_.canonicalWriteAdmission()||runtime_.appearanceSession_||runtime_.creationActive()||runtime_.selectionTransformActive()||runtime_.dispatchRuntime_.activeCount()!=0){out.error=VectorPathError::kBusy;return out;}
  if(!semantic::validateSketchVectorPath(request.geometry)){out.error=VectorPathError::kInvalid;return out;}
  semantic::ObjectRecord object;object.id=request.objectId.isZero()?runtime_.allocateTextIdentity():request.objectId;out.objectId=object.id;if(object.id.isZero()){out.error=VectorPathError::kRejected;return out;}object.kind=semantic::ObjectKind::kVectorPath;object.kind_version=1;object.content=semantic::VectorPathContent{request.geometry};object.transform=request.transform;
  object.placement.parent_id=runtime_.selection_.groupScope();
  if(object.placement.parent_id){const auto* parent=runtime_.sceneCoordinator_->runtimeScene().find(*object.placement.parent_id);semantic::Transform2D inverse;if(!parent||!runtime_.textWritable(parent->objectId)||!scene::inverseTransform(parent->transform,inverse)){out.error=VectorPathError::kRejected;return out;}object.transform=scene::composeTransform(inverse,object.transform);}
  const auto values=runtime_.appearanceDefaults();
  object.properties.entries={{3U,static_cast<float>(values.opacity)},{0x100U,values.fillKind==AppearanceFill::kNone?semantic::FillStyleValue{semantic::NoFill{}}:semantic::FillStyleValue{semantic::SolidFill{values.fill}}},{0x101U,values.strokeEnabled?semantic::StrokeStyleValue{semantic::SolidStroke{values.stroke,values.strokeWidth,semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}}}:semantic::StrokeStyleValue{semantic::NoStroke{}}}};
  runtime_.materializeAppearance(object,true);
  // This entry point uses versioned fill/stroke semantics even with roughness off.
  // Legacy unversioned paths retain their historical painter and reader contract.
  if(std::none_of(object.properties.entries.begin(),object.properties.entries.end(),[](const auto& p){return p.field_id==0x102U;}))
    object.properties.entries.push_back({0x102U,semantic::SketchStyleV1{1,runtime_.allocateSketchSeed(),values.roughness,values.enabled}});
  if(!assignSiblingOrderKey(runtime_.semanticObjects_,object.placement)){out.error=VectorPathError::kRejected;return out;}
  const auto forward=runtime_.allocateOperationId(),inverse=runtime_.allocateOperationId();
  if(forward.isZero()||inverse.isZero()||!runtime_.applyLocalHistoryOperation({forward,runtime_.textDocument(),1,1,semantic::InsertObjectsOp{{object}}},{inverse,runtime_.textDocument(),1,1,semantic::DeleteObjectsOp{{object.id}}})){out.error=VectorPathError::kRejected;return out;}
  (void)runtime_.selection_.click(object.id);runtime_.canonicalPresentationDirty_=true;out.applied=true;out.error=VectorPathError::kNone;out.generation=runtime_.semanticGeneration().value();return out;
}
VectorPathSnapshot CanvasRuntimeFacade::readVectorPath(foundation::ObjectId id) const {
  VectorPathSnapshot out;if(!ownerThread()||!runtime_.historySceneReady())return out;if(id.isZero())id=runtime_.selection_.primary();const auto* object=runtime_.semanticObjects_.find(id);if(!object||object->kind!=semantic::ObjectKind::kVectorPath)return out;
  out.available=true;out.objectId=id;out.geometry=std::get<semantic::VectorPathContent>(object->content).geometry;out.transform=object->transform;out.appearance=runtime_.appearanceValuesFor(*object);out.generation=runtime_.semanticGeneration().value();return out;
}

}
