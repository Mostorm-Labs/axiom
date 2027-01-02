#include "reference_validation_cache.hpp"
#include "render_execution.hpp"
#include "transient_display_state.hpp"
#include "erase_feedback_damage.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/foundation/internal/frame_timing.hpp"
#include "skia_render_cache_internal.hpp"
#include "body_demand.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/ink/compact_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPaint.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <map>
#include <tuple>

namespace canvas::render::internal {
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS) || defined(AXIOM_G5_UR0_DIAGNOSTICS)
#define OI_NOTE(...) do { __VA_ARGS__; } while(false)
#else
#define OI_NOTE(...) ((void)0)
#endif

// Ganesh does much of the work for historical Clear paths when it flushes.
// The preparation timer only sees command recording. Yield between complete
// groups once this much work is queued; a large group can always make progress.
constexpr std::size_t kHistoricalMaskPathsPerSlice = 512;
// The shader only paints the patch, but a new immutable crop must still
// receive all predecessor pixels. Limit this traffic to ~6 MiB per slice.
constexpr std::size_t kMaterialPixelsPerSlice = 1536 * 1024;

static bool isWatercolorWash(const CompactStrokeReferenceCommand& command) {
    const auto& config=command.content.get().stroke.config;
    return config.family==foundation::InkFamily::kWatercolor &&
           config.algorithmVersion==6 && config.materialVersion==10;
}

static std::size_t historicalMaskPathCount(const ReferenceTraversalEntry& entry) {
    std::size_t count = 0;
    for (const auto& mask : entry.record.eraseMasks) {
        const auto* swept = std::get_if<semantic::SweptCircleMask>(&mask.geometry);
        count += swept ? swept->segments.size() : 1;
    }
    return count;
}

void SkiaRenderCache::invalidateStaticScene([[maybe_unused]] bool count) noexcept {
    OI_NOTE(if(count && staticScene_) ++objectWork.invalidations);
    staticScene_.reset();
    OI_NOTE(objectWork.leaseBytes=0);
}
bool SkiaRenderCache::StaticSceneRange::moving(const ReferenceTraversalEntry& entry,
    std::size_t index,foundation::ObjectId selected) const {
    if (index>=first && index<end) return true;
    if (!repair || first==end || entry.record.kind!=semantic::ObjectKind::kConnector) return false;
    const auto& deps=entry.record.directDependencies;
    return std::find(deps.begin(),deps.end(),selected)!=deps.end();
}

