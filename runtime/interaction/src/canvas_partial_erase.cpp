#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/render/selection_region_geometry.hpp"
#include "canvas/render/material_erase_hit.hpp"
#include "partial_erase_geometry.hpp"
#include "erase_sweep_projection.hpp"
#include "cpu_pending_erase_state.hpp"
#include <algorithm>
#include <bit>
#include <unordered_map>
#if defined(AXIOM_ENABLE_FRAME_TIMING)
#include <cstdio>
#endif

namespace canvas::interaction {
// A conservative bounds hit is safe for a clipped mask, but could delete
// untouched textured ink. Use the object eraser's visible material query.
bool CanvasEditingRuntime::palmMaterialHit(const RuntimeSceneRecord& record,
    std::span<const foundation::WorldPoint> trace, double radius) const noexcept {
#if defined(CANVAS_RENDER_HAS_SKIA)
    if (!viewportController_ || surface_.logicalWidth<=0 || surface_.logicalHeight<=0) return false;
    const auto& camera=viewportController_->state();
    const double sx=double(surface_.width)/surface_.logicalWidth;
    const double sy=double(surface_.height)/surface_.logicalHeight;
    const semantic::Transform2D device{camera.scale*sx,0,0,camera.scale*sy,camera.translationX*sx,camera.translationY*sy};
    for (const auto point:trace)
        if (render::internal::materialEraseHit(record,point,radius,device)==render::SelectionGeometryHit::kHit)
            return true;
#else
    (void)record;(void)trace;(void)radius;
#endif
    return false;
}

std::optional<std::vector<semantic::EraseMaskAddItem>> CanvasEditingRuntime::partialEraseTargets(
    std::span<const foundation::WorldPoint> trace, double radius, bool exactHit, bool rejectReadOnly, bool* locked,
    const std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash>* eligible, bool objectErase,
    std::span<const foundation::ObjectId> queried) const {
    std::vector<semantic::EraseMaskAddItem> result;
    if (trace.empty() || !sceneCoordinator_) return result;
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::exact_prepare,true,semanticGeneration_.current().value(),sceneCoordinator_->runtimeScene().generation().value(),sceneRevision(),cameraGeneration(),surface_.generation,surface_.metricsGeneration,trace.size(),exactHit);
    double left=trace.front().x,right=left,top=trace.front().y,bottom=top;
    for(const auto& p:trace){left=std::min(left,double(p.x));right=std::max(right,double(p.x));top=std::min(top,double(p.y));bottom=std::max(bottom,double(p.y));}
    if(!runtimeSceneHost_)return std::nullopt;
    std::vector<foundation::ObjectId> owned;
    if (queried.empty()) {
        auto candidates=runtimeSceneHost_->query(canvas::SceneQuery{{float(left-radius),float(top-radius),float(right+radius),float(bottom+radius)}});
        if(!candidates)return std::nullopt;
        owned = std::move(candidates.value().backToFront);
        queried = owned;
    }
    const auto cohort=skiaRenderer_.exactQueryCohort(exactHit);
    const EraseSweepProjection projection(trace, radius, exactHit ? queried.size() : 0);
    for(const auto id:queried) {
        if(eligible && !eligible->contains(id))continue;
        const auto* found=sceneCoordinator_->runtimeScene().find(id);if(!found)return std::nullopt;
        const auto& record=*found;
        if(record.kind!=semantic::ObjectKind::kVectorStroke && record.kind!=semantic::ObjectKind::kDabStroke)continue;
        const bool writable=textWritable(record.objectId);
        if(!writable && !rejectReadOnly) {
            if (locked) *locked = true;
            continue;
        }
        const auto& b=record.worldBounds;
        if(b.right<left-radius||b.left>right+radius||b.bottom<top-radius||b.top>bottom+radius)continue;
        G5_SCOPE(g5MaskConstruct,g5::Tag::wa_mask_construct,g5::Purpose::none);
        auto mask=partialEraseGeometry(trace,record.transform,radius);
        G5_SCOPE_END(g5MaskConstruct);
        UR2D_COUNT(masksBuilt);
        if(!mask)return std::nullopt;
        if(exactHit) {
            G5_SCOPE(g5Path,g5::Tag::pathops,g5::Purpose::none);
            const auto hit=skiaRenderer_.intersectEraseGeometry(record,*mask);
            UR2D_COUNT(exactCalls);
            G5_SCOPE_END(g5Path);
            if(hit==render::SelectionGeometryHit::kInvalid){
#if defined(AXIOM_ENABLE_FRAME_TIMING)
                std::fprintf(stderr,"AXIOM_ERASE_REJECT stage=exact_geometry trace=%zu old_masks=%zu\n",trace.size(),record.eraseMasks.size());
#endif
                return std::nullopt;
            }
            if(hit==render::SelectionGeometryHit::kMiss)continue;
            if(objectErase && hit==render::SelectionGeometryHit::kUnsupported &&
               !palmMaterialHit(record,trace,radius))continue;
        }
        if (!writable) { if (locked) *locked = true; return std::nullopt; }
        // Textured materials have no exact opaque-coverage hit oracle. Their
        // bounded broad-phase is conservative; Skia clips the identical mask
        // against actual pigment coverage, never against other object kinds.
        result.push_back(projection.enabled() ? projection.hit(record, *mask) :
                         singleEraseHit(record.objectId, std::move(*mask)));
    }
    return result;
}
bool CanvasEditingRuntime::applyPartialErasePreview(render::ReferenceDrawList& list) const {
    if(!partialEraseFeedbackActive())return true;
    if (!appendPartialEraseMasks(list.entries)) return false;
    list.canonicalBytes.clear();list.digest.clear();return true;
}
// Disposable preview state. Canonical hit testing still uses the full trace.
struct CanvasEditingRuntime::LiveErasePreview {
    using Masks = scene::SharedVector<semantic::EraseMaskRecord>;
    struct Sweep {
        semantic::Transform2D pose;
        Masks masks;
        std::size_t samples = 0;
        std::size_t capacity = 0;
        std::optional<resources::ResourceLease> lease;
    };
    static constexpr std::size_t maxCandidates = 4096;
    static constexpr std::size_t maxPoses = 8;
    std::uint64_t session, revision, camera;
    double radius;
    resources::ResourceLease metadata;
    std::unordered_map<foundation::ObjectId, std::size_t, foundation::ObjectIdHash> candidates;
    std::size_t queried = 0;
    bool filtered = true;
    std::vector<Sweep> sweeps;

