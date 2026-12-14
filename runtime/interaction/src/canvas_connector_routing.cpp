#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/semantic/connector_validation.hpp"
#include <algorithm>
namespace canvas::interaction {
struct CanvasEditingRuntime::ConnectorPreviewRouting {
    std::uint64_t generation=0, appearanceRevision=0;
    semantic::ObjectId selected{};
    std::optional<semantic::Transform2D> transform;
    std::vector<std::pair<semantic::ObjectId, semantic::Transform2D>> transforms;
    std::optional<semantic::ObjectRecord> creation, sibling;
    std::vector<semantic::ObjectRecord> projected;
    const std::vector<semantic::ObjectRecord>* source = nullptr;
    scene::ConnectorRouteJob::Overrides overrides;
    const semantic::ObjectRecord& resolve(const semantic::ObjectRecord& record) const {
        const auto it = overrides.find(record.id);
        return it == overrides.end() ? record : it->second;
    }
    std::vector<const semantic::ObjectRecord*> queue;
    std::size_t cursor=0;
    std::unique_ptr<scene::ConnectorRouteJob> job;
    std::unordered_map<semantic::ObjectId,scene::ConnectorGeometry,foundation::ObjectIdHash> results;
};
bool CanvasEditingRuntime::connectorPreviewRoutingPending() const noexcept {
    return (endpointDrag_ && endpointDrag_->job) || (connectorPreviewRouting_&&connectorPreviewRouting_->cursor<connectorPreviewRouting_->queue.size());
}
bool CanvasEditingRuntime::connectorFollowsTransformPreview(const semantic::ObjectRecord& record) const noexcept {
    const auto* connector = std::get_if<semantic::ConnectorContent>(&record.content);
    if (!connector) return false;
    const auto moves = [&](semantic::ObjectId id) {
        for (std::size_t depth = 0; depth < semanticObjects_.size(); ++depth) {
            if (transformOverrides_.find(id)) return true;
            const auto* object = semanticObjects_.find(id);
            if (!object || !object->placement.parent_id) return false;
            id = *object->placement.parent_id;
        }
        return false;
    };
    const auto targetMoves = [&](const semantic::ConnectorEndpoint& endpoint) {
        const auto* attached = std::get_if<semantic::AttachedEndpoint>(&endpoint.value);
        return attached && moves(attached->target_object_id);
    };
    return moves(record.id) || targetMoves(connector->start) || targetMoves(connector->end);
}
scene::ConnectorGeometry CanvasEditingRuntime::previewConnectorGeometry(const semantic::ObjectRecord& record) {
    const auto* transform=transformOverrides_.find(selection_.primary());
    std::vector<std::pair<semantic::ObjectId, semantic::Transform2D>> transforms;
    if (!editingMultiInitial_.empty()) {
        for (const auto& [id, initial] : editingMultiInitial_) {
            (void)initial;
            if (const auto* current = transformOverrides_.find(id)) transforms.emplace_back(id, *current);
        }
    } else if (transform) transforms.emplace_back(selection_.primary(), *transform);
    std::optional<semantic::ObjectRecord> creation, sibling;
    if(creationActive()&&creationPreview().valid&&creationPreview().record.kind==semantic::ObjectKind::kConnector)
        creation=creationPreview().record;
    if(creation)if(const auto* target=quickConnectorSibling()){
        const auto start=*creations_.at(latestCreationPointer_).startAttachment();
        const auto port=std::get<semantic::StablePortAnchor>(start.anchor).port_id;
        sibling=*target;
        std::get<semantic::ConnectorContent>(creation->content).end.value=semantic::AttachedEndpoint{
            target->id,semantic::StablePortAnchor{siblingAttachmentPort(start.target_object_id,port)}};
    }
    const std::optional<semantic::Transform2D> current=transform?std::optional(*transform):std::nullopt;
    const auto appearanceRevision = appearanceSession_ && appearanceSession_->routingChanged ? appearancePreviewRevision_ : 0;
    if(!connectorPreviewRouting_||connectorPreviewRouting_->generation!=semanticGeneration_.current().value()||
       connectorPreviewRouting_->appearanceRevision!=appearanceRevision||
       connectorPreviewRouting_->selected!=selection_.primary()||connectorPreviewRouting_->transform!=current||
       connectorPreviewRouting_->transforms!=transforms||connectorPreviewRouting_->creation!=creation||connectorPreviewRouting_->sibling!=sibling) {
        auto next=std::make_shared<ConnectorPreviewRouting>();next->generation=semanticGeneration_.current().value();
        next->appearanceRevision=appearanceRevision;
        next->selected=selection_.primary();next->transform=current;next->transforms=transforms;next->creation=creation;next->sibling=sibling;
        // Moving independent roots does not change hierarchy or obstacle order. Borrow the
        // committed world projection for this generation; only moved routing inputs differ.
        // Group/hierarchy moves use the same full projection as creation/appearance previews.
        const auto movedRoot = [&](semantic::ObjectId id) {
            return std::find_if(transforms.begin(), transforms.end(), [&](const auto& t) { return t.first == id; });
        };
        // An idle generation can omit the routing source. Build the borrowed
        // input on demand before a later drag asks for it.
        if (!creation && !appearanceSession_ && !transforms.empty() &&
            connectorRoutingGeneration_ == next->generation &&
            connectorRoutingSource_.empty())
            connectorRoutingSource_ = scene::projectWorldObjects(semanticObjects_.allObjects());
        const bool independentDrag = !creation && !appearanceSession_ && !transforms.empty() &&
            connectorRoutingGeneration_ == next->generation &&
            std::none_of(connectorRoutingSource_.begin(), connectorRoutingSource_.end(), [&](const auto& object) {
                return object.placement.parent_id &&
                    (movedRoot(object.id) != transforms.end() || movedRoot(*object.placement.parent_id) != transforms.end());
            });
        if (independentDrag) {
            next->source = &connectorRoutingSource_;
            for (const auto& [id, pose] : transforms) {
                const auto* original = semanticObjects_.find(id);
                if (original && (original->kind == semantic::ObjectKind::kConnector ||
                                 semantic::isConnectableObjectKind(original->kind, original->kind_version))) {
                    auto& moved = next->overrides.emplace(id, *original).first->second;
                    moved.transform = pose;
                }
            }
        } else {
            next->projected=semanticObjects_.allObjects();
            for(auto& object:next->projected) {
                const auto found=std::find_if(transforms.begin(),transforms.end(),[&](const auto& item){return item.first==object.id;});
                if(found==transforms.end())continue;
                semantic::Transform2D inverseParent{};
                if(object.placement.parent_id) {
                    const auto* parent=sceneCoordinator_->runtimeScene().find(*object.placement.parent_id);
                    if(!parent||!scene::inverseTransform(parent->transform,inverseParent))continue;
                }
                object.transform=scene::composeTransform(inverseParent,found->second);
            }
            if(appearanceSession_)for(auto& object:next->projected)
                for(const auto& preview:appearanceSession_->after)if(object.id==preview.id)object.properties=preview.properties;
            if(sibling)next->projected.push_back(*sibling);
            next->projected=scene::projectWorldObjects(next->projected);
            next->source = &next->projected;
        }
        if(creation)next->queue.push_back(&*next->creation);
        else for(const auto& object:*next->source) {
            if(const auto* c=std::get_if<semantic::ConnectorContent>(&object.content);
               c && c->routing == semantic::ConnectorRouting::kOrthogonal &&
               (!transformDrag_.active() || connectorFollowsTransformPreview(object)))
                next->queue.push_back(&next->resolve(object));
        }
        if(connectorPreviewRouting_&&connectorPreviewRouting_->job)connectorPreviewRouting_->job->cancel();
        connectorPreviewRouting_=std::move(next);
    }
    const auto found=connectorPreviewRouting_->results.find(record.id);
    if(found!=connectorPreviewRouting_->results.end())return found->second;
    const auto& preview = *connectorPreviewRouting_;
    const auto* connector = creation && creation->id == record.id ? &*creation : &record;
    for (const auto& world : *preview.source)
        if (world.id == record.id) { connector = &preview.resolve(world); break; }
    scene::ConnectorRouteJob job(*connector, *preview.source, preview.overrides.empty() ? nullptr : &preview.overrides);
    auto route = scene::connectorDisplayRoute(*connector, job.geometry(true));
    if(route.status!=runtime::ConnectorRouteStatus::kPending)
        connectorPreviewRouting_->results.emplace(record.id,route);
    return route;
}
unsigned CanvasEditingRuntime::serviceConnectorPreviewRouting(unsigned quanta) {
    if(!transformDrag_.active()&&!creationActive()&&(!appearanceSession_||!appearanceSession_->routingChanged)) {connectorPreviewRouting_.reset();return 0;}
    if(!connectorPreviewRouting_)return 0;
    auto& preview=*connectorPreviewRouting_;
    unsigned used=0;
    while(used<quanta&&preview.cursor<preview.queue.size()) {
        const auto& object=*preview.queue[preview.cursor];
        if(preview.results.contains(object.id)) {++preview.cursor;continue;}
        if(!preview.job)preview.job=std::make_unique<scene::ConnectorRouteJob>(object, *preview.source,
            preview.overrides.empty() ? nullptr : &preview.overrides);
        ++used;
        if(preview.job->advance()==runtime::ConnectorRouteStatus::kPending)continue;
        preview.results[object.id]=scene::connectorDisplayRoute(object,preview.job->result());preview.job.reset();++preview.cursor;
        canonicalPresentationDirty_=true;transientOverlayDirty_=true;
    }
    return used;
}
void CanvasEditingRuntime::cancelConnectorRouting() noexcept {
    if(connectorPreviewRouting_&&connectorPreviewRouting_->job)connectorPreviewRouting_->job->cancel();
    connectorPreviewRouting_.reset();
    if(connectorRoutingJob_) connectorRoutingJob_->cancel();
    connectorRoutingJob_.reset();connectorRoutingSource_.clear();connectorRoutingQueue_.clear();
    connectorRoutingCursor_=0;connectorRoutingPending_=false;
    connectorRoutingGeneration_=std::numeric_limits<std::uint64_t>::max();
}
bool CanvasEditingRuntime::serviceConnectorRouting() noexcept {
    if(closed_||std::this_thread::get_id()!=ownerThread_||publicationCallbackActive_)return false;
    const auto generation=semanticGeneration_.current();
    if(connectorRoutingGeneration_!=generation.value()) {
        cancelConnectorRouting();
        const auto orthogonal = [](const auto& content) {
            const auto* link = std::get_if<semantic::ConnectorContent>(&content);
            return link && link->routing == semantic::ConnectorRouting::kOrthogonal;
        };
        const auto* projection = sceneCoordinator_ ? &sceneCoordinator_->runtimeScene() : nullptr;
        const auto records = projection ? projection->records() : scene::SharedVectorView<RuntimeSceneRecord>{};
        const bool current = projection && projection->generation() == generation &&
                             records.size() == semanticObjects_.size();
        if (!current) {
            // A stale projection cannot establish route status or world poses.
            connectorRoutingSource_=scene::projectWorldObjects(semanticObjects_.allObjects());
            for (std::size_t i=0;i<connectorRoutingSource_.size();++i)
                if (orthogonal(connectorRoutingSource_[i].content)) connectorRoutingQueue_.push_back(i);
        } else if (std::any_of(records.begin(), records.end(), [&](const auto& r) {
            return r.kind == semantic::ObjectKind::kConnector && orthogonal(r.content.get());
        })) {
            // A subsequent drag borrows the committed input even when every
            // route is ready. Reuse the projected transforms and inherited
            // properties instead of reading and projecting the document again.
            // Retain containers for the independent-drag hierarchy check.
            const auto relevant = [](const auto& r) {
                using Kind = semantic::ObjectKind;
                return r.kind == Kind::kConnector || r.kind == Kind::kGroup || r.kind == Kind::kSection ||
                       semantic::isConnectableObjectKind(r.kind, r.kindVersion);
            };
            connectorRoutingSource_.reserve(std::count_if(records.begin(), records.end(), relevant));
            for (const auto& r : records) {
                if (!relevant(r)) continue;
                if (r.kind == semantic::ObjectKind::kConnector && orthogonal(r.content.get())) {
                    const auto* geometry = std::get_if<scene::ConnectorGeometry>(&r.derivedGeometry);
                    if (!geometry || geometry->status == runtime::ConnectorRouteStatus::kPending)
                        connectorRoutingQueue_.push_back(connectorRoutingSource_.size());
                }
                connectorRoutingSource_.push_back({r.objectId, r.kind, r.kindVersion, r.placement,
                                                   r.transform, r.properties, r.content.get(), {}});
            }
        }
        connectorRoutingGeneration_=generation.value();
    }
    std::vector<std::pair<semantic::ObjectId,scene::ConnectorGeometry>> completed;
    // One live search arena, at most four quanta per owner opportunity. The
    // immutable source snapshot survives each yield; a new generation cancels
    // it before any further work or publication. Failed jobs never self-retry.
    serviceEndpointRoute();
    const unsigned previewQuanta=serviceConnectorPreviewRouting(2);
    for(unsigned quantum=previewQuanta;quantum<4&&connectorRoutingCursor_<connectorRoutingQueue_.size();++quantum) {
        const auto& object=connectorRoutingSource_[connectorRoutingQueue_[connectorRoutingCursor_]];
        if(!connectorRoutingJob_)connectorRoutingJob_=std::make_unique<scene::ConnectorRouteJob>(object,connectorRoutingSource_);
        if(connectorRoutingJob_->advance()==runtime::ConnectorRouteStatus::kPending)continue;
        completed.emplace_back(object.id,scene::connectorDisplayRoute(object,connectorRoutingJob_->result()));
        connectorRoutingJob_.reset();++connectorRoutingCursor_;
    }
    connectorRoutingPending_=connectorRoutingCursor_<connectorRoutingQueue_.size();
    if(!completed.empty()) {
        const auto publication = sceneCoordinator_->publishConnectorRoutes(completed, generation);
        if (!publication) {
            connectorRoutingCursor_-=completed.size();connectorRoutingPending_=true;
            return false;
        }
        if (publication.value().apply.beforeRevision != publication.value().apply.afterRevision)
            canonicalPresentationDirty_ = true;
    }
    return true;
}
}