bool SkiaRenderCache::staticSceneBasisMatches(const FramePlan& plan,StaticSceneRange range) const noexcept {
    if (!staticScene_ || !staticScene_->valid() || staticScene_->range!=range) return false;
    if (staticScene_->target!=target_ || staticScene_->resourceEpoch!=resourceEpoch_ ||
        staticScene_->targetEpoch!=targetEpoch_ || staticScene_->surface!=surface_ ||
        staticScene_->context!=surface_->recordingContext() ||
        staticScene_->frame.viewId!=plan.frame.viewId || staticScene_->frame.camera!=plan.frame.camera ||
        staticScene_->frame.viewportClip!=plan.frame.viewportClip ||
        staticScene_->frame.sceneGeneration!=plan.frame.sceneGeneration ||
        staticScene_->frame.sceneReadToken!=plan.frame.sceneReadToken || staticScene_->frame.metrics!=plan.frame.metrics ||
        staticScene_->frame.surfaceGeneration!=plan.frame.surfaceGeneration || staticScene_->frame.metricsGeneration!=plan.frame.metricsGeneration ||
        staticScene_->frame.worldViewport!=plan.frame.worldViewport || staticScene_->transform!=plan.referenceDrawList.worldToView ||
        staticScene_->background!=plan.background || staticScene_->transparent!=plan.transparentBackground ||
        staticScene_->isolate!=plan.isolateEraseMasks || staticScene_->active!=activeSource_ ||
        staticScene_->stamps.size()!=range.limit) return false;
    for (std::size_t i=0;i<staticScene_->stamps.size();++i) {
        const auto& entry=plan.referenceDrawList.entries[i];
        if (staticScene_->stamps[i].id!=entry.record.objectId) return false;
        const bool moving=range.moving(entry,i,activeSource_);
        if (moving!=staticScene_->stamps[i].moving) return false;
        if (moving) continue;
        const auto* group=groups_.find(entry.record.objectId);
        if (!group || staticScene_->stamps[i]!=StaticSceneStamp{entry.record.objectId,group->revisions,
            entry.presentationOpacity,entry.contributesPixels,entry.record.visualBounds,entry.record.worldBounds}) return false;
    }
    return true;
}
bool SkiaRenderCache::buildStaticScene(SkCanvas& canvas,const FramePlan& plan,
    StaticSceneRange range,ImageResourceResolver* images,SkiaTextResources* text,const CompactDeviceGrid* grid) {
    if(!budget || !sourceAdmission_ || !options.maxEntries) return false;
    // Charge stamps and planes separately from the per-object LRU. A long list
    // still holds only one scene, and never bypasses the shared byte budget.
    const auto info=surface_->imageInfo();
    const auto bytes=info.computeMinByteSize();
    const bool needSuffix=!range.repair && range.end<range.limit;
    const auto overhead=sizeof(StaticSceneCache)+256U;
    if(options.maxBytes<overhead || range.limit>(options.maxBytes-overhead)/sizeof(StaticSceneStamp))return false;
    const auto metadataBytes=overhead+range.limit*sizeof(StaticSceneStamp);
    const auto planes=std::size_t(1+needSuffix);
    if(metadataBytes>options.maxBytes || bytes>(options.maxBytes-metadataBytes)/planes) {
        OI_NOTE(++objectWork.denials); return false;
    }
    const auto total=bytes*planes;
    auto metadata=budget->reserve(resources::ResourceClass::kRecorded,metadataBytes,true);
    if(!metadata){OI_NOTE(++objectWork.denials);return false;}
    resources::ResourceLease metadataLease(budget,*metadata);
    auto token=budget->reserve(resources::ResourceClass::kRaster,total,true);
    if(!token){OI_NOTE(++objectWork.denials);return false;}
    resources::ResourceLease lease(budget,*token);
    const bool marked=lease.markGpuUse(); (void)marked; OI_NOTE(objectWork.gpuLeaseMarks+=marked);
    auto candidate=std::make_shared<StaticSceneCache>(target_,surface_->recordingContext(),resourceEpoch_,targetEpoch_,plan.frame,
        plan.referenceDrawList.worldToView,plan.background,plan.transparentBackground,plan.isolateEraseMasks,
        true,activeSource_,range);
    candidate->surface=surface_;
    candidate->pixelLease=std::move(lease);candidate->metadataLease=std::move(metadataLease);
    candidate->leaseBytes=total+metadataBytes;
    candidate->stamps.reserve(range.limit);
    for(std::size_t i=0;i<range.limit;++i){
        const auto& entry=plan.referenceDrawList.entries[i];
        const auto* group=groups_.find(entry.record.objectId);if(!group)return false;
        candidate->stamps.push_back({entry.record.objectId,group->revisions,entry.presentationOpacity,
            entry.contributesPixels,entry.record.visualBounds,entry.record.worldBounds,range.moving(entry,i,activeSource_)});
    }
    // Both ranges retain the original full plan's isolation and device grid.
    auto prefix=canvas.makeSurface(info);if(!prefix)return false;
    drawReferenceBackgroundToSkCanvas(*prefix->getCanvas(),plan);
    const auto stop=range.repair?range.limit:range.first;
    for(std::size_t i=0;i<stop;){
        if(candidate->stamps[i].moving){++i;continue;}
        const auto begin=i++;
        while(i<stop && !candidate->stamps[i].moving)++i;
        drawValidatedReferenceRangeToSkCanvas(*prefix->getCanvas(),plan,begin,i,images,text,true,this,grid);
        if(damageFailed_)return false;
    }
    candidate->prefix=prefix->makeImageSnapshot();if(!candidate->prefix)return false;
    if(needSuffix){
        auto suffix=canvas.makeSurface(info);if(!suffix)return false;
        suffix->getCanvas()->clear(SK_ColorTRANSPARENT);
        drawValidatedReferenceRangeToSkCanvas(*suffix->getCanvas(),plan,range.end,
            range.limit,images,text,true,this,grid);
        if(damageFailed_)return false;
        candidate->suffix=suffix->makeImageSnapshot();if(!candidate->suffix)return false;
    }
    if(auto* execution=RenderExecutionScope::current();execution&&(execution->pending()||execution->rejected()))return false;
    staticScene_=std::move(candidate);
    OI_NOTE(++objectWork.builds;objectWork.leaseBytes=staticScene_->leaseBytes);
    return true;
}
std::size_t SkiaRenderCache::drawHistoricalMasks(SkCanvas& canvas,const ReferenceTraversalEntry& entry,
    const SkIRect* inkPixels,bool countSubmissions,const SkIRect* patch){
    AXIOM_FRAME_TIMING_SCOPE(historyTiming,historical_mask_draw);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    AXIOM_FRAME_TIMING_ADD(history_draw_primitives,historicalMaskPathCount(entry));
#endif
    if(maskHistory&&!entry.record.eraseMasks.empty()){
        [[maybe_unused]]const auto before=maskHistory->work().history;
        auto plan=maskHistory->history(entry.record.eraseMasks,budget,options.maskHistoryMaxBytes());
        [[maybe_unused]]const auto after=maskHistory->work().history;
        G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask_history,false,3,g5::word(entry.record.objectId,0),g5::word(entry.record.objectId,1),
            reinterpret_cast<std::uintptr_t>(entry.record.eraseMasks.storage().get()),plan?plan->identity:0,
            after.identityHits-before.identityHits,after.valueRecords-before.valueRecords,after.valuePrimitives-before.valuePrimitives,
            after.flattenedPrimitives-before.flattenedPrimitives,after.copiedBytes-before.copiedBytes,
            after.primitiveBuilds-before.primitiveBuilds,after.prefixReuses-before.prefixReuses,after.denied-before.denied);
        if(plan){
            const auto matrix=canvas.getTotalMatrix();
            const bool cull=inkPixels&&matrix.isFinite()&&!matrix.hasPerspective();
            return plan->draw(canvas, 0, matrix, cull ? inkPixels : nullptr, countSubmissions,
                              cull ? patch : nullptr);
        }
    }
    // Optional preparation denial preserves the original sequential Skia mask
    // evaluator and target. This is not a CPU coverage or whole-frame fallback.
    if(inkPixels)return drawFeedbackDamageMasks(canvas,entry.record.eraseMasks,*inkPixels,true);
    drawEraseMasksToSkCanvas(canvas,entry);
    return historicalMaskPathCount(entry);
}
void SkiaRenderCache::beginMaskLayer(SkCanvas& canvas, const foundation::InkBrushConfig& brush) {
    if (!roundLayers_.enabled || brush.algorithmVersion != 1 ||
        brush.family != foundation::InkFamily::kRound) return;
    auto* context = GrAsDirectContext(canvas.recordingContext());
    if (!context || context != surface_->recordingContext() ||
        !roundLayers_.startLayer(canvas.getDeviceClipBounds())) return;
    // GL records earlier layers into the driver in order and Ganesh can reuse
    // their scratch textures. Leave submit, completion and presentation to
    // the existing frame owner, including when an erase is still in flight.
    AXIOM_FRAME_TIMING_SCOPE(flushTiming,coverage_flush);
    context->flush();
}
V1Coverage* SkiaRenderCache::roundCoverage(SkCanvas& canvas,const ReferenceTraversalEntry& entry,bool admit){
    if (!sourceAdmission_ || !canvas.recordingContext() ||
        (canvas.imageInfo().colorSpace() && !canvas.imageInfo().colorSpace()->isSRGB()) ||
        options.tileCandidate || !entry.contributesPixels) return nullptr;
    try {
        auto* round=roundCoverage_.get(entry,canvas.getTotalMatrix(),options,budget,work,admit);
        if(round && previewCoverage && admit)
            roundCoverage_.importPreview(*round,*previewCoverage,std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke.seed);
        return round;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
bool SkiaRenderCache::canRetainCompact(const SkCanvas& canvas,const ReferenceTraversalEntry& entry) const noexcept {
    // GPU v4 SrcOver material can be retained after an object affine. Keep
    // CPU Direct's exact quantization and permanent destination-clear masks.
    const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
    return options.gpuCoverageCandidate&&canvas.recordingContext()&&compact&&
        compact->content.get().stroke.config.algorithmVersion==4&&entry.record.eraseMasks.empty();
}
void SkiaRenderCache::releaseMaterialSources(bool releaseWorkSurfaces)noexcept{
    previewCoverage.reset();
    roundCoverage_.clear();
    bodyPixels_.reset();work.bodyPixelBytes=0;
    entries_.clear();coverage_.clear();runs_.clear();tileEntries_.clear();resetPreparation("cache-site-138");
    if(releaseWorkSurfaces){coverageTargets_.clear();scratch_.reset();scratchLease_.reset();}
    work.retainedBytes=0;work.entries=0;work.coverageBytes=0;work.retainedRunBytes=0;
}
void SkiaRenderCache::clear() noexcept {
    admittedPlan_.reset();
    sources_ = {};
    compactCount_ = imageCount_ = 0;
    stagedTextureErase_=false;previewCoverage.reset();roundCoverage_.clear();inkPlaneFrame_=0;resetMaskRegion();inkSupport_.clear();clearObjectRuns();bodyPixels_.reset();work.bodyPixelBytes=0;invalidateStaticScene(false);bodyDependencies_.clear();stagedBodies_=false;stagedMaterial_=false;stagedDemand_=0;stagedCreation_.reset();stagedCreationRoute_.reset();stagedCreationLease_.reset();inkLayers_->clear();maskHistory.reset();work.inkLayerBytes=0;entries_.clear();coverage_.clear();runs_.clear();work.retainedRunBytes=0;resetPreparation("cache-site-142");coverageTargets_.clear();scratch_.reset();scratchLease_.reset();tiles_.reset();tileEntries_.clear();groups_.clear();eraseDamage_={};pendingErase_={};hasPendingErase_=false;groupSourceLeases_.clear();groupMetadataLease_.reset();frame_.reset();work.retainedBytes=0;work.coverageBytes=0;work.entries=0;}
bool SkiaRenderCache::releaseIdleWorkBuffers(const FrameState& current,const WorldToViewAffine& camera,
    const void* target,std::uint64_t resourceEpoch)noexcept{
    const bool matching=frame_&&target_==target&&resourceEpoch_==resourceEpoch&&
        frame_->viewId==current.viewId&&frame_->sceneGeneration==current.sceneGeneration&&
        frame_->sceneReadToken==current.sceneReadToken&&frame_->metrics==current.metrics&&
        frame_->metricsGeneration==current.metricsGeneration&&frame_->surfaceGeneration==current.surfaceGeneration&&
        frame_->viewportClip==current.viewportClip&&transform_==camera;
    if(pending_&&matching)return false;
    if(!matching&&(pending_||composite_))resetPreparation("cache-site-151");
    scratch_.reset();scratchLease_.reset();coverageTargets_.clear();return true;
}
// Moving a V1 stroke from a clean isolated crop to a masked layer changes
// rounding along its entire edge. Repair its full original device crop. The
// provider canvas at begin() has not been scaled to the device grid yet.
SkIRect SkiaRenderCache::firstRoundDamage(const FramePlan& plan,
        const RenderGroupManager::Update& updates) const {
    if(updates.maskEdits.empty()||updates.maskEdits.size()!=updates.contributions.size())return {};
    SkIRect area=SkIRect::MakeEmpty();
    std::uint64_t remaining=0;
    for(const auto& entry:plan.referenceDrawList.entries){
        const auto old=admissions_.find(entry.record.objectId);
        if(old==admissions_.end()||old->second.crop.isEmpty())return {};
        const auto crop=old->second.crop;
        if(entry.record.eraseMasks.empty())remaining+=std::uint64_t(crop.width())*crop.height()*4;
        else{
            const auto layer=roundLayerClip(plan,entry);
            if(layer.isEmpty())return {};
            area.join(layer);
            area.join(crop);
        }
    }
    // Only use the streamed material path if unmodified crops still exceed
    // admission. An in-budget frame may use a different isolation route.
    if(remaining<=options.maxBytes||!area.intersect(SkIRect::MakeWH(surface_->width(),surface_->height()))||
       area.height()>surface_->height()/2)return {};
    return area;
}

void SkiaRenderCache::begin(const FramePlan& plan, const void* target, SkSurface& surface,
                            std::uint64_t resourceEpoch, foundation::ObjectId activeSource,
                            bool transient, RenderTargetBackend backend,
                            const std::shared_ptr<const FramePlan>& retainedPlan) {
    roundLayers_ = V1LayerBatch{backend == RenderTargetBackend::kOpenGL};
    const auto& f=plan.frame;
    // Transparent runs may cross a page color change, never a change
    // in board paint conversion (including cached ink between runs).
    if (boardMode_ != plan.colorMode) {
        clear();
        boardMode_ = plan.colorMode;
    }
    const bool retryingFrame = (!transient || retainedPlan.get()==&plan) && sourceAdmission_ && frame_ && *frame_ == f &&
        target_ == target && surface_ == &surface && resourceEpoch_ == resourceEpoch &&
        groupMetadataOwner_.lock() == budget;
    scenePixelsUnchanged_ = false;
    const auto previousDamage = localDamage_;
    localDamage_ = {};
    movingEraseBodies_=false;
    liveCoverageReady_=false;
    const bool ownerChanged = resourceEpoch_ != resourceEpoch || groupMetadataOwner_.lock() != budget;
    if (ownerChanged)
        clearObjectRuns();
    if(resourceEpoch_!=resourceEpoch){bodyPixels_.reset();work.bodyPixelBytes=0;invalidateStaticScene();inkLayers_->clear();work.inkLayerBytes=0;}
    inkLayers_->bindSurfaceBasis(target,resourceEpoch,f.surfaceGeneration.value(),f.viewId.value(),f.metricsGeneration.value());
    resourceEpoch_=resourceEpoch;
    const auto beforeRevision=frame_?frame_->sceneReadToken:foundation::SceneRevision{};
    if(!sourcePool)sourcePool=std::make_shared<SourceRetentionPool>();
    // Validation proofs are disposable before mandatory source/work capacity.
    // A miss below may reclaim them and retry the original admission once.
    SourceRetentions candidateSources;resources::ResourceLease candidateMetadata;
    std::size_t candidateBytes=0;
    // Each slice of one immutable plan reads exactly the sources already
    // pinned by these leases. Require the same pool generation as well as
    // the same owner and address. A borrowed plan always takes the full path.
    const auto admitted=admittedPlan_.lock();
    admittedPlan_.reset();
    const bool owned=retainedPlan.get()==&plan;
    const bool sameOwnedPlan=retryingFrame && owned && admitted==retainedPlan &&
        !admitted.owner_before(retainedPlan) && !retainedPlan.owner_before(admitted) &&
        !groupSourceLeases_.empty() && groupSourceLeases_.front()->usage.get()==&sourcePool->statistics();
    bool reuseMetadata=sameOwnedPlan;
    const auto retain=[&]()->bool{
        SourceRetentions holds;std::size_t bytes=0;
        for(const auto& source:plan.referenceDrawList.entries){
            auto retained=sourcePool->getFrame(source,budget,true);if(!retained)return false;
            holds.insert(holds.end(),retained->begin(),retained->end());
            bytes+=sizeof(ReferenceTraversalEntry)+frameSourceMetadataBytes(source)+128;
        }
        bytes+=holds.capacity()*sizeof(SourceRetentions::value_type);
        // A cooperative retry already owns this metadata. Reserving a second
        // copy at the shared limit would clear the prepared prefix. Recheck
        // each source above and keep the normal group/damage checks below.
        if (retryingFrame && frame_ && bytes==groupMetadataBytes_ && holds==groupSourceLeases_) {
            reuseMetadata=true;
            return true;
        }
        const auto token=reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRecorded,bytes);
        if(!token)return false;
        candidateBytes=bytes;
        candidateMetadata=resources::ResourceLease(budget,*token);candidateSources=std::move(holds);return true;
    };
    sourceAdmission_=reuseMetadata || retain();
    if(!sourceAdmission_){
        clear();if(preparedGeometry)while(preparedGeometry->reclaimUnused()){}
        sourceAdmission_=retain();
        if(!sourceAdmission_){
            // No unbudgeted source snapshots survive a failed admission. The
            // caller still owns this plan and executes permanent complete Direct.
            damage={beforeRevision,f.sceneReadToken,true,FullRedrawReason::kUnknownExtent,{},0,0,0};
            target_=target;surface_=&surface;frame_=std::make_unique<FrameState>(f);
            transform_=plan.referenceDrawList.worldToView;++targetEpoch_;return;
        }
    }
    const bool basisChanged = !frame_ || target_ != target || frame_->viewId != f.viewId ||
        frame_->surfaceGeneration != f.surfaceGeneration || frame_->metrics != f.metrics ||
        frame_->metricsGeneration != f.metricsGeneration;
    const bool targetChanged = basisChanged || surface_ != &surface;
    const auto& next = plan.referenceDrawList.worldToView;
    // A moving zoom would throw away the raster on the very next frame.
    // Draw at native resolution while the linear transform changes, then
    // bake once it settles. Integer translations can already reuse crops.
    canonicalObjects_ = !transient && (basisChanged ||
        (transform_.a == next.a && transform_.b == next.b &&
         transform_.c == next.c && transform_.d == next.d));
    // DXGI rotates wrapped backbuffers. Object pixels never borrow a
    // backbuffer and are portable only within one compatible Ganesh
    // context, provider and surface generation. Do not dereference the
    // previous frame's borrowed surface after resize or device loss.
    const auto* context = surface.recordingContext();
    const bool incompatible = !options.enabled || basisChanged || (!context && targetChanged) ||
        context != objectContext_ || surface.imageInfo() != objectInfo_ || !(surface.props() == objectProps_);
    if (incompatible)
        clearObjectRuns();
    objectContext_ = context;
    objectInfo_ = surface.imageInfo();
    objectProps_ = surface.props();
    if (incompatible || ownerChanged || transform_ != next) roundCoverage_.clear();
    const bool changed=targetChanged||transform_!=plan.referenceDrawList.worldToView;
    if(changed || !transient || activeSource_!=activeSource) invalidateStaticScene();
    if(changed){bodyPixels_.reset();work.bodyPixelBytes=0;inkLayers_->clearDeviceLayers();work.inkLayerBytes=0;}
    else inkLayers_->prune(plan.referenceDrawList.entries);
    coverageTargets_.budget=budget;
    const auto pressure=validationPressure(validationProofs,budget);
    coverageTargets_.setValidationPressure(pressure);inkLayers_->setValidationPressure(pressure);
    if(targetChanged){coverageTargets_.clear();coverage_.clear();scratch_.reset();scratchLease_.reset();work.coverageBytes=0;}
    const auto previous=frame_?frame_->sceneReadToken:foundation::SceneRevision{};
    tiledFrame_=false;
    if (changed) {
        tileEntries_.clear();
        if (tiles_) tiles_->invalidate();
        // A rotated drawable still needs a complete redraw. Only independently
        // owned canonical crops can cross it, with normal group validation.
        if (transient || ownerChanged || incompatible || transform_ != next) {
            entries_.clear();
            work.retainedBytes = 0;
            ++targetEpoch_;
        }
    }
    AXIOM_FRAME_TIMING_SCOPE(groupTiming,group_update);
    const bool sameBasis = !changed && preparationBackground_ == plan.background &&
        preparationTransparent_ == plan.transparentBackground && preparationIsolate_ == plan.isolateEraseMasks;
    // Leave small working sets on the per-object cache. Large scenes can
    // instead amortize the cost of copying a full viewport.
    const auto& ordered=plan.referenceDrawList.entries;
    const bool firstRound=cleanRoundStream_ && context && admissionReady_ && streamFrame_ && sameBasis && !incompatible && !ownerChanged &&
        frame_->camera==f.camera && frame_->sceneReadToken<f.sceneReadToken && !transient &&
        options.roundTextureBytes && ordered.size()==admissions_.size() && !plan.transparentBackground;
    const bool trackLocal = sameBasis && !transient && !options.tileCandidate && options.enabled &&
        (firstRound || imageCount_ || ordered.size() > options.maxEntries ||
         // imageCount_ describes the previous frame. The first CPU image
         // can alias a live navigation snapshot of the destination as well.
         (!context && frame_ && frame_->sceneReadToken != f.sceneReadToken &&
          std::any_of(ordered.begin(), ordered.end(), [](const auto& e) {
              return std::holds_alternative<ImageReferenceCommand>(e.command);
          })));
    // Only a completed begin publishes admittedPlan_. The group's source
    // list and leases are still bound to that immutable plan. A fresh lease
    // lookup that happens to return equal sources is insufficient. Keep all
    // damage tracking for live feedback and continue staging on every retry.
    RenderGroupManager::Update updates;
    const bool webGL = backend == RenderTargetBackend::kWebGL2;
    const bool sameStaged = sameOwnedPlan && sameBasis && !transient && stagedBodies_ &&
        !ordered.empty() && sources_.canonical && sources_.webGL == webGL;
    if (sameStaged) {
        updates.unchangedPrefix=true;
        updates.erase.continuous=true;
        updates.local.bounded=trackLocal;
    } else {
        updates=groups_.update(ordered,plan.referenceDrawList.viewportClip,resourceEpoch,trackLocal);
    }
    // A partial CPU repair is a private working surface. The exact painted
    // generation, device mapping and ordered ledger must survive every yield.
    if (!rasterImageClip_.isEmpty() && (!sameBasis || transient || incompatible || ownerChanged ||
        !frame_ || frame_->camera != f.camera || frame_->sceneReadToken != f.sceneReadToken ||
        frame_->sceneGeneration != f.sceneGeneration || !updates.contributions.empty() ||
        !updates.local.bounded || !updates.erase.continuous))
        resetPreparation("superseded image repair");
    // Recreated groups restart their revision counters. Drop stale
    // stamps here, including on frames presented via another fast path.
    pruneObjectRuns();
    if (!retryingFrame) roundCoverage_.prune(groups_);
    // A cooperative slice of the identical owned demand can continue the
    // same clipped repair. A different plan must re-prove the entire order.
    if (sameOwnedPlan && sameBasis && !transient && previousDamage.imageOnly &&
        updates.contributions.empty() && !ownerChanged) {
        localDamage_ = previousDamage;
    } else {
        localDamage_ = updates.local;
        imageDamageBase_ = trackLocal && !ownerChanged && !incompatible ? tick_ : 0;
    }
    // Group revisions already cover the complete resident source list, even
    // when an optional navigation snapshot could not admit that many entries.
    // Preserve this witness only across identical cooperative retries.
    if (!sameBasis || !updates.unchangedPrefix || !updates.contributions.empty()) {
        // DXGI rotates the drawable on presentation. Only the independent
        // canonical image can carry an append proof across that rotation.
        // Keep all drawable-local invalidation and require the same owner,
        // GPU context, pixel format, view and ordered scene prefix.
        const bool rotated = targetChanged && !incompatible && !ownerChanged && !transient &&
            context && transform_ == next && preparationBackground_ == plan.background &&
            preparationTransparent_ == plan.transparentBackground && preparationIsolate_ == plan.isolateEraseMasks;
        appendBaseFrame_=(sameBasis || rotated) && updates.appendedOnly ? identicalSince_ : 0;
        identicalSince_=tick_+1;
    }
    scenePixelsUnchanged_ = sameBasis && updates.contributions.empty() && updates.erase.continuous &&
        !updates.erase.active && !updates.erase.bounds;
    if(stagedBodies()&&(!updates.erase.continuous||updates.erase.bounds))resetPreparation("cache-site-208");
    AXIOM_IF_EVENT("nc_cache_begin semantic=%llu scene=%llu camera=%llu transient=%u changed=%u target_changed=%u contributions=%llu erase_continuous=%u erase_bounds=%u cursor=%llu pending=%u",(unsigned long long)f.sceneGeneration.value(),(unsigned long long)f.sceneReadToken.value(),(unsigned long long)f.camera.generation.value(),unsigned(transient),unsigned(changed),unsigned(targetChanged),(unsigned long long)updates.contributions.size(),unsigned(updates.erase.continuous),unsigned(updates.erase.bounds.has_value()),(unsigned long long)preparationCursor_,unsigned(bool(pending_)));
    eraseDamage_=updates.erase;
    if(transient){
        if(changed||!hasPendingErase_)pendingErase_=updates.erase;
        else {
            pendingErase_.active=updates.erase.active;
            pendingErase_.continuous&=updates.erase.continuous;
            if(const auto& area=updates.erase.bounds){
                if(!pendingErase_.bounds)pendingErase_.bounds=area;
                else {auto& b=*pendingErase_.bounds;b.left=std::min(b.left,area->left);b.top=std::min(b.top,area->top);b.right=std::max(b.right,area->right);b.bottom=std::max(b.bottom,area->bottom);}
            }
        }
        hasPendingErase_=true;eraseDamage_=pendingErase_;
    }else acknowledgeTransient();
    AXIOM_FRAME_TIMING_END(groupTiming);
    // Beyond the bounded navigation snapshot, the existing group ledger
    // can still prove continuity from a canonical all-ink frame. A changed
    // paint, order, transform or target ends that proof until a new frame.
    const auto previousInkPlane=inkPlaneFrame_;
    if(!transient)inkPlaneFrame_=tick_+1;
    else if(!sameBasis||!updates.contributions.empty())inkPlaneFrame_=0;
    // Keep prior source leases until every retained group has rebound. Both
    // generations remain charged throughout this owner-thread transaction.
    // Normally only the current unfinished body can be pinned. A preview
    // can also prepare a different tail. Reconcile such dependencies with
    // the full list before resuming, even when the plan is unchanged.
    const auto currentDependency = [&] {
        if (bodyDependencies_.empty()) return true;
        if (bodyDependencies_.size() != 1 || preparationCursor_ >= ordered.size()) return false;
        const auto& [id, pin] = *bodyDependencies_.begin();
        const auto& entry = ordered[preparationCursor_];
        return id == entry.record.objectId && sameBodyIdentity(pin.identity, preparedBodyIdentity(entry.command));
    };
    if (sameStaged && currentDependency()) {
        if (!sources_.inkPlane) inkPlaneFrame_ = 0;
    } else {
        classifySources(plan, owned, transient, webGL);
    }
    if(!trackLocal || !inkPlaneFrame_ || !updates.contributions.empty()){
        resetMaskRegion();
        if(trackLocal && inkPlaneFrame_ && previousInkPlane && !updates.maskEdits.empty() &&
           updates.maskEdits.size()==updates.contributions.size()){
            updateMaskRegion(plan,*surface.getCanvas(),updates);
            if(!maskRegion_.isEmpty())maskBaseFrame_=previousInkPlane;
        }
    }
    if (!reuseMetadata) {
        groupSourceLeases_=std::move(candidateSources);groupMetadataLease_=std::move(candidateMetadata);
        groupMetadataOwner_=budget;
        groupMetadataBytes_=candidateBytes;
    }
    if(changed||preparationBackground_!=plan.background||preparationTransparent_!=plan.transparentBackground||
       preparationIsolate_!=plan.isolateEraseMasks){runs_.clear();work.retainedRunBytes=0;}
    const auto runCount=runs_.size();
    std::erase_if(runs_,[&](const auto& run){
        return !validRun(run,plan)||(activeSource_!=activeSource&&
            std::any_of(run.stamps.begin(),run.stamps.end(),[&](const auto& stamp){return stamp.id==activeSource;}));
    });
    if(runCount!=runs_.size())resetPreparation("cache-site-240");
    activeSource_=activeSource;
    work.retainedRunBytes=0;for(const auto& run:runs_)work.retainedRunBytes+=run.bytes;
    if(changed||!updates.contributions.empty()||preparationBackground_!=plan.background||
       preparationTransparent_!=plan.transparentBackground||preparationIsolate_!=plan.isolateEraseMasks){
        const auto clip=firstRound&&trackLocal&&previousInkPlane==tick_&&inkPlaneFrame_ ?
            firstRoundDamage(plan,updates):SkIRect::MakeEmpty();
        const bool prefix=!clip.isEmpty() && composite_ && preparationCursor_ &&
            preparationCursor_<ordered.size() && !replayBase_ && !roundPrefix_ &&
            compositeLease_.markGpuUse();
        const bool complete=!clip.isEmpty() && compositeReady_ && preparedFrame_;
        // Repeated ink appends can otherwise restart the same private plane
        // every opportunity until every display slot awaits presentation.
        // Only immutable, ordered ink on the same full surface qualifies.
        // The new demand must still be admitted and finish before publication.
        const bool appendInk = sameBasis && !transient && !incompatible && !ownerChanged &&
            admissionReady_ && admissionSummary_.isolatedInk == requiresInkIsolation(plan) &&
            previousInkPlane == tick_ && inkPlaneFrame_ && updates.appendedOnly &&
            frame_->camera == f.camera && frame_->sceneReadToken < f.sceneReadToken &&
            !stagedBodies_ && !roundPrefix_ &&
            !plan.transparentBackground && activeSource_.isZero() &&
            plan.referenceDrawList.viewportClip == foundation::WorldRect{0,0,f.metrics.logicalWidth,f.metrics.logicalHeight};
        // The isolated job owns scratch, not the destination. A growing
        // non-streamed batch can also have completed residents ahead of it.
        // Recheck those residents after the replacement admission below.
        const bool resumeScratch = appendInk && (!preparationCursor_ || !streamFrame_) && !replayBase_ &&
            pending_ && scratch_ && preparationCursor_ < ordered.size() &&
            pending_->id == ordered[preparationCursor_].record.objectId &&
            admissions_.contains(pending_->id) &&
            admissions_.at(pending_->id).kind == AdmissionKind::kRaster &&
            (!context || scratchLease_.markGpuUse());
        const bool cleanPrefix = !pending_ || (admissions_.contains(pending_->id) &&
            admissions_.at(pending_->id).kind != AdmissionKind::kComposite);
        bool resumeInk = appendInk && preparationCursor_ && streamFrame_ && cleanPrefix &&
            !replayBase_ && composite_ &&
            (!context || compositeLease_.markGpuUse());
        // A finished stream owns an immutable image, possibly also retained
        // by navigation. Copy only into a separately charged private plane.
        // If the optional allocation fails, use normal full preparation.
        if (appendInk && streamFrame_ && preparationCursor_ && compositeReady_ && preparedFrame_ && !composite_ &&
            acquireWorkSurface(*surface.getCanvas(), composite_, compositeLease_, false,
                               resources::ResourceClass::kCanonicalFrame)) {
            (void)compositeLease_.markGpuUse();
            preparedFrame_->markGpuUse();
            SkPaint copy;
            copy.setBlendMode(SkBlendMode::kSrc);
            composite_->getCanvas()->drawImage(preparedFrame_->image, 0, 0, SkSamplingOptions{}, &copy);
            resumeInk = true;
        }
        const auto cursor=preparationCursor_;
        auto plane=std::move(composite_);
        auto lease=std::move(compositeLease_);
        auto scratchJob = resumeScratch ? std::move(pending_) : nullptr;
        resetPreparation("cache-site-245");
        if(scratchJob){
            pending_ = std::move(scratchJob);
            preparationCursor_ = cursor;
        }
        if(resumeInk){
            composite_=std::move(plane);
            compositeLease_=std::move(lease);
            streamFrame_=true;
            preparationCursor_=cursor;
        }else if(prefix){
            // Never publish this prefix or snapshot the pending scratch.
            // A failed or superseded job drops the target and its clip.
            composite_=std::move(plane);
            compositeLease_=std::move(lease);
            ++work.roundRepairFrames;
            work.roundRepairPixels+=std::uint64_t(clip.width())*clip.height();
            roundPrefix_=cursor;
            roundClip_=clip;
            auto* dst=composite_->getCanvas();
            dst->save();
            dst->clipIRect(clip);
            drawReferenceBackgroundToSkCanvas(*dst,plan);
        }else if(complete){
            roundBase_=previousInkPlane;
            roundClip_=clip;
        }
    }
    // Keep the existing Direct evaluator and destination grid, but build
    // the ordered plane privately, under the normal preparation budget.
    if (sources_.directTexturePaths >= kHistoricalMaskPathsPerSlice && options.enabled && options.maxEntries)
        streamFrame_ = true;
    preparationBackground_=plan.background;preparationTransparent_=plan.transparentBackground;
    preparationIsolate_=plan.isolateEraseMasks;
    AXIOM_FRAME_TIMING_SCOPE(damageTiming,damage);
    damage=DamageTracker{}.collect(previous,f.sceneReadToken,updates.contributions,
        changed?FullRedrawReason::kViewChanged:FullRedrawReason::kNone);
    AXIOM_FRAME_TIMING_END(damageTiming);
    // Removed/cull-out groups never retain an unbounded raster representation.
    for(auto it=entries_.begin();it!=entries_.end();)if(!groups_.find(it->first)){
        auto removed=it++;eraseEntry(removed);
    }else ++it;
    if (!sameStaged) std::erase_if(inkSupport_,[&](const auto& item){
        const auto* group=groups_.find(item.first);
        return !group||group->revisions.content!=item.second.content;
    });
    for(auto it=coverage_.begin();it!=coverage_.end();)if(!groups_.find(it->first)){
        work.coverageBytes-=it->second.bytes;it=coverage_.erase(it);
    }else ++it;
    if(options.tileCandidate){
        if(tileBackground_!=plan.background || tileClip_!=plan.referenceDrawList.viewportClip){
            tileEntries_.clear();if(tiles_)tiles_->invalidate();
            tileBackground_=plan.background;tileClip_=plan.referenceDrawList.viewportClip;
        }
        if(!tiles_)tiles_=std::make_unique<TileGrid>(options.tileWorldSize);
        tiles_->setEnabled(true);
        if(targetChanged)tiles_->invalidate();
        for(const auto& contribution:updates.contributions){
            if(contribution.before)tiles_->markDirty(contribution.before->bounds);
            if(contribution.after)tiles_->markDirty(contribution.after->bounds);
        }
        // Planning only: no unproved tiled source may qualify canonical pixels.
        work.tileRequests+=tiles_->requests(f.worldViewport,options.tileScale,64).size();
    }
    target_=target;surface_=&surface;frame_=std::make_unique<FrameState>(f);
    if (owned) admittedPlan_=retainedPlan;
    transform_=plan.referenceDrawList.worldToView;++tick_;work.entries=entries_.size();
}
std::shared_ptr<const FramePlan> SkiaRenderCache::pinEraseSource(const FramePlan& plan, bool* denied) const noexcept {
    if (denied) *denied = false;
    const auto source = admittedPlan_.lock();
    if (source.get() != &plan || !sourceAdmission_ || !budget || groupMetadataOwner_.lock() != budget ||
        !groupMetadataBytes_ || groupSourceLeases_.empty() || !sourcePool ||
        groupSourceLeases_.front()->usage.get() != &sourcePool->statistics()) return {};
    // A new plan can replace the cache on the very next input. Retain its
    // existing payload leases and independently charge the plan metadata
    // for as long as the displayed image can refer to it.
    struct Pin {
        resources::ResourceLease metadata;
        SourceRetentions payloads;
        std::shared_ptr<const FramePlan> source;
    };
    const auto cap = std::min(options.maxEntryBytes, options.maxBytes);
    std::size_t bytes = sizeof(Pin) + sizeof(FramePlan) + 128;
    const auto add = [&](std::size_t n) {
        if (bytes > cap || n > cap - bytes) return false;
        bytes += n;
        return true;
    };
    const auto& list = plan.referenceDrawList;
    if (!add(groupMetadataBytes_) || !add(list.canonicalBytes.capacity()) ||
        !add(list.digest.capacity()) ||
        !add((list.entries.capacity()-list.entries.size()) * sizeof(ReferenceTraversalEntry))) return {};
    for (const auto& e : list.entries)
        if (e.presentationEraseActive || !e.presentationEraseMasks.empty() || e.presentationOpacity != 1 ||
            !add(e.geometryChunkIndices.capacity()*sizeof(std::uint32_t))) return {};
    try {
        auto token = budget->reserve(resources::ResourceClass::kRecorded, bytes, false);
        if (!token) {
            if (denied) *denied = true;
            return {};
        }
        resources::ResourceLease lease(budget, *token);
        auto held = std::make_shared<Pin>();
        held->metadata = std::move(lease);
        held->payloads = groupSourceLeases_;
        held->source = source;
        return {std::move(held), source.get()};
    } catch (const std::bad_alloc&) { return {}; }
}

void SkiaRenderCache::classifySources(const FramePlan& plan, bool owned, bool transient, bool webGL) {
    // A pen following a frozen erase no longer qualifies for the eraser-only
    // preview. Texture brushes have no contour-body demand, so the ordinary
    // body quota cannot stop a single direct replay of the entire board.
    bool textureOnly = transient && webGL && options.enabled &&
        options.maxEntries && plan.referenceDrawList.entries.size() > options.maxEntries;
    bool liveErase = false;
    sources_ = {};
    sources_.canonical = owned && !transient;
    sources_.webGL = webGL;
    compactCount_ = imageCount_ = 0;
    for(const auto& entry:plan.referenceDrawList.entries){
        if (entry.presentationOpacity != 1 || entry.presentationEraseActive || !entry.presentationEraseMasks.empty())
            sources_.canonical = false;
        if(inkPlaneFrame_&&(entry.colorMode!=boardMode_||entry.geometryChunked||
           entry.presentationOpacity!=1||!std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)||
           (!transient&&(entry.presentationEraseActive||!entry.presentationEraseMasks.empty()))))
            inkPlaneFrame_=0;
        if(const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&entry.command)){
            ++compactCount_;
            const auto version = compact->content.get().stroke.config.algorithmVersion;
            if (version == 4 && entry.contributesPixels) ++sources_.contourCount;
            textureOnly &= version == 5 || version == 6;
            // Masked pencil, chalk and crayon go Direct at admission. A fully
            // masked board can therefore have zero resident demand and still
            // leave hundreds of thousands of Clear paths for final present.
            if (!transient && webGL && entry.contributesPixels &&
                sources_.directTexturePaths < kHistoricalMaskPathsPerSlice &&
                (version == 5 || version == 6) && !isWatercolorWash(*compact))
                sources_.directTexturePaths += historicalMaskPathCount(entry);
            // Whole-stroke feedback fades candidates instead of attaching masks.
            // An oversized texture plane needs the same bounded WebGL replay.
            if (transient && (entry.presentationEraseActive || entry.presentationOpacity < 1.f)) {
                // The last mask can already be canonical while a following
                // brush still owns the transient presentation. Keep slicing
                // the same ordered replay through that handoff.
                liveErase = true;
                if (version == 4 && !entry.presentationEraseMasks.empty()) movingEraseBodies_ = true;
            }
        } else textureOnly = false;
        if(entry.contributesPixels && std::holds_alternative<ImageReferenceCommand>(entry.command))++imageCount_;
        const auto found=bodyDependencies_.find(entry.record.objectId);if(found==bodyDependencies_.end())continue;
        if(!sameBodyIdentity(found->second.identity,preparedBodyIdentity(entry.command)))bodyDependencies_.erase(found);
        else found->second.seen=tick_+1;
    }
    // Keep the ordered working surface only for this transient demand.
    // Never let a masked prefix become a canonical append source.
    if (stagedTextureErase_ != (textureOnly && liveErase)) {
        stagedTextureErase_ = textureOnly && liveErase;
        resetPreparation("texture-erase-handoff");
    }
    sources_.inkPlane = inkPlaneFrame_ != 0;
    std::erase_if(bodyDependencies_,[&](const auto& item){return item.second.seen!=tick_+1;});
}

