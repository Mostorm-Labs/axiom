#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/interaction/region_selection_geometry.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/selection_region_geometry.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/text/text_layout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace canvas::interaction {
namespace {
// Textured strokes are transparent to selection, including over visible pigment.
// Compact brushes use vector records, and the graphite pencil shares the round family.
bool isDabStroke(const semantic::ObjectRecord& object) noexcept {
    if (object.kind == semantic::ObjectKind::kDabStroke) return true;
    if (object.kind != semantic::ObjectKind::kVectorStroke) return false;
    const auto* compact = std::get_if<semantic::CompactStrokeContent>(&object.content);
    if (!compact) return false;
    const auto& config = compact->stroke.config;
    using foundation::InkFamily;
    return config.family == InkFamily::kChalk || config.family == InkFamily::kCrayon ||
           config.family == InkFamily::kWatercolor ||
           config.materialResourceId == foundation::kInkPencilGraphiteResourceId;
}
} // namespace

void CanvasEditingRuntime::appendGroupScopeOutline(render::EditingOverlay& overlay) noexcept {
    const auto scope=selection_.groupScope();
    if(!scope || !sceneCoordinator_ || !viewportController_)return;
    try {
        const auto& projectedScene=sceneCoordinator_->runtimeScene();
        const auto* group=projectedScene.find(*scope);
        if(!group || group->kind!=semantic::ObjectKind::kGroup)return;
        auto bounds=group->worldBounds;
        if(transformDrag_.active()) {
            // Union the scope's actual descendant bounds against transient
            // world transforms, without copying or mutating the Scene.
            bool haveBounds=false;foundation::WorldRect combined{};
            for(const auto& item:projectedScene.records()) {
                if(item.kind==semantic::ObjectKind::kGroup)continue;
                bool belongs=false;auto parent=item.placement.parent_id;
                for(std::size_t depth=0;parent&&depth<=semanticObjects_.size();++depth) {
                    if(*parent==*scope){belongs=true;break;}
                    const auto* node=semanticObjects_.find(*parent);if(!node)break;
                    parent=node->placement.parent_id;
                }
                if(!belongs)continue;
                auto itemBounds=item.worldBounds;
                auto cursor=std::optional<foundation::ObjectId>(item.objectId);
                for(std::size_t depth=0;cursor&&depth<=semanticObjects_.size();++depth) {
                    if(const auto* preview=transformOverrides_.find(*cursor)) {
                        const auto* original=projectedScene.find(*cursor);semantic::Transform2D inverse{};
                        if(!original || !scene::inverseTransform(original->transform,inverse))return;
                        const auto world=scene::composeTransform(scene::composeTransform(*preview,inverse),item.transform);
                        bool have=false;foundation::WorldRect projected{};
                        for(double x:{static_cast<double>(item.visualBounds.left),static_cast<double>(item.visualBounds.right)})
                          for(double y:{static_cast<double>(item.visualBounds.top),static_cast<double>(item.visualBounds.bottom)}) {
                            const float px=static_cast<float>((world.a*x+world.c*y)+world.tx);
                            const float py=static_cast<float>((world.b*x+world.d*y)+world.ty);
                            const foundation::WorldRect point{px,py,px,py};
                            projected=have?foundation::unionRects(projected,point):point;have=true;
                          }
                        if(!projected.isFiniteAndOrdered())return;
                        itemBounds=projected;break;
                    }
                    const auto* node=semanticObjects_.find(*cursor);if(!node)break;
                    cursor=node->placement.parent_id;
                }
                if(!itemBounds.isFiniteAndOrdered())return;
                combined=haveBounds?foundation::unionRects(combined,itemBounds):itemBounds;haveBounds=true;
            }
            if(!haveBounds)return;
            bounds=combined;
        } else {
            // Empty Group has no invented visual area.
            bool haveBounds=false;
            for(const auto& item:projectedScene.records()) {
                if(item.kind==semantic::ObjectKind::kGroup)continue;
                auto parent=item.placement.parent_id;
                for(std::size_t depth=0;parent&&depth<=semanticObjects_.size();++depth) {
                    if(*parent==*scope){haveBounds=true;break;}
                    const auto* node=semanticObjects_.find(*parent);if(!node)break;
                    parent=node->placement.parent_id;
                }
                if(haveBounds)break;
            }
            if(!haveBounds)return;
        }
        if(!bounds.isFiniteAndOrdered())return;
        const auto v=viewportController_->state();
        const auto map=[&](float x,float y){return render::ScreenPoint{x*v.scale+v.translationX,y*v.scale+v.translationY};};
        overlay.readOnlyOutlines.push_back({{map(bounds.left,bounds.top),map(bounds.right,bounds.top),
            map(bounds.right,bounds.bottom),map(bounds.left,bounds.bottom)},{},true});
    } catch(const std::bad_alloc&) { /* Preserve the existing scene and selection. */ }
}
bool CanvasEditingRuntime::renderAcquisitionOverlay() noexcept {
    if (!surface_.available||!sceneCoordinator_||!runtimeSceneHost_||surface_.logicalWidth<=0||surface_.logicalHeight<=0) {
        selectionView_.reset();return false;
    }
    const auto viewport=viewportController_->state();
    const float zoom=viewport.scale;
    const render::FrameState frame{viewId_,
        render::CameraState{{(surface_.logicalWidth*.5F-viewport.translationX)/zoom,
                             (surface_.logicalHeight*.5F-viewport.translationY)/zoom},zoom,0,
                             render::CameraGeneration{cameraGeneration()}},
        {-1e9F,-1e9F,1e9F,1e9F},
        {surface_.logicalWidth,surface_.logicalHeight,surface_.width,surface_.height,surface_.devicePixelRatio,surface_.displayScale},
        semanticGeneration_.current(),runtimeSceneHost_->revision(),render::SurfaceGeneration{surface_.generation},
        render::MetricsGeneration{surface_.metricsGeneration},render::FrameId{nextCanonicalFrameId()},
        {0,0,surface_.logicalWidth,surface_.logicalHeight}};
    selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    auto& overlay=selectionView_->editingOverlay();
    appendGroupScopeOutline(overlay);
    const auto append=[&](auto ids,auto& outlines) {
        for (auto id:ids) {
            const auto* r=sceneCoordinator_->runtimeScene().find(id);if(!r)continue;
            const auto& b=r->visualBounds;
            const auto* transient=transformOverrides_.find(id);
            const auto& t=transient?*transient:r->transform;
            const auto map=[&](float x,float y) {return render::ScreenPoint{
                static_cast<float>((t.a*x+t.c*y+t.tx)*zoom+viewport.translationX),
                static_cast<float>((t.b*x+t.d*y+t.ty)*zoom+viewport.translationY)};};
            outlines.push_back(render::SelectionOutline{{map(b.left,b.top),map(b.right,b.top),map(b.right,b.bottom),map(b.left,b.bottom)},{},true});
        }
    };
    if (selectedObjectCount() > 1U) {
        const auto bounds = multiSelectionBounds();
        if (bounds && !regionSelection_.dragged()) {
            const bool editable = selectionMode_ && !panTool_ && !regionSelectionActive() &&
                selectionAcquisitionMode_ == runtime::CanvasSelectionMode::kPoint &&
                multiSelectionPermissionAllowed_ && canonicalWriteAdmission() &&
                std::all_of(selection_.selected().begin(), selection_.selected().end(),
                            [&](auto id) { return textWritable(id); });
            const bool rotatable = editable && std::all_of(selection_.selected().begin(), selection_.selected().end(),
                [&](auto id) {
                    const auto* item = pendingObject(id);
                    return item && item->kind != semantic::ObjectKind::kTable &&
                        item->kind != semantic::ObjectKind::kSection && item->kind != semantic::ObjectKind::kConnector;
                });
            const bool rotating = !editingMultiInitial_.empty() && editingHandle_ == render::HandleKind::kRotation;
            (void)overlay.update(render::EditingOverlayInput{
                selection_.primary(), rotating ? editingLocalBounds_ : *bounds,
                rotating ? editingMultiDelta_ : semantic::Transform2D{}, true, false, transformDrag_.active(),
                render::HandleCapabilities{editable, false, rotatable}, {}, {}});
        }
    } else {
        append(selection_.selected(),overlay.readOnlyOutlines);
    }
    append(regionCandidates_,overlay.candidateOutlines);
    if (regionSelection_.active()&&regionSelection_.dragged())
        for (auto p:regionSelection_.outline()) overlay.acquisitionOutline.push_back({static_cast<float>(p.x),static_cast<float>(p.y)});
    ++selectionOverlayUpdates_;return true;
}
RegionSelectionContext CanvasEditingRuntime::regionContext() const noexcept {
    return {selection_.revision(),cameraGeneration(),surface_.generation,surface_.metricsGeneration,
            regionBinding_,selection_.groupScope()};
}
foundation::ObjectId CanvasEditingRuntime::resolveSelectionRoot(foundation::ObjectId id) const {
    if(!semanticObjects_.contains(id)&&pendingObject(id))return id;
    if (const auto* child=semanticObjects_.find(id);child&&child->kind==semantic::ObjectKind::kRichText&&child->placement.parent_id) {
        if (const auto* parent=semanticObjects_.find(*child->placement.parent_id);parent&&parent->kind==semantic::ObjectKind::kSticky)
            id=parent->id;
    }
    return selection_.resolveHit(id,semanticObjects_);
}
foundation::Result<HitTestResult> CanvasEditingRuntime::selectionPointHits(foundation::WorldPoint point) const {
    if (!runtimeSceneHost_ || !historySceneReady() || !sceneCoordinator_ || !viewportController_)
        return foundation::Result<HitTestResult>::failure(
            {foundation::ErrorCode::kInvalidRevision, "Selection requires a coherent published Scene"});
    if (!surface_.width || !surface_.height || surface_.logicalWidth <= 0 || surface_.logicalHeight <= 0)
        return foundation::Result<HitTestResult>::failure(
            {foundation::ErrorCode::kInvalidArgument, "Selection requires a drawable viewport"});
    const auto& camera = viewportController_->state();
    const double sx = static_cast<double>(surface_.width) / surface_.logicalWidth;
    const double sy = static_cast<double>(surface_.height) / surface_.logicalHeight;
    const semantic::Transform2D worldToDevice{camera.scale*sx, 0, 0, camera.scale*sy,
                                              camera.translationX*sx, camera.translationY*sy};
    const float inkTolerance = static_cast<float>(std::hypot(1.0/worldToDevice.a, 1.0/worldToDevice.d));
    auto result = runtimeSceneHost_->hitTest({point, 4, {HitTestKindMask::kAll, true},
                                              std::max<std::size_t>(1, semanticObjects_.size()), inkTolerance});
    if (!result) return result;
    auto& ids = result.value().frontToBack;
    const auto isInk = [](semantic::ObjectKind kind) {
        return kind == semantic::ObjectKind::kVectorStroke || kind == semantic::ObjectKind::kDabStroke;
    };
    std::map<foundation::ObjectId, RuntimeSceneRecord> pending;
    const auto projection = [&](foundation::ObjectId id) -> const RuntimeSceneRecord* {
        const auto it = pending.find(id);
        return it != pending.end() ? &it->second : sceneCoordinator_->runtimeScene().find(id);
    };
    if (pendingLocalEnabled()) {
        bool added = false;
        for (const auto& intent : pendingLocalValue().intents) for (const auto id : intent.objects) {
            if (pending.contains(id)) continue;
            auto record = pendingSceneRecord(id);
            if (!record) continue;
            const auto& r = pending.emplace(id, std::move(*record)).first->second;
            std::erase(ids, id);
            bool hit;
            if (isInk(r.kind)) {
                const auto& b = r.worldBounds;
                hit = point.x >= b.left-inkTolerance && point.x <= b.right+inkTolerance &&
                      point.y >= b.top-inkTolerance && point.y <= b.bottom+inkTolerance;
            } else {
                semantic::Transform2D inv;
                if (!scene::inverseTransform(r.transform, inv)) continue;
                const double x = inv.a*point.x + inv.c*point.y + inv.tx, y = inv.b*point.x + inv.d*point.y + inv.ty;
                const auto& b = r.visualBounds;
                hit = x >= b.left && x <= b.right && y >= b.top && y <= b.bottom;
            }
            if (hit) { ids.push_back(id); added = true; }
        }
        if (added) std::stable_sort(ids.begin(), ids.end(), [&](auto a, auto b) {
            const auto* ra = projection(a);
            const auto* rb = projection(b);
            if (!ra || !rb) return a < b;
            if (isInk(ra->kind) != isInk(rb->kind)) return isInk(ra->kind);
            if (ra->placement.order_key != rb->placement.order_key) return ra->placement.order_key > rb->placement.order_key;
            return a > b;
        });
    }
    const std::array<RegionPoint,4> neighborhood{{{point.x-4,point.y-4},{point.x+4,point.y-4},{point.x+4,point.y+4},{point.x-4,point.y+4}}};
    // Every point-acquisition caller consumes the frontmost selectable object.
    for (const auto id : ids) {
        if (resolveSelectionRoot(id).isZero()) continue;
        const auto* object = pendingObject(id);
        if (!object || isDabStroke(*object)) continue;
        const auto* record = projection(id);
        if (!record) return foundation::Result<HitTestResult>::failure(
            {foundation::ErrorCode::kInvalidRecord, "Selection geometry unavailable"});
#if defined(CANVAS_RENDER_HAS_SKIA)
        const auto* shape = std::get_if<semantic::ShapeContent>(&object->content);
        // Scene already precisely handles triangles. An axis-aligned rectangle
        // keeps its established interior-hit behavior even without a fill.
        const bool shapeNeedsGeometry = interactionModeConfigured_ && shape && shape->shape_kind != 3U &&
            (shape->shape_kind != 1U || record->transform.b != 0.0 || record->transform.c != 0.0);
#endif
        if (isInk(object->kind)) {
            auto command = render::DirectReferenceSource::presentationCommand(*record);
            if (!command) return foundation::Result<HitTestResult>::failure(command.error());
            render::ReferenceTraversalEntry entry{};
            entry.record = *record;
            entry.command = std::move(command.value());
            if (partialEraseFeedbackActive() && !appendPartialEraseMasks(std::span(&entry, 1)))
                return foundation::Result<HitTestResult>::failure({foundation::ErrorCode::kInvalidRecord, "Ink erase feedback unavailable"});
            const auto hit = skiaRenderer_.hitTestInkPoint(entry, point, worldToDevice);
            if (hit == render::SelectionGeometryHit::kMiss) continue;
            if (hit != render::SelectionGeometryHit::kHit) return foundation::Result<HitTestResult>::failure(
                {foundation::ErrorCode::kInvalidRecord, "Ink selection coverage unavailable"});
        } else if (const auto* wire=std::get_if<scene::ConnectorGeometry>(&record->derivedGeometry); wire && wire->showsWarning()) {
            const std::array<foundation::WorldPoint,4> query{{{point.x-4,point.y-4},{point.x+4,point.y-4},
                                                              {point.x+4,point.y+4},{point.x-4,point.y+4}}};
            const auto hit=render::intersectVisibleSelectionGeometry(*record,query,render::SelectionGeometryUse::kPoint);
            if (hit==render::SelectionGeometryHit::kMiss) continue;
            if (hit!=render::SelectionGeometryHit::kHit) return foundation::Result<HitTestResult>::failure(
                {foundation::ErrorCode::kInvalidRecord,"Connector warning geometry unavailable"});
        } else if (
#if defined(CANVAS_RENDER_HAS_SKIA)
                   // Non-Skia hosts retain the pre-existing Scene hit path.
                   shapeNeedsGeometry ||
#endif
                   object->kind == semantic::ObjectKind::kVectorPath ||
                   std::any_of(object->properties.entries.begin(), object->properties.entries.end(),
                               [](const auto& e) { return e.field_id == 0x103U; })) {
            auto world = *object;
            world.transform = record->transform;
            const auto hit = intersectSelectionRegion(world, neighborhood, record);
            if (hit == RegionIntersection::kMiss) continue;
            if (hit != RegionIntersection::kHit) return foundation::Result<HitTestResult>::failure(
                {foundation::ErrorCode::kInvalidRecord, "Shape selection geometry unavailable"});
        }
        ids.assign(1, id);
        return result;
    }
    ids.clear();
    return result;
}
bool CanvasEditingRuntime::enterGroupAtViewPoint(float x,float y) {
    if (interactionMode_ == InteractionMode::kView || !selectionMode_ || selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kPoint ||
        !std::isfinite(x) || !std::isfinite(y)) return false;
    const auto world=viewportController_->viewToContent(x,y);
    const auto hit=selectionPointHits({world.first,world.second});
    if (!hit || hit.value().frontToBack.empty()) return false;
    const auto id=hit.value().frontToBack.front();
    const auto root=resolveSelectionRoot(id);
    const auto* object=semanticObjects_.find(root);
    if (!object || object->kind!=semantic::ObjectKind::kGroup) return false;
    auto after=selection_;
    if (!after.enterGroupScope(root,semanticObjects_)) return false;
    const auto child=after.resolveHit(id,semanticObjects_);
    if (!child.isZero())(void)after.click(child);
    selection_=std::move(after);selectionView_.reset();canonicalPresentationDirty_=true;
    return true;
}
bool CanvasEditingRuntime::publishSelectionAcquisition(std::span<const foundation::ObjectId> acquired,
    SelectionCombineMode mode,std::uint64_t expectedRevision) {
    if (interactionMode_ == InteractionMode::kView || selection_.revision()!=expectedRevision) return false;
    std::vector<foundation::ObjectId> combined;
    if(mode==SelectionCombineMode::kAdd)combined.assign(selection_.selected().begin(),selection_.selected().end());
    combined.insert(combined.end(),acquired.begin(),acquired.end());
    const auto roots=selection_.resolveRoots(combined,semanticObjects_);
    return roots&&selection_.applyAcquisition(*roots,SelectionCombineMode::kReplace,expectedRevision);
}
bool CanvasEditingRuntime::setSelectionAcquisitionMode(runtime::CanvasSelectionMode mode) noexcept {
    if (interactionMode_ == InteractionMode::kView || mode>runtime::CanvasSelectionMode::kFreeform||closed_||imageCropPointer_||
        (interaction_->textSession()&&interaction_->textSession()->read().phase!=runtime::TextPhase::kClosed)) return false;
    if (!setSelectionMode(true)) return false;
    if (selectionAcquisitionMode_!=mode) {
        dispatchRuntime_.cancelAll();
        cancelRegionSelection();
        if (sectionTitleEditor_ && sectionTitleEditor_->mode==runtime::SectionTitleEditorMode::kInline) {
            sectionTitleEditor_.reset();
            markCanonicalPresentationDirty();
        }
    }
    selectionAcquisitionMode_=mode;panTool_=false;textTool_=false;
    canonicalPresentationDirty_=true;return true;
}
void CanvasEditingRuntime::cancelRegionSelection() noexcept {
    pendingRegionSelection_.reset();
    skiaRenderer_.clearCpuLocalSelection();
    // The transient surface contains a full scene. Retire it only after a
    // replacement canonical submission, including invalidation during rendering.
    // Do not clear here: renderSelectionOverlay may run under preview locks.
    if (regionSelection_.active()) transientOverlayHandoffPending_=true;
    regionSelection_.cancel();regionCandidates_.clear();regionUnsupportedKinds_.clear();
    regionQueryStatus_=runtime::SelectionQueryStatus::kCancelled;
    ++regionBinding_;canonicalPresentationDirty_=true;
}
CanvasEditingRuntime::RegionQueryResult CanvasEditingRuntime::querySelectionRegion(
    std::span<const RegionPoint> points) const {
    using Status=runtime::SelectionQueryStatus;
    RegionQueryResult result;
    if (!runtimeSceneHost_||!sceneCoordinator_||!historySceneReady()) {result.status=Status::kStale;return result;}
    if (!validSelectionPolygon(points)) {result.status=Status::kInvalid;return result;}
    std::vector<RegionPoint> world;world.reserve(points.size());
    foundation::WorldRect bounds{std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),
        std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest()};
    for (auto p:points) {
        const auto w=viewportController_->viewToContent(static_cast<float>(p.x),static_cast<float>(p.y));
        if (!std::isfinite(w.first)||!std::isfinite(w.second)) {result.status=Status::kInvalid;return result;}
        world.push_back({w.first,w.second});bounds.left=std::min(bounds.left,w.first);bounds.top=std::min(bounds.top,w.second);
        bounds.right=std::max(bounds.right,w.first);bounds.bottom=std::max(bounds.bottom,w.second);
    }
    const auto queried=runtimeSceneHost_->query({bounds});
    if (!queried) return result;
    const auto& projected=sceneCoordinator_->runtimeScene();
    const auto generation=semanticGeneration_.current();
    if (runtimeSceneHost_->semanticGeneration()!=generation||projected.generation()!=generation) {result.status=Status::kStale;return result;}
    const auto read=runtimeSceneHost_->read();
    result.status=Status::kComplete;
    std::vector<foundation::ObjectId> sectionBackgrounds;
    // Missing text metrics imply unknown extent, so the spatial index cannot
    // prove NoHit. Keep this explicitly incomplete until the font/layout arrives.
    for(const auto& r:projected.records()) {
        if(r.kind!=semantic::ObjectKind::kRichText||(r.textLayout&&!r.textLayout->lines.empty()&&r.textLayout->diagnostics.empty())||
            !textWritable(r.objectId)||resolveSelectionRoot(r.objectId).isZero())continue;
        if(r.placement.parent_id)if(const auto* parent=semanticObjects_.find(*r.placement.parent_id);
            parent&&parent->kind==semantic::ObjectKind::kSticky)continue;
        const auto* text=std::get_if<semantic::RichTextContent>(&r.content.get());if(!text){result.status=Status::kFailed;return result;}
        const bool hasText=std::any_of(text->document.paragraphs.begin(),text->document.paragraphs.end(),[](const auto& paragraph){
            return std::any_of(paragraph.runs.begin(),paragraph.runs.end(),[](const auto& run){return !run.text.empty();});
        });
        if(hasText) {
            result.publishable=false;
            result.status=Status::kPartial;
            const auto kind=static_cast<std::uint32_t>(r.kind);
            if(std::find(result.unsupportedKinds.begin(),result.unsupportedKinds.end(),kind)==result.unsupportedKinds.end())result.unsupportedKinds.push_back(kind);
        }
    }
    const bool rectangle=selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kFreeform &&
        world.size()==4 && world[0].x==world[3].x && world[1].x==world[2].x &&
        world[0].y==world[1].y && world[2].y==world[3].y;
    for (auto it=queried.value().backToFront.rbegin();it!=queried.value().backToFront.rend();++it) {
        const auto* record=read.find(*it);
        if (!record) {result.status=Status::kStale;return result;}
        const auto flags=static_cast<std::uint32_t>(record->flags);
        if ((flags&static_cast<std::uint32_t>(SceneRecordFlags::kVisible))==0||
            (flags&static_cast<std::uint32_t>(SceneRecordFlags::kLocked))!=0) continue;
        auto id=*it;
        const auto* canonical=semanticObjects_.find(id);
        if (!canonical) {result.status=Status::kStale;return result;}
        if (canonical->kind==semantic::ObjectKind::kRichText&&canonical->placement.parent_id) {
            if (const auto* parent=semanticObjects_.find(*canonical->placement.parent_id);parent&&parent->kind==semantic::ObjectKind::kSticky) {
                canonical=parent;id=parent->id;
            }
        }
        const auto root=resolveSelectionRoot(id);
        if (root.isZero()) continue;
        const auto* projection=projected.find(id);
        if (!projection) {result.status=Status::kStale;return result;}
        RegionIntersection intersection=RegionIntersection::kInvalid;
        const auto& box=projection->worldBounds;
        if (rectangle && canonical->kind==semantic::ObjectKind::kShape &&
            (!projection->textLayout || projection->textLayout->diagnostics.empty()) &&
            box.left>bounds.left && box.right<bounds.right && box.top>bounds.top && box.bottom<bounds.bottom &&
            box.left<box.right && box.top<box.bottom &&
            hasSolidSelectionInterior(*canonical,projection->transform)) {
            intersection=RegionIntersection::kHit;
        } else if (isDabStroke(*canonical)) {
            intersection=RegionIntersection::kUnsupported;
        } else if(canonical->kind==semantic::ObjectKind::kVectorStroke&&
           std::holds_alternative<semantic::CompactStrokeContent>(projection->content.get())){
            std::vector<foundation::WorldPoint> query;query.reserve(world.size());
            for(const auto p:world)query.push_back({float(p.x),float(p.y)});
            bool pending=false;
            const auto hit=skiaRenderer_.intersectSelectionGeometry(*projection,query,&pending);
            if(pending){result.pending=true;result.publishable=false;continue;}
            switch(hit){
            case render::SelectionGeometryHit::kHit:intersection=RegionIntersection::kHit;break;
            case render::SelectionGeometryHit::kMiss:intersection=RegionIntersection::kMiss;break;
            case render::SelectionGeometryHit::kUnsupported:intersection=RegionIntersection::kUnsupported;break;
            case render::SelectionGeometryHit::kInvalid:intersection=RegionIntersection::kInvalid;break;
            }
        }else{
            auto object=*canonical;object.transform=projection->transform;
            intersection=intersectSelectionRegion(object,world,projection);
        }
        if (intersection==RegionIntersection::kInvalid) {result.status=Status::kFailed;return result;}
        if (intersection==RegionIntersection::kUnsupported) {
            // Only intentionally unsupported brush coverage may be skipped.
            // Missing layout/routes/resources still preserve the old selection.
            const bool brush=canonical->kind==semantic::ObjectKind::kDabStroke ||
                (canonical->kind==semantic::ObjectKind::kVectorStroke&&
                 std::holds_alternative<semantic::CompactStrokeContent>(canonical->content));
            result.publishable&=brush;
            result.status=Status::kPartial;
            const auto kind=static_cast<std::uint32_t>(canonical->kind);
            if (std::find(result.unsupportedKinds.begin(),result.unsupportedKinds.end(),kind)==result.unsupportedKinds.end())
                result.unsupportedKinds.push_back(kind);
        } else if(intersection==RegionIntersection::kHit) {
            bool sectionBackground=false;
            if(canonical->kind==semantic::ObjectKind::kSection){
                auto section=*canonical;section.transform=projection->transform;
                sectionBackground=selectionRegionInsideSection(section,world);
            }
            auto& targets=sectionBackground?sectionBackgrounds:result.roots;
            // resolveRoots already deduplicates while preserving front-to-back order.
            targets.push_back(root);
        }
    }
    if(result.roots.empty())result.roots=std::move(sectionBackgrounds);
    auto roots=selection_.resolveRoots(result.roots,semanticObjects_);
    if(!roots){result.status=Status::kStale;return result;}
    result.roots=std::move(*roots);
    if (read.revision()!=queried.value().revision||runtimeSceneHost_->revision()!=read.revision()||semanticGeneration_.current()!=generation)
        result.status=Status::kStale;
    return result;
}
bool CanvasEditingRuntime::regionSelectionPointer(const input::PointerSample& sample) noexcept {
    using Status=runtime::SelectionQueryStatus;
    if (sample.phase==input::PointerPhase::kDown) {
        pendingRegionSelection_.reset();skiaRenderer_.clearCpuLocalSelection();
        if (regionSelection_.active()) return true;
        const auto kind=selectionAcquisitionMode_==runtime::CanvasSelectionMode::kFreeform?RegionSelectionKind::kFreeform:
            selectionAcquisitionMode_==runtime::CanvasSelectionMode::kRectangle?RegionSelectionKind::kRectangle:RegionSelectionKind::kPendingRectangle;
        regionCandidates_.clear();regionUnsupportedKinds_.clear();regionQueryStatus_=Status::kIdle;
        return regionSelection_.begin(sample,kind,regionContext(),selection_.selected());
    }
    if (!regionSelection_.active()||sample.key!=regionSelection_.key()) return true;
    if (sample.phase==input::PointerPhase::kCancel) {cancelRegionSelection();(void)clearTransientOverlay();return true;}
    if (regionSelection_.context()!=regionContext()) {cancelRegionSelection();regionQueryStatus_=Status::kStale;return true;}
    if (sample.phase==input::PointerPhase::kUp) {
        const auto result=regionSelection_.finish(sample);
        if (result.status==RegionFinishStatus::kIgnored) return true;
        regionCandidates_.clear();regionUnsupportedKinds_.clear();
        if (result.status==RegionFinishStatus::kReady) {
            const auto query=querySelectionRegion(result.points);regionQueryStatus_=query.status;regionUnsupportedKinds_=query.unsupportedKinds;
            if(query.pending)pendingRegionSelection_=result;
            if (query.publishable&&(query.status==Status::kComplete||query.status==Status::kPartial)) {
                if(publishSelectionAcquisition(query.roots,result.combine,result.context.selectionRevision))snapGuides_.clear();
                else regionQueryStatus_=Status::kStale;
            }
        } else if (result.status==RegionFinishStatus::kClick) {
            regionQueryStatus_=publishSelectionAcquisition({},result.combine,result.context.selectionRevision)?Status::kComplete:Status::kStale;
        } else regionQueryStatus_=Status::kInvalid;
        canonicalPresentationDirty_=true;(void)clearTransientOverlay();(void)renderSelectionOverlay();return true;
    }
    if (!regionSelection_.update(sample)) {
        // Overflow/invalid coordinates may already have cancelled the leaf session.
        transientOverlayHandoffPending_=true;cancelRegionSelection();regionQueryStatus_=Status::kInvalid;return true;
    }
    if (regionSelection_.dragged()) {
        const auto query=querySelectionRegion(regionSelection_.outline());regionCandidates_=query.roots;
        regionUnsupportedKinds_=query.unsupportedKinds;regionQueryStatus_=query.status;
    }
    canonicalPresentationDirty_=true;(void)renderSelectionOverlay();(void)presentTransientOverlayFrame(nextCanonicalFrameId());return true;
}
void CanvasEditingRuntime::servicePendingRegionSelection()noexcept{
    if(!pendingRegionSelection_)return;
    try{
        const auto& result=*pendingRegionSelection_;
        if(result.context!=regionContext()){pendingRegionSelection_.reset();skiaRenderer_.clearCpuLocalSelection();regionQueryStatus_=runtime::SelectionQueryStatus::kStale;return;}
        const auto query=querySelectionRegion(result.points);
        if(query.pending){canonicalPresentationDirty_=true;return;}
        regionQueryStatus_=query.status;regionUnsupportedKinds_=query.unsupportedKinds;
        if(query.publishable&&(query.status==runtime::SelectionQueryStatus::kComplete||query.status==runtime::SelectionQueryStatus::kPartial))
            if(!publishSelectionAcquisition(query.roots,result.combine,result.context.selectionRevision))regionQueryStatus_=runtime::SelectionQueryStatus::kStale;
        pendingRegionSelection_.reset();skiaRenderer_.clearCpuLocalSelection();canonicalPresentationDirty_=true;
    }catch(const std::bad_alloc&){canonicalPresentationDirty_=true;}
}
bool CanvasEditingRuntime::acquisitionPointer(const input::PointerSample& sample) noexcept {
    if (sample.predicted) return true;
    const bool touch=sample.capabilities.tool==input::PointerTool::kFinger;
    // Wait for the existing contact coordinator to resolve touch intent. Publishing
    // a new root on the first Down would lose the prior selection on pinch/pan.
    if (pendingPointTouch_ && pendingPointTouch_->down.key==sample.key &&
        sample.phase!=input::PointerPhase::kDown) {
        if (sample.phase==input::PointerPhase::kCancel) {
            pendingPointTouch_.reset();
            return true;
        }
        if (sample.phase==input::PointerPhase::kMove &&
            coordinator_->disposition(sample.key)==ContactDisposition::kPending) return true;
        const auto pending=*pendingPointTouch_;
        pendingPointTouch_.reset();
        if (pending.context!=regionContext() || pending.generation!=semanticGeneration_.current().value() ||
            selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kPoint) return true;
        // Dispatch already owns the session. Replay the original hit position
        // before applying the first drag delta or finishing a single tap.
        if (!resolvedAcquisitionPointer(pending.down)) return false;
    } else if (touch && sample.phase==input::PointerPhase::kDown &&
               selectionAcquisitionMode_==runtime::CanvasSelectionMode::kPoint &&
               coordinator_->disposition(sample.key)==ContactDisposition::kPending) {
        pendingPointTouch_=PendingPointTouch{sample,regionContext(),semanticGeneration_.current().value()};
        return true;
    }
    return resolvedAcquisitionPointer(sample);
}