    LiveErasePreview(std::uint64_t id, std::uint64_t rev, std::uint64_t view,
                     double r, resources::ResourceLease lease)
        : session(id), revision(rev), camera(view), radius(r), metadata(std::move(lease)) {
        sweeps.reserve(maxPoses);
    }

    void advance(const canvas::Scene& scene, std::span<const foundation::WorldPoint> trace, double pad) {
        // Include the segment joining two frames. Keep prior candidates even
        // after leaving the viewport. An unavailable index disables culling.
        if (!filtered || queried >= trace.size()) return;
        // Amortize a backlog or camera reset over at most eight Scene queries.
        // Wider windows only add candidates. No sample is dropped.
        const auto window = std::max<std::size_t>(16, (trace.size()-queried+7)/8);
        while (filtered && queried < trace.size()) {
            const auto begin = queried ? queried-1 : 0;
            const auto end = std::min(trace.size(), begin + window + 1);
            const auto hull = partialEraseWorldHull(trace.subspan(begin, end-begin), radius + pad);
            if (!hull) { filtered = false; break; }
            const auto result = scene.query(canvas::SceneQuery{*hull});
            if (!result) { filtered = false; break; }
            for (const auto id : result.value().backToFront) {
                if (candidates.size() == maxCandidates) { filtered = false; break; }
                candidates.try_emplace(id, begin);
            }
            queried = end;
        }
    }