void SkiaRenderCache::evict(std::size_t bytes){
    while(!entries_.empty()&&(work.retainedBytes+work.bodyPixelBytes>options.maxBytes-bytes||entries_.size()+std::size_t(bool(bodyPixels_))>=options.maxEntries)){
        auto victim=std::min_element(entries_.begin(),entries_.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});
        eraseEntry(victim);++work.evictions;
    }
}
sk_sp<SkPicture> SkiaRenderCache::coverage(const ReferenceTraversalEntry& source,
    const RenderGroup& group,const SkRect& support){
    // V3 AA width depends on the actual device matrix. A picture recorded at
    // identity cannot be used as a camera-independent exact coverage source.
    if(std::get<CompactStrokeReferenceCommand>(source.command).content.get().stroke.config.algorithmVersion==3)return nullptr;
    AXIOM_FRAME_TIMING_SCOPE(coverageTiming,coverage_record);
    const auto& r=group.revisions;
    auto found=coverage_.find(source.record.objectId);
    if(found!=coverage_.end()){
        const auto& old=found->second.revisions;
        if(old.content==r.content && old.resource==r.resource){
            found->second.used=tick_;++work.coverageHits;return found->second.picture;
        }
        work.coverageBytes-=found->second.bytes;coverage_.erase(found);
    }
    const auto& stroke=std::get<CompactStrokeReferenceCommand>(source.command).content.get().stroke;
    // Admission bounds shader/recording construction before allocating it.
    const auto estimate=stroke.knots.size()*1024ULL+4096;
    if(estimate>options.maxEntryBytes || estimate>options.maxBytes || !support.isFinite())return nullptr;
    auto token=budget?budget->reserve(resources::ResourceClass::kRecorded,estimate,false):std::optional<std::uint64_t>{};
    if(budget&&!token)return nullptr;
    resources::ResourceLease lease(budget,token.value_or(0));
    if(workId_==UINT64_MAX)return nullptr;
    const auto job=++workId_;
    if(!scheduler_.submit({job,1,scheduling::WorkPriority::kVisible,0,{},static_cast<std::size_t>(estimate)}))return nullptr;
    const auto admitted=scheduler_.take();if(!admitted||admitted->id!=job)return nullptr;
    SkPictureRecorder recorder;
    auto* canvas=recorder.beginRecording(support.makeOutset(2,2));
    G5_ROUTE(g5RecordRoute,g5::Route::recording);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
    if(g5::enabled())g5::observeTarget(reinterpret_cast<std::uintptr_t>(canvas),3,0,0,0,options.gpuCoverageCandidate);
#endif
    // Recording has no GPU context. Carry the target realization explicitly;
    // white GPU coverage uses fixed-function SrcOver rather than destination-
    // reading Lighten. CPU recordings keep the pinned evaluator unchanged.
    drawCompactCoverageToSkCanvas(*canvas,stroke.config,stroke.knots,0,-1,stroke.seed,true,true,
        options.gpuCoverageCandidate&&surface_->recordingContext());
    auto picture=recorder.finishRecordingAsPicture();(void)scheduler_.finish(job,1);if(!picture)return nullptr;
    const auto bytes=std::max<std::size_t>(picture->approximateBytesUsed(),estimate);
    if(bytes>options.maxEntryBytes || bytes>options.maxBytes)return nullptr;
    if(bytes>estimate&&budget){lease.reset();token=budget->reserve(resources::ResourceClass::kRecorded,bytes,false);if(!token)return nullptr;lease=resources::ResourceLease(budget,*token);}
    while(!coverage_.empty() && (work.coverageBytes>options.maxBytes-bytes || coverage_.size()>=options.maxEntries)){
        auto victim=std::min_element(coverage_.begin(),coverage_.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});
        work.coverageBytes-=victim->second.bytes;coverage_.erase(victim);++work.evictions;
    }
    coverage_.emplace(source.record.objectId,Coverage{r,picture,bytes,tick_,std::move(lease)});
    work.coverageBytes+=bytes;++work.coverageBuilds;return picture;
}
bool SkiaRenderCache::drawTiles(SkCanvas& canvas,const FramePlan& plan){
    if(plan.transparentBackground || plan.background.color[3]!=1.0F ||
       plan.background.mode!=foundation::BackgroundMode::kPlain)return false;
    for(const auto& entry:plan.referenceDrawList.entries){const auto& t=entry.record.transform;
        if(!std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)||!entry.record.eraseMasks.empty()||
           t.a!=1||t.b!=0||t.c!=0||t.d!=1||t.tx!=0||t.ty!=0)return false;
    }
    if(!tiles_||transform_.b!=0||transform_.c!=0||transform_.a<=0||transform_.a!=transform_.d)return false;
    const double px=plan.frame.metrics.physicalWidth/plan.frame.metrics.logicalWidth;
    const double py=plan.frame.metrics.physicalHeight/plan.frame.metrics.logicalHeight;
    const auto clip=canvas.getDeviceClipBounds();
    const foundation::WorldRect world{float((clip.left()/px-transform_.tx)/transform_.a),
        float((clip.top()/py-transform_.ty)/transform_.d),float((clip.right()/px-transform_.tx)/transform_.a),
        float((clip.bottom()/py-transform_.ty)/transform_.d)};
    const auto keys=tiles_->coverage(world,options.tileScale,256);if(keys.empty())return false;
    std::vector<SkIRect> rects;
    for(const auto& key:keys){const auto b=tiles_->bounds(key);
        const double x0=(b.left*transform_.a+transform_.tx)*px,x1=(b.right*transform_.a+transform_.tx)*px;
        const double y0=(b.top*transform_.d+transform_.ty)*py,y1=(b.bottom*transform_.d+transform_.ty)*py;
        if(std::floor(x0)!=x0||std::floor(x1)!=x1||std::floor(y0)!=y0||std::floor(y1)!=y1)return false;
        if(std::max({std::abs(x0),std::abs(x1),std::abs(y0),std::abs(y1)})>1e8)return false;
        auto rect=SkIRect::MakeLTRB(int(x0),int(y0),int(x1),int(y1));if(!rect.intersect(clip))return false;rects.push_back(rect);
    }
    const auto requests=tiles_->requests(world,options.tileScale,256);work.tileRequests+=requests.size();
    for(const auto& request:requests)tileEntries_.erase(request.key);
    const auto info=surface_->imageInfo();const auto scratchBytes=std::size_t(info.width())*info.height()*4;
    if(!scratch_){auto token=budget?budget->reserve(resources::ResourceClass::kScratch,scratchBytes,true):std::optional<std::uint64_t>{};
        if(budget&&!token)return false;
        resources::ResourceLease lease(budget,token.value_or(0));
        scratch_=canvas.makeSurface(info);if(!scratch_)return false;scratchLease_=std::move(lease);++work.scratchAllocations;}
    const CompactDeviceGrid grid{clip.left(),clip.top(),clip.right(),clip.bottom()};
    for(std::size_t i=0;i<keys.size();++i){const auto key=keys[i];const auto rect=rects[i];
        if(tileEntries_.contains(key)){++work.tileHits;continue;}
        const auto request=std::find_if(requests.begin(),requests.end(),[&](const auto& r){return r.key==key;});
        if(request==requests.end())return false;
        if(workId_==UINT64_MAX)return false;
        const auto job=++workId_;
        if(!scheduler_.submit({job,request->generation,scheduling::WorkPriority::kVisible,0,{},0}))return false;
        const auto admitted=scheduler_.take();if(!admitted||admitted->id!=job)return false;
        struct JobRelease {scheduling::RuntimeScheduler& scheduler;std::uint64_t id,generation;~JobRelease(){(void)scheduler.cancel(id,generation);}} jobRelease{scheduler_,job,request->generation};
        const auto bytes=std::size_t(rect.width())*rect.height()*4;
        if(bytes>options.maxEntryBytes||bytes>options.maxBytes)return false;
        auto token=budget?budget->reserve(resources::ResourceClass::kTile,bytes,true):std::optional<std::uint64_t>{};
        if(budget&&!token)return false;
        resources::ResourceLease lease(budget,token.value_or(0));
        auto* draw=scratch_->getCanvas();draw->save();draw->resetMatrix();draw->clear(SK_ColorTRANSPARENT);draw->clipIRect(rect);
        // Same absolute matrix and original coverage grid; raster only this
        // tile's shading region. No local-origin shader rebasing.
        auto tileList=plan.referenceDrawList;const auto worldBounds=tiles_->bounds(key);
        std::erase_if(tileList.entries,[&](const auto& e){const auto& b=e.record.worldBounds;return b.right<worldBounds.left||b.left>worldBounds.right||b.bottom<worldBounds.top||b.top>worldBounds.bottom;});
        const FramePlan tilePlan{plan.frame,std::move(tileList),plan.background,plan.transparentBackground,plan.isolateEraseMasks,plan.colorMode};
        const auto result=drawReferencePlanToSkCanvas(*draw,tilePlan,nullptr,nullptr,true,nullptr,&grid,validationProofs.get());
        draw->restore();if(result.code!=BackendSubmissionCode::kAccepted)return false;
        auto crop=canvas.makeSurface(info.makeWH(rect.width(),rect.height()));if(!crop)return false;
        crop->getCanvas()->clear(SK_ColorTRANSPARENT);crop->getCanvas()->drawImage(scratch_->makeImageSnapshot(),static_cast<SkScalar>(-rect.left()),static_cast<SkScalar>(-rect.top()));
        auto image=crop->makeImageSnapshot();if(!image||!tiles_->complete(*request))return false;
        tileEntries_.emplace(key,TileEntry{request->generation,image,rect,std::move(lease)});(void)scheduler_.finish(job,request->generation);++work.tileRasters;
    }
    canvas.save();canvas.resetMatrix();for(const auto& key:keys){const auto& e=tileEntries_.at(key);canvas.drawImage(e.image,static_cast<SkScalar>(e.device.left()),static_cast<SkScalar>(e.device.top()));}canvas.restore();
    return true;
}
void SkiaRenderCache::eraseEntry(std::unordered_map<foundation::ObjectId,Entry,foundation::ObjectIdHash>::iterator it){
    if(it->second.clean.image)work.retainedBytes-=it->second.bytes;
    if(!it->second.material||it->second.material.use_count()==1)work.retainedBytes-=it->second.bytes;
    entries_.erase(it);work.entries=entries_.size();
}
bool SkiaRenderCache::sameMaskSource(const ReferenceTraversalEntry& entry,const Entry& resident)const{
    const auto* command=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
    if(!command||entry.geometryChunked||!entry.contributesPixels||entry.presentationEraseActive||
       !entry.presentationEraseMasks.empty()||entry.presentationOpacity!=1.f||!resident.image||
       !resident.material||resident.material.use_count()!=1)return false;
    const auto& material=*resident.material;
    if(material.targetEpoch!=targetEpoch_||material.resourceEpoch!=resourceEpoch_||
       material.transform!=entry.record.transform||material.properties!=entry.record.properties||
       material.colorMode!=entry.colorMode)return false;

    // Only the mask history may differ. The effect stamp also covers properties,
    // compared above. Keep every other pixel dependency, including the clip.
    const auto* group=groups_.find(entry.record.objectId);
    const auto* previous=std::get_if<CompactStrokeReferenceCommand>(&material.command);
    if(!group||!previous||previous->content!=command->content)return false;
    auto prior=resident.validity;
    prior.revisions.effect=group->revisions.effect;
    return RenderSourceResolver::resolve(prior,{group->revisions,targetEpoch_,false})==RenderSourceKind::kRasterCache;
}
bool SkiaRenderCache::canReuseCleanCrop(const ReferenceTraversalEntry& entry,const Entry& resident)const{
    if(!sameMaskSource(entry,resident))return false;
    const auto& config=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke.config;
    return ((config.algorithmVersion==1&&config.family==foundation::InkFamily::kRound)||
            isWatercolorWash(std::get<CompactStrokeReferenceCommand>(entry.command)))&&
        (resident.material->masks.empty()||resident.clean.image);
}

SkIRect SkiaRenderCache::materialDamage(const ReferenceTraversalEntry& entry,const Entry& resident,
    const SkMatrix& matrix)const{
    if(!sameMaskSource(entry,resident)||!resident.material->coverageMaterial)return SkIRect::MakeEmpty();
    // Mask IDs are sorted. Insertions and undo can change the middle of a
    // history. Bound the changed portions on BOTH sides, preserving order.
    const auto& before=std::as_const(resident.material->masks);
    const auto& after=entry.record.eraseMasks;
    std::size_t first=0,a=before.size(),b=after.size();
    while(first<a&&first<b&&before[first]==after[first])++first;
    while(a>first&&b>first&&before[a-1]==after[b-1]){--a;--b;}
    SkRect changedMaskBounds=SkRect::MakeEmpty();
    const auto extend=[&](const auto& masks,std::size_t end){
        for(auto i=first;i<end;++i){
            const auto* sweep=std::get_if<semantic::SweptCircleMask>(&masks[i].geometry);
            if(!sweep)return false;
            for(const auto& segment:sweep->segments){
                SkRect box;
                if(!feedbackMaskBounds(segment,matrix,box))return false;
                if(box.intersect(SkRect::Make(resident.bounds)))changedMaskBounds.join(box);
            }
        }
        return true;
    };
    if(!extend(before,a)||!extend(after,b)||changedMaskBounds.isEmpty())return SkIRect::MakeEmpty();
    const auto patch=changedMaskBounds.roundOut();
    // A wide edit is cheaper to rebuild than to copy the predecessor too.
    if(patch.width()*std::int64_t(patch.height())>resident.bounds.width()*std::int64_t(resident.bounds.height())/2)
        return SkIRect::MakeEmpty();
    return patch;
}
bool SkiaRenderCache::equivalentMaterial(const ReferenceTraversalEntry& a,const ReferenceTraversalEntry& b){
    if(a.geometryChunked||b.geometryChunked||a.record.transform!=b.record.transform||a.record.properties!=b.record.properties||
       a.record.eraseMasks.size()!=b.record.eraseMasks.size())return false;
    const auto body=readyBody(a,PreparedConsumer::kCanonical);
    if(!body||body!=readyBody(b,PreparedConsumer::kCanonical))return false;
    for(std::size_t i=0;i<a.record.eraseMasks.size();++i)
        if(a.record.eraseMasks[i].geometry!=b.record.eraseMasks[i].geometry)return false;
    return true;
}
bool SkiaRenderCache::aliasMaterial(const ReferenceTraversalEntry& source,const RenderCacheValidity& validity,
    const SkIRect& crop,foundation::ObjectId id){
    if(id.isZero()||entries_.contains(source.record.objectId)||source.geometryChunked)return false;
    if(entries_.size()+std::size_t(bool(bodyPixels_))>=options.maxEntries){bodyPixels_.reset();work.bodyPixelBytes=0;}
    if(entries_.size()>=options.maxEntries)return false;
    const auto body=readyBody(source,PreparedConsumer::kCanonical);if(!body)return false;
    const auto candidate=entries_.find(id);
    if(candidate==entries_.end())return false;
    const auto& resident=candidate->second;
    const auto& material=resident.material;
    // A ready body is pinned by the prepared owner after full immutable
    // content/config/seed comparison. Per-object revision numbers are not
    // an equivalence proof. All other pixel dependencies are checked here.
    const auto* group=groups_.find(id);
    if(!group||RenderSourceResolver::resolve(resident.validity,{group->revisions,targetEpoch_,false})!=RenderSourceKind::kRasterCache||
       !material||material->body!=body||material->targetEpoch!=targetEpoch_||material->resourceEpoch!=resourceEpoch_||resident.bounds!=crop||
       material->transform!=source.record.transform||material->properties!=source.record.properties||
       material->masks.size()!=source.record.eraseMasks.size()||material->colorMode!=source.colorMode)return false;
    for(std::size_t i=0;i<material->masks.size();++i)
        if(material->masks[i].geometry!=source.record.eraseMasks[i].geometry)return false;
    const auto token=budget->reserve(resources::ResourceClass::kRecorded,sizeof(Entry)+128,true);if(!token)return false;
    Entry alias{validity,resident.image,crop,resident.bytes,tick_,material,resources::ResourceLease(budget,*token)};
    entries_.emplace(source.record.objectId,std::move(alias));AXIOM_FRAME_TIMING_ADD(material_alias_hits,1);++work.hits;work.entries=entries_.size();
    if(auto* execution=RenderExecutionScope::current())execution->reusePixels();return true;
}
SkiaRenderCache::Preparation SkiaRenderCache::prepareTransientMaterial(SkCanvas& canvas,const FramePlan& plan,
    PreparationAllowance& allowance,ImageResourceResolver* images,SkiaTextResources* text){
    // Preparation ignores presentation masks; the transient scene applies them
    // only to complete immutable canonical material. It never publishes scratch.
    SkAutoCanvasRestore restore(&canvas,true);
    canvas.scale(plan.frame.metrics.physicalWidth/plan.frame.metrics.logicalWidth,
        plan.frame.metrics.physicalHeight/plan.frame.metrics.logicalHeight);
    const auto& clip=plan.referenceDrawList.viewportClip;
    canvas.clipRect(SkRect::MakeLTRB(clip.left,clip.top,clip.right,clip.bottom));
    // The effect revision invalidates masked crops, not the immutable white
    // coverage. Never resume an older composite. Require a witness for every
    // live source and recheck it on the actual scratch grid at draw time.
    liveCoverageReady_=false;
    auto remaining=allowance.limits;
    if(!admissionReady_ && movingEraseBodies_ && !stagedBodies_ && sourceAdmission_ && !pending_ && !composite_ &&
       remaining.maxGroups && remaining.maxCoverageSteps && remaining.maxMicroseconds && options.maxEntries &&
       !streamFrame_ && !options.tileCandidate && options.gpuCoverageCandidate && canvas.recordingContext()){
        const auto& entries=plan.referenceDrawList.entries;
        const bool live=std::all_of(entries.begin(),entries.end(),[](const auto& e){
            const auto* cmd=std::get_if<CompactStrokeReferenceCommand>(&e.command);
            return cmd && e.presentationEraseActive && !e.geometryChunked && e.presentationOpacity==1.f &&
                cmd->content.get().stroke.config.algorithmVersion==4;
        });
        if(live && std::any_of(entries.begin(),entries.end(),[](const auto& e){return !e.record.eraseMasks.empty();})){
            // Do not let a later object evict an earlier witness. If the set
            // cannot fit, leave streaming and admission to the normal path.
            bool ready=true;
            for(const auto& e:entries){
                if(!e.contributesPixels||hasPixels(e))continue;
                const auto body=readyBody(e,PreparedConsumer::kDirect);
                const auto matrix=entryMatrix(canvas,plan,e);
                SkMatrix basis;
                if(inkLayers_->exactLiveCoverage(body,matrix,canvas,basis))continue;
                if(!remaining.maxGroups||allowance.exhausted())return Preparation::kPending;
                sk_sp<SkImage> pixels;
                const auto status=inkLayers_->prepareNavigationBody(e,body,matrix,canvas,
                    options,budget,coverageTargets_,work,allowance,pixels,basis,true);
                if(status==SkiaInkLayers::BodyPreparation::kPending)return Preparation::kPending;
                if(status!=SkiaInkLayers::BodyPreparation::kReady ||
                   !inkLayers_->exactLiveCoverage(body,matrix,canvas,basis)){ready=false;break;}
                --remaining.maxGroups;
                if(transientSharedBodyRefused())return Preparation::kPending;
            }
            if(ready){liveCoverageReady_=true;return Preparation::kReady;}
        }
    }
    const auto result=prepare(canvas,plan,remaining,images,text,&allowance);
    if(result==Preparation::kResourcePending||result==Preparation::kRejected)return result;
    if(streamFrame_){
        // Canonical streaming includes no live masks. Use the existing complete
        // transient working-set evaluator when all material cannot reside;
        // never synchronously redraw nonresident sources after preparation.
        stagedBodies_=true;stagedMaterial_=true;
        stagedDemand_=std::count_if(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),
            [&](const auto& entry){return needsPreparedBody(entry);});
        resetPreparation("cache-site-449");return Preparation::kPending;
    }
    return result;
}
bool SkiaRenderCache::restoreBodyPixels([[maybe_unused]] SkCanvas& canvas,const ReferenceTraversalEntry& source,const SkIRect& crop){
    if(!bodyPixels_||source.geometryChunked)return false;
    const auto body=readyBody(source,PreparedConsumer::kCanonical);const auto& pixels=*bodyPixels_;const auto& basis=*pixels.material;
    // This witness pins the prepared body's fully validated immutable content,
    // config and seed. Mask identities never enter body-pixel qualification.
    if(!body||body!=basis.body||basis.targetEpoch!=targetEpoch_||basis.resourceEpoch!=resourceEpoch_||pixels.crop!=crop||
       basis.transform!=source.record.transform||basis.properties!=source.record.properties)return false;
    (void)basis.pixels.markGpuUse();auto* target=scratch_->getCanvas();target->resetMatrix();target->clear(SK_ColorTRANSPARENT);
    SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);target->drawImage(pixels.image,float(crop.left()),float(crop.top()),SkSamplingOptions{},&copy);
    ++work.bodyPixelHits;if(auto* execution=RenderExecutionScope::current())execution->reusePixels();return true;
}
void SkiaRenderCache::retainBodyPixels(SkCanvas& canvas,const ReferenceTraversalEntry& source,const SkIRect& crop){
    if(source.geometryChunked||!scratch_)return;
    const auto body=readyBody(source,PreparedConsumer::kCanonical);if(!body)return;
    const auto bytes=std::size_t(crop.width())*crop.height()*4;
    const auto optionalOther=work.retainedBytes+work.coverageBytes+work.retainedRunBytes+work.inkLayerBytes;
    if(!bytes||bytes>options.maxEntryBytes||bytes>options.maxBytes||optionalOther>options.maxBytes-bytes||
       entries_.size()>=options.maxEntries)return;
    // The old artifact is optional. Retirement stays charged through its last
    // real GPU read; a denied replacement simply keeps cooperative raster.
    bodyPixels_.reset();work.bodyPixelBytes=0;
    auto token=budget->reserve(resources::ResourceClass::kRaster,bytes,true);if(!token)return;
    resources::ResourceLease lease(budget,*token);
    auto metadata=budget->reserve(resources::ResourceClass::kRecorded,sizeof(BodyPixels)+sizeof(Material)+sourceMetadataBytes(source)+256,true);if(!metadata)return;
    resources::ResourceLease meta(budget,*metadata);auto bodySource=source;bodySource.record.eraseMasks.clear();bodySource.presentationEraseMasks.clear();
    auto sources=sourcePool->get(bodySource,budget,true);if(!sources)return;
    auto target=canvas.makeSurface(surface_->imageInfo().makeWH(crop.width(),crop.height()));if(!target)return;
    target->getCanvas()->clear(SK_ColorTRANSPARENT);auto image=scratch_->makeImageSnapshot();if(!image)return;
    target->getCanvas()->drawImage(image,float(-crop.left()),float(-crop.top()));image=target->makeImageSnapshot();if(!image)return;
    auto material=std::make_shared<Material>();material->body=body;material->command=source.command;
    material->transform=source.record.transform;material->properties=source.record.properties;material->sources=std::move(*sources);
    material->pixels=std::move(lease);material->metadata=std::move(meta);material->targetEpoch=targetEpoch_;material->resourceEpoch=resourceEpoch_;
    bodyPixels_=BodyPixels{std::move(image),crop,std::move(material),bytes};work.bodyPixelBytes=bytes;++work.bodyPixelBuilds;
}
bool SkiaRenderCache::hasPixels(const ReferenceTraversalEntry& entry)const{
    const auto* group=groups_.find(entry.record.objectId);if(!group)return false;
    const auto found=entries_.find(entry.record.objectId);
    return found!=entries_.end()&&RenderSourceResolver::resolve(found->second.validity,{group->revisions,targetEpoch_,false})==RenderSourceKind::kRasterCache;
}
void SkiaRenderCache::rememberSupport(const ReferenceTraversalEntry& entry,const SkRect& local){
    const auto id=entry.record.objectId;
    if(!sourceAdmission_||!budget||entry.geometryChunked||local.isEmpty()||!local.isFinite()||
       compactCount_<=options.maxEntries||inkSupport_.contains(id))return;
    const auto& config=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke.config;
    if(config.algorithmVersion!=4 &&
       !(config.algorithmVersion==1 && config.family==foundation::InkFamily::kRound))return;
    const auto* group=groups_.find(id);
    if(!group)return;
    const auto token=budget->reserve(resources::ResourceClass::kRecorded,
        sizeof(InkSupport)+sizeof(foundation::ObjectId)+64,false);
    if(!token)return;
    InkSupport support{local,group->revisions.content,resources::ResourceLease(budget,*token)};
    try{inkSupport_.emplace(id,std::move(support));}
    catch(const std::bad_alloc&){/* Optional proof. Unproven objects still draw. */}
}
void SkiaRenderCache::resetMaskRegion() noexcept {
    maskBaseFrame_=0;
    maskRegion_.setEmpty();
    maskRegionLease_.reset();
}
// Repaint the complete raster supports of changed strokes. Keeping the
// rectangles separate avoids rebuilding every stroke inside the bounding
// box of a diagonal gesture. No presentation masks are copied to the scene.
void SkiaRenderCache::updateMaskRegion(const FramePlan& plan, SkCanvas& canvas,
                                       const RenderGroupManager::Update& updates) {
    const auto& entries=plan.referenceDrawList.entries;
    for(const auto& entry:entries){
        const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
        if(!ink || ink->content.get().stroke.config.algorithmVersion!=4)return;
    }
    SkAutoCanvasRestore restore(&canvas,true);
    canvas.resetMatrix();
    const auto& metrics=plan.frame.metrics;
    canvas.scale(metrics.physicalWidth/metrics.logicalWidth,metrics.physicalHeight/metrics.logicalHeight);
    const auto viewport=SkRect::MakeIWH(metrics.physicalWidth,metrics.physicalHeight);
    std::array<SkIRect,RenderGroupManager::Update::maxMaskEdits> rects;
    int count=0;
    for(auto index:updates.maskEdits){
        const auto& entry=entries[index];
        const auto found=inkSupport_.find(entry.record.objectId);
        if(found==inkSupport_.end())return;
        auto area=entryMatrix(canvas,plan,entry).mapRect(found->second.local).makeOutset(4,4);
        if(!area.isFinite() || area.isEmpty())return;
        if(area.intersect(viewport))rects[count++]=area.roundOut();
    }
    if(!count || !budget || !maskRegion_.setRects(rects.data(),count))return;
    const auto token=budget->reserve(resources::ResourceClass::kRecorded,
        maskRegion_.writeToMemory(nullptr)+64,false);
    if(!token){maskRegion_.setEmpty();return;}
    maskRegionLease_=resources::ResourceLease(budget,*token);
}
bool SkiaRenderCache::outsideInkClip(SkCanvas& canvas,const FramePlan& plan,
    const ReferenceTraversalEntry& entry,const SkIRect& clip,const SkRegion* region)const{
    if(entry.geometryChunked||inkSupport_.empty())return false;
    const auto found=inkSupport_.find(entry.record.objectId);
    if(found==inkSupport_.end())return false;
    // Use the current object and view transforms, including DPR, never a
    // viewport-clipped rectangle from an older camera or a scene estimate.
    const auto device=entryMatrix(canvas,plan,entry).mapRect(found->second.local).makeOutset(4,4);
    return device.isFinite() && !device.isEmpty() &&
        (!SkRect::Intersects(device,SkRect::Make(clip)) || (region && !region->intersects(device.roundOut())));
}
bool SkiaRenderCache::needsPreparedBody(const ReferenceTraversalEntry& entry)const noexcept{
    const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
    return options.enabled&&options.gpuCoverageCandidate&&surface_&&surface_->recordingContext()&&preparedGeometry&&
        compact&&compact->content.get().stroke.config.algorithmVersion==4&&entry.contributesPixels;
}
SkiaRenderCache::Preparation SkiaRenderCache::prepareBody(const ReferenceTraversalEntry& entry,PreparationAllowance& allowance){
    if(!needsPreparedBody(entry))return Preparation::kReady;
    auto found=bodyDependencies_.find(entry.record.objectId);
    const auto identity=preparedBodyIdentity(entry.command);
    if(found!=bodyDependencies_.end()&&!sameBodyIdentity(found->second.identity,identity)){
        bodyDependencies_.erase(found);found=bodyDependencies_.end();
    }
    // Copies share one immutable body. A ready lookup neither builds geometry
    // nor scans its history. Keep a charged representative dependency alive;
    // the other aliases do not require a second per-object body reservation.
    std::shared_ptr<const PreparedNavigationGeometry> resident;
    if(movingEraseBodies_){
        resident=preparedGeometry->lookup(entry,PreparedConsumer::kDirect);
        if(resident&&std::any_of(bodyDependencies_.begin(),bodyDependencies_.end(),[&](const auto& held){return held.second.body==resident;}))return Preparation::kReady;
    }
    if(found==bodyDependencies_.end()){
        if(bodyDependencies_.size()>=options.maxEntries)return Preparation::kResourcePending;
        constexpr auto charge=sizeof(BodyDependency)+sizeof(foundation::ObjectId)+128;
        auto token=budget?budget->reserve(resources::ResourceClass::kRecorded,charge,true):std::optional<std::uint64_t>{};
        while(budget&&!token&&preparedGeometry->reclaimUnused())token=budget->reserve(resources::ResourceClass::kRecorded,charge,true);
        if(!token&&validationProofs){validationProofs->reclaimFor(budget);token=budget->reserve(resources::ResourceClass::kRecorded,charge,true);}
        if(!token)return Preparation::kResourcePending;
        resources::ResourceLease metadata(budget,*token);
        auto body=resident?std::move(resident):preparedGeometry->request(entry,options,budget);
        if(!body)return preparedGeometry->requestRejected()?Preparation::kRejected:Preparation::kResourcePending;
        found=bodyDependencies_.emplace(entry.record.objectId,BodyDependency{identity,std::move(body),std::move(metadata)}).first;
    }
    const auto& body=found->second.body;
    while(!body->ready()){
        if(body->failed()||!allowance.limits.maxCoverageSteps||!allowance.limits.maxMicroseconds)return Preparation::kRejected;
        if(allowance.exhausted()){++work.preparationYields;return Preparation::kPending;}
        const auto before=allowance.steps;preparedGeometry->advance(body,allowance);
        // A removed/cancelled owner cannot advance this job. Re-admit through
        // the same bounded path on the next dirty retry, never a legacy leaf.
        if(allowance.steps==before){bodyDependencies_.erase(found);return Preparation::kPending;}
    }
    return Preparation::kReady;
}
void SkiaRenderCache::stageInkAppend(const FramePlan& plan) noexcept {
    // The caller holds the full old plane. Its optional per-object crops
    // must not crowd out the next plane. Release leases normally (including
    // GPU retirement), then prepare only the suffix on the working surface.
    releaseMaterialSources(false);
    bodyDependencies_.clear();
    stagedBodies_=true;
    stagedDemand_=std::count_if(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),
        [&](const auto& entry){return needsPreparedBody(entry);});
}