bool CanvasEditingRuntime::resolvedAcquisitionPointer(const input::PointerSample& sample) noexcept {
    const bool touch=sample.capabilities.tool==input::PointerTool::kFinger;
    if (acquisitionClickPointers_.contains(sample.key)) {
        if (sample.phase==input::PointerPhase::kUp||sample.phase==input::PointerPhase::kCancel) acquisitionClickPointers_.erase(sample.key);
        return true;
    }
    if (!editingAllowed()) {
        if (regionSelection_.active()) return regionSelectionPointer(sample);
        if (sample.phase != input::PointerPhase::kDown) return true;
        if (selectionAcquisitionMode_ != runtime::CanvasSelectionMode::kPoint)
            return regionSelectionPointer(sample);
        const auto world = viewportController_->viewToContent(sample.x, sample.y);
        const auto hit = selectionPointHits({world.first, world.second});
        if (!hit) return true;
        if (hit.value().frontToBack.empty()) return regionSelectionPointer(sample);
        const auto root = resolveSelectionRoot(hit.value().frontToBack.front());
        if (!root.isZero()) {
            const std::array roots{root};
            (void)publishSelectionAcquisition(roots, input::hasShift(sample.modifiers)
                ? SelectionCombineMode::kAdd : SelectionCombineMode::kReplace, selection_.revision());
        }
        acquisitionClickPointers_.insert(sample.key);
        canonicalPresentationDirty_=true;
        (void)renderSelectionOverlay();
        return true;
    }
    if (connectorEndpointPointer(sample)) return true;
    if (regionSelection_.active()) return regionSelectionPointer(sample);
    if (sample.phase!=input::PointerPhase::kDown) {
        const bool clickOnly = sample.phase == input::PointerPhase::kUp && pendingMultiClick_ &&
            editingPointer_ == sample.key && !editingMultiInitial_.empty() &&
            std::abs(viewportController_->viewToContent(sample.x,sample.y).first-editingDownWorld_.x)<1e-6 &&
            std::abs(viewportController_->viewToContent(sample.x,sample.y).second-editingDownWorld_.y)<1e-6;
        const auto root = pendingMultiClick_;
        const bool accepted = selectionPointer(sample.key,sample.phase,sample.x,sample.y,std::nullopt,touch);
        if (sample.phase==input::PointerPhase::kUp||sample.phase==input::PointerPhase::kCancel) {
            pendingMultiClick_.reset();
            if (clickOnly && root) {
                const std::span<const foundation::ObjectId> roots(&*root, root->isZero() ? 0U : 1U);
                (void)publishSelectionAcquisition(roots,SelectionCombineMode::kReplace,selection_.revision());
                canonicalPresentationDirty_=true;(void)renderSelectionOverlay();
            }
        }
        return accepted;
    }
    if (selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kPoint) return regionSelectionPointer(sample);
    // Point mode keeps the existing handle/port owner priority.
    (void)renderSelectionOverlay();
    if (const auto* overlay=selectionOverlay()) {
        if (overlay->hitTest({sample.x,sample.y})!=render::HandleKind::kNone)
            return selectionPointer(sample.key,sample.phase,sample.x,sample.y,std::nullopt,touch);
        for (const auto& p:overlay->attachmentPoints())
            if (std::hypot(p.center.x-sample.x,p.center.y-sample.y)<=16)
                return selectionPointer(sample.key,sample.phase,sample.x,sample.y,std::nullopt,touch);
    }
    const auto w=viewportController_->viewToContent(sample.x,sample.y);
    const auto hit=selectionPointHits({w.first,w.second});
    if (!hit) {regionQueryStatus_=runtime::SelectionQueryStatus::kFailed;return true;}
    const auto root = hit.value().frontToBack.empty() ? foundation::ObjectId{}
        : resolveSelectionRoot(hit.value().frontToBack.front());
    // Defer the click until Up. Dragging a gap (even over another object)
    // belongs to the existing selection, while a plain blank tap clears it.
    const auto* overlay = selectionOverlay();
    const auto insideFrame = [&] {
        if (!overlay || !overlay->selectionOutline().visible) return false;
        const auto& p = overlay->selectionOutline().corners;
        bool positive = false, negative = false;
        for (std::size_t i = 0; i < p.size(); ++i) {
            const auto& a = p[i];
            const auto& b = p[(i + 1) % p.size()];
            const auto cross = (b.x-a.x)*(sample.y-a.y) - (b.y-a.y)*(sample.x-a.x);
            positive |= cross > 0;
            negative |= cross < 0;
        }
        return positive != negative;
    };
    if (!input::hasShift(sample.modifiers) && selection_.selected().size()>1) {
        if (insideFrame() || (!root.isZero() &&
            std::find(selection_.selected().begin(),selection_.selected().end(),root)!=selection_.selected().end())) {
            pendingMultiClick_=root;
            if (!selectionPointer(sample.key,sample.phase,sample.x,sample.y,root,touch)) {
                pendingMultiClick_.reset();acquisitionClickPointers_.insert(sample.key);
            }
            return true;
        }
    }
    if (hit.value().frontToBack.empty()) {
        const auto* selected = pendingObject(selection_.primary());
        if (!input::hasShift(sample.modifiers) && selected &&
            selected->kind == semantic::ObjectKind::kGroup && insideFrame())
            return selectionPointer(sample.key,sample.phase,sample.x,sample.y,selection_.primary(),touch);
        return regionSelectionPointer(sample);
    }
    if (input::hasShift(sample.modifiers)||selection_.selected().size()>1) {
        if (!root.isZero()) {
            const std::array roots{root};
            (void)publishSelectionAcquisition(roots,input::hasShift(sample.modifiers)?SelectionCombineMode::kAdd:SelectionCombineMode::kReplace,selection_.revision());
        }
        acquisitionClickPointers_.insert(sample.key);canonicalPresentationDirty_=true;(void)renderSelectionOverlay();return true;
    }
    return selectionPointer(sample.key,sample.phase,sample.x,sample.y,root,touch);
}
} // namespace canvas::interaction