    const Masks* maskFor(render::SkiaRenderer& renderer, const semantic::Transform2D& pose,
                         std::span<const foundation::WorldPoint> trace) {
        auto it = std::find_if(sweeps.begin(), sweeps.end(), [&](const Sweep& s){return s.pose == pose;});
        if (it == sweeps.end()) {
            if (sweeps.size() == maxPoses || !partialEraseSimilarityScale(pose)) return nullptr;
            sweeps.emplace_back().pose = pose;
            it = std::prev(sweeps.end());
        }
        if (it->samples == trace.size()) return &it->masks;
        const auto needed = std::bit_ceil(std::max<std::size_t>(16, trace.size()-1));
        if (it->capacity < needed) {
            // A retained frame may still own the old storage during growth.
            auto grant = renderer.reserveCpuPendingMetadata(512 + 2 * needed * sizeof(semantic::EraseCubicSegment));
            if (!grant) return nullptr;
            it->lease = std::move(grant);
            it->capacity = needed;
        }
        if (it->masks.empty()) it->masks.push_back({{},semantic::SweptCircleMask{}});
        auto& sweep = std::get<semantic::SweptCircleMask>(it->masks.front().geometry);
        sweep.segments.reserve(needed);
        if (!extendPartialEraseSweep(sweep, trace, it->samples, pose, radius)) return nullptr;
        it->samples = trace.size();
        return &it->masks;
    }
};