SkiaRenderCache::Preparation SkiaRenderCache::prepareBodies(SkCanvas& canvas,const FramePlan& plan,PreparationAllowance& allowance){
    if(!options.enabled||!options.gpuCoverageCandidate||!canvas.recordingContext()||!preparedGeometry)return Preparation::kReady;
    if(!sourceAdmission_)return Preparation::kResourcePending;
    // With no resident pixels, every contributing V4 entry requires a
    // body. Only reuse the staging decision. A lower demand, changed quota
    // or newly resident pixels still go through ordinary admission.
    if (stagedBodies_ && sources_.canonical && admittedPlan_.lock().get() == &plan &&
        entries_.empty() && surface_ && surface_->recordingContext() &&
        sources_.contourCount > options.maxEntries && sources_.contourCount >= stagedDemand_)
        return Preparation::kReady;
    // Do not spend the preparation slice recounting an oversized prefix.
    // This bounds only admission. The working set still prepares every
    // required body in painter order, including after replay invalidation.
    const auto demands=bodyDemandForAdmission(plan.referenceDrawList.entries,options.maxEntries,stagedBodies_,stagedDemand_,
        [&](const auto& e){return needsPreparedBody(e)&&(!hasPixels(e)||e.presentationEraseActive);});
    // A strictly smaller demand gets one normal-residency admission attempt.
    // Same-demand retries retain their cooperative staged progress and latch.
    if(stagedBodies_&&demands<stagedDemand_){
        stagedBodies_=false;stagedMaterial_=false;stagedDemand_=0;bodyDependencies_.clear();resetPreparation("cache-site-543");
    }
    if(demands>options.maxEntries&&!stagedBodies_&&!movingEraseBodies_){
        stagedDemand_=demands;stagedBodies_=true;bodyDependencies_.clear();resetPreparation("cache-site-546");
    }
    // An oversized unique body set remains staged. Re-admitting the full
    // prefix before every staged step discards the same job indefinitely.
    if(stagedBodies_&&(stagedMaterial_||!movingEraseBodies_||demands>options.maxEntries))return Preparation::kReady;
    for(const auto& entry:plan.referenceDrawList.entries){
        if(!needsPreparedBody(entry)||(hasPixels(entry)&&!entry.presentationEraseActive))continue;
        const auto result=prepareBody(entry,allowance);
        if(result==Preparation::kResourcePending){
            // Optional whole-demand residency is not a document limit. The
            // existing ordered staging consumes/reclaims one body at a time.
            stagedDemand_=demands;stagedBodies_=true;bodyDependencies_.clear();resetPreparation("cache-site-557");return Preparation::kReady;
        }
        if(result!=Preparation::kReady)return result;
    }
    if(stagedBodies_&&movingEraseBodies_){
        // Same-demand staging is a pixel-residency decision, not a permanent
        // veto on an affordable active body set. All current bodies are now
        // ready and pinned under the existing quota. Use the existing ordered
        // damage renderer and independent body/history mask tiles. Obsolete
        // composite pixels cannot represent the new active prefix.
        stagedBodies_=false;stagedDemand_=0;resetPreparation("cache-site-567");
    }
    return Preparation::kReady;
}
SkiaRenderCache::Preparation SkiaRenderCache::prepareWorkingSet(SkCanvas& canvas,const FramePlan& plan,
    PreparationAllowance& allowance,ImageResourceResolver* images,SkiaTextResources* text,bool direct,
    const EditingOverlay* overlay,const InkReplay* replay) try {
    if(!stagedBodies())return Preparation::kReady;
    if(!sourceAdmission_)return Preparation::kResourcePending;
    if(!allowance.limits.maxGroups||!allowance.limits.maxCoverageSteps||!allowance.limits.maxMicroseconds)return Preparation::kRejected;
    const auto* creation=overlay&&overlay->creationPreview()?&*overlay->creationPreview():nullptr;
    if(creation)replay=nullptr;
    const auto* route=creation?overlay->creationRoute():nullptr;
    const bool creationChanged=bool(creation)!=bool(stagedCreation_)||
        (creation&&*creation!=*stagedCreation_)||bool(route)!=bool(stagedCreationRoute_)||
        (route&&*route!=*stagedCreationRoute_);
    if(creationChanged){
        resetPreparation("cache-site-581");stagedCreation_.reset();stagedCreationRoute_.reset();stagedCreationLease_.reset();
        if(creation){
            // One derived creation object, charged before copying it. Reuse
            // the existing UI-owned value and drawing helper; no projection
            // or alternate semantic/brush owner is introduced here.
            std::size_t bytes=sizeof(semantic::ObjectRecord)+4096+sourceContentBytes(creation->content)+
                creation->properties.entries.capacity()*sizeof(semantic::PropertyEntry)+
                creation->erase_masks.capacity()*sizeof(semantic::EraseMaskRecord);
            for(const auto& mask:creation->erase_masks)std::visit([&](const auto& g){
                if constexpr(requires{g.segments;})bytes+=g.segments.capacity()*sizeof(semantic::EraseCubicSegment);
                if constexpr(requires{g.path.commands;})bytes+=g.path.commands.capacity()*sizeof(typename std::remove_cvref_t<decltype(g.path.commands)>::value_type);
            },mask.geometry);
            for(const auto& p:creation->properties.entries)if(const auto* v=std::get_if<semantic::StrokeStyleValue>(&p.value))
                if(const auto* stroke=std::get_if<semantic::SolidStroke>(v))if(const auto* dash=std::get_if<semantic::DashPattern>(&stroke->dash))bytes+=dash->segments.capacity()*sizeof(double);
            if(route)bytes+=sizeof(*route)+route->route.capacity()*sizeof(foundation::WorldPoint)+route->sketchObstacles.capacity()*sizeof(foundation::WorldRect);
            const auto token=reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRecorded,bytes);
            if(!token)return Preparation::kResourcePending;
            stagedCreationLease_=resources::ResourceLease(budget,*token);stagedCreation_=*creation;if(route)stagedCreationRoute_=*route;
        }
    }
    bindReplay(replay);
    if(compositeReady_)return Preparation::kReady;
    SkAutoCanvasRestore restore(&canvas,true);
    canvas.scale(plan.frame.metrics.physicalWidth/plan.frame.metrics.logicalWidth,
        plan.frame.metrics.physicalHeight/plan.frame.metrics.logicalHeight);
    const auto& clip=plan.referenceDrawList.viewportClip;
    canvas.clipRect(SkRect::MakeLTRB(clip.left,clip.top,clip.right,clip.bottom));
    const auto frameBytes=std::size_t(surface_->width())*surface_->height()*4;
    const auto tileBytes=std::size_t(std::min(256,surface_->width()))*std::min(256,surface_->height())*4;
    if(tileBytes>options.sharedMaxBytes||frameBytes>(options.sharedMaxBytes-tileBytes)/2)return Preparation::kRejected;
    if(!ensureComposite(canvas,plan,replay))return allocationFailure_;
    auto* destination=composite_->getCanvas();
    const auto yield=[&]{flushPreparation();++work.preparationYields;return Preparation::kPending;};
    const bool budgetGpuHistory = !direct && canvas.recordingContext();
    std::size_t historicalPaths = 0;
    std::size_t built=0;
    const bool nonInk=requiresInkIsolation(plan);
    const auto entries=plan.referenceDrawList.entries.size(),total=creation?entries*2+1:entries;
    for(;preparationCursor_<total;++preparationCursor_){
        // Cull before budget accounting. A long suffix of proven misses
        // requires no geometry work and must not postpone publication.
        const bool suffix = replay && replay->damage && preparationCursor_ >= replay->prefix;
        // The clip belongs to this private surface, including across yields.
        // A suffix can itself suspend, so restore only once.
        if (suffix && destination->getSaveCount() > 1) destination->restore();
        const auto* repairDamage = replay && !suffix ? replay->damage : nullptr;
        if(replay&&!suffix&&!replayFirst_&&(replay->clip.isEmpty()||
           outsideInkClip(canvas,plan,plan.referenceDrawList.entries[preparationCursor_],
                          replay->clip,replay->sparse?&maskRegion_:repairDamage))){
            if(direct)++work.eraseCulledSources;
            continue;
        }
        if(built>=allowance.limits.maxGroups||allowance.exhausted()||
           historicalPaths>=kHistoricalMaskPathsPerSlice)return yield();
        if(creation&&preparationCursor_==entries){
            drawTransientObjectToSkCanvas(*composite_->getCanvas(),plan,*creation,route);++built;++allowance.steps;continue;
        }
        const auto index=creation&&preparationCursor_>entries?preparationCursor_-entries-1:preparationCursor_;
        const auto& entry=plan.referenceDrawList.entries[index];
        if(!entry.contributesPixels||(creation&&(isInkReference(entry)!=(preparationCursor_>entries))))continue;
        if(!needsPreparedBody(entry)){
            // Direct material layers must keep the full device grid, even
            // when the destination clip only contains narrow disjoint strips.
            const CompactDeviceGrid grid{0, 0, surface_->width(), surface_->height(), nullptr, repairDamage};
            drawValidatedReferenceRangeToSkCanvas(*destination,plan,index,index+1,images,text,
                                                  true,nullptr,repairDamage?&grid:nullptr);
            if (budgetGpuHistory || stagedTextureErase_) historicalPaths += historicalMaskPathCount(entry);
            ++built;++allowance.steps;continue;
        }
        const auto prepared=prepareBody(entry,allowance);
        if(prepared!=Preparation::kReady){if(prepared==Preparation::kResourcePending&&reclaimPreparation)reclaimPreparation(tileBytes);return prepared;}
        const auto geometry=readyBody(entry,direct?PreparedConsumer::kDirect:PreparedConsumer::kCanonical);
        if(geometry)rememberSupport(entry,geometry->support());
        if(allowance.exhausted())return yield();
        const bool isolated=requiresInkEntryIsolation(entry,nonInk)||canRetainCompact(canvas,entry)||entry.presentationEraseActive||
            !entry.presentationEraseMasks.empty()||entry.presentationOpacity!=1.0F||
            (plan.isolateEraseMasks&&!entry.record.eraseMasks.empty());
        if(isolated&&!ensureScratch(canvas,true))return allocationFailure_;
        auto* target=(isolated?scratch_:composite_)->getCanvas();
        const auto* group=groups_.find(entry.record.objectId);if(!group)return Preparation::kRejected;
        const RenderCacheValidity validity{group->revisions,targetEpoch_,false};
        const auto& stroke=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
        if(!pending_){
            if(isolated){target->resetMatrix();target->clear(SK_ColorTRANSPARENT);}
            configureScratch(*target,plan,entryMatrix(canvas,plan,entry));
            const auto bounds=target->getDeviceClipBounds();
            const CompactDeviceGrid grid{bounds.left(),bounds.top(),bounds.right(),bounds.bottom(),
                replay&&replay->localMask&&!direct&&isolated?&replay->clip:nullptr};
            auto job=std::make_unique<CompactStrokeRasterJob>(*target,stroke.config,stroke.knots,grid.bodyClip?&grid:nullptr,
                options.gpuCoverageCandidate,budget,std::min(options.maxEntryBytes,options.maxBytes),reclaimRecorded,true,
                geometry,direct);
            target->restore();pending_=std::make_unique<Pending>(Pending{entry.record.objectId,validity,{},std::move(job)});
        }
        bool complete=false;
        do{
            configureScratch(*target,plan,entryMatrix(canvas,plan,entry));CompactRasterWork rasterWork;
            try{complete=pending_->raster->step(*target,stroke.config,stroke.knots,stroke.seed,coverageTargets_,options.gpuCoverageCandidate,&rasterWork,entry.colorMode,nullptr,repairDamage);}
            catch(...){target->restore();throw;}
            target->restore();noteCoverage(rasterWork);++allowance.steps;++work.preparationCoverageSteps;
            if(pending_->raster->resourcePending()){
                // Prefix and current body/job survive quota retry. Reclaim only
                // unreferenced prepared cache entries and existing optional work.
                while(preparedGeometry->reclaimUnused()){}
                if(reclaimPreparation)reclaimPreparation(tileBytes);
                flushPreparation();return Preparation::kResourcePending;
            }
            if(!complete&&allowance.exhausted())return yield();
        }while(!complete);
        configureScratch(*target,plan,entryMatrix(canvas,plan,entry));
        // Clear operations cannot affect transparent pixels outside this
        // isolated body's support. Keep the full device clip for surviving
        // masks so Skia applies the same edge coverage.
        const auto support=isolated&&geometry?target->getTotalMatrix().mapRect(geometry->support()).makeOutset(2,2):SkRect::MakeEmpty();
        SkIRect inkPixels=SkIRect::MakeEmpty();
        if(support.isFinite())support.roundOut(&inkPixels);
        const bool canCull=!inkPixels.isEmpty()&&inkPixels.intersect(target->getDeviceClipBounds());
        const auto drawnPaths = drawHistoricalMasks(*target,entry,canCull&&budgetGpuHistory?&inkPixels:nullptr);
        if (budgetGpuHistory) historicalPaths += drawnPaths;
        if(direct&&replay)drawFeedbackDamageMasks(*target,entry.presentationEraseMasks,replay->clip);
        else drawPresentationEraseMasksToSkCanvas(*target,entry);
        target->restore();
        if(isolated){
            SkPaint paint;paint.setAlphaf(std::clamp(entry.presentationOpacity,0.0F,1.0F));
            // Keep the raster job's original AA grid and mask clip. Its full
            // scratch surface is transparent outside the exact device support.
            // Avoid blending a viewport of transparent pixels for every mark.
            SkAutoCanvasRestore crop(destination,canCull);
            if(canCull)destination->clipIRect(inkPixels);
            destination->drawImage(scratch_->makeImageSnapshot(),0,0,SkSamplingOptions{},&paint);
        }
        pending_.reset();bodyDependencies_.erase(entry.record.objectId);++built;++work.rasterizedGroups;
    }
    if(direct&&overlay)drawTransientChrome(*composite_->getCanvas(),plan,*overlay);
    if(!finishComposite())return Preparation::kResourcePending;
    flushPreparation();return Preparation::kReady;
} catch (const std::bad_alloc&) {
    // A mixed staged pass can enter synchronous legacy coverage without
    // going through prepare(). Discard the partially painted plane and
    // release its leases before either canonical or transient retry.
    clear();
    return Preparation::kResourcePending;
}
SkiaRenderCache::Preparation SkiaRenderCache::prepare(
    SkCanvas& canvas,const FramePlan& plan,const RenderPreparationBudget& slice,ImageResourceResolver* images,SkiaTextResources* text,PreparationAllowance* shared,const InkReplay* replay,bool changedView){
    G5_SCOPE(g5Prepare,g5::Tag::prepare,g5::Purpose::none);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    diagnosticProgress("prepare-before","entry",-1,shared);
    struct ProgressEnd {std::function<void()> run;~ProgressEnd(){run();}} snrEnd{[&]{diagnosticProgress("prepare-after","return",-1,shared);}};
#endif
    G5_ROUTE(g5PreparedRoute,g5::Route::canonical_prepared);

    bindReplay(replay);
    if(!sourceAdmission_)return Preparation::kResourcePending;
    if(!options.enabled||options.tileCandidate||!slice.maxGroups||!slice.maxMicroseconds||!slice.maxCoverageSteps||
       !options.maxEntries)return Preparation::kFallback;
    PreparationAllowance local(slice);auto& allowance=shared?*shared:local;
    // Standalone private cache consumers use this same admission entry point.
    // A ready miss resumes the existing job; it cannot just yield forever.
    const auto bodies=prepareBodies(canvas,plan,allowance);
    if(bodies!=Preparation::kReady)return bodies;
    if(stagedBodies_){
        SkAutoCanvasRestore restore(&canvas,true);canvas.resetMatrix();
        return prepareWorkingSet(canvas,plan,allowance,images,text,false,nullptr,replay);
    }
    // A large object-only view otherwise records and flushes every visible
    // path in the final present. Keep the old display while a private,
    // budgeted plane converges. A denied optional plane keeps Direct.
    const auto& visible=plan.referenceDrawList.entries;
    // Cold image decoding belongs to the same cooperative work surface.
    // A single source may consume the entire remaining time allowance.
    const bool manyImages=images && imageCount_>=kImageBatchThreshold;
    if(!replay && !admissionReady_ && !settlingObjects_ && budget &&
       (manyImages || (changedView && visible.size()>=1536)) &&
       canvas.recordingContext() && !composite_ && !compositeReady_ &&
       std::all_of(visible.begin(),visible.end(),[](const auto& entry){
            return !isInkReference(entry) && !entry.presentationEraseActive &&
                   entry.presentationEraseMasks.empty() && entry.presentationOpacity==1;
       }) && acquireWorkSurface(canvas,composite_,compositeLease_,false,resources::ResourceClass::kCanonicalFrame)){
        settlingObjects_=true;
        // Keep the first slice's crop policy across retries. Panning reuses
        // translated object runs, zooming preserves the Direct AA sequence.
        settlingRuns_=canonicalObjects_;
        preparationCursor_=0;
        drawReferenceBackgroundToSkCanvas(*composite_->getCanvas(),plan);
    }
    if(settlingObjects_){
        if(compositeReady_)return Preparation::kReady;
        (void)compositeLease_.markGpuUse();
        ++work.preparationSlices;
        std::size_t batches=0;
        // Use the same 32-object windows as the steady-state raster cache.
        // Cap pending GPU work even when recording it is inexpensive.
        constexpr std::size_t maxBatches=32;
        while(preparationCursor_<visible.size()){
            if(batches>=std::min(slice.maxGroups,maxBatches) || allowance.exhausted()){
                flushPreparation();++work.preparationYields;
                return Preparation::kPending;
            }
            const auto end=std::min(preparationCursor_+kObjectRunLength,visible.size());
            ++allowance.steps;
            ++batches;
            do {
                auto stop=end;
                if(manyImages){
                    // A cold image may consume the remaining time on its own.
                    // Keep warm hits in the usual 32-object scheduling window.
                    for(auto i=preparationCursor_;i<end;++i){
                        if(std::holds_alternative<ImageReferenceCommand>(visible[i].command)){
                            stop=i+1;
                            break;
                        }
                    }
                }
                drawValidatedReferenceRangeToSkCanvas(*composite_->getCanvas(),plan,
                    preparationCursor_,stop,images,text,true,settlingRuns_?this:nullptr);
                if(auto* execution=RenderExecutionScope::current();execution && (execution->pending() || execution->rejected())){
                    resetPreparation("object plane not ready");
                    return execution->rejected()?Preparation::kRejected:Preparation::kResourcePending;
                }
                preparationCursor_=stop;
            } while(preparationCursor_<end && !allowance.exhausted());
        }
        if(!finishComposite())return Preparation::kResourcePending;
        flushPreparation();
        return Preparation::kReady;
    }
    // Admission is reused only while begin() has verified all group revisions,
    // target/metrics/resource stamps and camera. Never retain a plan pointer.
    if(!admissionReady_){
        AXIOM_FRAME_TIMING_SCOPE(scanTiming,prepare_scan);
        std::uint64_t bytes=0;std::size_t admitted=0,missingRasterBytes=0;
        admissionSummary_={};
        admissionSummary_.isolatedInk=requiresInkIsolation(plan);
        // The index lives only during admission. Retain one source ID per
        // equivalent material across slices, never a borrowed plan pointer.
        using MaterialKey=std::tuple<std::uint64_t,int,int,int,int,std::size_t>;
        std::multimap<MaterialKey,const ReferenceTraversalEntry*> materials;
        for(const auto& entry:plan.referenceDrawList.entries){
            const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
            if(compact&&compact->content.get().stroke.config.algorithmVersion==3)admissionSummary_.hasV3=true;
            // entryMatrix already contains the object affine. A moved stroke
            // needs the same bounded preparation as identity ink; routing it
            // Direct makes every camera update synchronously raster it again.
            // V4 masks affect completed material, not the pinned body evaluator.
            // Keep its body cooperative; applying masks via Direct here made
            // an individual entry bypass the owner's coverage quantum.
            // A masked V1 object is eligible only with a complete, isolated
            // clean source on the same device grid. A cold miss keeps Direct.
            const bool masked=!entry.record.eraseMasks.empty();
            const auto old=compact?entries_.find(entry.record.objectId):entries_.end();
            bool current=old!=entries_.end()&&hasPixels(entry);
            // A streamed mask pass can leave the clean material at its original
            // effect revision. Undo may requalify it only after both histories
            // are empty and every non-mask pixel dependency still matches.
            const bool cleanContour=!current && old!=entries_.end() && needsPreparedBody(entry) &&
                sameMaskSource(entry,old->second) && old->second.material->masks.empty();
            if(cleanContour && !masked){
                old->second.validity.revisions.effect=groups_.find(entry.record.objectId)->revisions.effect;
                current=true;
            }
            // Keep a GPU wash on the same device grid for cold and warm
            // masks. A Direct layer requantizes translucent overlap even
            // outside the swept area.
            const bool wash=compact&&canvas.recordingContext()&&options.gpuCoverageCandidate&&
                !entry.geometryChunked&&isWatercolorWash(*compact);
            const bool reuseClean=compact&&(wash||compact->content.get().stroke.config.algorithmVersion==1)&&
                (masked||!current)&&old!=entries_.end()&&canvas.recordingContext()&&
                (plan.isolateEraseMasks||requiresInkEntryIsolation(entry,admissionSummary_.isolatedInk))&&
                canReuseCleanCrop(entry,old->second) &&
                // A direct erase used a bounded layer on this grid. On redo
                // preserve its mask AA phase even if undo has since finished
                // an unmasked crop on the full-frame scratch.
                !(!wash && masked && roundCoverage_.get(entry, entryMatrix(canvas,plan,entry), options,budget,work,false));
            if(!compact||!entry.contributesPixels||(masked&&
               compact->content.get().stroke.config.algorithmVersion!=4&&!wash&&!reuseClean)){
                admissions_.insert_or_assign(entry.record.objectId,Admission{{},AdmissionKind::kDirect});
                AXIOM_FRAME_TIMING_ADD(prepare_direct,1);
                ++work.preparationDirectEntries;continue;
            }
            auto body=readyBody(entry,PreparedConsumer::kCanonical);
            SkRect support=body?body->support():SkRect::MakeEmpty();
            const bool useBounds=current||reuseClean;
            if(!body&&!useBounds&&needsPreparedBody(entry))return Preparation::kPending;
            if(!body&&!useBounds){
                AXIOM_FRAME_TIMING_ADD(prepare_knots,compact->content.get().stroke.knots.size());
                for(const auto& k:compact->content.get().stroke.knots){
                    if(auto* execution=RenderExecutionScope::current())execution->sourceWork(1,0);
                    const auto radius=ink::compactRadius(compact->content.get().stroke.config,k.pressure);
                    support.join(SkRect::MakeLTRB(float(k.x-radius),float(k.y-radius),float(k.x+radius),float(k.y+radius)));
                }
            }
            if(!useBounds)rememberSupport(entry,support);
            auto device=useBounds?SkRect::Make(old->second.bounds):entryMatrix(canvas,plan,entry).mapRect(support);
            if(!useBounds)device.outset(2,2);
            if(!device.isFinite()){
                admissions_.insert_or_assign(entry.record.objectId,Admission{{},AdmissionKind::kDirect});
                AXIOM_FRAME_TIMING_ADD(prepare_budget,1);
                ++work.preparationDirectEntries;continue;
            }
            SkIRect crop;device.roundOut(&crop);
            if(!crop.intersect(canvas.getDeviceClipBounds())){
                admissions_.insert_or_assign(entry.record.objectId,Admission{SkIRect::MakeEmpty(),AdmissionKind::kEmpty});
                continue;
            }
            const auto& t=entry.record.transform;
            if(!requiresInkEntryIsolation(entry,admissionSummary_.isolatedInk)&&!canRetainCompact(canvas,entry)&&!(plan.isolateEraseMasks&&!entry.record.eraseMasks.empty())&&
               (t.a!=1||t.b!=0||t.c!=0||t.d!=1||t.tx!=0||t.ty!=0)){
                // Direct transformed ink-only material blends onto the actual
                // backdrop. A transparent per-object cache adds a quantization
                // pass. Stream into the bounded full-frame composite instead.
                admissions_.insert_or_assign(entry.record.objectId,Admission{crop,AdmissionKind::kComposite});
                streamFrame_=true;continue;
            }
            const auto allocation=std::uint64_t(crop.width())*crop.height()*4;
            // Count each completed isolated material once, not once per object.
            // Admission is still bounded by maxEntries for all aliases.
            const bool shareable=needsPreparedBody(entry)&&(plan.isolateEraseMasks||
                requiresInkEntryIsolation(entry,admissionSummary_.isolatedInk)||canRetainCompact(canvas,entry));
            foundation::ObjectId materialSource{};
            const bool indexed=shareable&&body&&!entry.geometryChunked&&admitted<options.maxEntries;
            const MaterialKey key{body?body->identity():0,crop.left(),crop.top(),crop.right(),crop.bottom(),
                                  entry.record.eraseMasks.size()};
            if(indexed){
                const auto [first,last]=materials.equal_range(key);
                for(auto it=first;it!=last;++it){
                    const auto& prior=*it->second;
                    if(entry.colorMode!=prior.colorMode||!equivalentMaterial(entry,prior))continue;
                    materialSource=prior.record.objectId;
                    // A later resident may be the only surviving copy. Let
                    // the first source borrow it before rebuilding coverage.
                    if(current&&!hasPixels(prior))admissions_.at(materialSource).materialSource=entry.record.objectId;
                    break;
                }
            }
            const bool alias=!materialSource.isZero();
            // Keep the original Direct route when the pair of crops would
            // displace an already admitted entry or exceed the cache cap.
            const auto charge=allocation+(reuseClean&&masked?allocation:0);
            if(reuseClean&&(crop!=old->second.bounds||allocation>options.maxEntryBytes||
               charge>options.maxBytes||bytes>options.maxBytes-charge||admitted>=options.maxEntries)){
                admissions_.insert_or_assign(entry.record.objectId,Admission{{},AdmissionKind::kDirect});
                ++work.preparationDirectEntries;continue;
            }
            if(allocation>options.maxEntryBytes||allocation>options.maxBytes||(!alias&&bytes>options.maxBytes-allocation)||admitted>=options.maxEntries){
                admissions_.insert_or_assign(entry.record.objectId,Admission{crop,AdmissionKind::kDirect});
                AXIOM_FRAME_TIMING_ADD(prepare_budget,1);
                ++work.preparationBudgetEntries;streamFrame_=true;continue;
            }
            if(!alias){
                bytes+=charge;
                if(!current)missingRasterBytes+=allocation;
            }
            if(indexed&&!alias)materials.emplace(key,&entry);
            ++admitted;
            Admission item{crop,AdmissionKind::kRaster,reuseClean,materialSource};
            item.streamClean=cleanContour && masked && !alias && crop==old->second.bounds;
            if(indexed&&!alias&&!current&&old!=entries_.end()&&old->second.bounds==crop&&
               old->second.material&&old->second.material->body==body)
                item.patch=materialDamage(entry,old->second,entryMatrix(canvas,plan,entry));
            admissions_.insert_or_assign(entry.record.objectId,item);
        }
        // Admission is deterministic for the entire demand. Drop ineligible
        // and stale residents before filling it; never evict a prepared prefix.
        for(auto it=entries_.begin();it!=entries_.end();){
            const auto admissionEntry=admissions_.find(it->first);const auto* group=groups_.find(it->first);
            if(admissionEntry==admissions_.end()||admissionEntry->second.kind!=AdmissionKind::kRaster||!group||
               (!admissionEntry->second.reuseClean&&!admissionEntry->second.streamClean&&admissionEntry->second.patch.isEmpty()&&
                RenderSourceResolver::resolve(it->second.validity,{group->revisions,targetEpoch_,false})!=RenderSourceKind::kRasterCache)){
                auto removed=it++;eraseEntry(removed);
            }else ++it;
        }
        // Check the actual shared pool before preparing a prefix that cannot
        // all reside. Existing resident images remain usable by the stream.
        if(!streamFrame_&&budget&&missingRasterBytes){
            const auto scratchBytes=scratch_?0:std::size_t(surface_->width())*surface_->height()*4;
            const auto cap=options.sharedMaxBytes;
            if(scratchBytes>cap||missingRasterBytes>cap-scratchBytes||
               budget->reserveAvailability(resources::ResourceClass::kRaster,missingRasterBytes+scratchBytes,true)==
                   resources::ResourceBudgetManager::ReserveAvailability::kUnavailable)
                streamFrame_=true;
        }
        // These requirements stay fixed across preparation slices. A raster
        // entry downgraded to direct still needs its non-empty scratch crop.
        for(const auto& [id,item]:admissions_){
            if(item.crop.isEmpty())continue;
            admissionSummary_.needsCoverage=true;
            if(item.kind!=AdmissionKind::kComposite){admissionSummary_.needsScratch=true;break;}
        }
        // Appending can switch to streaming or evict an earlier crop. In
        // either case start at zero: scratch cannot stand in for a prefix.
        if (pending_ && preparationCursor_ && !composite_) {
            const auto job = admissions_.find(pending_->id);
            if (streamFrame_ || job==admissions_.end() || job->second.kind!=AdmissionKind::kRaster ||
                job->second.crop!=pending_->crop ||
                !std::all_of(visible.begin(),visible.begin()+preparationCursor_,
                    [&](const auto& entry){return hasPixels(entry);})) {
                pending_.reset();
                preparationCursor_=0;
            }
        }
        admissionReady_=true;
    }
    if(replay||roundPrefix_)streamFrame_=true;
    if(streamFrame_ && !replay && !roundPrefix_ && options.roundTextureBytes && !preparationCursor_ &&
       canvas.getTotalMatrix()==SkMatrix::Scale(plan.frame.metrics.physicalWidth/plan.frame.metrics.logicalWidth,
                                                plan.frame.metrics.physicalHeight/plan.frame.metrics.logicalHeight) &&
       canvas.isClipRect() &&
       canvas.getDeviceClipBounds()==SkIRect::MakeWH(surface_->width(),surface_->height()) &&
       !plan.transparentBackground && visible.size()<=64 && visible.size()<=options.maxEntries){
        cleanRoundStream_=std::all_of(visible.begin(),visible.end(),[](const auto& entry){
            const auto* cmd=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
            const auto& t=entry.record.transform;
            return cmd && t.a==1 && t.d==1 && t.b==0 && t.c==0 &&
                entry.contributesPixels && !entry.geometryChunked &&
                entry.record.eraseMasks.empty() && !entry.presentationEraseActive &&
                entry.presentationEraseMasks.empty() && entry.presentationOpacity==1 &&
                !entry.record.placement.parent_id && entry.record.directDependencies.empty() &&
                cmd->content.get().stroke.config.algorithmVersion==1 &&
                cmd->content.get().stroke.config.family==foundation::InkFamily::kRound;
        });
    }
    // A streamed frame needs both an ordered destination and an isolated ink
    // target. Optional cache capacity is not the admission cap for this work.
    // Reject structurally impossible requests instead of retrying forever or
    // escaping into an unbounded synchronous renderer.
    const auto frameBytes=std::size_t(surface_->width())*surface_->height()*4;
    const auto buffers=std::size_t(streamFrame_)+std::size_t(admissionSummary_.needsScratch);
    const auto coverageBytes=std::size_t(std::min(256,surface_->width()))*std::min(256,surface_->height())*4;
    const bool hybrid=options.gpuCoverageCandidate&&canvas.recordingContext()&&admissionSummary_.hasV3;
    const auto coverageReserve=admissionSummary_.needsCoverage?coverageBytes*(hybrid?2:1):0;
    if(coverageReserve>options.sharedMaxBytes||
        (buffers&&frameBytes>(options.sharedMaxBytes-coverageReserve)/buffers))return Preparation::kRejected;
    if(compositeReady_)return Preparation::kReady;
    if(streamFrame_&&!ensureComposite(canvas,plan,replay))return allocationFailure_;
    if(streamFrame_&&admissionSummary_.needsScratch&&!ensureScratch(canvas,true))return allocationFailure_;
    if(!admissionSummary_.runsPlanned){
        if(!replay)planRuns(canvas,plan);
        admissionSummary_.runsPlanned=true;
    }
    ++work.preparationSlices;
    const bool budgetGpuHistory = canvas.recordingContext() != nullptr;
    std::size_t historicalPaths = 0;
    std::size_t built=0,patchOutputPixels=0;
    const auto exhausted=[&]{return built>=slice.maxGroups||allowance.exhausted()||
        historicalPaths>=kHistoricalMaskPathsPerSlice||patchOutputPixels>=kMaterialPixelsPerSlice;};
    const auto yield=[&]{
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        diagnosticProgress("prepare-yield","allowance-or-layer",int(Preparation::kPending),&allowance);
#endif
        flushPreparation();++work.preparationYields;return Preparation::kPending;};
    for(;preparationCursor_<plan.referenceDrawList.entries.size();++preparationCursor_){
        const auto& entry=plan.referenceDrawList.entries[preparationCursor_];
        const auto admission=admissions_.find(entry.record.objectId);
        if(admission==admissions_.end())return Preparation::kFallback;
        if (!rasterImageClip_.isEmpty() && !admission->second.crop.isEmpty() &&
            !rasterImageClip_.intersects(admission->second.crop)) {
            // The normal streamed compositor clips this exact source to
            // its admitted device crop. Unbounded effects stay on Direct.
            ++work.rasterImageCulls;
            continue;
        }
        if(roundPrefix_){
            if(preparationCursor_==roundPrefix_){
                composite_->getCanvas()->restore();
                roundPrefix_=0;
            }else if(!admission->second.crop.isEmpty() &&
                     !SkIRect::Intersects(admission->second.crop,roundClip_))continue;
        }
        if(replay&&!replay->first&&(replay->clip.isEmpty()||
           (!admission->second.crop.isEmpty()&&!SkIRect::Intersects(admission->second.crop,replay->clip))))
            continue;
        if(admission->second.kind==AdmissionKind::kEmpty){captureRunEntry(plan,preparationCursor_,nullptr);continue;}
        const bool raster=admission->second.kind==AdmissionKind::kRaster;
        const bool directComposite=admission->second.kind==AdmissionKind::kComposite;
        const bool streamedCompact=streamFrame_&&!raster&&!admission->second.crop.isEmpty();
        if(!raster&&!streamedCompact){
            if(streamFrame_){
                if(exhausted())return yield();
                const auto* command=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
                if(options.roundTextureBytes && command && !entry.geometryChunked &&
                   !entry.presentationEraseActive && entry.presentationEraseMasks.empty() &&
                   !entry.record.placement.parent_id && entry.record.directDependencies.empty() &&
                   entry.presentationOpacity==1 && !entry.record.eraseMasks.empty() &&
                   command->content.get().stroke.config.algorithmVersion==1 &&
                   command->content.get().stroke.config.family==foundation::InkFamily::kRound)
                    drawStreamedRound(*composite_->getCanvas(),plan,entry,images,text);
                else drawValidatedReferenceRangeToSkCanvas(*composite_->getCanvas(),plan,
                    preparationCursor_,preparationCursor_+1,images,text);
                historicalPaths += historicalMaskPathCount(entry);
                noteDirect();++built;++allowance.steps;
            }
            continue;
        }
        const auto* group=groups_.find(entry.record.objectId);if(!group)return Preparation::kFallback;
        const RenderCacheValidity validity{group->revisions,targetEpoch_,false};
        if(raster&&!pending_&&!admission->second.materialSource.isZero())
            aliasMaterial(entry,validity,admission->second.crop,admission->second.materialSource);
        const auto found=entries_.find(entry.record.objectId);
        if(raster&&found!=entries_.end()&&RenderSourceResolver::resolve(found->second.validity,validity)==RenderSourceKind::kRasterCache){
            if(found->second.material)(void)found->second.material->pixels.markGpuUse();
            captureRunEntry(plan,preparationCursor_,found->second.image,found->second.bounds.left(),found->second.bounds.top());
            if(streamFrame_){
                if(exhausted())return yield();
                composite_->getCanvas()->drawImage(found->second.image,float(found->second.bounds.left()),float(found->second.bounds.top()));
                if(isInkReference(entry))++work.inkPixelHits;
                found->second.used=tick_;++work.hits;if(auto* execution=RenderExecutionScope::current())execution->reusePixels();++allowance.steps;
            }
            continue;
        }
        if(exhausted())return yield();
        // Reuse the existing device body/history tiles for canonical isolated
        // v4 sources too. Partial work stays on disposable scratch; each retry
        // clears scratch and resumes already qualified tiles, never a provider.
        const auto* layered=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
        const auto layerBytes=std::uint64_t(admission->second.crop.width()+2*SkiaInkLayers::tileSize)*
            (admission->second.crop.height()+2*SkiaInkLayers::tileSize)*10;
        const auto inkCount=compactCount_;
        const auto tileCount=std::size_t((admission->second.crop.width()+SkiaInkLayers::tileSize-1)/SkiaInkLayers::tileSize+1)*
            ((admission->second.crop.height()+SkiaInkLayers::tileSize-1)/SkiaInkLayers::tileSize+1);
        const bool layerFits=inkCount&&layerBytes<=options.maxBytes/std::size_t(inkCount)&&
            tileCount<=options.maxEntries/std::size_t(inkCount);
        bool paintedLayer = false;
        if(raster&&!pending_&&!entry.presentationEraseActive&&entry.presentationEraseMasks.empty()&&entry.presentationOpacity==1.0F&&layered&&layered->content.get().stroke.config.algorithmVersion==4&&
           options.gpuCoverageCandidate&&canvas.recordingContext()&&layerFits&&
           (plan.isolateEraseMasks||requiresInkEntryIsolation(entry,admissionSummary_.isolatedInk))){
            if(!ensureScratch(canvas,true))return allocationFailure_;
            auto* target=scratch_->getCanvas();target->resetMatrix();target->clear(SK_ColorTRANSPARENT);
            const auto& clip=plan.referenceDrawList.viewportClip;const auto& metrics=plan.frame.metrics;
            SkIRect viewport;SkMatrix scale=SkMatrix::Scale(metrics.physicalWidth/metrics.logicalWidth,metrics.physicalHeight/metrics.logicalHeight);
            scale.mapRect(SkRect::MakeLTRB(clip.left,clip.top,clip.right,clip.bottom)).roundOut(&viewport);
            viewport.intersect(SkIRect::MakeWH(surface_->width(),surface_->height()));
            target->save();target->clipIRect(admission->second.crop);
            bool painted=false,resourcePending=false;
            const bool complete=inkLayers_->draw(*target,*scratch_,entry,entryMatrix(canvas,plan,entry),viewport,nullptr,
                options,budget,sourcePool,coverageTargets_,work,painted,resourcePending,preparedGeometry,
                readyBody(entry,PreparedConsumer::kCanonical),maskHistory,&allowance);
            target->restore();
            if(!complete&&resourcePending){
                if(allowance.exhausted())return yield();
                const auto bytes=SkiaInkLayers::tileSize*SkiaInkLayers::tileSize*4U;
                if(budget&&budget->reserveAvailability(resources::ResourceClass::kRaster,bytes,true)==
                    resources::ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease)return yield();
                inkLayers_->clearDeviceLayers();work.inkLayerBytes=0;
            }
            paintedLayer=complete;
        }
        const bool bodyReusable=!directComposite&&needsPreparedBody(entry)&&
            (plan.isolateEraseMasks||requiresInkEntryIsolation(entry,admissionSummary_.isolatedInk)||canRetainCompact(canvas,entry));
        if(!directComposite&&!ensureScratch(canvas,true))return allocationFailure_;
        bool bodyHit=paintedLayer||(bodyReusable&&!pending_&&restoreBodyPixels(canvas,entry,admission->second.crop));
        auto* target=(directComposite?composite_:scratch_)->getCanvas();
        bool restoredClean=false,coverageMaterial=false;
        SkIRect patch=SkIRect::MakeEmpty();
        // The stream consumes scratch immediately in painter order. Keep the
        // single charged clean crop instead of replacing it with masked pixels
        // and rebuilding its white coverage on each history transition.
        const bool streamClean=streamFrame_&&admission->second.streamClean;
        // A completed device layer already includes the historical masks.
        // Restoring its unmasked crop here would overwrite the erasure, and
        // the mask pass below deliberately skips completed layers.
        if(!paintedLayer&&raster&&!pending_&&(admission->second.reuseClean||streamClean)){
            // The workspace may have been reclaimed during an earlier slice.
            // Restore only this crop. Nothing outside it is read by store().
            const auto resident=entries_.find(entry.record.objectId);
            if(resident!=entries_.end()&&resident->second.bounds==admission->second.crop&&
               (streamClean ? sameMaskSource(entry,resident->second)&&resident->second.material->masks.empty()
                            : canReuseCleanCrop(entry,resident->second))){
                auto& previous=resident->second;
                auto& lease=previous.clean.image?previous.clean.pixels:previous.material->pixels;
                const auto& image=previous.clean.image?previous.clean.image:previous.image;
                (void)lease.markGpuUse();
                SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);
                target->resetMatrix();
                // kSrc replaces even transparent pixels inside the crop. The
                // stream clips its read to that same rectangle, and masked
                // entries cannot enter retained runs. Keep mask AA on the
                // full device grid without clearing the entire viewport.
                target->drawImage(image,float(previous.bounds.left()),float(previous.bounds.top()),SkSamplingOptions{},&copy);
                restoredClean=true;
                bodyHit=true;
                ++allowance.steps;
            }
        }
        if(!bodyHit&&bodyReusable&&!pending_&&!entry.geometryChunked){
            sk_sp<SkImage> bodyImage;SkMatrix sourceMatrix;
            const auto transform=entryMatrix(canvas,plan,entry);
            const auto status=inkLayers_->prepareNavigationBody(entry,readyBody(entry,PreparedConsumer::kCanonical),transform,*target,
                options,budget,coverageTargets_,work,allowance,bodyImage,sourceMatrix);
            if(status==SkiaInkLayers::BodyPreparation::kPending)return yield();
            if(status==SkiaInkLayers::BodyPreparation::kReady){
                coverageMaterial=true;
                if(!streamFrame_&&raster&&!admission->second.patch.isEmpty()&&entries_.contains(entry.record.objectId)){
                    patch=admission->second.patch;
                    ++allowance.steps;
                }
                target->resetMatrix();
                target->save();
                if(!patch.isEmpty())target->clipIRect(patch);
                target->clear(SK_ColorTRANSPARENT);
                target->setMatrix(transform);
                compositeCompactCoverageToSkCanvas(*target,*bodyImage,std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke.config,
                    std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke.seed,
                    int(std::round(transform.getTranslateX()-sourceMatrix.getTranslateX())),
                    int(std::round(transform.getTranslateY()-sourceMatrix.getTranslateY())),entry.colorMode);
                target->restore();bodyHit=true;
                if (movingEraseBodies_ && transientSharedBodyRefused()) return yield();
            }
        }
        if(!bodyHit){
            if(!pending_){
                if(!directComposite&&!ensureScratch(canvas,true))return allocationFailure_;
                const auto admissionEntry=admissions_.find(entry.record.objectId);if(admissionEntry==admissions_.end())return Preparation::kFallback;
                target=(directComposite?composite_:scratch_)->getCanvas();
                if(!directComposite){target->resetMatrix();target->clear(SK_ColorTRANSPARENT);}
                configureScratch(*target,plan,entryMatrix(canvas,plan,entry));
                const auto& stroke=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
                auto rasterJob=std::make_unique<CompactStrokeRasterJob>(*target,stroke.config,stroke.knots,nullptr,options.gpuCoverageCandidate,budget,
                    std::min(options.maxEntryBytes,options.maxBytes),reclaimRecorded,true,readyBody(entry,PreparedConsumer::kCanonical));
                target->restore();
                pending_=std::make_unique<Pending>(Pending{entry.record.objectId,validity,admissionEntry->second.crop,std::move(rasterJob)});
                ++work.misses;
            }
            if(pending_->id!=entry.record.objectId||RenderSourceResolver::resolve(pending_->validity,validity)!=RenderSourceKind::kRasterCache){
                pending_.reset();return Preparation::kFallback;
            }
            const auto& stroke=std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
            bool complete=false;
            do{
                configureScratch(*target,plan,entryMatrix(canvas,plan,entry));
                CompactRasterWork rasterWork;
                const bool staged=options.roundTextureBytes && previewCoverage &&
                    previewCoverage->contains(stroke.seed);
                auto* round=stroke.config.algorithmVersion==1 ? roundCoverage(*target,entry,staged) : nullptr;
                try{complete=pending_->raster->step(*target,stroke.config,stroke.knots,stroke.seed,
                        coverageTargets_,options.gpuCoverageCandidate,&rasterWork,entry.colorMode,round);}
                catch(...){target->restore();pending_.reset();throw;}
                target->restore();noteCoverage(rasterWork);++allowance.steps;++work.preparationCoverageSteps;
                if(pending_->raster->resourcePending()){
                    // Admission failure is an expected resumable state. Never
                    // throw across a no-exception WASM Runtime boundary, discard
                    // the job, or publish its partial coverage.
    #if defined(AXIOM_ENABLE_FRAME_TIMING)
                    std::fprintf(stderr,"AXIOM_RENDER_RESOURCE_RETRY {\"stage\":\"coverage\",\"used_bytes\":%llu,\"hard_bytes\":%llu}\n",
                        static_cast<unsigned long long>(budget?budget->used():0),static_cast<unsigned long long>(options.sharedMaxBytes));
    #endif
                    if(reclaimPreparation)reclaimPreparation(coverageBytes*(hybrid?2:1));
                    flushPreparation();++work.preparationYields;return Preparation::kResourcePending;
                }
                if(!complete&&exhausted())return yield();
            }while(!complete);
            if(movingEraseBodies_&&transientTileRefused())return yield();
            if(bodyReusable)retainBodyPixels(canvas,entry,admission->second.crop);
        }
        // Match Direct's original destination and complete viewport clip.
        // Isolated entries clear scratch only; legacy transformed ink-only
        // entries clear the ordered composite, preserving existing semantics.
        if(!paintedLayer&&!entry.record.eraseMasks.empty()){
            configureScratch(*target,plan,entryMatrix(canvas,plan,entry));
            // For V1 replay complete sweeps, including after undo. Segment
            // culling can split a batch and change coverage at an AA cap.
            // Charge the actual Clear paths submitted by these complete
            // batches to the GPU limit. The timer still bounds CPU recording.
            const auto drawnPaths = drawHistoricalMasks(*target,entry,
                bodyReusable&&budgetGpuHistory?&admission->second.crop:nullptr,restoredClean,
                patch.isEmpty()?nullptr:&patch);
            if (budgetGpuHistory) historicalPaths += drawnPaths;
            target->restore();
        }
        const auto crop=admission->second.crop;pending_.reset();
        if(directComposite){++work.rasterizedGroups;++built;continue;}
        // Leave coverage workspace available when keeping optional pixels
        // from an already-streaming frame. The finished body can be consumed
        // directly from scratch even if this cache allocation is unavailable.
        const auto bytes=std::size_t(crop.width())*crop.height()*4;
        // A streamed ink append copies its immutable predecessor into a
        // separately charged destination. Keep room for that copy while
        // filling the current plane. Before streaming starts, both planes
        // are still outstanding. This is only an optional crop decision:
        // the actual surfaces must still acquire leases on the next tick.
        const auto room = options.sharedMaxBytes - coverageReserve;
        // Do not force a small resident-only workload into a stream if the
        // configured pool cannot even hold scratch and both destinations.
        const bool allowCopy = inkPlaneFrame_ && frameBytes <= room / 3;
        const auto inkPlanes = allowCopy ? (streamFrame_ ? 1u : 2u) : 0u;
        const bool canKeep=(!streamFrame_ && !inkPlanes)||!budget||
            (bytes<=room && (!inkPlanes || frameBytes<=(room-bytes)/inkPlanes) &&
             budget->reserveAvailability(resources::ResourceClass::kRaster,
                                         bytes+coverageReserve+frameBytes*inkPlanes,true)==
                 resources::ResourceBudgetManager::ReserveAvailability::kAvailable);
        const bool stored=raster&&!(streamClean&&restoredClean)&&canKeep&&store(canvas,entry,validity,crop,false,true,
            restoredClean&&!entry.record.eraseMasks.empty(),patch);
        // Consume the already materialized source; never run coverage again to
        // warm a retained layer. Its device grid and shader origin stay intact.
        if(stored){const auto& resident=entries_.at(entry.record.objectId);
            resident.material->coverageMaterial=coverageMaterial;
            if(!patch.isEmpty())patchOutputPixels+=bytes/4;
            captureRunEntry(plan,preparationCursor_,resident.image,resident.bounds.left(),resident.bounds.top());
        }
        if(streamFrame_){
            auto* compositeTarget=composite_->getCanvas();
            if(stored){const auto& cached=entries_.at(entry.record.objectId);
                compositeTarget->drawImage(cached.image,float(cached.bounds.left()),float(cached.bounds.top()));
            }else{
                const auto image=scratch_->makeImageSnapshot();
                captureRunEntry(plan,preparationCursor_,image);
                compositeTarget->save();compositeTarget->clipIRect(crop);
                compositeTarget->drawImage(image,0,0);compositeTarget->restore();
                ++work.rasterizedGroups;
            }
        }else if(!stored){
            // Global shared-budget pressure can deny a previously admitted
            // object. Restart as streamed composition instead of accumulating
            // unbounded synchronous work at the final target submission.
            admissions_.at(entry.record.objectId).kind=AdmissionKind::kDirect;
            ++work.preparationBudgetEntries;streamFrame_=true;preparationCursor_=0;
            pending_.reset();return yield();
        }
        // A crop copy consumed a coverage step and the mask/time allowance,
        // but did not build a new ink body.
        if(!restoredClean&&patch.isEmpty()){AXIOM_FRAME_TIMING_ADD(built_groups,1);++built;}
    }
    if(streamFrame_&&!finishComposite())return Preparation::kResourcePending;
    flushPreparation();
    return Preparation::kReady;
}
bool SkiaRenderCache::validRun(const RetainedRun& run,const FramePlan& plan)const {
    if(run.end>plan.referenceDrawList.entries.size()||run.end-run.begin!=run.stamps.size())return false;
    for(std::size_t i=run.begin;i<run.end;++i){
        const auto& entry=plan.referenceDrawList.entries[i];const auto* group=groups_.find(entry.record.objectId);
        if(entry.presentationOpacity!=1.0F||!entry.presentationEraseMasks.empty()||!group||run.stamps[i-run.begin]!=RunStamp{entry.record.objectId,group->revisions})return false;
    }
    return true;
}
SkiaRenderCache::InkDraw SkiaRenderCache::drawDamagedInk(SkCanvas& canvas,const FramePlan& plan,
    const ReferenceTraversalEntry& source,ImageResourceResolver* images,SkiaTextResources* text,const CompactDeviceGrid* grid) {
    if(transientObjectRefused()){damageFailed_=true;return InkDraw::kRetry;}
    const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&source.command);
    const bool cached=hasPixels(source);
    if(damageOnly_&&!cached&&compact&&source.contributesPixels&&
       outsideInkClip(canvas,plan,source,canvas.getDeviceClipBounds())){
        ++work.eraseCulledSources;
        return InkDraw::kDrawn;
    }
    if(damageOnly_&&cached&&sourceAdmission_&&options.enabled&&!options.tileCandidate&&
       options.maxEntries&&compact&&source.contributesPixels){
        // Only a revision- and target-valid crop proves where this source can
        // contribute. Erase masks remove coverage and cannot expand that crop.
        // A forced Direct draw may use different bounds, so keep its normal path.
        const auto admission=admissions_.find(source.record.objectId);
        const bool direct=admissionReady_&&admission!=admissions_.end()&&admission->second.kind==AdmissionKind::kDirect;
        if(!direct&&!SkIRect::Intersects(entries_.at(source.record.objectId).bounds,canvas.getDeviceClipBounds())){
            ++work.eraseCulledSources;
            return InkDraw::kDrawn;
        }
    }
    if(needsPreparedBody(source)&&!cached&&!readyBody(source,PreparedConsumer::kDirect)){
        if(auto* execution=RenderExecutionScope::current())execution->unavailable({},ExecutionReason::kAllocationDenied);
        damageFailed_=true;return InkDraw::kRetry;
    }
    if(cached&&source.presentationEraseMasks.empty()&&source.presentationOpacity==1.0F){
        if(draw(canvas,plan,source,true,true,false))return InkDraw::kDrawn;
    }
    const bool gpuLive=options.enabled&&options.gpuCoverageCandidate&&canvas.recordingContext()&&
        (damageOnly_||source.presentationEraseActive)&&compact&&compact->content.get().stroke.config.algorithmVersion==4;
    if(gpuLive&&!ensureScratch(canvas,true)){damageFailed_=true;return InkDraw::kRetry;}
    constexpr auto edge=SkiaInkLayers::tileSize,guard=SkiaInkLayers::maskGuard;
    const auto layerTileBytes=std::size_t(edge)*std::min(edge,surface_->height())*4U;
    const auto inkSources=compactCount_;
    const auto original=grid?SkIRect::MakeLTRB(grid->left,grid->top,grid->right,grid->bottom):canvas.getDeviceClipBounds();
    auto demand=canvas.getDeviceClipBounds();const bool visible=demand.intersect(original);
    const auto columns=visible?std::size_t((demand.right()-1-original.left())/edge-(demand.left()-original.left())/edge+1):0;
    const auto rows=visible?std::size_t((demand.bottom()-1-original.top())/edge-(demand.top()-original.top())/edge+1):0;
    const auto tiles=columns*rows;
    // Evicted images remain charged until GPU completion. A synchronous live
    // frame cannot stream a working set larger than optional residency: it
    // would restart the same incomplete frame on every RAF. Keep the existing
    // narrow direct path when this demand cannot retain all affected sources.
    const auto tilePeak=layerTileBytes+std::size_t(edge+2*guard)*(std::min(edge,surface_->height())+2*guard)*4U+1024;
    const auto used=budget?budget->used():options.sharedMaxBytes;
    const auto nonLayers=used-std::min(used,work.inkLayerBytes);
    const auto layerCapacity=std::min(options.maxBytes,options.sharedMaxBytes-std::min(options.sharedMaxBytes,nonLayers));
    const bool fits=tiles&&tiles<=layerCapacity/tilePeak&&std::size_t(inkSources)<=layerCapacity/(tilePeak*tiles);
    if(gpuLive&&!liveCoverageReady_&&!hasPixels(source)&&sourceAdmission_&&options.maxEntryBytes>=layerTileBytes&&fits){
        // Body layers have no permanent/transient masks in their identity.
        // All masks retain the original full viewport/device grid.
        const auto transform=entryMatrix(canvas,plan,source);
        const auto& v=plan.referenceDrawList.viewportClip;const auto& m=plan.frame.metrics;
        SkIRect viewport;
        if(grid)viewport=SkIRect::MakeLTRB(grid->left,grid->top,grid->right,grid->bottom);
        else {SkMatrix scale=SkMatrix::Scale(float(m.physicalWidth)/m.logicalWidth,float(m.physicalHeight)/m.logicalHeight);
            scale.mapRect(SkRect::MakeLTRB(v.left,v.top,v.right,v.bottom)).roundOut(&viewport);viewport.intersect(SkIRect::MakeWH(surface_->width(),surface_->height()));}
        bool painted=false,resourcePending=false;
        if(inkLayers_->draw(canvas,*scratch_,source,transform,viewport,grid,options,budget,sourcePool,coverageTargets_,work,painted,resourcePending,preparedGeometry,readyBody(source,PreparedConsumer::kRetainedInk),maskHistory))return InkDraw::kDrawn;
        // An allocation miss after any composite must reject this entire
        // disposable frame; replaying Direct would blend already drawn ink.
        // Reuse denial is otherwise safe because the provider is not presented.
        if(painted||resourcePending){
            if(resourcePending&&reclaimPreparation)reclaimPreparation(tilePeak);
            damageFailed_=true;return InkDraw::kRetry;
        }
    }
    // A nonresident V1 stroke uses the same device-sized mask target on
    // Down and Move. A bounded saveLayer changes the AA phase of the caps.
    const bool liveRound=!cached&&source.presentationEraseActive&&compact&&
        compactCount_>options.maxEntries&&canvas.recordingContext()&&
        compact->content.get().stroke.config.algorithmVersion==1&&
        compact->content.get().stroke.config.family==foundation::InkFamily::kRound;
    if((!damageOnly_&&!gpuLive&&!liveRound)||!scratch_)return InkDraw::kSkipped;
    auto* isolated=scratch_->getCanvas();isolated->resetMatrix();
    if(!damageOnly_)isolated->clear(SK_ColorTRANSPARENT);
    const auto transform=entryMatrix(canvas,plan,source);
    // Reuse a complete resident source when available. A miss never enters the
    // LRU: only the small damage coverage is evaluated on the existing scratch.
    isolated->save();isolated->clipIRect(canvas.getDeviceClipBounds());
    if(damageOnly_){
        // The final 1:1 composite can sample only this device clip. Leave the
        // rest untouched, then restore the original grid for mask edge AA.
        isolated->clear(SK_ColorTRANSPARENT);
        const auto cleared=isolated->getDeviceClipBounds();
        ++work.eraseScratchClears;
        work.eraseScratchClearPixels+=std::uint64_t(cleared.width())*cleared.height();
    }
    // This canvas is scratch_, in physical pixel coordinates. A miss must not
    // enter draw's builder: it would omit the destination DPR transform and
    // composite its result back into the same scratch surface a second time.
    const bool resident=draw(*isolated,plan,source,true,true,false);isolated->restore();
    configureScratch(*isolated,plan,transform);
    if(!resident) {
        G5_ROUTE(g5EraseMiss,g5::Route::erase_miss);
        G5_CANVAS(*isolated,true);
        isolated->save();isolated->resetMatrix();isolated->clipIRect(canvas.getDeviceClipBounds());isolated->setMatrix(transform);
        // A nonresident body is still part of the live GPU presentation path.
        // Preserve the qualified v4 coverage policy instead of silently using
        // the CPU Direct oracle on every damage frame under cache pressure.
        const bool gpuV4=options.gpuCoverageCandidate&&compact&&compact->content.get().stroke.config.algorithmVersion==4&&isolated->recordingContext();
        CompactRasterWork rasterWork;
        SkMatrix basis;
        const auto coverage=gpuLive && liveCoverageReady_ && !source.geometryChunked && source.presentationEraseActive ?
            inkLayers_->exactLiveCoverage(readyBody(source,PreparedConsumer::kDirect),transform,*isolated,basis) : nullptr;
        if(liveCoverageReady_&&!coverage){
            // A released lease or different scratch basis invalidates the
            // preflight. Never replace a missing job with synchronous raster.
            isolated->restore();
            isolated->restore();
            damageFailed_=true;
            return InkDraw::kRetry;
        }
        if(coverage){
            const auto& stroke=compact->content.get().stroke;
            compositeCompactCoverageToSkCanvas(*isolated,*coverage,stroke.config,stroke.seed,
                int(std::round(transform.getTranslateX()-basis.getTranslateX())),
                int(std::round(transform.getTranslateY()-basis.getTranslateY())),source.colorMode);
        }else drawInkBodyToSkCanvas(*isolated,source,images,text,grid,&rasterWork,gpuV4,gpuV4?&coverageTargets_:nullptr,true,readyBody(source,PreparedConsumer::kDirect).get(),roundCoverage(*isolated,source,true));
        noteCoverage(rasterWork);isolated->restore();
        if(rasterWork.resourcePending){
            isolated->restore();if(reclaimPreparation)reclaimPreparation(256U*256U*4U);
            damageFailed_=true;return InkDraw::kRetry;
        }
        // Narrowing this clip changes Skia stroke-mask AA at existing edges.
        // Keep both mask evaluators on their full original device surface.
        // Cull disjoint historical primitives, but draw each surviving
        // mask on the original scratch grid to preserve its AA phase.
        const auto historicalClip=canvas.getDeviceClipBounds();
        const bool local=damageOnly_ && options.roundTextureBytes && compact &&
            compact->content.get().stroke.config.algorithmVersion==1 &&
            compact->content.get().stroke.config.family==foundation::InkFamily::kRound;
        drawHistoricalMasks(*isolated,source,local?&historicalClip:nullptr);noteDirect();
    }
    if(damageOnly_)drawFeedbackDamageMasks(*isolated,source.presentationEraseMasks,canvas.getDeviceClipBounds());
    else drawPresentationEraseMasksToSkCanvas(*isolated,source);
    isolated->restore();
    SkPaint feedback;feedback.setAlphaf(std::clamp(source.presentationOpacity,0.0F,1.0F));
    auto image=scratch_->makeImageSnapshot();
    if(!image){damageFailed_=true;return InkDraw::kRetry;} // Reject this frame; never present missing ink.
    canvas.save();canvas.resetMatrix();canvas.drawImage(image,0,0,SkSamplingOptions{},&feedback);
    canvas.restore();return InkDraw::kDrawn;
}
void SkiaRenderCache::planRuns(SkCanvas& canvas,const FramePlan& plan){
    // Small scenes already fit the per-object cache. Runs are a bounded
    // composition representation for pressure, not another unbounded residency.
    if(!options.enabled||plan.referenceDrawList.entries.size()<=options.maxEntries)return;
    const auto eligible=[&](const ReferenceTraversalEntry& entry){
        const auto& t=entry.record.transform;
        // Identity compact entries have destination-independent isolation in
        // the shared mapping. Legacy destination-clear never enters a run.
        return entry.presentationOpacity==1.0F&&entry.presentationEraseMasks.empty()&&entry.record.objectId!=activeSource_&&std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)&&
            entry.contributesPixels&&entry.record.eraseMasks.empty()&&t.a==1&&t.b==0&&t.c==0&&t.d==1&&t.tx==0&&t.ty==0;
    };
    std::erase_if(runs_,[&](const auto& run){return !validRun(run,plan);});
    work.retainedRunBytes=0;for(const auto& run:runs_)work.retainedRunBytes+=run.bytes;
    const auto bytes=std::size_t(surface_->width())*surface_->height()*4;
    for(std::size_t i=0;i<plan.referenceDrawList.entries.size();){
        if(!eligible(plan.referenceDrawList.entries[i])){++i;continue;}
        const auto begin=i;while(i<plan.referenceDrawList.entries.size()&&eligible(plan.referenceDrawList.entries[i]))++i;
        // A resumed plane skips these inputs. A new run starting before
        // the cursor can never capture its first entry or release its build buffers.
        if(begin<preparationCursor_)continue;
        if(i-begin<2||std::any_of(runs_.begin(),runs_.end(),[&](const auto& r){return r.begin==begin&&r.end==i;}))continue;
        const auto allocation=bytes*(begin==0?2:1);
        if(runs_.size()>=8||allocation>options.maxBytes||work.retainedRunBytes>options.maxBytes-allocation)continue;
        auto token=budget?budget->reserve(resources::ResourceClass::kRaster,allocation,true):std::optional<std::uint64_t>{};
        if(budget&&!token)continue;
        RetainedRun run;run.begin=begin;run.end=i;run.next=begin;run.bytes=allocation;
        run.lease=resources::ResourceLease(budget,token.value_or(0));
        run.building=canvas.makeSurface(surface_->imageInfo());if(!run.building)continue;
        run.building->getCanvas()->clear(SK_ColorTRANSPARENT);
        if(begin==0){
            run.prefix=canvas.makeSurface(surface_->imageInfo());if(!run.prefix)continue;
            drawReferenceBackgroundToSkCanvas(*run.prefix->getCanvas(),plan);
        }
        for(std::size_t j=begin;j<i;++j){const auto id=plan.referenceDrawList.entries[j].record.objectId;
            run.stamps.push_back({id,groups_.find(id)->revisions});}
        runs_.push_back(std::move(run));work.retainedRunBytes+=allocation;
    }
}
void SkiaRenderCache::captureRunEntry(const FramePlan& plan,std::size_t index,const sk_sp<SkImage>& image,int x,int y){
    if(replayBase_)return;
    for(auto& run:runs_){
        if(run.image||!run.building||index<run.begin||index>=run.end||index!=run.next)continue;
        (void)plan;
        if(image){run.building->getCanvas()->drawImage(image,float(x),float(y));
            if(run.prefix)run.prefix->getCanvas()->drawImage(image,float(x),float(y));}
        // Cache hits can record three alternating render targets without
        // consuming a raster step. Bound the deferred Ganesh work before a
        // single flush becomes a multi-second task. No CPU fence or present.
        constexpr std::size_t submitStride=32;
        if(image&&run.building->recordingContext()&&(index+1-run.begin)%submitStride==0)
            flushPreparation();
        if(++run.next==run.end){
            run.image=run.building->makeImageSnapshot();run.building.reset();
            if(run.prefix){run.prefixImage=run.prefix->makeImageSnapshot();run.prefix.reset();}
            ++work.retainedRunBuilds;
        }
    }
}
bool SkiaRenderCache::compositeRetainedRun(SkCanvas& canvas,const FramePlan& plan,std::size_t& index,bool inkPass){
    for(const auto& run:runs_){
        if(!run.image||index!=run.begin||!validRun(run,plan))continue;
        canvas.save();canvas.resetMatrix();
        SkPaint paint;
        if(!inkPass&&run.prefixImage)paint.setBlendMode(SkBlendMode::kSrc);
        canvas.drawImage(!inkPass&&run.prefixImage?run.prefixImage:run.image,0,0,SkSamplingOptions{},&paint);canvas.restore();
        index=run.end-1;++work.retainedRunHits;return true;
    }
    return false;
}
static void copyStaticPrefix(SkCanvas& canvas,const sk_sp<SkImage>& image) {
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    canvas.drawImage(image,0,0,SkSamplingOptions{},&paint);
}

bool SkiaRenderCache::drawStaticPatch(SkCanvas& canvas,const FramePlan& plan,const StaticSceneCache& retained,
    ImageResourceResolver* images,SkiaTextResources* text,bool includeInk,const CompactDeviceGrid* grid) {
    const auto& entries=plan.referenceDrawList.entries;
    const auto& range=retained.range;
    const bool raster=!canvas.recordingContext();
    if(!raster || range.first==range.end)copyStaticPrefix(canvas,retained.prefix);
    if(range.first!=range.end){
        const auto& v=plan.referenceDrawList.worldToView;
        const auto& m=plan.frame.metrics;
        SkMatrix world;
        world.setAll(float(v.a),float(v.c),float(v.tx),float(v.b),float(v.d),float(v.ty),0,0,1);
        const auto device=SkMatrix::Scale(m.physicalWidth/m.logicalWidth,m.physicalHeight/m.logicalHeight);
        const auto viewport=canvas.getDeviceClipBounds();
        const auto bounds=[&](std::size_t i){
            const auto area=objectDeviceBounds(entries[i],world,device);
            // Unknown extents are never grounds to drop a contribution.
            return area.isEmpty() || !area.isFinite() ? viewport : area.roundOut();
        };
        // The cached plane excludes the moving object and its wires. Repair
        // only the current footprint, replaying both sides in original order.
        // Every frame starts from that clean plane, so there is no old trail.
        auto clip=SkIRect::MakeEmpty();
        for(std::size_t i=0;i<range.limit;++i)if(retained.stamps[i].moving)clip.join(bounds(i));
        if(clip.intersect(viewport)){
            SkAutoCanvasRestore restore(&canvas,true);
            // A tight raster clip can change the analytic AA of a shape
            // crossing that clip. Restore its outside from the saved plane
            // after drawing with the same raster clip as a full frame.
            if(!raster)canvas.clipIRect(clip);
            drawReferenceBackgroundToSkCanvas(canvas,plan);
            std::size_t begin=0;
            for(std::size_t i=0;i<=range.limit;++i){
                if(i<range.limit && (retained.stamps[i].moving || SkIRect::Intersects(bounds(i),clip)))continue;
                if(i>begin){
                    drawValidatedReferenceRangeToSkCanvas(canvas,plan,begin,i,images,text,true,this,grid);
                    if(damageFailed_)return false;
                }
                begin=i+1;
            }
            if(raster){
                canvas.clipRect(SkRect::Make(clip),SkClipOp::kDifference,false);
                copyStaticPrefix(canvas,retained.prefix);
            }
        }else if(raster)copyStaticPrefix(canvas,retained.prefix);
    }
    if(range.limit<entries.size())
        drawValidatedReferenceRangeToSkCanvas(canvas,plan,range.limit,entries.size(),images,text,includeInk,this,grid);
    return !damageFailed_;
}