bool CanvasEditingRuntime::appendPartialEraseMasks(std::span<render::ReferenceTraversalEntry> entries) const try {
    // Feedback may reuse transparent sources for translated ink too. Scope
    // this to the active gesture: exact canonical composition remains unchanged.
    for(auto& entry:entries)
        if((entry.record.kind==semantic::ObjectKind::kVectorStroke || entry.record.kind==semantic::ObjectKind::kDabStroke) && textWritable(entry.record.objectId))
            entry.presentationEraseActive=true;
    // Overlapping sessions, uncommitted creates and transforms require the
    // ordered replay below. Only a stable scene can supply the spatial proof.
    const bool hasPalm=std::any_of(touchContacts_.begin(),touchContacts_.end(),[](const auto& entry){
        return entry.second.action==TouchAction::kPalm;
    });
    if (eraserTraces_.size() == 1 && !hasPalm && !cpuPendingBusy() && runtimeSceneHost_ && sceneCoordinator_ &&
        transformOverrides_.empty() && !selectionTransformActive() && !appearanceSession_) {
        const auto& [session, trace] = *eraserTraces_.begin();
        if (trace.empty()) return true;
        double radius = eraserDiameterLogicalPx_ * .5;
        if (cpuPending_) for (const auto& slot : cpuPending_->slots)
            if (slot && slot->session == session) radius = slot->radius;
        auto& cache = liveErasePreview_;
        auto& renderer = const_cast<render::SkiaRenderer&>(skiaRenderer_);
        if (cache && (cache->session != session || cache->revision != sceneRevision() ||
                      cache->camera != cameraGeneration() || cache->radius != radius ||
                      cache->queried > trace.size())) cache.reset();
        if (!cache && trace.size() <= 8193) {
            const auto count = std::min(LiveErasePreview::maxCandidates, sceneCoordinator_->runtimeScene().records().size());
            if (auto lease = renderer.reserveCpuPendingMetadata(4096 + count * 96))
                cache = std::make_shared<LiveErasePreview>(session, sceneRevision(), cameraGeneration(), radius, std::move(*lease));
        }
        if (cache && trace.size() <= 8193) {
            const auto scale = viewportController_ ? viewportController_->state().scale : 1.f;
            cache->advance(*runtimeSceneHost_, trace, 3.0 / scale);
            for (auto& entry : entries) {
                if (!entry.presentationEraseActive) continue;
                const auto hit = cache->candidates.find(entry.record.objectId);
                if (cache->filtered && hit == cache->candidates.end()) continue;
                if (const auto* shared = cache->maskFor(renderer, entry.record.transform, trace)) {
                    entry.presentationEraseMasks = *shared;
                    // Keep the complete mask for painting and canonical handoff.
                    // A newly reached object cannot dirty the earlier sweep.
                    if (cache->filtered) entry.presentationEraseFirstSegment = hit->second;
                } else {
                    auto mask = partialEraseGeometry(trace, entry.record.transform, radius);
                    if (!mask) return false;
                    entry.presentationEraseMasks.push_back({{},std::move(*mask)});
                }
            }
            return true;
        }
    }
    const auto appendTrace=[&](std::span<const foundation::WorldPoint> trace,double radius,
                               const std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash>* allowed=nullptr){
        // Pure presentation mask generation uses the captured world trace;
        // no new PathOps or semantic target decision is made here.
        // An active trace extends a frozen prefix. Keep its shared storage
        // alive while comparing identities so an allocator cannot recycle it.
        const render::ReferenceTraversalEntry* previous=nullptr;
        LiveErasePreview::Masks prefix;
        for(auto& entry:entries){
            if(!entry.presentationEraseActive || (allowed && !allowed->contains(entry.record.objectId)))continue;
            if(previous && previous->record.transform==entry.record.transform &&
               entry.presentationEraseMasks.identity()==prefix.identity()){
                entry.presentationEraseMasks=previous->presentationEraseMasks;
                continue;
            }
            prefix=entry.presentationEraseMasks;
            previous=&entry;
            auto mask=partialEraseGeometry(trace,entry.record.transform,radius);
            if(!mask)return false;
            entry.presentationEraseMasks.push_back({{},std::move(*mask)});
        }
        return true;
    };
    const auto dimObjects=[&](const auto& trace,double radius,const auto& admits) {
        auto targets=partialEraseTargets(trace,radius,true,false,nullptr,nullptr,true);
        if(!targets)return false;
        std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> hits;
        for(const auto& item:*targets)if(admits(item.object_id))hits.insert(item.object_id);
        for(auto& entry:entries)if(hits.contains(entry.record.objectId))entry.presentationOpacity=.2F;
        return true;
    };
    if(cpuPendingBusy()){
        std::vector<const CpuPendingEraseState::Intent*> ordered;
        for(const auto& p:cpuPending_->slots)if(p&&p->serial){
            if(p->objectErase){
                if(!dimObjects(p->trace,p->radius,[&](auto id){return p->admits(id);}))return false;
            }else ordered.push_back(p.get());
        }
        std::sort(ordered.begin(),ordered.end(),[](const auto* a,const auto* b){return a->serial<b->serial;});
        // Only a single frozen copy of the last live trace can inherit its
        // candidate set. The intent remains the immutable mask owner, so
        // navigation and concurrent edits still use ordered pose replay.
        auto* preview=liveErasePreview_.get();
        const auto* frozen=ordered.size()==1 ? ordered.front() : nullptr;
        const bool retained=preview && frozen && !frozen->restrictTargets && frozen->kind==CpuPendingEraseState::Kind::Erase &&
            eraserTraces_.empty() && runtimeSceneHost_ && transformOverrides_.empty() &&
            !selectionTransformActive() && !appearanceSession_ && preview->session==frozen->session &&
            preview->revision==sceneRevision() && preview->camera==cameraGeneration() &&
            preview->radius==frozen->radius && preview->queried<=frozen->trace.size();
        if(retained){
            const auto scale=viewportController_ ? viewportController_->state().scale : 1.f;
            preview->advance(*runtimeSceneHost_,frozen->trace,3.0/scale);
        }
        // Brush inserts cannot change existing poses. Only pre-existing ink
        // shares the full list; each new brush must respect its own birth.
        const bool stablePoses=std::all_of(ordered.begin(),ordered.end(),[](const auto* p){
            return !p->restrictTargets && (p->kind==CpuPendingEraseState::Kind::Erase || p->kind==CpuPendingEraseState::Kind::Brush);
        });
        const render::ReferenceTraversalEntry* representative=nullptr;
        semantic::Transform2D sharedPose{};
        for(auto& entry:entries){
            if(!entry.presentationEraseActive)continue;
            if(retained && preview->filtered){
                const auto hit=preview->candidates.find(entry.record.objectId);
                if(hit==preview->candidates.end())continue;
                entry.presentationEraseFirstSegment=hit->second;
            }
            std::uint64_t born=0;
            if(!semanticObjects_.contains(entry.record.objectId))for(const auto* p:ordered)for(const auto& created:p->creates)if(created.id==entry.record.objectId)born=p->serial;
            auto pose=entry.record.transform;
            if(const auto* canonical=sceneCoordinator_->runtimeScene().find(entry.record.objectId))pose=canonical->transform;
            else if(const auto* object=pendingObject(entry.record.objectId))pose=object->transform;
            if(stablePoses && !born && entry.presentationEraseMasks.empty()){
                if(representative && sharedPose==pose){
                    entry.presentationEraseMasks=representative->presentationEraseMasks;
                    continue;
                }
                representative=&entry;
                sharedPose=pose;
            }
            for(const auto* p:ordered){
                if(p->kind==CpuPendingEraseState::Kind::Transform)for(const auto& item:p->transforms.items)if(item.object_id==entry.record.objectId)pose=item.transform;
                if(p->kind!=CpuPendingEraseState::Kind::Erase||p->trace.empty()||p->serial<born||!p->admits(entry.record.objectId))continue;
                const auto known=std::find_if(p->presentationMasks.begin(),p->presentationMasks.end(),[&](const auto& m){return m.pose==pose;});
                if(known!=p->presentationMasks.end()){
                    ++p->presentationHits;
                    if (entry.presentationEraseMasks.empty()) entry.presentationEraseMasks = known->masks;
                    else entry.presentationEraseMasks.push_back(std::as_const(known->masks).front());
                    continue;
                }
                auto mask=partialEraseGeometry(p->trace,pose,p->radius);if(!mask)return false;
                ++p->presentationBuilds;
                const auto bytes=sizeof(CpuPendingEraseState::Intent::PresentationMask)+sizeof(semantic::EraseMaskRecord)+128+std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.capacity()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.capacity()*sizeof(semantic::PathCommand);},*mask);
                // Optional immutable conversion reuse. Allocation stays in this
                // intent and is returned only after its last owner is gone.
                auto& renderer=const_cast<render::SkiaRenderer&>(skiaRenderer_);
                if(p->presentationMasks.size()<64&&bytes<=8U*1048576U-p->presentationBytes)if(auto lease=renderer.reserveCpuPendingMetadata(bytes)){
                    LiveErasePreview::Masks immutable;
                    immutable.push_back({{},std::move(*mask)});
                    if (entry.presentationEraseMasks.empty()) entry.presentationEraseMasks = immutable;
                    else entry.presentationEraseMasks.push_back(std::as_const(immutable).front());
                    p->presentationMasks.push_back({pose,std::move(immutable),std::move(*lease)});
                    p->presentationBytes+=bytes;
                    continue;
                }
                entry.presentationEraseMasks.push_back({{},std::move(*mask)});
            }
        }
    }
    for(const auto& [pointer,trace]:eraserTraces_) {
        const auto palm=std::find_if(touchContacts_.begin(),touchContacts_.end(),[&](const auto& entry){
            return entry.second.action==TouchAction::kPalm && entry.second.session==pointer;
        });
        if(palm!=touchContacts_.end()) {
            const auto& contact=palm->second;
            if(trace.size()<2)continue;
            if(contact.objectErase){
                if(!dimObjects(trace,contact.radius,[&](auto id){return contact.eligible.contains(id);}))return false;
            }else if(!appendTrace(trace,contact.radius,&contact.eligible))return false;
            continue;
        }
        // The renderer clips this disposable mask against the actual source.
        // A precise CPU PathOps intersection here repeats contour/mask work on
        // every frame without changing pixels. Keep it at the canonical commit
        // boundary, where no-op/history semantics require exact target filtering.
        if(cpuPending_){
            const auto found=std::find_if(cpuPending_->slots.begin(),cpuPending_->slots.end(),[&](const auto& p){return p&&p->session==pointer&&!p->serial;});
            if(found!=cpuPending_->slots.end()){if(!appendTrace(trace,(*found)->radius))return false;continue;}
        }
        auto masks=partialEraseTargets(trace,eraserDiameterLogicalPx_ * .5,false);if(!masks)return false;
        for(const auto& item:*masks)for(auto& entry:entries)if(entry.record.objectId==item.object_id)
            entry.presentationEraseMasks.insert(entry.presentationEraseMasks.end(),item.masks.begin(),item.masks.end());
    }
    return true;
} catch (const std::bad_alloc&) {
    // Discard partial builder state. The caller rejects this disposable plan
    // and a retry reconstructs the preview from the authoritative trace.
    liveErasePreview_.reset();
    return false;
}
}