bool SkiaRenderCache::drawTransientScene(SkCanvas& canvas,const FramePlan& plan,ImageResourceResolver* images,SkiaTextResources* text,bool includeInk,bool damageOnly,const CompactDeviceGrid* grid,bool objectTransform){
    struct Restore {bool& value;bool old;~Restore(){value=old;}} restore{damageOnly_,damageOnly_};
    damageOnly_=damageOnly;damageFailed_=false;
    // A transient source may include permanent masks that cooperative exact
    // preparation routes Direct. Reuse/build its bounded isolated cache here;
    // never keep an exact-frame admission that forbids that source reuse.
    if(pending_||composite_)resetPreparation("cache-site-1130");
    const auto& entries=plan.referenceDrawList.entries;
    const auto active=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.record.objectId==activeSource_;});
    const bool supported=active!=entries.end() && active->contributesPixels &&
        (active->record.kind==semantic::ObjectKind::kShape || active->record.kind==semantic::ObjectKind::kSticky ||
         active->record.kind==semantic::ObjectKind::kTable || active->record.kind==semantic::ObjectKind::kImage);
    const bool full=options.enabled && options.maxEntries && sourceAdmission_ && !stagedBodies_ &&
        !damageOnly && canvas.getTotalMatrix().isIdentity() && canvas.isClipRect() &&
        canvas.getDeviceClipBounds()==SkIRect::MakeWH(surface_->width(),surface_->height());
    bool eligible=full && objectTransform && includeInk && supported;
    const std::size_t first=std::size_t(std::distance(entries.begin(),active));
    StaticSceneRange range{first,first+std::size_t(supported),entries.size(),false};
    const bool hasNonInk=requiresInkIsolation(plan);
    std::size_t movingWires=0;
    if(eligible)for(std::size_t i=0;i<entries.size();++i){
        const auto& e=entries[i];
        if(e.presentationEraseActive || !e.presentationEraseMasks.empty())eligible=false;
        if(i!=first && !e.record.eraseMasks.empty() &&
           !requiresInkEntryIsolation(e,hasNonInk) && !plan.isolateEraseMasks)eligible=false;
        if(i!=first && std::find(e.record.directDependencies.begin(),e.record.directDependencies.end(),activeSource_)!=e.record.directDependencies.end()){
            // A large fan covers most of the surface. Keep the original
            // Ganesh batch boundaries there: splitting the coincident caps
            // out of the full draw can change edge coverage by a color step.
            if(e.record.kind==semantic::ObjectKind::kConnector && ++movingWires<=64)range.repair=true;
            else eligible=false;
        }
        if(e.record.placement.parent_id && *e.record.placement.parent_id==activeSource_){
            if(i!=range.end)eligible=false;else ++range.end;
        }
    }
    if(eligible && (range.repair || entries.size()>options.maxEntries)){
        range.repair=true;
        // Never fold mutable ink into a backdrop. A dense fan of wires at the
        // top of the z-order can be painted directly after the local repair.
        const auto ink=std::find_if(entries.begin(),entries.end(),isInkReference);
        range.limit=std::size_t(std::distance(entries.begin(),ink));
        if(range.end>range.limit)eligible=false;
        while(range.limit>range.end && range.moving(entries[range.limit-1],range.limit-1,activeSource_))--range.limit;
    }else if(full && !objectTransform && (!includeInk ||
        std::any_of(entries.begin(),entries.end(),[](const auto& e){return e.presentationOpacity<1 && isInkReference(e);}))){
        // Creation goes underneath ink. The object eraser changes only ink
        // opacity. Retain the common ordered prefix and leave all ink live.
        const auto stop=std::find_if(entries.begin(),entries.end(),[](const auto& e){
            return isInkReference(e) || e.presentationEraseActive || !e.presentationEraseMasks.empty() || e.presentationOpacity!=1;
        });
        const auto count=std::size_t(std::distance(entries.begin(),stop));
        eligible=count>=64 || plan.background.mode!=foundation::BackgroundMode::kPlain;
        range={count,count,count,true};
    }
    if(eligible){
        const bool hit=staticSceneBasisMatches(plan,range);
        if(!hit){
            invalidateStaticScene();
            if(buildStaticScene(canvas,plan,range,images,text,grid)){
                OI_NOTE(++objectWork.fullSceneDraws);
            }else if(damageFailed_ || (RenderExecutionScope::current() &&
                (RenderExecutionScope::current()->pending() || RenderExecutionScope::current()->rejected())))return false;
        }
        const auto retained=staticScene_;
        if(retained){
            const bool marked=retained->pixelLease.markGpuUse();(void)marked;
            OI_NOTE(objectWork.gpuLeaseMarks+=marked;objectWork.hits+=hit;++objectWork.activeDraws);
            if(auto* execution=RenderExecutionScope::current())execution->reusePixels();
            if(range.repair)return drawStaticPatch(canvas,plan,*retained,images,text,includeInk,grid);
            copyStaticPrefix(canvas,retained->prefix);
            drawValidatedReferenceRangeToSkCanvas(canvas,plan,range.first,range.end,images,text,true,this,grid);
            if(damageFailed_)return false;
            if(retained->suffix){
                (void)retained->pixelLease.markGpuUse();
                SkAutoCanvasRestore restoreCanvas(&canvas,true);canvas.resetMatrix();
                SkPaint paint;paint.setBlendMode(SkBlendMode::kSrcOver);
                canvas.drawImage(retained->suffix,0,0,SkSamplingOptions{},&paint);
            }
            return true;
        }
    }else invalidateStaticScene();
    OI_NOTE(++objectWork.fullSceneDraws);
    drawReferenceBackgroundToSkCanvas(canvas,plan);
    std::size_t begin=0;
    if(includeInk)for(std::size_t i=0;i<plan.referenceDrawList.entries.size();++i){
        const auto found=std::find_if(runs_.begin(),runs_.end(),[&](const auto& run){return run.image&&run.begin==i&&validRun(run,plan);});
        if(found==runs_.end())continue;
        drawValidatedReferenceRangeToSkCanvas(canvas,plan,begin,i,images,text,true,this,grid);
        if(damageFailed_)return false;
        (void)compositeRetainedRun(canvas,plan,i);begin=i+1;
    }
    drawValidatedReferenceRangeToSkCanvas(canvas,plan,begin,plan.referenceDrawList.entries.size(),images,text,includeInk,this,grid);
    return !damageFailed_;
}
void SkiaRenderCache::resetPreparation([[maybe_unused]] const char* reason){
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    diagnosticProgress("reset-before",reason,-1);++snrResetSequence_;
#endif
    AXIOM_IF_EVENT("nc_reset semantic=%llu scene=%llu camera=%llu cursor=%llu pending=%u composite_ready=%u body_dependencies=%llu",(unsigned long long)(frame_?frame_->sceneGeneration.value():0),(unsigned long long)(frame_?frame_->sceneReadToken.value():0),(unsigned long long)(frame_?frame_->camera.generation.value():0),(unsigned long long)preparationCursor_,unsigned(bool(pending_)),unsigned(compositeReady_),(unsigned long long)bodyDependencies_.size());
    AXIOM_FRAME_TIMING_ADD(prepare_resets,1);
    cleanRoundStream_=false;
    roundPrefix_=0;
    roundBase_=0;
    pending_.reset();admissions_.clear();admissionReady_=false;preparationCursor_=0;
    rasterImageClip_.setEmpty();
    replayBase_=0;replayClip_=SkIRect::MakeEmpty();replayFirst_=0;replayDamageOnly_=replaySparse_=false;replayPrefix_=0;
    composite_.reset();compositeLease_.reset();preparedFrame_.reset();streamFrame_=false;compositeReady_=false;
    settlingObjects_=false;settlingRuns_=false;
}
void SkiaRenderCache::bindReplay(const InkReplay* replay){
    // A retry may lose the navigation proof under memory pressure. Never
    // continue a clipped job as though it covered a different region or base.
    if(replayBase_!=(replay?replay->base->uniqueID():0)||
       (replay&&(replayClip_!=replay->clip||replayFirst_!=replay->first||
                 replayDamageOnly_!=replay->damageOnly||replaySparse_!=replay->sparse||replayPrefix_!=replay->prefix))){
        const auto repairBase=roundBase_;
        resetPreparation("ink replay basis");
        if(replay)roundBase_=repairBase;
        if(replay){
            replayBase_=replay->base->uniqueID();
            replayClip_=replay->clip;replayFirst_=replay->first;
            replayDamageOnly_=replay->damageOnly;replaySparse_=replay->sparse;replayPrefix_=replay->prefix;
            preparationCursor_=replayFirst_;
        }
    }
}
bool SkiaRenderCache::ensureComposite(SkCanvas& canvas,const FramePlan& plan,const InkReplay* replay){
    if(composite_){(void)compositeLease_.markGpuUse();return true;}
    if(!acquireWorkSurface(canvas,composite_,compositeLease_,true,resources::ResourceClass::kCanonicalFrame))return false;
    auto* destination=composite_->getCanvas();
    if(replay){
        if(!replay->damageOnly){
            SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);
            SkAutoCanvasRestore restore(destination,true);
            if(roundBase_){
                ++work.roundRepairFrames;
                work.roundRepairPixels+=std::uint64_t(replay->clip.width())*replay->clip.height();
                destination->clipIRect(replay->clip,SkClipOp::kDifference);
            }
            destination->drawImage(replay->base,0,0,SkSamplingOptions{},&copy);
        }
        // The disposable composite owns this clip across cooperative yields.
        // Abandoning it also discards the clip; provider state is untouched.
        if (replay->damage) {
            destination->save();
            destination->clipRegion(*replay->damage);
        } else if(replay->sparse)destination->clipRegion(maskRegion_);
        else destination->clipIRect(replay->clip);
    }
    if(!replayFirst_)drawReferenceBackgroundToSkCanvas(*destination,plan);
    return true;
}
bool SkiaRenderCache::resumeRasterPlane(const FramePlan& plan, sk_sp<RasterPlane> plane, const SkRegion& clip) {
    if (!plane || !plane->unique() || !plane->surface || !plane->surface->unique() ||
        !sourceAdmission_ || composite_ || preparedFrame_ || pending_ || preparationCursor_ ||
        stagedBodies() || clip.isEmpty()) return false;
    composite_ = std::move(plane->surface);
    compositeLease_ = std::move(plane->pixels);
    streamFrame_ = true;
    rasterImageClip_ = clip;
    auto* destination = composite_->getCanvas();
    destination->save();
    destination->clipRegion(clip);
    drawReferenceBackgroundToSkCanvas(*destination, plan);
    ++work.rasterImageRepairs;
    for (SkRegion::Iterator it(clip); !it.done(); it.next())
        work.rasterImagePixels += std::uint64_t(it.rect().width()) * it.rect().height();
    return true;
}
bool SkiaRenderCache::finishComposite(){
    const auto bytes=sizeof(PreparedFrameImage)+128;
    auto token=reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRecorded,bytes);
    if(budget&&!token){
        if(reclaimPreparation)reclaimPreparation(bytes);
        return false;
    }
    resources::ResourceLease metadata(budget,token.value_or(0));
    auto candidate=std::make_shared<PreparedFrameImage>();
    SkPixmap pixmap;
    if (streamFrame_ && !composite_->recordingContext() && composite_->peekPixels(&pixmap)) {
        // A SkSurface snapshot would silently copy the full frame on write.
        // Share the already charged CPU pixels read-only. Reclaim them only
        // after the last image, subset or display-list reader has released.
        auto raster = sk_make_sp<RasterPlane>();
        candidate->image = SkImages::RasterFromPixmap(pixmap, [](const void*, void* context) {
            static_cast<RasterPlane*>(context)->unref();
        }, sk_ref_sp(raster.get()).release());
        if (!candidate->image) return false;
        if (!rasterImageClip_.isEmpty()) {
            composite_->getCanvas()->restore();
            rasterImageClip_.setEmpty();
        }
        raster->surface = std::move(composite_);
        raster->pixels = std::move(compositeLease_);
        candidate->raster = std::move(raster);
    } else {
        candidate->image=composite_->makeImageSnapshot();if(!candidate->image)return false;
        candidate->pixels=std::move(compositeLease_);
    }
    candidate->metadata=std::move(metadata);
    preparedFrame_=std::move(candidate);composite_.reset();compositeReady_=true;return true;
}
bool SkiaRenderCache::acquireWorkSurface(SkCanvas& canvas,sk_sp<SkSurface>& target,
    resources::ResourceLease& targetLease,bool mandatory,resources::ResourceClass kind){
    if(target)return true;
    const auto info=surface_->imageInfo();const auto bytes=std::size_t(info.width())*info.height()*4;
    allocationFailure_=Preparation::kResourcePending;
    if(bytes>(mandatory?options.sharedMaxBytes:options.maxBytes)){
        allocationFailure_=Preparation::kRejected;return false;
    }
    auto token=budget?budget->reserve(kind,bytes,true):std::optional<std::uint64_t>{};
    if (budget && !token && mandatory && !objectRuns_.empty()) {
        clearObjectRuns();
        token = budget->reserve(kind, bytes, true);
    }
    if(budget&&!token&&mandatory&&validationProofs){validationProofs->reclaimFor(budget);token=budget->reserve(kind,bytes,true);}
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
    if(budget&&!token&&mandatory&&temporaryRetirementReserveDenied)temporaryRetirementReserveDenied();
#endif
    const auto retirementMaySatisfy=[&]{
        if(!budget||token||!mandatory)return false;
        using Availability=resources::ResourceBudgetManager::ReserveAvailability;
        const auto available=budget->reserveAvailability(kind,bytes,true);
        // Completion may race the denied reserve. Retry once against the real
        // manager when quota is already available, before discarding progress.
        if(available==Availability::kAvailable)token=budget->reserve(kind,bytes,true);
        return !token&&available!=Availability::kUnavailable;
    };
    if(retirementMaySatisfy())return false;
    if(budget&&!token&&mandatory){
        // Completed prefix pixels are already in composite_; optional resident
        // sources can be rebuilt. Never drop the active raster job or its grid.
        bodyPixels_.reset();work.bodyPixelBytes=0;entries_.clear();coverage_.clear();runs_.clear();inkLayers_->clear();work.inkLayerBytes=0;
        work.retainedBytes=0;work.entries=0;work.coverageBytes=0;work.retainedRunBytes=0;
        if(preparedGeometry)while(preparedGeometry->reclaimUnused()){}
        if(reclaimPreparation)reclaimPreparation(bytes);
        token=budget->reserve(kind,bytes,true);
        // Reclaiming an in-flight optional image can itself create the pending
        // release. Keep the remaining dependency/job progress while it retires.
        if(retirementMaySatisfy())return false;
        // A rotating frame can temporarily pin the previous composite.
        // Do not discard reusable coverage while that frame retires.
        if (!token && !roundCoverage_.empty()) {
            roundCoverage_.clear();
            token=budget->reserve(kind,bytes,true);
            if(retirementMaySatisfy())return false;
        }
        // These small local bounds are the only culling proof for strokes
        // beyond the raster LRU. Keep them across temporary GPU pressure.
        // Only sacrifice them after pixel reclamation cannot make progress.
        if(!token&&!inkSupport_.empty()){
            inkSupport_.clear();
            token=budget->reserve(kind,bytes,true);
        }
    }
    if(budget&&!token){
        if(!stagedBodies_&&bodyDependencies_.size()>1){stagedDemand_=bodyDependencies_.size();stagedBodies_=true;bodyDependencies_.clear();resetPreparation("cache-site-1252");}
        return false;
    }
    resources::ResourceLease lease(budget,token.value_or(0));
    auto candidate=canvas.makeSurface(info);
    if(!candidate){allocationFailure_=Preparation::kRejected;return false;}
    target=std::move(candidate);targetLease=std::move(lease);++work.scratchAllocations;
    return true;
}
void SkiaRenderCache::flushPreparation(){
    AXIOM_FRAME_TIMING_SCOPE(flushTiming,coverage_flush);
    // Submit bounded offscreen work without presenting or a CPU fence. Leaving
    // all GL work queued until the final present merely moves the long stall.
    if(auto* context=GrAsDirectContext(surface_->recordingContext())){
        context->flush();(void)context->submit(GrSyncCpu::kNo);
    }
}
bool SkiaRenderCache::compositePreparedFrame(SkCanvas& canvas){
    G5_SCOPE(g5Composite,g5::Tag::material,g5::Purpose::none);
    if(!compositeReady_||!preparedFrame_)return false;
    preparedFrame_->markGpuUse();
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
    canvas.save();canvas.resetMatrix();canvas.drawImage(preparedFrame_->image,0,0,SkSamplingOptions{},&paint);canvas.restore();
    return true;
}
SkMatrix SkiaRenderCache::entryMatrix(SkCanvas& canvas,const FramePlan& plan,const ReferenceTraversalEntry& source)const{
    const auto& r=source.record.transform;const auto& v=plan.referenceDrawList.worldToView;
    SkMatrix world;world.setAll(float(v.a),float(v.c),float(v.tx),float(v.b),float(v.d),float(v.ty),0,0,1);
    SkMatrix object;object.setAll(float(r.a),float(r.c),float(r.tx),float(r.b),float(r.d),float(r.ty),0,0,1);
    return SkMatrix::Concat(canvas.getTotalMatrix(),SkMatrix::Concat(world,object));
}
bool SkiaRenderCache::ensureScratch(SkCanvas& canvas,bool mandatory){
    const auto info=surface_->imageInfo();const auto bytes=std::size_t(info.width())*info.height()*4;
    if(!acquireWorkSurface(canvas,scratch_,scratchLease_,mandatory))return false;
    work.scratchPeakBytes=std::max(work.scratchPeakBytes,bytes);return true;
}
void SkiaRenderCache::configureScratch(SkCanvas& target,const FramePlan& plan,const SkMatrix& matrix){
    target.save();target.resetMatrix();
    target.scale(plan.frame.metrics.physicalWidth/plan.frame.metrics.logicalWidth,
        plan.frame.metrics.physicalHeight/plan.frame.metrics.logicalHeight);
    const auto& clip=plan.referenceDrawList.viewportClip;
    target.clipRect(SkRect::MakeLTRB(clip.left,clip.top,clip.right,clip.bottom));target.setMatrix(matrix);
}
void SkiaRenderCache::noteCoverage(const CompactRasterWork& rasterWork){
    work.gpuCoverageTiles+=rasterWork.gpuTiles;work.cpuCoverageTiles+=rasterWork.cpuTiles;
    work.coverageTargetAllocations+=rasterWork.allocatedTiles;work.coverageTargetReuses+=rasterWork.targetReuses;
    work.gpuInteriorPixels+=rasterWork.gpuInteriorPixels;work.cpuEdgePixels+=rasterWork.cpuEdgePixels;
}
bool SkiaRenderCache::draw(SkCanvas& canvas,const FramePlan& plan,const ReferenceTraversalEntry& source,bool isolated,bool composite,bool allowBuild){
    G5_SCOPE(g5Lookup,g5::Tag::lookup,g5::Purpose::none);

    AXIOM_FRAME_TIMING_SCOPE(drawTiming,cache_draw);
    if(!sourceAdmission_)return false;
    // A short object run may fall back to Direct while its settling plane
    // is being recorded. The caller owns that canvas until the slice ends.
    if(settlingObjects_ && composite_ && canvas.getSurface()==composite_.get())return false;
    // A synchronous draw may overwrite the scratch used by suspended work.
    // Its next cooperative demand must start from a fresh offscreen target.
    if(pending_||composite_)resetPreparation("cache-site-1307");
    if(options.enabled && options.tileCandidate && !plan.referenceDrawList.entries.empty()){
        if(tiledFrame_)return true;
        if(source.record.objectId==plan.referenceDrawList.entries.front().record.objectId&&drawTiles(canvas,plan)){tiledFrame_=true;return true;}
        return false;
    }
    const auto* compact=std::get_if<CompactStrokeReferenceCommand>(&source.command);
    // SrcOver isolated groups are independent of the destination. Unknown
    // effects and destination-dependent erase stay on the Direct path.
    if(!options.enabled||!compact||!isolated||!source.contributesPixels||!options.maxEntries)return false;
    // A premultiplied crop has already rounded the edge. Live V1 feedback
    // must apply the material exactly once, as on a cold first contact.
    if(options.roundTextureBytes && source.presentationEraseActive &&
       compact->content.get().stroke.config.algorithmVersion==1 &&
       compact->content.get().stroke.config.family==foundation::InkFamily::kRound)return false;
    // begin() invalidates these admission results with camera/clip/content.
    // A conservative Scene hit outside the acquired clip contributes nothing.
    if(admissionReady_){
        const auto admission=admissions_.find(source.record.objectId);
        if(admission!=admissions_.end()){
            if(admission->second.kind==AdmissionKind::kEmpty)return true;
            if(admission->second.kind==AdmissionKind::kDirect)return false;
        }
    }
    const auto* group=groups_.find(source.record.objectId);if(!group)return false;
    const RenderCacheValidity validity{group->revisions,targetEpoch_,false};
    auto found=entries_.find(source.record.objectId);
    if(found!=entries_.end()&&RenderSourceResolver::resolve(found->second.validity,validity)==RenderSourceKind::kRasterCache){
        G5_ROUTE(g5Resident,source.presentationEraseActive?g5::Route::erase_resident:g5::context().route);
        G5_CANVAS(canvas,true);
        G5_OBSERVE(g5::Kind::Stage,g5::Tag::cached_pixels,true,g5::word(source.record.objectId,0),g5::word(source.record.objectId,1),targetEpoch_,plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.camera.generation.value());
        if(composite){canvas.save();canvas.resetMatrix();canvas.drawImage(found->second.image,static_cast<float>(found->second.bounds.left()),static_cast<float>(found->second.bounds.top()));canvas.restore();}
        if(found->second.material)(void)found->second.material->pixels.markGpuUse();
        if(composite&&isInkReference(source))++work.inkPixelHits;
        found->second.used=tick_;++work.hits;if(auto* execution=RenderExecutionScope::current())execution->reusePixels();return true;
    }
    // Damage feedback can reuse a complete resident source, but a miss is
    // painted directly under the small destination clip. Never cycle the LRU
    // or create clipped images that could later masquerade as full sources.
    if(damageOnly_||!allowBuild)return false;
    // Building full per-object crops on Down would rerasterize every
    // visible stroke, then discard them to admit the feedback surface.
    const auto& brush=compact->content.get().stroke.config;
    if(previewCoverage && source.presentationEraseActive && brush.algorithmVersion==1 &&
       brush.family==foundation::InkFamily::kRound)return false;
    ++work.misses;
    if(found!=entries_.end()){eraseEntry(found);}
    const auto& r=source.record.transform;
    const auto& v=plan.referenceDrawList.worldToView;
    SkMatrix world;world.setAll(static_cast<float>(v.a),static_cast<float>(v.c),static_cast<float>(v.tx),static_cast<float>(v.b),static_cast<float>(v.d),static_cast<float>(v.ty),0,0,1);
    SkMatrix object;object.setAll(static_cast<float>(r.a),static_cast<float>(r.c),static_cast<float>(r.tx),static_cast<float>(r.b),static_cast<float>(r.d),static_cast<float>(r.ty),0,0,1);
    const auto matrix=SkMatrix::Concat(canvas.getTotalMatrix(),SkMatrix::Concat(world,object));
    const auto body=readyBody(source,PreparedConsumer::kDirect);
    if(!body&&needsPreparedBody(source))return false;
    SkRect support=body?body->support():SkRect::MakeEmpty();
    if(!body)for(const auto& k:compact->content.get().stroke.knots){
        if(auto* execution=RenderExecutionScope::current())execution->sourceWork(1,0);
        const auto radius=ink::compactRadius(compact->content.get().stroke.config,k.pressure);
        support.join(SkRect::MakeLTRB(static_cast<float>(k.x-radius),static_cast<float>(k.y-radius),static_cast<float>(k.x+radius),static_cast<float>(k.y+radius)));}
    const auto commands=body?sk_sp<SkPicture>{}:coverage(source,*group,support);
    support=matrix.mapRect(support);support.outset(2,2);
    if(!support.isFinite())return false;
    SkIRect crop;support.roundOut(&crop);if(!crop.intersect(canvas.getDeviceClipBounds()))return false;
    const auto bytes=std::uint64_t(crop.width())*crop.height()*4;
    if(bytes>options.maxEntryBytes||bytes>options.maxBytes)return false;
    // Preserve the original device clip, grid anchor, shader coordinates and
    // color type. Only the snapshot is cropped; rasterization is never rebased.
    // Full-size scratch is bounded and transient, not a huge-group texture.
    if(!ensureScratch(canvas))return false;
    auto* target=scratch_->getCanvas();target->resetMatrix();target->clear(SK_ColorTRANSPARENT);
    configureScratch(*target,plan,matrix);
    {AXIOM_FRAME_TIMING_SCOPE(scratchTiming,scratch_draw);
    CompactRasterWork rasterWork;
    if(compact->content.get().stroke.config.algorithmVersion==4&&!source.record.eraseMasks.empty()){
        // The existing v4 command mapping has no range/picture override here:
        // keep its same prepared body/material/target, then consume history.
        drawInkBodyToSkCanvas(*target,source,nullptr,nullptr,nullptr,&rasterWork,options.gpuCoverageCandidate,&coverageTargets_,false,body.get());
        drawHistoricalMasks(*target,source);
    }else drawValidatedIsolatedEntryToSkCanvas(*target,source,commands.get(),nullptr,&rasterWork,options.gpuCoverageCandidate,&coverageTargets_,nullptr,nullptr,nullptr,body.get());
    noteCoverage(rasterWork);}
    target->restore();
    return store(canvas,source,validity,crop,composite);
}
bool SkiaRenderCache::store(SkCanvas& canvas,const ReferenceTraversalEntry& source,
    const RenderCacheValidity& validity,const SkIRect& crop,bool composite,bool preservePrepared,bool retainClean,SkIRect patch){
    const auto info=surface_->imageInfo();const auto bytes=std::size_t(crop.width())*crop.height()*4;
    CleanCrop clean;
    const auto old=entries_.find(source.record.objectId);
    sk_sp<SkImage> predecessor;
    resources::ResourceLease previousPixels;
    if(!patch.isEmpty()){
        if(old==entries_.end()||old->second.bounds!=crop||!crop.contains(patch)||
           !sameMaskSource(source,old->second))return false;
        predecessor=old->second.image;
        previousPixels=std::move(old->second.material->pixels);
    }
    if(old!=entries_.end()){
        // Transfer the existing lease, never retain a second uncharged image.
        // Keep the image reference in the old entry until eraseEntry debits it.
        auto& previous=old->second;
        if(retainClean&&previous.bounds==crop&&previous.material&&previous.material.use_count()==1&&
           (previous.clean.image||previous.material->masks.empty())){
            clean.image=previous.clean.image?previous.clean.image:previous.image;
            clean.pixels=std::move(previous.clean.image?previous.clean.pixels:previous.material->pixels);
        }
        eraseEntry(old);
    }
    // Own a physically cropped representation. A subset image is allowed to
    // retain its source allocation, which would undercount residency.
    if(bodyPixels_&&(work.retainedBytes+work.bodyPixelBytes>options.maxBytes-bytes||
       entries_.size()+1>=options.maxEntries)){bodyPixels_.reset();work.bodyPixelBytes=0;}
    if(!preservePrepared)evict(static_cast<std::size_t>(bytes));
    if(work.retainedBytes+work.bodyPixelBytes>options.maxBytes-bytes||
       entries_.size()+std::size_t(bool(bodyPixels_))>=options.maxEntries){
        // Complete material has priority over its optional reusable body.
        // Dropping the owner does not free an in-flight GPU pixel reservation.
        bodyPixels_.reset();work.bodyPixelBytes=0;
    }
    auto reserved=preservePrepared?reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRaster,bytes):
        (budget?budget->reserve(resources::ResourceClass::kRaster,bytes,true):std::optional<std::uint64_t>{});
    if(budget&&!reserved&&bodyPixels_){
        bodyPixels_.reset();work.bodyPixelBytes=0;
        reserved=budget->reserve(resources::ResourceClass::kRaster,bytes,true);
    }
    if(budget&&!reserved&&preservePrepared)return false;
    if(budget&&!reserved){work.evictions+=entries_.size();entries_.clear();work.retainedBytes=0;reserved=budget->reserve(resources::ResourceClass::kRaster,bytes,true);if(!reserved)return false;}
    resources::ResourceLease lease(budget,reserved.value_or(0));
    AXIOM_FRAME_TIMING_SCOPE(snapshotTiming,raster_snapshot);
    auto cropped=canvas.makeSurface(info.makeWH(crop.width(),crop.height()));
    if(!cropped)return false;
    auto fullImage=scratch_->makeImageSnapshot();if(!fullImage)return false;
    auto* output=cropped->getCanvas();
    if(predecessor){
        // Mask AA is evaluated with the original full viewport clip. Replace
        // only the affected device pixels, including transparent pixels on undo.
        (void)previousPixels.markGpuUse();
        SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);
        output->drawImage(predecessor,0,0,SkSamplingOptions{},&copy);
        output->save();
        output->clipIRect(patch.makeOffset(-crop.left(),-crop.top()));
        output->drawImage(fullImage,float(-crop.left()),float(-crop.top()),SkSamplingOptions{},&copy);
        output->restore();
        ++work.materialPatches;
        work.materialPatchPixels+=std::uint64_t(patch.width())*patch.height();
        work.materialCropPixels+=std::uint64_t(crop.width())*crop.height();
    }else{
        output->clear(SK_ColorTRANSPARENT);
        output->drawImage(fullImage,float(-crop.left()),float(-crop.top()));
    }
    auto image=cropped->makeImageSnapshot();if(!image)return false;
    AXIOM_FRAME_TIMING_END(snapshotTiming);
    auto sources=sourcePool?sourcePool->get(source,budget,true):std::nullopt;if(!sources)return false;
    const auto charge=sizeof(Material)+sourceMetadataBytes(source)+256;
    const auto ownerToken=preservePrepared?reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRecorded,charge):
        budget->reserve(resources::ResourceClass::kRecorded,charge,true);
    if(!ownerToken)return false;resources::ResourceLease ownerLease(budget,*ownerToken);
    const auto aliasToken=preservePrepared?reserveWithValidationReclaim(budget,validationProofs.get(),resources::ResourceClass::kRecorded,sizeof(Entry)+128):
        budget->reserve(resources::ResourceClass::kRecorded,sizeof(Entry)+128,true);
    if(!aliasToken)return false;resources::ResourceLease aliasLease(budget,*aliasToken);
    auto material=std::make_shared<Material>();material->body=readyBody(source,PreparedConsumer::kCanonical);
    material->command=source.command;material->masks=source.record.eraseMasks;material->transform=source.record.transform;
    material->colorMode=source.colorMode;
    material->properties=source.record.properties;material->sources=std::move(*sources);material->pixels=std::move(lease);
    material->metadata=std::move(ownerLease);material->targetEpoch=targetEpoch_;material->resourceEpoch=resourceEpoch_;
    if(clean.image&&(bytes>options.maxBytes/2||work.retainedBytes+work.bodyPixelBytes>options.maxBytes-2*bytes))
        clean={};
    const auto cost=clean.image?2*bytes:bytes;
    entries_.emplace(source.record.objectId,Entry{validity,image,crop,static_cast<std::size_t>(bytes),tick_,std::move(material),
        std::move(aliasLease),std::move(clean)});
    work.retainedBytes+=cost;work.entries=entries_.size();++work.rasterizedGroups;
    if(composite){canvas.save();canvas.resetMatrix();canvas.drawImage(image,static_cast<float>(crop.left()),static_cast<float>(crop.top()));canvas.restore();}
    return true;
}
}

#if defined(AXIOM_ENABLE_FRAME_TIMING)
namespace canvas::render::internal {
void SkiaRenderCache::diagnosticProgress(const char* phase,const char* reason,int outcome,const PreparationAllowance* allowance)const noexcept {
    std::uint64_t primitive=0,knot=0;int x=0,y=0;bool done=false;
    if(pending_&&pending_->raster)pending_->raster->diagnosticCursor(primitive,knot,x,y,done);
    std::size_t pendingBytes=0;if(budget)for(unsigned i=0;i<unsigned(resources::ResourceClass::kCount);++i)pendingBytes+=budget->snapshot(static_cast<resources::ResourceClass>(i)).pendingRelease;
    std::fprintf(stderr,"AXIOM_SNR_PROGRESS {\"phase\":\"%s\",\"reason\":\"%s\",\"outcome\":%d,\"cache\":\"%llu\",\"job\":\"%llu\",\"frame\":\"%llu\",\"semantic\":\"%llu\",\"scene\":\"%llu\",\"camera\":\"%llu\",\"surface\":\"%llu\",\"metrics\":\"%llu\",\"provider\":\"%llu\",\"target\":\"%llu\",\"resource\":\"%llu\",\"target_epoch\":\"%llu\",\"cursor\":%zu,\"pending_raster\":\"%llu\",\"primitive\":%llu,\"knot\":%llu,\"tile_x\":%d,\"tile_y\":%d,\"raster_done\":%s,\"admissions\":%zu,\"residents\":%zu,\"staged\":%s,\"stream\":%s,\"complete\":%s,\"steps\":%llu,\"coverage_steps\":%llu,\"body_builds\":%llu,\"body_tiles\":%llu,\"mask_updates\":%llu,\"raster_groups\":%llu,\"used_bytes\":%zu,\"pending_bytes\":%zu,\"gpu_epochs\":%zu,\"source_stamp\":\"%llu\",\"transform\":[%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]}\n",
      phase,reason,outcome,(unsigned long long)reinterpret_cast<std::uintptr_t>(this),(unsigned long long)snrResetSequence_,
      (unsigned long long)(frame_?frame_->frameId.value():0),(unsigned long long)(frame_?frame_->sceneGeneration.value():0),(unsigned long long)(frame_?frame_->sceneReadToken.value():0),(unsigned long long)(frame_?frame_->camera.generation.value():0),(unsigned long long)(frame_?frame_->surfaceGeneration.value():0),(unsigned long long)(frame_?frame_->metricsGeneration.value():0),
      (unsigned long long)reinterpret_cast<std::uintptr_t>(target_),(unsigned long long)reinterpret_cast<std::uintptr_t>(surface_),(unsigned long long)resourceEpoch_,(unsigned long long)targetEpoch_,preparationCursor_,(unsigned long long)reinterpret_cast<std::uintptr_t>(pending_?pending_->raster.get():nullptr),(unsigned long long)primitive,(unsigned long long)knot,x,y,done?"true":"false",admissions_.size(),entries_.size(),stagedBodies_?"true":"false",streamFrame_?"true":"false",compositeReady_?"true":"false",(unsigned long long)(allowance?allowance->steps:0),(unsigned long long)work.preparationCoverageSteps,(unsigned long long)work.preparedBodyBuilds,(unsigned long long)work.bodyTileBuilds,(unsigned long long)work.maskTileUpdates,(unsigned long long)work.rasterizedGroups,budget?budget->used():0,pendingBytes,budget?budget->pendingGpuEpochCount():0,(unsigned long long)tick_,transform_.a,transform_.b,transform_.c,transform_.d,transform_.tx,transform_.ty);
}
}
#endif
