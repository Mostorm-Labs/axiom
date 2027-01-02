#include "verified_erase_cuts.hpp"
#include "mask_residency_policy.hpp"
#include "compact_raster_internal.hpp"
#include "canvas/semantic/operation_payload.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/material_erase_hit.hpp"
#include <climits>
#include "canvas/scene/hierarchy_geometry.hpp"
#include "cpu_worker_protocol.hpp"
#include "cpu_local_exact.hpp"
#include "resource_reclaim.hpp"
#include "reference_validation_cache.hpp"
#include "render_execution.hpp"
#include "render_memory_budget.hpp"
#include "compact_preview_coverage.hpp"
#include "material_preview_cache.hpp"
#include "include/core/SkColorSpace.h"

#include "canvas/render/skia_brush_renderer.hpp"
#include "canvas/render/brush_outline_skia_path.hpp"
#include "canvas/render/skia_ink_backend.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/cpu_candidate_executor.hpp"
#include "canvas/ink/compact_geometry.hpp"
#include "skia_render_cache_internal.hpp"
#include "render_source_identity.hpp"
#include "skia_navigation_tiles.hpp"
#include "navigation_source_snapshot.hpp"
#include "navigation_overview.hpp"
#include "continuous_zoom_observation.hpp"
#include "navigation_reference_validation.hpp"
#include "navigation_sharing_observation.hpp"
#include "skia_gpu_lifetime.hpp"
#include "transient_display_state.hpp"
#include "selection_region_geometry_internal.hpp"
#include "skia_erase_mask.hpp"
#include "skia_geometry_internal.hpp"
#include "temporary_outline_internal.hpp"
#include "temporary_overlay_layout.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkVertices.h"
#include "include/effects/SkDashPathEffect.h"
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <chrono>
#include <atomic>

#include <cmath>
#include <algorithm>
#include <type_traits>

namespace canvas::render {
namespace {
bool feedbackBare(const EditingOverlay*);
bool feedbackBodyEqual(const ReferenceTraversalEntry&, const ReferenceTraversalEntry&,
                       bool comparePaintLayout = false);

// The v3 dry/wet watercolor shader has zero alpha on black coverage. On CPU
// its procedural noise still runs for every pixel in drawPaint. Restrict only
// that final blend, using actual raster bytes (including the retained prefix),
// never estimated knot bounds. No readback, GPU synchronization or extra plane.
void compositePreview(SkCanvas& canvas, const SkImage& coverage,
                      const foundation::InkBrushConfig& config, std::uint64_t seed) {
    SkAutoCanvasRestore restore(&canvas, false);
    SkPixmap pixels;
    const auto matrix = canvas.getTotalMatrix();
    if (config.algorithmVersion == 6 && config.materialVersion == 4 &&
        config.family == foundation::InkFamily::kWatercolor &&
        matrix.isScaleTranslate() && matrix.getTranslateY() == 0 &&
        matrix.getScaleY() >= .125F && matrix.getScaleY() <= 8 &&
        coverage.height() <= 16384 && coverage.dimensions() == canvas.getBaseLayerSize() &&
        coverage.colorType() == kRGBA_8888_SkColorType && coverage.peekPixels(&pixels)) {
        const auto black = SkPreMultiplyColor(SK_ColorBLACK);
        const auto empty = [&](int y) {
            const auto* row = pixels.addr32(0, y);
            return std::all_of(row, row + pixels.width(),
                               [black](auto pixel) { return pixel == black; });
        };
        int top = 0, bottom = pixels.height();
        while (top < bottom && empty(top)) ++top;
        while (top < bottom && empty(bottom - 1)) --bottom;
        if (top == bottom) return;
        // The inverse local matrix maps coverage to device pixels. Include
        // the linear filter footprint and a row for floating point rounding.
        const auto transform = canvas.getLocalToDevice();
        canvas.save();
        canvas.resetMatrix();
        canvas.clipIRect(SkIRect::MakeLTRB(0, top - 2, pixels.width(), bottom + 2));
        canvas.setMatrix(transform);
    }
    internal::compositeCompactCoverageToSkCanvas(canvas, coverage, config, seed);
}

SkColor backgroundColor(const foundation::DocumentBackground& background) noexcept {
    const auto& c = background.color;
    return SkColor4f{c[0], c[1], c[2], c[3]}.toSkColor();
}

bool hasBackgroundPattern(const foundation::DocumentBackground& background) noexcept {
    return background.mode != foundation::BackgroundMode::kPlain && background.patternColor[3] != 0;
}
}
#if defined(AXIOM_ENABLE_FRAME_TIMING)
namespace {
struct PostworkerRenderObservation final {
    const SkiaRenderer& renderer;
    const std::shared_ptr<resources::ResourceBudgetManager>& budget;
    RenderCacheWork before;
    PostworkerRenderObservation(const SkiaRenderer& r,const std::shared_ptr<resources::ResourceBudgetManager>& b):renderer(r),budget(b),before(r.renderCacheWork()){}
    ~PostworkerRenderObservation(){const auto after=renderer.renderCacheWork();
        AXIOM_FRAME_TIMING_ADD(render_pending,after.executionPending-before.executionPending);
        AXIOM_FRAME_TIMING_ADD(render_alloc_denials,after.executionAllocationDenials-before.executionAllocationDenials);
        AXIOM_FRAME_TIMING_ADD(body_builds,after.preparedBodyBuilds-before.preparedBodyBuilds);
        AXIOM_FRAME_TIMING_ADD(body_advances,after.preparedAdvances-before.preparedAdvances);
        AXIOM_FRAME_TIMING_ADD(body_compile,after.preparedCompileInputs-before.preparedCompileInputs);
        AXIOM_FRAME_TIMING_ADD(body_replay,after.bodyReplayInputs-before.bodyReplayInputs);
        AXIOM_FRAME_TIMING_ADD(mask_primitive_draws,after.maskPrimitiveDraws-before.maskPrimitiveDraws);
        AXIOM_FRAME_TIMING_ADD(mask_tile_resets,after.maskTileResets-before.maskTileResets);
        AXIOM_FRAME_TIMING_ADD(coverage_steps,after.preparationCoverageSteps-before.preparationCoverageSteps);
        if(budget){std::size_t pending=0;for(unsigned i=0;i<unsigned(resources::ResourceClass::kCount);++i)pending+=budget->snapshot(static_cast<resources::ResourceClass>(i)).pendingRelease;
            AXIOM_FRAME_TIMING_SET(resource_used,budget->used());AXIOM_FRAME_TIMING_SET(resource_pending_release,pending);AXIOM_FRAME_TIMING_SET(resource_gpu_epochs,budget->pendingGpuEpochCount());}
    }
};
}
#endif
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
namespace {
struct ObservationCounters final {
 const SkiaRenderer& renderer;bool on=g5::enabled();RenderCacheWork before=on?renderer.renderCacheWork():RenderCacheWork{};
 ~ObservationCounters(){if(!on)return;const auto w=renderer.renderCacheWork();
  G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask,false,3,w.bodyTileBuilds-before.bodyTileBuilds,w.bodyTileHits-before.bodyTileHits,w.maskTileUpdates-before.maskTileUpdates,w.maskPrimitiveDraws-before.maskPrimitiveDraws,w.maskTileResets-before.maskTileResets,w.inkLayerBytes);
  G5_OBSERVE(g5::Kind::Counter,g5::Tag::coverage,false,4,w.gpuCoverageTiles-before.gpuCoverageTiles,w.cpuCoverageTiles-before.cpuCoverageTiles,w.gpuInteriorPixels-before.gpuInteriorPixels,w.cpuEdgePixels-before.cpuEdgePixels,w.preparationCoverageSteps-before.preparationCoverageSteps,w.coverageBuilds-before.coverageBuilds,w.coverageHits-before.coverageHits,w.retainedBytes,w.coverageBytes,w.scratchPeakBytes);
 }
};
}
#endif

SkiaRenderer::SkiaRenderer():renderCacheOptions_(internal::configuredRenderCacheOptions()){}
void SkiaRenderer::setTemporaryBounds(TemporaryBoundsList values) {
    temporaryBounds_ = std::move(values);
    if (navigationTiles_) navigationTiles_->requestPresentation();
}
internal::ReferenceValidationCache* SkiaRenderer::validationService()const noexcept{
    try{
        if(!renderCacheOptions_.enabled)return nullptr;
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
        if(!validationProofs_)validationProofs_=std::make_shared<internal::ReferenceValidationCache>();
        validationProofs_->bind(renderCacheOptions_,resourceBudget_,sourceRetention_);
        const auto pressure=internal::validationPressure(validationProofs_,resourceBudget_);
        sourceRetention_->setValidationPressure(pressure);
        if(preparedGeometry_)preparedGeometry_->setValidationPressure(pressure);
        if(eraseQueries_)eraseQueries_->setValidationPressure(pressure);
        if(localExact_)localExact_->setValidationPressure(pressure);
        return validationProofs_.get();
    }catch(const std::bad_alloc&){return nullptr;}
}

SkiaRenderer::~SkiaRenderer(){
    closeCompactResources(false);
    feedbackMisses_.clear();feedbackMissMetadata_.reset();localSelection_.clear();localExact_.reset();cpuPathHandoffs_.clear();eraseQueries_.reset();
    // Seal quota before old contexts can abandon their completion callbacks.
    if(resourceBudget_)resourceBudget_->close();
    clearRenderCache();gpuRetirements_.reset();
}
void SkiaRenderer::serviceResourceRetirements(ResourceServiceMode mode)noexcept {
    if(mode!=ResourceServiceMode::kOwnerOpportunity)validatedDemand_.reset();
    if(mode!=ResourceServiceMode::kOwnerOpportunity&&validationProofs_)validationProofs_->clear();
    if(mode==ResourceServiceMode::kBeginSurfaceTransition)preserveWorldPreparation_=true;
    if(mode==ResourceServiceMode::kEndSurfaceTransition)preserveWorldPreparation_=false;
    serviceCompactRetirements();
    pollGpuRetirements();
    if (resourceBudget_ && renderCacheOptions_.underPressure(resourceBudget_->used())) {
        // Only drop recreatable proof/index caches at the owner boundary.
        // Active grants and in-flight GPU leases retain their original fences.
        if (validationProofs_) validationProofs_->reclaimFor(resourceBudget_);
        if (localExact_) localExact_->reclaimUnused();
        // Evict at most one unpinned body per turn. A full LRU sweep here
        // can otherwise starve the next input on a dense page.
        if (preparedGeometry_) (void)preparedGeometry_->reclaimUnused();
    }
}
void SkiaRenderer::pollGpuRetirements() noexcept {
    if(gpuRetirements_)gpuRetirements_->service();
}
bool SkiaRenderer::resourceRetirementPending()const noexcept {return compactReleasePending() || (gpuRetirements_ && gpuRetirements_->pending());}

// Constant-size validity only. Pixels remain owned by the qualified target;
// canonical source records and mask-prefix validation stay in RenderGroupManager.
struct SkiaRenderer::PartialEraseFrame final {
    FrameState frame;
    WorldToViewAffine transform;
    foundation::DocumentBackground background;
    bool transparent=false,isolate=false;
    const SkiaSurfaceProvider* provider=nullptr;
    const SkSurface* surface=nullptr;
    const internal::SkiaRenderCache* cache=nullptr;
    std::uint64_t sequence=0,resource=0,presents=0;
    std::uint32_t contents=0;
    resources::ResourceLease metadata;
    explicit PartialEraseFrame(const FramePlan& p):frame(p.frame),transform(p.referenceDrawList.worldToView),
        background(p.background),transparent(p.transparentBackground),isolate(p.isolateEraseMasks){}
    bool matches(const SkiaSurfaceProvider& target,SkSurface& acquired,const FramePlan& p,
                 const internal::SkiaRenderCache& current,std::uint64_t epoch)const {
        const auto& f=p.frame;
        return provider==&target&&surface==&acquired&&cache==&current&&sequence<current.frameSequence()&&
            presents==target.presentCount()&&contents==acquired.generationID()&&resource==epoch&&
            frame.viewId==f.viewId&&frame.camera==f.camera&&frame.worldViewport==f.worldViewport&&
            frame.sceneGeneration==f.sceneGeneration&&frame.sceneReadToken==f.sceneReadToken&&
            frame.metrics==f.metrics&&frame.metricsGeneration==f.metricsGeneration&&
            frame.surfaceGeneration==f.surfaceGeneration&&frame.viewportClip==f.viewportClip&&
            frame.frameId.value()<f.frameId.value()&&transform==p.referenceDrawList.worldToView&&
            background==p.background&&transparent==p.transparentBackground&&isolate==p.isolateEraseMasks;
    }
};
// A resource refresh discards the render groups. When a second, independent
// copy of the displayed plan could not be admitted, transfer the existing
// records and their exact leases instead. Never use them for navigation.
namespace internal {
struct DisplayedInkGroups final {
    resources::ResourceLease wrapper, metadata;
    SourceRetentions payloads;
    RenderGroupManager groups;
    bool charged = false;

    bool take(SkiaRenderCache& cache, const FrameState& frame, const WorldToViewAffine& view,
              const void* provider, const SkSurface* surface, std::uint64_t sequence,
              std::uint64_t epoch, std::size_t count) {
        if (!cache.sourceAdmission_ || !cache.sources_.canonical || !cache.frame_ || *cache.frame_ != frame ||
            cache.target_ != provider || cache.surface_ != surface || cache.transform_ != view ||
            cache.resourceEpoch_ != epoch || cache.frameSequence() != sequence ||
            cache.groupMetadataOwner_.lock() != cache.budget || !cache.groupMetadataBytes_ ||
            cache.groupSourceLeases_.empty() || cache.groups_.entries_.size() != count ||
            cache.groupSourceLeases_.front()->usage.get() != &cache.sourcePool->statistics()) return false;
        for (const auto& [id, record] : cache.groups_.entries_) {
            const auto& e = record.source;
            if (record.resourceEpoch != epoch || record.ordinal >= count || e.record.objectId != id ||
                e.record.placement.parent_id || !e.record.directDependencies.empty() || e.record.textLayout ||
                !std::holds_alternative<CompactStrokeReferenceCommand>(e.command) || e.geometryChunked ||
                e.presentationOpacity != 1 || e.presentationEraseActive || !e.presentationEraseMasks.empty())
                return false;
        }
        groups.entries_.swap(cache.groups_.entries_);
        payloads.swap(cache.groupSourceLeases_);
        metadata = std::move(cache.groupMetadataLease_);
        return true;
    }
    bool admit(const std::shared_ptr<resources::ResourceBudgetManager>& budget) noexcept {
        if (!budget) return false;
        if (charged) return budget->reserveAvailability(resources::ResourceClass::kRecorded, 0, false) ==
            resources::ResourceBudgetManager::ReserveAvailability::kAvailable;
        try {
            const auto id = budget->reserve(resources::ResourceClass::kRecorded, sizeof(*this) + 128, false);
            if (!id) return false;
            wrapper = resources::ResourceLease(budget, *id);
            charged = true;
            return true;
        } catch (const std::bad_alloc&) { return false; }
    }
    const ReferenceTraversalEntry* at(foundation::ObjectId id, std::size_t ordinal) const {
        const auto i = groups.entries_.find(id);
        return i != groups.entries_.end() && i->second.ordinal == ordinal ? &i->second.source : nullptr;
    }
};
}

struct SkiaRenderer::NavigationCache final {
    const void* provider=nullptr;
    sk_sp<SkImage> image;
    std::unique_ptr<FrameState> frame;
    WorldToViewAffine transform;
    resources::ResourceLease lease;
    std::shared_ptr<const internal::PreparedFrameImage> prepared;
    foundation::DocumentBackground background{};
    std::shared_ptr<const internal::NavigationSourceSnapshot> sources;
    internal::NavigationRegions valid;
    std::uint64_t proofSemantic=0,proofScene=0,resource=0;
    // Independent of the navigation validity region. These stamps advance
    // only on uninterrupted local mask commits. The saved pixels never do.
    std::uint64_t eraseSemantic = 0, eraseScene = 0;
    bool eraseBasisAt(std::uint64_t generation, std::uint64_t scene) const noexcept {
        return frame && (eraseSemantic ? eraseSemantic : frame->sceneGeneration.value()) == generation &&
            (eraseScene ? eraseScene : frame->sceneReadToken.value()) == scene;
    }

    // Live and committed masks can share a sweep across thousands of ink
    // objects. Borrow the geometry just for this frame. The canonical masks
    // and the individual history entries are never changed.
    internal::VerifiedEraseCuts verifiedCuts;
    std::shared_ptr<const FramePlan> eraseSource;
    // Reservation failure is the only path allowed to try the resident groups.
    // Keep no payload alive until the exact displayed cache is being cleared.
    std::weak_ptr<internal::SkiaRenderCache> groupOwner;
    const SkSurface* groupSurface = nullptr;
    std::uint64_t groupFrame = 0;
    std::unique_ptr<internal::DisplayedInkGroups> inkGroups;
    std::span<const ReferenceTraversalEntry> eraseBasis() const noexcept {
        if (sources) return sources->entries;
        if (eraseSource) return eraseSource->referenceDrawList.entries;
        return {};
    }
    static bool independentInk(std::span<const ReferenceTraversalEntry> entries) {
        return !entries.empty() && std::all_of(entries.begin(), entries.end(), [](const auto& entry) {
            return std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) &&
                   entry.record.directDependencies.empty() && !entry.record.textLayout;
        });
    }

    bool presentedBasis(const FrameState* presented, std::uint64_t epoch) const {
        return presented && frame && *frame == *presented && resource == epoch &&
            capturedFullViewport && valid.full(worldBounds()) && !needsEditProof && !eraseScene;
    }

    bool takeDisplayedGroups(const FrameState* presented, SkiaRenderer& owner) {
        if (!groupFrame || groupFrame != sceneCacheFrame || eraseSource || sources ||
            !presentedBasis(presented, owner.resourceEpoch_) || !matches(provider, *frame) ||
            !owner.renderCache_ || groupOwner.lock() != owner.renderCache_ ||
            !owner.resourceBudget_ || owner.resourceBudget_ != owner.renderCache_->budget ||
            !owner.sourceRetention_ || owner.sourceRetention_ != owner.renderCache_->sourcePool)
            return false;
        auto groups = std::make_unique<internal::DisplayedInkGroups>();
        if (!groups->take(*owner.renderCache_, *frame, transform, provider, groupSurface,
                          groupFrame, resource, capturedEntries)) return false;
        inkGroups = std::move(groups);
        return true;
    }

    bool presentedInk(const FrameState* presented, std::uint64_t epoch) const {
        return presentedBasis(presented, epoch) && eraseSource && !sources && eraseSource->frame == *frame &&
            eraseSource->referenceDrawList.worldToView == transform && eraseSource->background == background &&
            eraseBasis().size() == capturedEntries && independentInk(eraseBasis());
    }

    struct ErasePreview {
        std::size_t committed = 0;
        std::array<const semantic::SweptCircleMask*, 64> cuts{};
        std::size_t count = 0, remaining = 2048;
        std::size_t backdropObjects = 0;

        bool add(const semantic::EraseMaskRecord& mask) {
            const auto* sweep = std::get_if<semantic::SweptCircleMask>(&mask.geometry);
            if (!sweep || sweep->segments.empty()) return false;
            for (auto n = count; n > 0; --n)
                if (cuts[n-1] == sweep || *cuts[n-1] == *sweep) return true;
            if (count == cuts.size() || sweep->segments.size() > remaining) return false;
            for (const auto& part : sweep->segments)
                if (part.p0.radius != part.p1.radius) return false;
            remaining -= sweep->segments.size();
            cuts[count++] = sweep;
            return true;
        }

        bool include(const ReferenceTraversalEntry& old, const ReferenceTraversalEntry& entry,
                     bool committedOnly = false) {
            // Only these immutable, non-ink entries can be replayed into
            // the paper. Never let an ineligible stroke become a backdrop.
            // Sticky labels are drawn by their parent. The matching child
            // stays in the ordered traversal as a non-painting group.
            const bool embeddedLabel = std::holds_alternative<GroupReferenceCommand>(entry.command) &&
                entry.record.kind == semantic::ObjectKind::kRichText && entry.record.placement.parent_id;
            if (embeddedLabel || std::holds_alternative<ImageReferenceCommand>(entry.command) ||
                std::holds_alternative<ShapeReferenceCommand>(entry.command) ||
                std::holds_alternative<ConnectorReferenceCommand>(entry.command) ||
                std::holds_alternative<StickyReferenceCommand>(entry.command) ||
                std::holds_alternative<RichTextReferenceCommand>(entry.command) ||
                std::holds_alternative<TableReferenceCommand>(entry.command)) {
                ++backdropObjects;
                return !entry.presentationEraseActive &&
                    entry.presentationEraseMasks.empty() && entry.record.eraseMasks.empty() &&
                    old.record.eraseMasks.empty() && !old.geometryChunked && !entry.geometryChunked &&
                    old.colorMode == entry.colorMode && feedbackBodyEqual(old, entry, true);
            }
            const auto& t = entry.record.transform;
            if ((!committedOnly && !entry.presentationEraseActive) || entry.geometryChunked || old.geometryChunked ||
                t.a != 1 || t.b || t.c || t.d != 1 || t.tx || t.ty ||
                !std::holds_alternative<CompactStrokeReferenceCommand>(entry.command) ||
                old.colorMode != entry.colorMode || !feedbackBodyEqual(old, entry)) return false;
            const auto& before = old.record.eraseMasks;
            const auto& now = entry.record.eraseMasks;
            if (before.storage() != now.storage()) {
                if (now.size() < before.size()) return false;
                // Canonical history is ordered by mask ID, not commit time.
                // The next local ID can sort before an earlier cut. Require
                // every prior record unchanged, including its geometry.
                auto prior = before.begin();
                for (const auto& mask : now) {
                    if (prior != before.end() && prior->id == mask.id) {
                        if (*prior != mask) return false;
                        ++prior;
                    } else if (!add(mask)) {
                        return false;
                    }
                }
                if (prior != before.end()) return false;
            }
            return true;
        }

        void draw(SkCanvas& canvas, SkColor paper, const sk_sp<SkShader>& backdrop) const {
            SkPaint paint;
            paint.setColor(paper);
            paint.setShader(backdrop);
            paint.setAntiAlias(true);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeCap(SkPaint::kRound_Cap);
            paint.setStrokeJoin(SkPaint::kRound_Join);
            for (std::size_t n = 0; n < count; ++n) {
                for (const auto& part : cuts[n]->segments) {
                    SkPathBuilder path;
                    internal::appendEraseCubic(path, part);
                    paint.setStrokeWidth(float(2 * part.p0.radius));
                    canvas.drawPath(path.detach(), paint);
                }
            }
        }
    };

    // An accepted brush suffix can still be visible only on the upper
    // canvas. Keep its progress across mask-only changes and never present
    // a partially reconstructed suffix.
    struct EraseTail {
        resources::ResourceLease metadata, pixels;
        std::shared_ptr<const internal::NavigationSourceSnapshot> witness;
        sk_sp<SkSurface> plane;
        sk_sp<SkImage> image;
        std::size_t cursor = 0;
        std::unique_ptr<internal::CompactStrokeRasterJob> job;
    };
    std::unique_ptr<EraseTail> eraseTail;

    bool collectErasePreview(const FramePlan& plan, SkiaRenderer& owner, ErasePreview& preview) {
        const auto& entries = plan.referenceDrawList.entries;
        const auto basis = eraseBasis();
        if (basis.empty() || basis.size() > entries.size()) return false;
        const auto first = basis.size();
        const auto suffix = entries.size() - first;
        if (suffix > 64) return false;
        const auto generation = plan.frame.sceneGeneration.value();
        const auto scene = plan.frame.sceneReadToken.value();
        if (suffix && !eraseTail) {
            if (eraseScene || generation != frame->sceneGeneration.value() + suffix) return false;
        } else if (!eraseBasisAt(generation, scene) ||
                   suffix != (eraseTail ? eraseTail->witness->entries.size() : 0)) return false;

        for (std::size_t i = 0; i < first; ++i)
            if (!preview.include(basis[i], entries[i])) return false;

        if (suffix && !eraseTail) {
            const auto bytes = sizeof(EraseTail) + sizeof(internal::CompactStrokeRasterJob) +
                suffix * sizeof(ReferenceTraversalEntry);
            const auto meta = owner.resourceBudget_->reserve(resources::ResourceClass::kRecorded, bytes, true);
            if (!meta) return false;
            resources::ResourceLease metadataLease(owner.resourceBudget_, *meta);
            std::vector<ReferenceTraversalEntry> added;
            added.reserve(suffix);
            for (auto i = first; i < entries.size(); ++i) {
                const auto& e = entries[i];
                const auto* cmd = std::get_if<CompactStrokeReferenceCommand>(&e.command);
                if (!cmd || !e.presentationEraseActive || !e.record.eraseMasks.empty() || e.geometryChunked ||
                    e.presentationOpacity != 1 || !e.contributesPixels || e.record.placement.parent_id ||
                    !e.record.directDependencies.empty()) return false;
                const auto version = cmd->content.get().stroke.config.algorithmVersion;
                if (version < 4 || version > 6) return false;
                added.push_back(e);
                added.back().presentationEraseActive = false;
                added.back().presentationEraseMasks = {};
                if (!preview.include(added.back(), e)) return false;
            }
            auto tail = std::make_unique<EraseTail>();
            tail->witness = internal::NavigationSourceSnapshot::capture(
                added, owner.renderCacheOptions_, owner.resourceBudget_, owner.sourceRetention_);
            if (!tail->witness) return false;
            tail->metadata = std::move(metadataLease);
            eraseTail = std::move(tail);
            eraseSemantic = generation;
            eraseScene = scene;
        } else {
            for (std::size_t i = 0; i < suffix; ++i)
                if (!preview.include(eraseTail->witness->entries[i], entries[first+i])) return false;
        }
        preview.committed = preview.count;
        // Finish the immutable prefix before considering any temporary mask.
        // In particular a repeat of a committed cut must survive cancellation.
        for (const auto& entry : entries)
            for (const auto& mask : entry.presentationEraseMasks)
                if (!preview.add(mask)) return false;
        return preview.count != 0;
    }

    void setInkTransform(SkCanvas& canvas, const WorldToViewAffine& pose) const {
        const auto& m = frame->metrics;
        canvas.scale(float(m.physicalWidth) / m.logicalWidth, float(m.physicalHeight) / m.logicalHeight);
        canvas.translate(float(pose.tx), float(pose.ty));
        canvas.scale(float(pose.a), float(pose.d));
    }

    // At full eraser coverage only the ordered non-ink scene remains.
    // Keep one device-resolution copy per validated navigation source.
    // collectErasePreview rechecks every entry, including text and object
    // placement, before each use. The suffix can only contain new strokes.
    struct Backdrop {
        resources::ResourceLease pixels;
        sk_sp<SkSurface> building;
        sk_sp<SkShader> ready;
        std::size_t cursor = 0;
    };
    enum class BackdropResult { Ready, Pending, Unavailable };
    Backdrop eraseBackdrop;
    // Only a previously displayed ink-only image may have this underlay.
    // Its non-ink prefix is independently admitted and checked on every move.
    struct Underlay {
        std::shared_ptr<const internal::NavigationSourceSnapshot> prefix;
        WorldToViewAffine view{};
        SkIRect clip{};
        Backdrop paper;
    } underlay;
    std::optional<WorldToViewAffine> eraseViewport;

    void resetEraseBackdrop() {
        verifiedCuts = {};
        eraseViewport.reset();
        eraseBackdrop.ready.reset();
        eraseBackdrop.building.reset();
        eraseBackdrop.pixels = {};
        eraseBackdrop.cursor = 0;
    }

    // A partially replayed backdrop is private to this immutable source.
    // Neither a new contact nor a mask-only commit changes its non-ink
    // pixels. collectErasePreview revalidates the entire prefix on resume.
    BackdropResult prepareEraseBackdrop(const ErasePreview& preview, const FramePlan& plan,
                                        SkCanvas& canvas, SkiaRenderer& owner,
                                        internal::SkiaGpuLifetime& gpu, internal::PreparationAllowance& slice) {
        const auto& view = plan.referenceDrawList.worldToView;
        if (eraseViewport != view) {
            resetEraseBackdrop();
            eraseViewport = view;
        }
        if (!preview.backdropObjects && !hasBackgroundPattern(background)) return BackdropResult::Ready;
        try {
            const auto result = advanceBackdrop(plan, canvas, owner, gpu, eraseBasis().size(), eraseBackdrop, slice);
            if (result == BackdropResult::Ready) eraseBackdrop.building.reset();
            if (result == BackdropResult::Unavailable) resetEraseBackdrop();
            return result;
        } catch (...) {
            // A failed draw may have blended part of the current run.
            // Never resume it over those pixels or retain its old proof.
            resetEraseBackdrop();
            throw;
        }
    }

    BackdropResult advanceBackdrop(const FramePlan& plan, SkCanvas& canvas, SkiaRenderer& owner,
                                   internal::SkiaGpuLifetime& gpu, std::size_t end,
                                   Backdrop& paper, internal::PreparationAllowance& slice,
                                   const SkIRect* clip = nullptr) const {
        if (paper.ready)
            return !canvas.recordingContext() || paper.pixels.markGpuUse()
                ? BackdropResult::Ready : BackdropResult::Unavailable;
        if (!slice.limits.maxMicroseconds || !slice.limits.maxCoverageSteps || !slice.limits.maxGroups)
            return BackdropResult::Unavailable;
        if (!paper.building) {
            const auto bytes = image->imageInfo().computeMinByteSize();
            if (bytes > owner.renderCacheOptions_.maxBytes) return BackdropResult::Unavailable;
            const auto token = owner.resourceBudget_->reserve(resources::ResourceClass::kNavigation, bytes, true);
            if (!token) return BackdropResult::Unavailable;
            resources::ResourceLease pixels(owner.resourceBudget_, *token);
            auto surface = canvas.makeSurface(image->imageInfo());
            if (!surface || (canvas.recordingContext() && !pixels.markGpuUse())) return BackdropResult::Unavailable;
            gpu.touch();
            if (clip) surface->getCanvas()->clipIRect(*clip);
            internal::drawReferenceBackgroundToSkCanvas(*surface->getCanvas(), plan);
            paper.pixels = std::move(pixels);
            paper.building = std::move(surface);
        } else if (canvas.recordingContext() && !paper.pixels.markGpuUse()) {
            return BackdropResult::Unavailable;
        }
        gpu.touch();
        auto& dst = *paper.building->getCanvas();
        const auto& entries = plan.referenceDrawList.entries;
        // Keep the former bounded draw as one unit of progress, not a
        // lifetime limit on the scene. The frame clock may already have
        // expired during validation of the (much larger) ink prefix.
        constexpr std::size_t batchSize = 64;
        while (paper.cursor < end) {
            if (std::holds_alternative<CompactStrokeReferenceCommand>(entries[paper.cursor].command)) {
                ++paper.cursor;
                continue;
            }
            if (slice.exhausted()) return BackdropResult::Pending;
            const auto first = paper.cursor;
            const auto limit = std::min(batchSize, slice.limits.maxCoverageSteps - slice.steps);
            std::size_t count = 0;
            auto next = first;
            while (next < end && count < limit) {
                if (!std::holds_alternative<CompactStrokeReferenceCommand>(entries[next].command)) ++count;
                ++next;
            }
            internal::drawValidatedReferenceRangeToSkCanvas(dst, plan, first, next,
                owner.images_, &owner.textResources_, false, nullptr, nullptr);
            slice.steps += count;
            paper.cursor = next;
        }
        // Cancel the sweep's world-to-device transform for 1:1 sampling.
        SkAutoCanvasRestore restore(&dst, true);
        setInkTransform(dst, plan.referenceDrawList.worldToView);
        SkMatrix inverse;
        if (!dst.getTotalMatrix().invert(&inverse)) return BackdropResult::Unavailable;
        auto snapshot = paper.building->makeImageSnapshot();
        if (!snapshot) return BackdropResult::Unavailable;
        paper.ready = snapshot->makeShader(SkSamplingOptions{}, inverse);
        return paper.ready ? BackdropResult::Ready : BackdropResult::Unavailable;
    }

    // The old image contains only ink. All new paint must be a contiguous
    // prefix below it. Never cover a protected stroke, a changed source or a
    // later brush with paper, even when the camera and counts still match.
    BackdropResult prepareContact(const FramePlan& plan, SkCanvas& canvas, SkiaRenderer& owner,
                                  internal::SkiaGpuLifetime& gpu, internal::PreparationAllowance& slice,
                                  ErasePreview& preview) {
        const auto& entries = plan.referenceDrawList.entries;
        const auto ink = eraseBasis();
        if (!capturedEntries || (!inkGroups && ink.size() != capturedEntries) ||
            capturedEntries >= entries.size() || eraseTail || background.color[3] != 1)
            return BackdropResult::Unavailable;
        const auto prefix = std::span(entries).first(entries.size() - capturedEntries);
        if (prefix.size() > owner.renderCacheOptions_.maxEntries) return BackdropResult::Unavailable;
        for (std::size_t i = 0; i < capturedEntries; ++i) {
            const auto& e = entries[prefix.size() + i];
            const auto* old = inkGroups ? inkGroups->at(e.record.objectId, i) : &ink[i];
            if (!old || e.record.placement.parent_id || !preview.include(*old, e))
                return BackdropResult::Unavailable;
        }
        preview.committed = preview.count;
        for (const auto& e : entries)
            for (const auto& mask : e.presentationEraseMasks)
                if (!preview.add(mask)) return BackdropResult::Unavailable;
        if (preview.count == preview.committed) return BackdropResult::Unavailable;

        // Cache the columns touched by the current sweeps, including the
        // cubic control hull and antialias gutter. Only the swept paths
        // themselves will replace pixels on the visible target.
        SkIRect area = SkIRect::MakeEmpty();
        for (std::size_t i = 0; i < preview.count; ++i) {
            for (const auto& part : preview.cuts[i]->segments) {
                const auto r = part.p0.radius;
                const auto a = part.p0.position, b = part.p1.position, c = part.control1, d = part.control2;
                const auto bounds = inkClip(plan, {float(std::min({a.x,b.x,c.x,d.x}) - r),
                                                   float(std::min({a.y,b.y,c.y,d.y}) - r),
                                                   float(std::max({a.x,b.x,c.x,d.x}) + r),
                                                   float(std::max({a.y,b.y,c.y,d.y}) + r)});
                if (!bounds) return BackdropResult::Unavailable;
                area.join(*bounds);
            }
        }
        if (area.isEmpty()) return BackdropResult::Unavailable;
        const auto band = SkIRect::MakeLTRB(area.left(), 0, area.right(), image->height());
        const auto view = plan.referenceDrawList.worldToView;
        if (underlay.view != view || !underlay.clip.contains(band) ||
            (underlay.prefix && underlay.prefix->entries.size() != prefix.size())) underlay = {};
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            const auto& e = prefix[i];
            if (e.record.placement.parent_id || e.presentationOpacity != 1 ||
                !(std::holds_alternative<ImageReferenceCommand>(e.command) ||
                  std::holds_alternative<ShapeReferenceCommand>(e.command) ||
                  std::holds_alternative<RichTextReferenceCommand>(e.command)) ||
                !preview.include(underlay.prefix ? underlay.prefix->entries[i] : e, e)) {
                underlay = {};
                return BackdropResult::Unavailable;
            }
        }
        if (!underlay.prefix) {
            underlay.prefix = internal::NavigationSourceSnapshot::capture(
                prefix, owner.renderCacheOptions_, owner.resourceBudget_, owner.sourceRetention_);
            if (!underlay.prefix) return BackdropResult::Unavailable;
            underlay.view = view;
            underlay.clip = band;
        }
        const auto result = advanceBackdrop(plan, canvas, owner, gpu, prefix.size(), underlay.paper,
                                            slice, &underlay.clip);
        if (result == BackdropResult::Ready) underlay.paper.building.reset();
        if (result == BackdropResult::Unavailable) underlay = {};
        return result;
    }

    bool prepareEraseTail(SkCanvas& canvas, SkiaRenderer& owner, internal::SkiaRenderCache& cache,
                          internal::SkiaGpuLifetime& gpu, internal::PreparationAllowance& slice) {
        if (!eraseTail) return true;
        auto& tail = *eraseTail;
        if (tail.image) return tail.pixels.markGpuUse();
        if (!tail.plane) {
            // A preview is optional. Do not evict the very plane we need to
            // copy, or canonical work, to allocate its temporary surface.
            const auto bytes = image->imageInfo().computeMinByteSize();
            if (bytes > owner.renderCacheOptions_.maxBytes) return false;
            auto token = owner.resourceBudget_->reserve(resources::ResourceClass::kNavigation, bytes, true);
            if (!token) return false;
            resources::ResourceLease pixelLease(owner.resourceBudget_, *token);
            auto surface = canvas.makeSurface(image->imageInfo());
            if (!surface || !pixelLease.markGpuUse()) return false;
            gpu.touch();
            drawScenePixels(*surface->getCanvas());
            tail.plane = std::move(surface);
            tail.pixels = std::move(pixelLease);
        } else if (!tail.pixels.markGpuUse()) return false;
        gpu.touch();
        auto* dst = tail.plane->getCanvas();
        SkAutoCanvasRestore restore(dst, true);
        setInkTransform(*dst, transform);
        while (tail.cursor < tail.witness->entries.size()) {
            const auto& entry = tail.witness->entries[tail.cursor];
            const auto& stroke = std::get<CompactStrokeReferenceCommand>(entry.command).content.get().stroke;
            if (!tail.job) {
                if (cache.prepareBody(entry, slice) != internal::SkiaRenderCache::Preparation::kReady) return false;
                tail.job = std::make_unique<internal::CompactStrokeRasterJob>(
                    *dst, stroke.config, stroke.knots, nullptr, true, owner.resourceBudget_,
                    owner.renderCacheOptions_.maxEntryBytes, std::function<void(std::size_t)>{}, true,
                    cache.readyBody(entry, internal::PreparedConsumer::kDirect), true);
            }
            if (slice.exhausted()) return false;
            ++slice.steps;
            if (tail.job->step(*dst, stroke.config, stroke.knots, stroke.seed, cache.executionTargets(),
                               true, nullptr, entry.colorMode)) {
                tail.job.reset();
                ++tail.cursor;
            } else if (tail.job->resourcePending()) return false;
        }
        tail.image = tail.plane->makeImageSnapshot();
        return bool(tail.image);
    }

    // New pictures can be *below* the saved strokes in painter order.
    // Prove the old sources as an ordered subsequence, then reconstruct the
    // current non-ink scene inside the sweeps. Only objects strictly above
    // the entire retained plane can be painted over it outside the cuts.
    bool drawCommittedErase(const CommittedErase& proof, const FramePlan& plan,
                            SkCanvas& canvas, SkiaRenderer& owner, internal::SkiaGpuLifetime& gpu,
                            internal::PreparationAllowance& slice) {
        const auto& entries = plan.referenceDrawList.entries;
        const auto basis = eraseBasis();
        if (basis.size() != capturedEntries || !capturedEntries ||
            entries.size() < capturedEntries || eraseTail || background.color[3] != 1) return false;
        auto end = entries.size();
        if (!proof.continuation.isZero()) {
            const auto& last = entries.back();
            if (last.record.objectId != proof.continuation || !last.record.eraseMasks.empty() ||
                !std::holds_alternative<CompactStrokeReferenceCommand>(last.command)) return false;
            --end;
        }
        if (end < capturedEntries || end - capturedEntries > 64) return false;
        ErasePreview preview;
        std::size_t added = 0, prior = 0, suffix = 0;
        for (std::size_t i = 0; i < end; ++i) {
            const auto& entry = entries[i];
            if (entry.presentationOpacity != 1 || entry.presentationEraseActive ||
                !entry.presentationEraseMasks.empty() || entry.record.placement.parent_id) return false;
            if (prior == capturedEntries || basis[prior].record.objectId != entry.record.objectId) {
                if (!entry.record.eraseMasks.empty() || entry.geometryChunked ||
                    !(std::holds_alternative<ImageReferenceCommand>(entry.command) ||
                      std::holds_alternative<ShapeReferenceCommand>(entry.command) ||
                      std::holds_alternative<RichTextReferenceCommand>(entry.command))) return false;
                if (prior < capturedEntries) ++preview.backdropObjects;
                continue;
            }
            const auto& old = basis[prior++];
            suffix = i + 1;
            if (!preview.include(old, entry, true)) return false;
            added += entry.record.eraseMasks.size() - old.record.eraseMasks.size();
        }
        if (prior != capturedEntries || added != proof.targets || !preview.count ||
            preview.count > proof.cuts) return false;
        // A newly inserted object below the old ink changes the ordered
        // backdrop. Never read or replace the live witness in that case.
        // Objects strictly above the old plane are drawn after the sweep.
        Backdrop local;
        const bool unchanged = suffix == capturedEntries;
        if (preview.backdropObjects || hasBackgroundPattern(background)) {
            const auto result = unchanged ? prepareEraseBackdrop(preview, plan, canvas, owner, gpu, slice)
                : advanceBackdrop(plan, canvas, owner, gpu, suffix, local, slice);
            if (result != BackdropResult::Ready) return false;
        }
        gpu.touch();
        drawScenePixels(canvas);
        {
            SkAutoCanvasRestore restore(&canvas, true);
            setInkTransform(canvas, plan.referenceDrawList.worldToView);
            preview.draw(canvas, backgroundColor(background), unchanged ? eraseBackdrop.ready : local.ready);
        }
        internal::drawValidatedReferenceRangeToSkCanvas(canvas, plan, suffix, end,
            owner.images_, &owner.textResources_);
        return true;
    }

    void drawErasePreview(SkCanvas& canvas, const ErasePreview& preview) const {
        const auto& view = *eraseViewport;
        if (eraseTail) {
            SkPaint copy;
            copy.setBlendMode(SkBlendMode::kSrc);
            canvas.drawImage(eraseTail->image, 0, 0, SkSamplingOptions{}, &copy);
        } else if (view != transform) {
            canvas.clear(backgroundColor(background));
            drawNavigationPixels(canvas, {float(view.a), float(view.tx), float(view.ty)},
                                 frame->metrics, worldBounds(), false, false);
        } else drawScenePixels(canvas);
        SkAutoCanvasRestore restore(&canvas, true);
        setInkTransform(canvas, view);
        preview.draw(canvas, backgroundColor(background), eraseBackdrop.ready);
    }
    struct InkPatch {
        foundation::ObjectId object;
        foundation::WorldRect area;
        std::uint64_t generation = 0, scene = 0;
        int left = 0, top = 0;
        resources::ResourceLease pixels;
        sk_sp<SkImage> image;
    };
    std::optional<InkPatch> insertedInk;

    bool prepareInkPatch(SkCanvas& target, internal::SkiaGpuLifetime& gpu, const FramePlan& plan,
                         const std::shared_ptr<resources::ResourceBudgetManager>& budget, const RenderCacheOptions& limits) {
        if (!insertedInk || !budget) return false;
        auto& patch = *insertedInk;
        if (patch.generation != plan.frame.sceneGeneration.value() || patch.scene != plan.frame.sceneReadToken.value())
            return false;
        const auto& entries = plan.referenceDrawList.entries;
        const auto inserted = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.record.objectId == patch.object;
        });
        if (inserted == entries.end()) return false;
        // Reproject the full original raster only where the final scene puts
        // this ink above every intersecting source. Recheck order at each new camera.
        if (std::any_of(std::next(inserted), entries.end(), [&](const auto& entry) {
                return entry.contributesPixels && entry.record.worldBounds.intersects(patch.area);
            })) return false;
        if (patch.image) return true;
        const auto* command = std::get_if<CompactStrokeReferenceCommand>(&inserted->command);
        if (!command || !inserted->contributesPixels || !inserted->record.eraseMasks.empty() ||
            inserted->presentationOpacity != 1 || inserted->presentationEraseActive ||
            !inserted->presentationEraseMasks.empty()) return false;
        const auto& stroke = command->content.get().stroke;
        if (stroke.knots.empty() || stroke.knots.size() > 64 || stroke.config.algorithmVersion < 4 ||
            stroke.config.algorithmVersion > 6) return false;
        const auto& metrics = frame->metrics;
        const double sx = static_cast<float>(metrics.physicalWidth) / metrics.logicalWidth;
        const double sy = static_cast<float>(metrics.physicalHeight) / metrics.logicalHeight;
        const auto& a = patch.area;
        const auto pixels = SkRect::MakeLTRB(float((a.left*transform.a + transform.tx)*sx),
            float((a.top*transform.d + transform.ty)*sy), float((a.right*transform.a + transform.tx)*sx),
            float((a.bottom*transform.d + transform.ty)*sy));
        if (!pixels.isFinite()) return false;
        const auto rect = pixels.roundOut();
        // Preserve a short stroke's logical footprint on high-density GPU
        // targets. Software materials retain their smaller cooperative limit.
        const bool gpuTarget = target.recordingContext() != nullptr;
        const double widthFactor = gpuTarget ? std::clamp(sx / 2., 1., 2.) : 1.;
        const double heightFactor = gpuTarget ? std::clamp(sy / 2., 1., 2.) : 1.;
        if (rect.isEmpty() || rect.width() > 1024 * widthFactor || rect.height() > 1024 * heightFactor)
            return false;
        const auto area = std::size_t(rect.width()) * rect.height();
        const auto maxPixels = gpuTarget ? std::size_t(256U * 1024U * widthFactor * heightFactor) : 8U * 1024U;
        if (area > maxPixels) return false;
        const auto bytes = area * 4;
        if (bytes > limits.maxEntryBytes / 3) return false;
        const auto reservation = budget->reserve(resources::ResourceClass::kNavigation, 3 * bytes, true, bytes);
        if (!reservation) return false;
        resources::ResourceLease patchLease(budget, *reservation);
        const auto info = SkImageInfo::MakeN32Premul(rect.width(),rect.height());
        gpu.touch(true);
        (void)patchLease.markGpuUse();
        auto coverage = target.makeSurface(info), paint = target.makeSurface(info);
        if (!coverage || !paint) return false;
        auto* canvas = coverage->getCanvas();
        canvas->clear(SK_ColorBLACK);
        const auto& object = inserted->record.transform;
        canvas->translate(-static_cast<float>(rect.left()), -static_cast<float>(rect.top()));
        canvas->scale(float(sx),float(sy));
        canvas->concat(SkMatrix::MakeAll(float(transform.a),0,float(transform.tx),0,float(transform.d),float(transform.ty),0,0,1));
        canvas->concat(SkMatrix::MakeAll(float(object.a),float(object.c),float(object.tx),
                                         float(object.b),float(object.d),float(object.ty),0,0,1));
        internal::drawCompactCoverageToSkCanvas(*canvas,stroke.config,stroke.knots,0,ink::compactLength(stroke.knots),stroke.seed);
        const auto mask = coverage->makeImageSnapshot();
        if (!mask) return false;
        auto* color = paint->getCanvas();
        color->clear(SK_ColorTRANSPARENT);
        color->setMatrix(canvas->getTotalMatrix());
        internal::compositeCompactCoverageToSkCanvas(*color,*mask,stroke.config,stroke.seed,0,0,inserted->colorMode);
        auto patchImage = paint->makeImageSnapshot();
        if (!patchImage || !gpu.publish(patchLease, bytes)) return false;
        patch.image = std::move(patchImage);
        patch.left = rect.left();
        patch.top = rect.top();
        patch.pixels = std::move(patchLease);
        return true;
    }

    bool isolate=false;
    std::uint64_t sceneCacheFrame = 0;
    std::size_t capturedEntries = 0;
    bool capturedFullViewport = false;
    foundation::BoardColorMode inkPlaneColor = foundation::BoardColorMode::kLight;
    bool inkIsolation = false;
    bool usedForAcquisition = false;
    std::shared_ptr<const internal::NavigationSourceSnapshot> committedSources;
    std::shared_ptr<internal::TransientDisplaySurface> display;
    TransientDisplayIdentity presentation;
    std::vector<ReferenceTraversalEntry> feedbackSources;
    internal::SourceRetentions feedbackPayloads;
    resources::ResourceLease feedbackMetadata;
    std::shared_ptr<const FramePlan> overviewPlan;
    bool coversDocument = false;
    internal::NavigationOverview::InkLayers overviewInk;
    resources::ResourceLease overviewCutLease;
    sk_sp<SkImage> overviewCut;
    GrRecordingContext* context=nullptr;
    std::optional<CanonicalViewportTransform> feedbackCamera;
    // A drag preview can precede or differ from the committed transform.
    // Its pixels need a current stamped Scene comparison even at the same generation.
    bool needsEditProof = false;
    bool backgroundProofRejected=false;
    bool feedbackExposureRejected=false;
    bool sameTarget(const void* target,const FrameState& current)const noexcept {
        return image&&frame&&provider==target&&frame->viewId==current.viewId&&
            frame->metrics==current.metrics&&frame->metricsGeneration==current.metricsGeneration&&
            frame->surfaceGeneration==current.surfaceGeneration&&frame->viewportClip==current.viewportClip&&
            transform.a>0&&std::isfinite(transform.a)&&transform.d==transform.a&&transform.b==0&&transform.c==0&&
            std::isfinite(transform.tx)&&std::isfinite(transform.ty);
    }
    std::optional<foundation::WorldRect> frozenEraseArea(const FramePlan& preview,
            const TransientDisplayIdentity& identity, const foundation::WorldRect* frozenWorldHull,
            const foundation::WorldRect& visible) const {
        if (!presentation.matches(identity)) return {};
        const auto covered = worldBounds();
        const auto& entries = preview.referenceDrawList.entries;
        auto bounds = frozenWorldHull && identity.contributionCount == 1
            ? internal::translatedSweepBounds(*frozenWorldHull, feedbackSources, entries) : std::nullopt;
        if (!bounds) bounds = internal::presentationMaskBounds(entries);
        if (!bounds) return {};
        const auto damage = internal::maskSamplingDamage(*bounds, density(), covered);
        if (!damage || !visible.isFiniteAndOrdered()) return {};
        if (!damage->intersects(visible)) return damage;
        const foundation::WorldRect area{std::max(damage->left, visible.left), std::max(damage->top, visible.top),
                                        std::min(damage->right, visible.right), std::min(damage->bottom, visible.bottom)};
        if (area.left < covered.left || area.top < covered.top ||
            area.right > covered.right || area.bottom > covered.bottom) return {};

        // New objects may enter the viewport. Only source values and order
        // inside the replacement rectangle must still match the saved pixels.
        const auto affected = [&](const auto& entry) {
            return entry.contributesPixels && entry.record.worldBounds.intersects(area);
        };
        auto before = std::find_if(feedbackSources.begin(), feedbackSources.end(), affected);
        auto after = std::find_if(entries.begin(), entries.end(), affected);
        while (before != feedbackSources.end() && after != entries.end()) {
            if (!feedbackBodyEqual(*before, *after) ||
                before->record.eraseMasks.storage() != after->record.eraseMasks.storage() ||
                before->presentationEraseActive != after->presentationEraseActive ||
                before->presentationEraseMasks != after->presentationEraseMasks) return {};
            before = std::find_if(std::next(before), feedbackSources.end(), affected);
            after = std::find_if(std::next(after), entries.end(), affected);
        }
        return before == feedbackSources.end() && after == entries.end() ? std::optional{area} : std::nullopt;
    }
    bool matches(const void* target,const FrameState& current)const noexcept {
        return !needsEditProof&&sameTarget(target,current)&&valid.count&&proofSemantic==current.sceneGeneration.value()&&proofScene==current.sceneReadToken.value();
    }
    bool matchesScenePixels(const SkiaSurfaceProvider& target, const FramePlan& plan,
                            const internal::SkiaRenderCache& cache, std::uint64_t epoch) const noexcept {
        const auto& metrics = plan.frame.metrics;
        return sceneCacheFrame != 0 && cache.scenePixelsUnchanged() && cache.frameSequence() - 1 == sceneCacheFrame &&
            matches(&target, plan.frame) && resource == epoch && frame->camera == plan.frame.camera &&
            transform == plan.referenceDrawList.worldToView && background == plan.background &&
            isolate == plan.isolateEraseMasks && !plan.transparentBackground &&
            plan.referenceDrawList.viewportClip == foundation::WorldRect{0, 0, metrics.logicalWidth, metrics.logicalHeight} &&
            valid.full(worldBounds());
    }
    bool sharesRasterPixels(SkSurface& target) const {
        SkPixmap oldPixels, targetPixels;
        return !prepared && !context && image && image->peekPixels(&oldPixels) &&
            target.peekPixels(&targetPixels) && oldPixels.addr() == targetPixels.addr() &&
            oldPixels.rowBytes() == targetPixels.rowBytes() && oldPixels.info() == targetPixels.info();
    }
    void drawScenePixels(SkCanvas& canvas) const {
        if (prepared) prepared->markGpuUse();
        (void)lease.markGpuUse();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.resetMatrix();
        SkPaint copy;
        copy.setBlendMode(SkBlendMode::kSrc);
        canvas.drawImage(image, 0, 0, SkSamplingOptions{}, &copy);
    }
    // Only a fully revalidated, unchanged traversal can use the old image
    // at a new camera. A clipped object may extend into newly exposed paper.
    // Leave the navigation filter gutter around every visible source.
    bool canProjectErase(const FramePlan& plan) const {
        const auto& next = plan.referenceDrawList.worldToView;
        const auto& entries = plan.referenceDrawList.entries;
        if (eraseTail || display || insertedInk || overviewCut || hasBackgroundPattern(background) ||
            entries.size() != eraseBasis().size() || transform.b || transform.c || transform.a != transform.d ||
            next.b || next.c || next.a != next.d || !(next.a > 0 && next.a <= transform.a) ||
            !std::isfinite(next.tx) || !std::isfinite(next.ty)) return false;
        const auto area = worldBounds();
        const auto pad = 2 / density();
        return std::all_of(entries.begin(), entries.end(), [&](const auto& entry) {
            const auto& b = entry.record.worldBounds;
            return b.left >= area.left + pad && b.top >= area.top + pad &&
                   b.right <= area.right - pad && b.bottom <= area.bottom - pad;
        });
    }

    // A preserved canonical plane is a seed, never evidence of a new
    // presentation. Only an exact device mapping can avoid resampling it.
    enum class ReplayMapping { Exact, SubpixelFeedback, ProjectedErase };
    bool inkReplayBasis(const SkiaSurfaceProvider& target,const FramePlan& plan,
                        const SkCanvas& canvas,std::uint64_t epoch,
                        ReplayMapping mapping = ReplayMapping::Exact) const {
        const auto& m=plan.frame.metrics;
        const auto& list=plan.referenceDrawList;
        // Reversing a float zoom/pan sequence can leave a subpixel residue.
        // Only disposable feedback may tolerate it. Bound both endpoints of
        // each axis on the physical grid, including accumulated scale error.
        const auto aligned = [&] {
            const auto& next = list.worldToView;
            if (transform == next) return true;
            if (mapping == ReplayMapping::ProjectedErase) return canProjectErase(plan);
            if (mapping != ReplayMapping::SubpixelFeedback || next.b || next.c ||
                next.a != next.d || !(next.a > 0)) return false;
            const auto close = [&](double offset, double extent, double pixels) {
                const auto delta = (next.a - transform.a) / transform.a;
                return std::max(std::abs(offset), std::abs(offset + delta * extent)) * pixels / extent < 1.0 / 64;
            };
            return close(next.tx - transform.tx * next.a / transform.a, m.logicalWidth, m.physicalWidth) &&
                   close(next.ty - transform.ty * next.d / transform.d, m.logicalHeight, m.physicalHeight);
        };
        return sceneCacheFrame&&capturedFullViewport&&inkPlaneColor==plan.colorMode&&
            sameTarget(&target,plan.frame)&&resource==epoch&&
            !needsEditProof&&aligned()&&
            background==plan.background&&!plan.transparentBackground&&isolate==plan.isolateEraseMasks&&
            list.viewportClip==foundation::WorldRect{0,0,m.logicalWidth,m.logicalHeight}&&
            canvas.getTotalMatrix().isIdentity()&&canvas.isClipRect()&&
            canvas.getDeviceClipBounds()==SkIRect::MakeWH(image->width(),image->height());
    }
    internal::SkiaRenderCache::InkReplay inkRegion(SkIRect clip,std::size_t first=0) const {
        if(prepared)prepared->markGpuUse();
        (void)lease.markGpuUse();
        return {image.get(),clip,first};
    }
    std::optional<SkIRect> inkClip(const FramePlan& plan,const foundation::WorldRect& bounds,float pad=4) const {
        if(!bounds.isFiniteAndOrdered())return {};
        const auto& m=plan.frame.metrics;
        const auto sx=static_cast<float>(m.physicalWidth)/m.logicalWidth;
        const auto sy=static_cast<float>(m.physicalHeight)/m.logicalHeight;
        const auto& v=plan.referenceDrawList.worldToView;
        SkMatrix matrix;
        matrix.setAll(float(v.a*sx),float(v.c*sx),float(v.tx*sx),
                      float(v.b*sy),float(v.d*sy),float(v.ty*sy),0,0,1);
        auto area=matrix.mapRect(SkRect::MakeLTRB(bounds.left,bounds.top,bounds.right,bounds.bottom));
        area.outset(pad,pad);
        if(!area.isFinite())return {};
        if(!area.intersect(SkRect::MakeIWH(image->width(),image->height())))return SkIRect::MakeEmpty();
        return area.roundOut();
    }
    // A navigation snapshot may be projected for feedback. The canonical
    // frame may only reuse a complete image on the very same device grid.
    // Pinning the old plan does not prove that it still describes the new
    // frame. Check every ordered paint source and every earlier mask once.
    std::weak_ptr<const FramePlan> checkedRepair;
    resources::ResourceLease repairLease;
    SkRegion repairRegion;

    bool collectRepair(const FramePlan& plan,
                       const std::shared_ptr<resources::ResourceBudgetManager>& budget) try {
        const auto& before = eraseSource->referenceDrawList.entries;
        const auto& after = plan.referenceDrawList.entries;
        if (before.size() != capturedEntries || before.size() > 8192 ||
            after.size() < before.size() || after.size() - before.size() > 1 ||
            !internal::requiresInkIsolation(plan)) return false;
        if (after.size() != before.size()) {
            const auto& tail = after.back();
            const auto* ink = std::get_if<CompactStrokeReferenceCommand>(&tail.command);
            if (!ink || ink->content.get().stroke.config.algorithmVersion != 4 ||
                tail.record.placement.parent_id || !tail.record.directDependencies.empty() ||
                !tail.contributesPixels || tail.geometryChunked || !tail.record.eraseMasks.empty() ||
                tail.presentationOpacity != 1 || tail.presentationEraseActive ||
                !tail.presentationEraseMasks.empty()) return false;
        }
        ErasePreview changes;
        std::size_t remaining = 262144;
        for (std::size_t i = 0; i < before.size(); ++i) {
            const auto& old = before[i];
            const auto& entry = after[i];
            if (old.presentationEraseActive || entry.presentationEraseActive ||
                !old.presentationEraseMasks.empty() || !entry.presentationEraseMasks.empty() ||
                old.presentationOpacity != 1 || entry.presentationOpacity != 1) return false;
            const auto& masks = entry.record.eraseMasks;
            if (old.record.eraseMasks.storage() != masks.storage()) {
                const auto* ink = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
                if (!ink || masks.size() > 32 || masks.size() < old.record.eraseMasks.size()) return false;
                const auto version = ink->content.get().stroke.config.algorithmVersion;
                // The first Direct texture mask introduces saveLayer. The
                // additional premultiplication can change the entire stroke.
                if (version != 4 && ((version != 5 && version != 6) || old.record.eraseMasks.empty()))
                    return false;
                for (const auto& mask : masks) {
                    const auto* sweep = std::get_if<semantic::SweptCircleMask>(&mask.geometry);
                    if (!sweep || sweep->segments.empty() || sweep->segments.size() > remaining) return false;
                    remaining -= sweep->segments.size();
                }
            }
            if (!changes.include(old, entry, true)) return false;
        }
        if (!changes.count || !budget) return false;
        // Linear input bound, quadratic worst-case runs for crossing strips.
        // Reserve before building the temporary region and the one-segment
        // mask used by the same conservative bounds code as local replay.
        constexpr std::size_t maxParts = 64;
        constexpr std::size_t bytes = 64 * maxParts * maxParts + 4096;
        const auto token = budget->reserve(resources::ResourceClass::kRecorded, bytes, false);
        if (!token) return false;
        resources::ResourceLease regionReservation(budget, *token);
        std::array<SkIRect, maxParts> rects;
        std::size_t count = 0, parts = 0;
        semantic::EraseMaskRecord one;
        auto& sweep = one.geometry.emplace<semantic::SweptCircleMask>();
        for (std::size_t i = 0; i < changes.count; ++i) {
            for (const auto& segment : changes.cuts[i]->segments) {
                if (++parts > maxParts) return false;
                sweep.segments.assign(1, segment);
                const auto bounds = internal::maskBounds(one);
                if (!bounds) return false;
                const auto clip = inkClip(plan, *bounds);
                if (!clip) return false;
                if (!clip->isEmpty()) rects[count++] = *clip;
            }
        }
        SkRegion area;
        if (!count || !area.setRects(rects.data(), int(count)) || area.writeToMemory(nullptr) > bytes / 2)
            return false;
        std::uint64_t pixels = 0;
        for (SkRegion::Iterator it(area); !it.done(); it.next())
            pixels += std::uint64_t(it.rect().width()) * it.rect().height();
        if (pixels > std::uint64_t(image->width()) * image->height() / 3) return false;
        repairRegion = std::move(area);
        repairLease = std::move(regionReservation);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }

    std::optional<internal::SkiaRenderCache::InkReplay> repairInkReplay(
        const SkiaSurfaceProvider& target, const std::shared_ptr<const FramePlan>& plan,
        const SkCanvas& canvas, std::uint64_t epoch,
        const std::shared_ptr<resources::ResourceBudgetManager>& budget) {
        if (!plan || !prepared || !inkIsolation || !eraseSource ||
            !inkReplayBasis(target, *plan, canvas, epoch)) return {};
        const auto previous = checkedRepair.lock();
        if (previous != plan || previous.owner_before(plan) || plan.owner_before(previous)) {
            checkedRepair = plan;
            repairRegion.setEmpty();
            repairLease.reset();
            if (!collectRepair(*plan, budget)) return {};
        }
        if (repairRegion.isEmpty()) return {};
        auto replay = inkRegion(repairRegion.getBounds());
        replay.damage = &repairRegion;
        replay.prefix = capturedEntries;
        return replay;
    }

    std::optional<internal::SkiaRenderCache::InkReplay> liveInkReplay(
            const SkiaSurfaceProvider& target,const FramePlan& plan,const SkCanvas& canvas,
            std::uint64_t epoch,const internal::SkiaRenderCache& cache) const {
        if(!inkReplayBasis(target,plan,canvas,epoch)||!matches(&target,plan.frame)||!valid.full(worldBounds()))return {};
        const auto& entries=plan.referenceDrawList.entries;
        if(!cache.sameInkPlane(sceneCacheFrame)){
            if(!sources||sources->entries.size()!=entries.size())return {};
            for(std::size_t i=0;i<entries.size();++i){
                const auto& old=sources->entries[i];const auto& current=entries[i];
                if(!feedbackBodyEqual(old,current)||old.colorMode!=current.colorMode||
                   old.geometryChunked||current.geometryChunked||old.presentationEraseActive||
                   !old.presentationEraseMasks.empty()||
                   old.record.eraseMasks.storage()!=current.record.eraseMasks.storage())return {};
            }
        }
        if(std::none_of(entries.begin(),entries.end(),[](const auto& e){return !e.presentationEraseMasks.empty();}))
            return inkRegion(SkIRect::MakeEmpty());
        const auto bounds=internal::presentationMaskBounds(entries);
        if(!bounds)return {};
        const auto clip=inkClip(plan,*bounds);
        if(!clip)return {};
        return inkRegion(*clip);
    }
    // A frame can contain several commits. Undo of the last one may
    // leave a short suffix beyond the preceding, independently owned image.
    std::optional<internal::SkiaRenderCache::InkReplay> denseInkHistory(
            const SkiaSurfaceProvider& target,const FramePlan& plan,const SkCanvas& canvas,
            std::uint64_t epoch) const {
        if(!sources || !capturedEntries || capturedEntries!=sources->entries.size() ||
           !inkReplayBasis(target,plan,canvas,epoch) ||
           inkIsolation!=internal::requiresInkIsolation(plan))return {};
        const auto& entries=plan.referenceDrawList.entries;
        if(entries.size()<capturedEntries || entries.size()>internal::kMaxAppendWitnessEntries)return {};
        for(const auto& entry:entries){
            const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
            if(!ink || !entry.contributesPixels || entry.record.placement.parent_id ||
               !entry.record.directDependencies.empty() || !entry.record.eraseMasks.empty() ||
               entry.presentationEraseActive || !entry.presentationEraseMasks.empty() ||
               entry.presentationOpacity!=1 || entry.geometryChunked)return {};
            const auto algorithm=ink->content.get().stroke.config.algorithmVersion;
            if(algorithm!=4 && algorithm!=5 && algorithm!=6)return {};
        }
        for(std::size_t i=0;i<capturedEntries;++i){
            const auto& old=sources->entries[i];
            if(old.colorMode!=entries[i].colorMode || old.geometryChunked ||
               !old.record.eraseMasks.empty())return {};
        }
        const auto prefix=std::span(entries).first(capturedEntries);
        const auto comparison=internal::maskPixelDifference(sources->entries,prefix,true);
        if(!comparison.compatible || comparison.damage)return {};
        return inkRegion(SkIRect::MakeWH(image->width(),image->height()),capturedEntries);
    }
    std::optional<internal::SkiaRenderCache::InkReplay> canonicalInkReplay(
            const SkiaSurfaceProvider& target,const FramePlan& plan,const SkCanvas& canvas,
            std::uint64_t epoch,const internal::SkiaRenderCache& cache) const {
        if(!inkReplayBasis(target,plan,canvas,epoch))return {};
        const auto& after=plan.referenceDrawList.entries;
        const auto full=SkIRect::MakeWH(image->width(),image->height());
        if (const auto* bounds = cache.imageRepair(sceneCacheFrame);
            bounds && prepared && context && context == canvas.recordingContext() &&
            frame->camera == plan.frame.camera && frame->sceneReadToken < plan.frame.sceneReadToken &&
            valid.full(worldBounds()) && inkIsolation == internal::requiresInkIsolation(plan)) {
            const auto clip = inkClip(plan, *bounds);
            if (clip && *clip != full) return inkRegion(*clip);
        }
        if(const auto* area=cache.firstRoundRepair(sceneCacheFrame);
           area && after.size()<=cache.options.maxEntries){
            if(!prepared || !context || context!=canvas.recordingContext() ||
               frame->camera!=plan.frame.camera || !valid.full(worldBounds()))return {};
            return inkRegion(*area);
        }
        // Navigation dirties the new stroke's area on commit, but the
        // captured image still contains every pixel of the PREVIOUS plane.
        // A cross-scene rebind clears sceneCacheFrame and cannot qualify.
        // Several strokes can land between two GPU submissions. The group
        // ledger proves the entire old prefix; qualify every new entry and
        // start exactly at the captured count, never at just the last mark.
        if(cache.appendedTo(sceneCacheFrame) && capturedEntries && capturedEntries<after.size() &&
           inkIsolation==internal::requiresInkIsolation(plan)){
            const auto eligible=[&](const auto& entry){
                const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
                // Staged material draws the new suffix in painter order on
                // the canonical device grid. Keep resident crops on their
                // existing path and reject any change to the prefix above.
                const auto algorithm=ink?ink->content.get().stroke.config.algorithmVersion:0;
                const bool appendable=algorithm==4 || ((algorithm==5 || algorithm==6) &&
                    after.size()>cache.options.maxEntries) ||
                    (after.size()>cache.options.maxEntries && capturedEntries+1==after.size() &&
                     std::holds_alternative<ShapeReferenceCommand>(entry.command));
                return appendable && entry.contributesPixels && !entry.record.placement.parent_id &&
                    entry.record.directDependencies.empty() && entry.record.eraseMasks.empty() &&
                    !entry.presentationEraseActive && entry.presentationEraseMasks.empty() &&
                    entry.presentationOpacity==1 && !entry.geometryChunked;
            };
            if(std::all_of(after.begin()+capturedEntries,after.end(),eligible))
                return inkRegion(full,capturedEntries);
        }
        if(after.size()<=cache.options.maxEntries &&
           (!sources || sources->entries.size()!=after.size()))return {};
        if(const auto* region=cache.maskRepair(sceneCacheFrame); region && after.size()>cache.options.maxEntries){
            auto replay=inkRegion(region->getBounds());
            replay.sparse=true;
            return replay;
        }
        // Navigation may have invalidated regions since the last edit. The
        // original image and its immutable, ordered capture still describe
        // each other until a cross-scene navigation proof rebinds the sources.
        if(!sources)return {};
        const auto& before=sources->entries;
        if(before.empty()||after.size()>internal::kMaxAppendWitnessEntries)return {};
        if(after.size()==before.size()+1){
            // Recovered documents may order a new root between two existing
            // marks. Only a proven suffix can be drawn over the old plane.
            const auto mismatch=std::mismatch(before.begin(),before.end(),after.begin(),
                [](const auto& x,const auto& y){return x.record.objectId==y.record.objectId;});
            const auto insertion=std::size_t(mismatch.first-before.begin());
            const auto& mark=after[insertion];
            const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&mark.command);
            if(!ink||ink->content.get().stroke.config.algorithmVersion!=4||
               !mark.contributesPixels||mark.record.placement.parent_id||!mark.record.directDependencies.empty()||
               !mark.record.eraseMasks.empty()||mark.presentationEraseActive||!mark.presentationEraseMasks.empty()||
               mark.presentationOpacity!=1||mark.geometryChunked||
               inkIsolation!=internal::requiresInkIsolation(plan))return {};
            for(std::size_t i=0;i<before.size();++i){
                const auto& a=before[i];const auto& b=after[i+(i>=insertion)];
                if(!feedbackBodyEqual(a,b)||a.colorMode!=b.colorMode||a.presentationEraseActive||
                   !a.presentationEraseMasks.empty()||b.presentationEraseActive||
                   !b.presentationEraseMasks.empty()||a.geometryChunked!=b.geometryChunked||
                   a.geometryChunkIndices!=b.geometryChunkIndices||
                   a.record.eraseMasks.storage()!=b.record.eraseMasks.storage())return {};
                if(insertion!=before.size()){
                    const auto* old=std::get_if<CompactStrokeReferenceCommand>(&b.command);
                    if(!old||b.geometryChunked)return {};
                    const auto& config=old->content.get().stroke.config;
                    if(config.algorithmVersion!=4&&!(config.algorithmVersion==1&&
                       config.family==foundation::InkFamily::kRound&&b.record.eraseMasks.empty()&&
                       b.record.transform==semantic::Transform2D{}))return {};
                }
            }
            if(insertion==before.size())return inkRegion(full,before.size());
            const auto clip=inkClip(plan,mark.record.worldBounds);
            if(!clip)return {};
            return inkRegion(*clip);
        }
        if(before.size()!=after.size())return {};
        // A local mask replay requires independently isolated, whole ink
        // sources. A destination clear or changed paint order requires a
        // normal full preparation.
        const bool isolated=internal::requiresInkIsolation(plan);
        for(std::size_t i=0;i<after.size();++i){
            const auto& e=after[i];const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&e.command);
            if(!ink||e.geometryChunked||before[i].geometryChunked||before[i].colorMode!=e.colorMode)return {};
            const auto version=ink->content.get().stroke.config.algorithmVersion;
            if(version!=4 && (after.size()>cache.options.maxEntries || (version!=5 && version!=6) ||
               (!before[i].record.eraseMasks.empty()&&!inkIsolation) ||
               (!e.record.eraseMasks.empty()&&!isolated)))return {};
        }
        const auto difference=internal::maskPixelDifference(before,after,true,
            internal::MaskReplaySource::IsolatedMaterial);
        if(!difference.compatible)return {};
        if(!difference.damage)return inkRegion(full,after.size());
        // On a single coverage tile the resident material patch path
        // already limits the damage. Do not force it into streaming.
        if(!cache.stagedBodies() && after.size()<=cache.options.maxEntries &&
           full.width()<=internal::kCompactCoverageTileExtent &&
           full.height()<=internal::kCompactCoverageTileExtent)return {};
        const auto& view=plan.referenceDrawList.worldToView;
        // addBounds already includes the swept radii and float error.
        // A direct device-grid replay needs only the AA fringe. Repainting
        // a wider halo requantizes translucent material outside the mask.
        const bool deviceMask=after.size()<=cache.options.maxEntries &&
            view.a==1 && view.d==1 && view.b==0 && view.c==0 && view.tx==0 && view.ty==0;
        const auto clip=inkClip(plan,*difference.damage,deviceMask?1.f:4.f);
        if(!clip)return {};
        auto replay=inkRegion(*clip);
        // Under memory pressure, staged bodies can lose every material
        // even below the entry limit. Only the qualified mask delta above
        // permits skipping coverage tiles on this path.
        replay.localMask=after.size()<=cache.options.maxEntries;
        return replay;
    }
    // The canonical snapshot precedes selection chrome. Only the immediately
    // following group comparison can prove which of those pixels survive.
    bool replayLocalEdit(SkCanvas& canvas, const SkiaSurfaceProvider& target,
                         const FramePlan& plan, internal::SkiaRenderCache& cache,
                         std::uint64_t epoch, ImageResourceResolver* images, SkiaTextResources* text) const {
        const auto& list = plan.referenceDrawList;
        const auto& metrics = plan.frame.metrics;
#if defined(__EMSCRIPTEN__)
        // The previous canonical image excludes preview and selection. The
        // ordered group ledger proves the prefix. Reuse only the same resident
        // material that a full canonical pass would draw for the new stroke.
        // Copying a full plane loses on sparse boards. Estimate the cost of
        // repainting resident RGBA crops in units of three full planes.
        const auto planePixels = std::uint64_t(metrics.physicalWidth) * metrics.physicalHeight;
        if (cache.work.retainedBytes / 12 >= planePixels &&
            context && context == canvas.recordingContext() && !cache.streamedInkAppend() &&
            !cache.options.tileCandidate && capturedEntries && capturedEntries + 1 == list.entries.size() &&
            list.entries.size() <= cache.options.maxEntries && cache.sameInkPlane(cache.frameSequence()) &&
            cache.appendedTo(sceneCacheFrame) && inkReplayBasis(target, plan, canvas, epoch) &&
            frame->camera == plan.frame.camera && frame->sceneReadToken < plan.frame.sceneReadToken &&
            inkIsolation == internal::requiresInkIsolation(plan)) {
            const auto& added = list.entries.back();
            const auto* ink = std::get_if<CompactStrokeReferenceCommand>(&added.command);
            const auto version = ink ? ink->content.get().stroke.config.algorithmVersion : 0;
            if ((cache.canRetainCompact(canvas, added) || version == 5 || version == 6) &&
                added.contributesPixels && !added.record.placement.parent_id &&
                added.record.directDependencies.empty() && added.record.eraseMasks.empty() &&
                cache.hasPixels(added)) {
                drawScenePixels(canvas);
                internal::drawValidatedReferenceRangeToSkCanvas(
                    canvas, plan, capturedEntries, list.entries.size(), images, text, true, &cache);
                return true;
            }
        }
#endif
        // A first permanent mask changes the isolation and rounding of a
        // previously clean stroke. Only reuse an already isolated plane.
        if(cache.options.roundTextureBytes && context && context==canvas.recordingContext() &&
           sources && !list.entries.empty() && list.entries.size()<=64 &&
           sources->entries.size()==list.entries.size() && inkReplayBasis(target,plan,canvas,epoch) &&
           std::equal(sources->entries.begin(),sources->entries.end(),list.entries.begin(),
               [](const auto& a,const auto& b){return a.colorMode==b.colorMode;}) &&
           frame->camera==plan.frame.camera && inkIsolation && internal::requiresInkIsolation(plan) &&
           frame->sceneReadToken < plan.frame.sceneReadToken && valid.full(worldBounds()) &&
           std::all_of(list.entries.begin(),list.entries.end(),[&](const auto& e){
               const auto* c=std::get_if<CompactStrokeReferenceCommand>(&e.command);
               return c && !e.geometryChunked && !e.record.eraseMasks.empty() && !cache.hasPixels(e) &&
                   e.presentationOpacity==1 && c->content.get().stroke.config.algorithmVersion==1 &&
                   c->content.get().stroke.config.family==foundation::InkFamily::kRound;
           })){
            const auto change=internal::maskPixelDifference(sources->entries,list.entries,true,internal::MaskReplaySource::IsolatedRound);
            if(change.compatible && change.damage){
                const auto area=inkClip(plan,*change.damage);
                if(area && !area->isEmpty() && std::int64_t(area->width())*area->height()<
                   std::int64_t(image->width())*image->height()/2){
                    {
                        SkAutoCanvasRestore restore(&canvas,true);
                        canvas.clipIRect(*area);
                        internal::drawReferenceBackgroundToSkCanvas(canvas,plan);
                    }
                    // Keep the clip and layer bounds of every submitted tile
                    // intact. Restore the exterior last because intersecting
                    // tiles may also have painted outside the repair.
                    internal::CompactDeviceGrid grid{0,0,image->width(),image->height(),&*area};
                    internal::drawValidatedReferenceRangeToSkCanvas(canvas,plan,0,list.entries.size(),images,text,true,&cache,&grid);
                    SkAutoCanvasRestore restore(&canvas,true);
                    canvas.clipIRect(*area,SkClipOp::kDifference);
                    drawScenePixels(canvas);
                    ++cache.work.roundRepairFrames;
                    cache.work.roundRepairPixels+=std::uint64_t(area->width())*area->height();
                    ++cache.work.eraseDamageFrames;
                    cache.work.eraseDamagePixels+=std::uint64_t(area->width())*area->height();
                    return true;
                }
            }
        }
        const auto& damage = cache.localDamage();
        if (!damage.bounded || !sceneCacheFrame || cache.frameSequence() - 1 != sceneCacheFrame ||
            !sameTarget(&target, plan.frame) || !matches(&target, *frame) ||
            frame->sceneReadToken >= plan.frame.sceneReadToken || resource != epoch ||
            frame->camera != plan.frame.camera || transform != list.worldToView ||
            background != plan.background || isolate != plan.isolateEraseMasks ||
            inkIsolation != internal::requiresInkIsolation(plan) || plan.transparentBackground ||
            list.viewportClip != foundation::WorldRect{0,0,metrics.logicalWidth,metrics.logicalHeight} ||
            !valid.full(worldBounds()) || !canvas.getTotalMatrix().isIdentity() ||
            !canvas.isClipRect() || canvas.getDeviceClipBounds() != SkIRect::MakeWH(image->width(),image->height()))
            return false;
        if (!damage.bounds) {
            drawScenePixels(canvas);
            return true;
        }
        // Only WebGL2 has been qualified for high-density GPU replay.
        const bool denseGpu = canvas.recordingContext() &&
            (metrics.physicalWidth > metrics.logicalWidth || metrics.physicalHeight > metrics.logicalHeight);
        if (denseGpu && target.describe().backend != RenderTargetBackend::kWebGL2) return false;
        const auto area = internal::maskSamplingDamage(*damage.bounds,density(),worldBounds());
        if (!area) return false;
        const double sx = image->width()/double(metrics.logicalWidth);
        const double sy = image->height()/double(metrics.logicalHeight);
        auto device = SkRect::MakeLTRB(float((area->left*transform.a+transform.tx)*sx),
                                       float((area->top*transform.a+transform.ty)*sy),
                                       float((area->right*transform.a+transform.tx)*sx),
                                       float((area->bottom*transform.a+transform.ty)*sy));
        if (!device.isFinite()) return false;
        if (!device.intersect(SkRect::MakeIWH(image->width(), image->height()))) {
            drawScenePixels(canvas);
            return true;
        }
        const auto clip = device.roundOut();
        if (double(clip.width())*clip.height() > double(image->width())*image->height()/2) return false;
        // Include AA coverage of unchanged neighbours and the outward pixel
        // rounding of the repair clip. Keep ink and other unbounded sources.
        const auto replay = internal::maskSamplingDamage(*area,density()/2,worldBounds());
        if (!replay) return false;
        // Ganesh can merge a thin connector with a rectangle fill and
        // change subpixel coverage. At high density only cull translated
        // copies, retaining the paint order and extent of the last batch
        // before each style change or source that touches the repair.
        const auto outside = [&](const ReferenceTraversalEntry& entry) {
            const auto* shape = std::get_if<ShapeReferenceCommand>(&entry.command);
            if (!shape || shape->showExpandButton || entry.record.worldBounds.intersects(*replay))
                return false;
            if (!denseGpu) return true;
            const auto& box = shape->content.get();
            const auto& label = shape->labelLayout;
            // Shape projection supplies a layout even without authored text.
            // Only glyphs, bullets and decorations draw into the label clip.
            return box.shape_kind == 1 && !box.label && entry.record.eraseMasks.empty() &&
                (!label || (label->runs.empty() && label->decorations.empty() &&
                    std::none_of(label->paragraphs.begin(), label->paragraphs.end(),
                                 [](const auto& paragraph) { return paragraph.bulleted; })));
        };
        const auto samePaint = [](const ReferenceTraversalEntry& a, const ReferenceTraversalEntry& b) {
            const auto& x = a.record.transform;
            const auto& y = b.record.transform;
            return std::tie(x.a,x.b,x.c,x.d) == std::tie(y.a,y.b,y.c,y.d) && a.colorMode == b.colorMode &&
                std::get<ShapeReferenceCommand>(a.command).content == std::get<ShapeReferenceCommand>(b.command).content &&
                a.record.properties == b.record.properties;
        };
        std::size_t begin = 0;
        const auto draw = [&](std::size_t end) {
            if (begin < end) internal::drawValidatedReferenceRangeToSkCanvas(
                canvas,plan,begin,end,images,text,true,&cache);
        };
        for (std::size_t i=0;i<list.entries.size();) {
            const auto first = i++;
            if (!outside(list.entries[first])) continue;
            auto keepFrom = first;
            auto extent = list.entries[first].record.worldBounds;
            while (i < list.entries.size() && outside(list.entries[i])) {
                if (denseGpu) {
                    if (!samePaint(list.entries[first], list.entries[i])) break;
                    // A fill overlapping the accumulated outlines cannot
                    // move ahead of them. Keep the entire last disjoint
                    // sequence to preserve its accumulated bounds.
                    const auto& box = list.entries[i].record.worldBounds;
                    if (extent.intersects(box)) {
                        keepFrom = i;
                        extent = box;
                    } else {
                        extent = foundation::unionRects(extent,box);
                    }
                }
                ++i;
            }
            if (!denseGpu) keepFrom = i;
            if (keepFrom == first) continue;
            // Keep the full device clip. A tighter scissor changes Skia's
            // AA coverage of long strokes. Start only once a gap is proven.
            if (!begin) internal::drawReferenceBackgroundToSkCanvas(canvas,plan);
            draw(first);
            begin = keepFrom;
        }
        if (!begin) return false;
        draw(list.entries.size());
        SkAutoCanvasRestore restore(&canvas,true);
        canvas.clipIRect(clip,SkClipOp::kDifference);
        drawScenePixels(canvas);
        return true;
    }
    void drawNavigationPixels(SkCanvas& canvas, const CanonicalViewportTransform& camera,
                              const SurfaceMetrics& metrics, const foundation::WorldRect& area,
                              bool patterned, bool drawInk, const SkImage* liveMask = nullptr) const {
        if (prepared) prepared->markGpuUse();
        (void)lease.markGpuUse();
        const double ratio = camera.scale / transform.a;
        const double sx = double(metrics.physicalWidth) / metrics.logicalWidth;
        const double sy = double(metrics.physicalHeight) / metrics.logicalHeight;
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.resetMatrix();
        canvas.clipRect(SkRect::MakeLTRB(float((area.left*camera.scale+camera.translationX)*sx),
            float((area.top*camera.scale+camera.translationY)*sy), float((area.right*camera.scale+camera.translationX)*sx),
            float((area.bottom*camera.scale+camera.translationY)*sy)));
        if (!patterned) canvas.drawColor(backgroundColor(background), SkBlendMode::kSrc);
        canvas.translate(float((camera.translationX-ratio*transform.tx)*sx),
                         float((camera.translationY-ratio*transform.ty)*sy));
        canvas.scale(float(ratio * metrics.physicalWidth / image->width()),
                     float(ratio * metrics.physicalHeight / image->height()));
        if (const auto* cut = liveMask ? liveMask : overviewCut.get()) {
            (void)overviewInk.pixels.markGpuUse();
            if (!liveMask) (void)overviewCutLease.markGpuUse();
            const SkSamplingOptions sampling(SkFilterMode::kLinear);
            canvas.drawImage(overviewInk.backdrop, 0, 0, sampling);
            SkPaint ink;
            ink.setShader(SkShaders::Blend(SkBlendMode::kDstOut,
                overviewInk.ink->makeShader(sampling), cut->makeShader(sampling)));
            canvas.drawRect(SkRect::MakeIWH(image->width(), image->height()), ink);
            return;
        }
        canvas.drawImage(image, 0, 0, SkSamplingOptions(SkFilterMode::kLinear));
        if (drawInk && insertedInk->area.intersects(area)) {
            (void)insertedInk->pixels.markGpuUse();
            canvas.drawImage(insertedInk->image, float(insertedInk->left), float(insertedInk->top),
                             SkSamplingOptions(SkFilterMode::kLinear));
        }
    }
    foundation::WorldRect worldBounds()const noexcept {
        return {float(-transform.tx/transform.a),float(-transform.ty/transform.a),
            float((frame->metrics.logicalWidth-transform.tx)/transform.a),
            float((frame->metrics.logicalHeight-transform.ty)/transform.a)};
    }
    double worldArea()const noexcept {
        return frame->metrics.logicalWidth*frame->metrics.logicalHeight/(transform.a*transform.a);
    }
    double density() const noexcept {
        return transform.a * std::min(image->width()/double(frame->metrics.logicalWidth),
                                      image->height()/double(frame->metrics.logicalHeight));
    }
    std::span<const ReferenceTraversalEntry> eraseSources() const noexcept {
        if (overviewPlan) return overviewPlan->referenceDrawList.entries;
        return feedbackSources;
    }
};
// A partially painted overview belongs to one immutable scene and projection.
// Keep it separate from the two displayable images while exact frames arrive.
struct SkiaRenderer::OverviewPreparation final {
    const SkiaSurfaceProvider* provider;
    std::uint64_t resource;
    FrameState frame;
    foundation::DocumentBackground background;
    TransientDisplayIdentity erase;
    resources::ResourceLease metadata;
    internal::SourceRetentions sources;
    std::shared_ptr<const FramePlan> plan;
    internal::NavigationOverview painter;

    OverviewPreparation(SkiaSurfaceProvider& target, const FrameState& state,
                        const foundation::DocumentBackground& backdrop, std::uint64_t epoch,
                        const TransientDisplayIdentity& identity)
        : provider(&target), resource(epoch), frame(state), background(backdrop), erase(identity) {}

    bool sameScene(const SkiaSurfaceProvider& target, const FramePlan& framePlan, std::uint64_t epoch) const {
        return sameScene(target, framePlan.frame, framePlan.background, epoch);
    }
    bool sameScene(const SkiaSurfaceProvider& target, const FrameState& f,
                   const foundation::DocumentBackground& backdrop, std::uint64_t epoch) const {
        return frame.sceneGeneration == f.sceneGeneration && frame.sceneReadToken == f.sceneReadToken &&
            sameTarget(target, f, backdrop, epoch);
    }
    bool sameTarget(const SkiaSurfaceProvider& target, const FrameState& f,
                    const foundation::DocumentBackground& backdrop, std::uint64_t epoch) const {
        return provider == &target && resource == epoch && frame.viewId == f.viewId &&
            frame.surfaceGeneration == f.surfaceGeneration && frame.metricsGeneration == f.metricsGeneration &&
            frame.metrics == f.metrics && frame.viewportClip == f.viewportClip &&
            background == backdrop;
    }
    // Keep only a candidate. The new validated plan must still prove the
    // projection, content and order before a single patch can be used.
    bool possibleInkInsert(const SkiaSurfaceProvider& target, const FrameState& f,
                           const foundation::DocumentBackground& backdrop, std::uint64_t epoch) const {
        return plan && !erase.owner && supportsCompactOverview(target.describe().backend) &&
            f.sceneGeneration.value() > frame.sceneGeneration.value() &&
            f.sceneGeneration.value() - frame.sceneGeneration.value() == 1 && sameTarget(target, f, backdrop, epoch);
    }
};

struct SkiaRenderer::LiveEraseOverview final {
    std::weak_ptr<NavigationCache> base;
    TransientDisplayIdentity identity;
    resources::ResourceLease lease;
    sk_sp<SkSurface> mask;
    sk_sp<SkImage> snapshot;
    std::size_t segments = 0;
};

void SkiaRenderer::discardEraseOverview() noexcept {
    liveEraseOverview_.reset();
    pendingOverview_.reset();
    if (overviewPreparation_ && overviewPreparation_->erase.owner) overviewPreparation_.reset();
}

bool SkiaRenderer::retireOptionalEraseWork(std::size_t bytes) noexcept {
    if (!resourceBudget_) return false;
    using Availability=resources::ResourceBudgetManager::ReserveAvailability;
    const auto available=[&]{
        return resourceBudget_->reserveAvailability(resources::ResourceClass::kRecorded,bytes,true);
    };
    if (available()!=Availability::kUnavailable) return true;
    // The provider retains its last displayed pixels. Reclaim optional
    // material and abandoned work buffers before touching the live overview.
    // GPU releases still go through their actual completion fence.
    if (renderCache_) renderCache_->releaseMaterialSources();
    if (validationProofs_) validationProofs_->reclaimFor(resourceBudget_);
    if (preparedGeometry_) while (preparedGeometry_->reclaimUnused()) {}
    pollGpuRetirements();
    if (available()!=Availability::kUnavailable) return true;
    eraseInkSource_.reset();
    navigationCache_.reset();
    navigationTiles_.reset();
    return available()!=Availability::kUnavailable;
}

std::shared_ptr<internal::CpuCandidateExecutor> SkiaRenderer::startCpuCandidateExecutor(bool native, bool& retry) noexcept {
    using Executor=internal::CpuCandidateExecutor;
    retry=false;
    if (auto worker=Executor::create(resourceBudget_,renderCacheOptions_,native)) return worker;
    if (native && retireOptionalEraseWork(Executor::reservationBytes(native))) {
        if (auto worker=Executor::create(resourceBudget_,renderCacheOptions_,native)) return worker;
        retry=resourceBudget_->reserveAvailability(resources::ResourceClass::kRecorded,
            Executor::reservationBytes(native),true) ==
            resources::ResourceBudgetManager::ReserveAvailability::kAfterPendingRelease;
    }
    return {};
}

BackendSubmissionResult SkiaRenderer::prepareNavigationOverview(SkiaSurfaceProvider& provider, const FrameState& projection,
        const foundation::WorldRect& documentBounds, const foundation::DocumentBackground& background,
        const std::function<std::optional<FramePlan>(const FrameState&)>& build,
        const TransientDisplayIdentity& erase, std::optional<std::chrono::steady_clock::time_point> strokeDeadline) {
    const auto backend = provider.describe().backend;
    const bool compact = supportsCompactOverview(backend);
    auto& retained = erase.owner ? pendingOverview_ : navigationFallback_;
    const auto covers = [&](const foundation::WorldRect& world) {
        return world.left < documentBounds.left && world.top < documentBounds.top &&
            world.right > documentBounds.right && world.bottom > documentBounds.bottom;
    };
    // An insert may move the fitted center even though every source still
    // fits the old projection. Keep its grid, but query the new scene.
    const auto& grid = retained && retained->overviewPlan && retained->sameTarget(&provider, projection) &&
        retained->resource == resourceEpoch_ && covers(retained->frame->worldViewport) &&
        retained->frame->camera.zoom >= projection.camera.zoom * .9F ? *retained->frame : projection;
    const FrameState f{projection.viewId, {grid.camera.worldCenter, grid.camera.zoom, 0, projection.camera.generation},
        grid.worldViewport, projection.metrics, projection.sceneGeneration, projection.sceneReadToken,
        projection.surfaceGeneration, projection.metricsGeneration, projection.frameId, projection.viewportClip};
    const auto unavailable = [&] {
        return BackendSubmissionResult::rejected("restored overview unavailable");
    };
    if (!renderCacheOptions_.enabled || !resourceBudget_ || (!compact &&
        (!navigationCache_ || !navigationCache_->matches(&provider, f) || navigationCache_->resource != resourceEpoch_)) ||
        provider.generation() != f.surfaceGeneration.value() ||
        f.viewportClip != foundation::WorldRect{0, 0, f.metrics.logicalWidth, f.metrics.logicalHeight} ||
        !f.worldViewport.isFiniteAndOrdered() || hasBackgroundPattern(background) || background.color[3] != 1)
        return unavailable();

    try {
        if (retained && retained->matches(&provider, f) && retained->resource == resourceEpoch_ &&
            retained->background == background && retained->valid.full(retained->worldBounds()) &&
            (erase.owner ? retained->presentation.matches(erase) : !retained->presentation.owner) &&
            retained->worldArea() >= (f.worldViewport.right-f.worldViewport.left)*double(f.worldViewport.bottom-f.worldViewport.top)*.99999 &&
            retained->worldBounds().intersects(f.worldViewport)) return BackendSubmissionResult::accepted();

        if (!overviewPreparation_ || !overviewPreparation_->sameScene(provider, f, background, resourceEpoch_) ||
            overviewPreparation_->frame.worldViewport != f.worldViewport ||
            (erase.owner ? !overviewPreparation_->erase.matches(erase) : bool(overviewPreparation_->erase.owner))) {
            // Two small interaction planes, their layers and uploads need
            // headroom even when the previous exact frame filled the pool.
            // Drop only idle work surfaces in their owning WebGL context.
            // Outstanding GPU leases remain charged until actual completion.
            constexpr std::size_t overviewHeadroom = 8U * 1024 * 1024;
            if (backend == RenderTargetBackend::kWebGL2 && !erase.owner && renderCache_ &&
                resourceBudget_->reserveAvailability(resources::ResourceClass::kNavigation, overviewHeadroom, true)
                    == resources::ResourceBudgetManager::ReserveAvailability::kUnavailable) {
                const auto acquired = provider.acquire();
                if (acquired.code != SkiaSurfaceAcquireCode::kAcquired)
                    return BackendSubmissionResult::retry("overview target busy");
                if (acquired.frame.generation == f.surfaceGeneration.value()) renderCache_->releaseIdleScratch();
                provider.release();
            }
            std::shared_ptr<OverviewPreparation> interrupted;
            if (!erase.owner && overviewPreparation_ && overviewPreparation_->frame.worldViewport == f.worldViewport &&
                overviewPreparation_->possibleInkInsert(provider, f, background, resourceEpoch_))
                interrupted = std::move(overviewPreparation_);
            overviewPreparation_ = std::make_shared<OverviewPreparation>(provider, f, background, resourceEpoch_, erase);
            auto plan = build(f);
            if (!plan || plan->frame != f || plan->background != background || plan->transparentBackground ||
                plan->referenceDrawList.viewportClip != f.viewportClip)
                return unavailable();
            const auto& entries = plan->referenceDrawList.entries;
            if (!erase.owner && std::any_of(entries.begin(), entries.end(), [](const auto& e) {
                    return e.presentationEraseActive || !e.presentationEraseMasks.empty();
                })) return unavailable();
            // Keep only one admitted immutable plan through camera changes.
            // The Scene owns the body/history payloads; the pool charges only
            // their retained references and the private mask copies here.
            std::size_t bytes = sizeof(OverviewPreparation) + sizeof(FramePlan) +
                entries.size() * (sizeof(ReferenceTraversalEntry) + 8 * sizeof(internal::SourceRetentions::value_type));
            for (const auto& e : entries) bytes += internal::frameSourceMetadataBytes(e);
            if (bytes > renderCacheOptions_.maxEntryBytes) return unavailable();
            auto token = resourceBudget_->reserve(resources::ResourceClass::kRecorded, bytes, true);
            if (!token && interrupted) {
                interrupted.reset();
                token = resourceBudget_->reserve(resources::ResourceClass::kRecorded, bytes, true);
            }
            if (!token) return unavailable();
            resources::ResourceLease metadata(resourceBudget_, *token);
            internal::SourceRetentions sources;
            for (const auto& e : entries) {
                auto pins = sourceRetention_->getFrame(e, resourceBudget_, true);
                if (!pins) return unavailable();
                sources.insert(sources.end(), pins->begin(), pins->end());
            }
            if (internal::validateNavigationReferencePlan(*plan, validationService()).code != BackendSubmissionCode::kAccepted)
                return unavailable();
            overviewPreparation_->metadata = std::move(metadata);
            overviewPreparation_->sources = std::move(sources);
            overviewPreparation_->plan = std::make_shared<FramePlan>(std::move(*plan));
            if (interrupted)
                overviewPreparation_->painter.resumeInkInsert(interrupted->painter, *interrupted->plan,
                                                              *overviewPreparation_->plan);
        }
        auto& preparation = *overviewPreparation_;
        if (!preparation.plan) return unavailable();
        pollGpuRetirements();
        auto& stage = preparation.painter;
        auto idleOptions = renderCacheOptions_;
        // Frozen Metal erase previews compete with live mask feedback. Keep
        // their shorter slice and full-detail raster policy.
        idleOptions.navigationMicroseconds = backend == RenderTargetBackend::kMetal && erase.owner
            ? 3000 : kNavigationOverviewBudget.count();
        std::optional<internal::NavigationOverview::Previous> previous;
        if (!erase.owner && retained && retained->overviewPlan && !retained->overviewCut &&
            !retained->presentation.owner && retained->sameTarget(&provider, f) &&
            retained->resource == resourceEpoch_ && retained->valid.full(retained->worldBounds()))
            previous.emplace(*retained->overviewPlan, *retained->image, retained->overviewInk);
        if (strokeDeadline) {
            // Charge input, preview and initial plan construction against the
            // same allowance. Keep the admitted plan if this frame is full.
            const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
                *strokeDeadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) return BackendSubmissionResult::retry("overview deferred for ink");
            idleOptions.navigationMicroseconds = std::min<std::uint64_t>(idleOptions.navigationMicroseconds, remaining);
        }
        const auto result = stage.advance(*preparation.plan, idleOptions, resourceBudget_, images_, &textResources_,
                                          renderCache_.get(), compact, previous ? &*previous : nullptr,
                                          compact && !erase.owner);
        if (result == internal::NavigationOverview::Status::kPending)
            return BackendSubmissionResult::retry("restored overview progressing");
        if (result != internal::NavigationOverview::Status::kReady) {
            preparation.plan.reset();preparation.sources.clear();preparation.metadata.reset();
            return unavailable();
        }

        auto plane = std::make_shared<NavigationCache>();
        plane->frame = std::make_unique<FrameState>(f);
        plane->image = stage.takeImage();
        plane->lease = stage.takeLease();
        plane->overviewInk = stage.takeInkLayers();
        if (!plane->image) return unavailable();
        plane->provider = &provider;
        plane->resource = resourceEpoch_;
        plane->proofSemantic = f.sceneGeneration.value();
        plane->proofScene = f.sceneReadToken.value();
        plane->background = background;
        plane->isolate = preparation.plan->isolateEraseMasks;
        plane->transform = preparation.plan->referenceDrawList.worldToView;
        plane->valid.reset(plane->worldBounds());
        plane->coversDocument = covers(f.worldViewport) && covers(plane->worldBounds());
        plane->presentation = erase;
        plane->overviewPlan = std::move(preparation.plan);
        plane->feedbackMetadata = std::move(preparation.metadata);
        plane->feedbackPayloads = std::move(preparation.sources);
        retained = std::move(plane);
        if (!erase.owner) liveEraseOverview_.reset();
        overviewPreparation_.reset();
        return BackendSubmissionResult::accepted();
    } catch (const std::bad_alloc&) {
        overviewPreparation_.reset();
        return unavailable();
    }
}

bool SkiaRenderer::presentLiveEraseOverview(SkiaSurfaceProvider& provider, const FrameState& frame,
        const CanonicalViewportTransform& camera, const foundation::DocumentBackground& background,
        const TransientDisplayIdentity& identity, const EditingOverlay* overlay,
        const NavigationBackgroundQuery& backgroundOnly,
        const std::function<semantic::EraseCubicSegment(std::size_t)>& segment,
        const foundation::WorldRect* frozenEraseBounds) {
    if (provider.describe().backend == RenderTargetBackend::kWebGL2) {
        // Reuse only a full, verified immutable prefix, never live input or
        // canonical receipts. Unverified commits, pose changes or lost sources force
        // another complete traversal. No texture crosses GL contexts.
        const auto base = navigationCache_;
        if (!base || !gpuRetirements_ || !renderCache_ || !identity.owner || !identity.contributionCount ||
            !feedbackBare(overlay) || pendingNavigation_ || base->needsEditProof ||
            !base->sameTarget(&provider,frame) || base->resource!=resourceEpoch_ ||
            base->eraseBackdrop.building || !base->eraseViewport ||
            (*base->eraseViewport != base->transform && !identity.submittedNavigation) ||
            base->eraseViewport->a!=camera.scale ||
            base->eraseViewport->tx!=camera.translationX ||
            base->eraseViewport->ty!=camera.translationY || base->background!=background ||
            (base->eraseTail && !base->eraseTail->image)) return false;
        const auto& proof=base->verifiedCuts;
        if (proof.owner.lock()!=identity.owner || proof.generation!=frame.sceneGeneration.value() ||
            proof.scene!=frame.sceneReadToken.value() || !base->eraseBasisAt(proof.generation,proof.scene))
            return false;
        NavigationCache::ErasePreview preview;
        std::array<std::shared_ptr<const semantic::EraseMaskRecord>,64> pins;
        std::array<semantic::EraseMaskRecord, std::tuple_size_v<decltype(identity.contributions)>> pending;
        if (identity.contributionCount > pending.size()) return false;
        try {
            for (std::size_t i=0;i<proof.count;++i) {
                pins[i]=proof.committed[i];
                if (!pins[i] || !preview.add(*pins[i])) return false;
            }
            std::size_t cursor=0;
            for (std::size_t i=0;i<identity.contributionCount;++i) {
                const auto samples=identity.contributions[i].samples;
                if (!samples || samples>preview.remaining+1) return false;
                const auto n=std::max<std::size_t>(1,samples-1);
                auto& parts=pending[i].geometry.emplace<semantic::SweptCircleMask>().segments;
                parts.reserve(n);
                for (std::size_t j=0;j<n;++j) parts.push_back(segment(cursor++));
                if (!preview.add(pending[i])) return false;
            }
        } catch (const std::bad_alloc&) { return false; }

        pollGpuRetirements();
        const auto acquired=provider.acquire();
        if (acquired.code!=SkiaSurfaceAcquireCode::kAcquired || !acquired.frame.surface) return false;
        auto* surface=acquired.frame.surface;
        auto* canvas=surface->getCanvas();
        const auto fail=[&] { provider.release();return false; };
        if (acquired.frame.generation!=frame.surfaceGeneration.value() ||
            surface->recordingContext()!=base->context || surface->width()!=int(frame.metrics.physicalWidth) ||
            surface->height()!=int(frame.metrics.physicalHeight) || !canvas->getTotalMatrix().isIdentity() ||
            !canvas->isClipRect() || canvas->getDeviceClipBounds()!=SkIRect::MakeWH(surface->width(),surface->height()))
            return fail();
        const auto contents=surface->generationID();
        const auto presents=provider.presentCount();
        internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,GrAsDirectContext(surface->recordingContext()),
            internal::GpuResourceRetirement::canonicalAllocations,internal::GpuResourceRetirement::canonicalReads,
            internal::validationPressure(validationProofs_,resourceBudget_));
        gpu.bindFrame(frame,resourceEpoch_);
        if (!gpu.ready() || gpuRetirements_->blocked() ||
            (base->eraseBackdrop.ready && !base->eraseBackdrop.pixels.markGpuUse()) ||
            (base->eraseTail && !base->eraseTail->pixels.markGpuUse()) ||
            internal::transientPublicationRefused() || provider.generation()!=acquired.frame.generation ||
            base!=navigationCache_ || !renderCache_ || surface->generationID()!=contents || provider.presentCount()!=presents)
            return fail();
        partialEraseFrame_.reset();
        gpu.touch();
        base->drawErasePreview(*canvas,preview);
        provider.release();
        if (!gpu.finish() || provider.present().code!=BackendSubmissionCode::kAccepted) return false;
        renderCache_->acknowledgeTransient();
        ++submissions_;
        return true;
    }
    const auto base = navigationFallback_;
    if (!base || !base->overviewInk || !base->overviewPlan || !base->matches(&provider, frame) ||
        base->resource != resourceEpoch_ || base->background != background ||
        !base->valid.full(base->worldBounds()) || (overlay && !feedbackBare(overlay)) ||
        !identity.owner || identity.contributionCount != 1 || !identity.contributions.front().samples)
        return false;
    try {
        const auto contact = identity.contributions.front();
        if (!liveEraseOverview_ || liveEraseOverview_->base.lock() != base ||
            liveEraseOverview_->identity.owner != identity.owner ||
            liveEraseOverview_->identity.contributions.front().session != contact.session ||
            liveEraseOverview_->identity.contributions.front().samples > contact.samples) {
            const auto width = base->image->width(), height = base->image->height();
            // Charge raster, upload and any in-flight prior upload against
            // the same navigation budget as its source projection.
            const auto bytes = 4U*std::size_t(width)*height + sizeof(LiveEraseOverview);
            auto token=resourceBudget_->reserve(resources::ResourceClass::kNavigation,bytes,true);
            if (!token) return false;
            resources::ResourceLease lease(resourceBudget_,*token);
            auto next=std::make_shared<LiveEraseOverview>();
            next->mask=SkSurfaces::Raster(SkImageInfo::MakeA8(width,height));
            if (!next->mask) return false;
            next->base=base;
            next->lease=std::move(lease);
            liveEraseOverview_=std::move(next);
        }
        auto& live=*liveEraseOverview_;
        const auto count=contact.samples-1;
        live.identity=identity;
        if (count > live.segments || !live.snapshot) {
            live.snapshot.reset();
            auto* canvas=live.mask->getCanvas();
            // On the first segment, replace the provisional dot with the
            // full sweep, composited over any already committed cut.
            if (live.segments == 0) {
                canvas->clear(SK_ColorTRANSPARENT);
                if (base->overviewCut) canvas->drawImage(base->overviewCut,0,0);
            }
            const auto dx=base->image->width()/base->frame->metrics.logicalWidth;
            const auto dy=base->image->height()/base->frame->metrics.logicalHeight;
            SkAutoCanvasRestore restore(canvas,true);
            canvas->scale(dx,dy);
            canvas->translate(float(base->transform.tx),float(base->transform.ty));
            canvas->scale(float(base->transform.a),float(base->transform.d));
            if (!count) internal::drawErasePrimitive(*canvas, segment(0), SkBlendMode::kSrcOver);
            for (; live.segments<count; ++live.segments)
                internal::drawErasePrimitive(*canvas, segment(live.segments), SkBlendMode::kSrcOver);
            live.snapshot=live.mask->makeImageSnapshot();
        }
        if (!live.snapshot) return false;
        return presentNavigationPlane(provider,camera,frame,backgroundOnly,base,&live,frozenEraseBounds);
    } catch (const std::bad_alloc&) {
        liveEraseOverview_.reset();
        return false;
    }
}

struct SkiaRenderer::CompactCache final {
    // While canonical preparation is pending the preview may contain many
    // completed strokes. Retain their ordered result separately from the tail.
    struct Stamp {
        std::uint64_t session, revision, seed;
        std::weak_ptr<const ink::BrushPreviewDelta::Chunk> chunks;
        foundation::InkBrushConfig paint;

        static Stamp capture(const PreviewGeometry::Contour& c, const PreviewStyleOverride& style) {
            return {c.session, c.revision, c.compactSeed, c.compactChunks,
                    internal::previewCompactConfig(*c.compactConfig, style)};
        }
        bool matches(const PreviewGeometry::Contour& c, const PreviewStyleOverride& style) const {
            return session == c.session && revision == c.revision && seed == c.compactSeed &&
                chunks.lock() == c.compactChunks &&
                paint == internal::previewCompactConfig(*c.compactConfig, style);
        }
    };
    struct Prefix {
        const SkiaSurfaceProvider* provider;
        const GrRecordingContext* context;
        std::uint64_t document;
        std::vector<Stamp> stamps;
        resources::ResourceLease lease;
        sk_sp<SkImage> pixels;
        SkIRect bounds;
        std::uint32_t contents = 0;
        std::optional<Stamp> tail;

        std::uint64_t bytes() const {
            return std::uint64_t(bounds.width()) * bounds.height() * 4;
        }

        bool matches(const SkiaSurfaceProvider& owner, SkSurface& surface,
                     const PreviewGeometry& g, const PreviewStyleOverride& style) const {
            if (provider != &owner || context != surface.recordingContext() ||
                document != g.documentEpoch || stamps.size() >= g.contours.size() ||
                pixels->imageInfo() != surface.imageInfo().makeDimensions(bounds.size())) return false;
            for (std::size_t i = 0; i < stamps.size(); ++i) {
                if (!stamps[i].matches(g.contours[i], style)) return false;
            }
            return true;
        }
    };
    std::optional<Prefix> prefix;

    void rememberPrefix(SkiaSurfaceProvider& provider, SkSurface& surface,
                        const PreviewGeometry& g, const PreviewStyleOverride& style,
                        const std::shared_ptr<resources::ResourceBudgetManager>& budget,
                        std::size_t bytes, SkIRect bounds) {
        prefix.reset();
        try {
            const auto token = budget->reserve(resources::ResourceClass::kRaster, bytes, false);
            if (!token) return;
            Prefix next{&provider, surface.recordingContext(), g.documentEpoch, {},
                        resources::ResourceLease(budget, *token), {}, bounds, 0, {}};
            if (!next.lease.markGpuUse()) return;
            next.stamps.reserve(g.contours.size() - 1);
            for (std::size_t i = 0; i + 1 < g.contours.size(); ++i) {
                next.stamps.push_back(Stamp::capture(g.contours[i], style));
            }
            next.pixels = bounds == SkIRect::MakeWH(surface.width(), surface.height())
                ? surface.makeImageSnapshot() : surface.makeImageSnapshot(bounds);
            if (next.pixels) prefix.emplace(std::move(next));
        } catch (const std::bad_alloc&) {
            // Optional cache. The destination already contains this prefix.
        }
    }

    std::unordered_map<std::uint64_t, internal::CompactPreviewCoverage> v4;
    struct Entry {std::shared_ptr<const ink::BrushPreviewDelta::Chunk> prefix;sk_sp<SkSurface> surface;foundation::InkBrushConfig config;};
    std::unordered_map<std::uint64_t,Entry> entries;
    sk_sp<SkSurface> scratch;
    std::uint64_t generation=0;float scale=0,x=0,y=0,px=0,py=0;int width=0,height=0;
    std::size_t legacySlots = 0;
    std::uint64_t temporaryBytes = 0;

    // Budget all active sessions before allocating this frame's temporary.
    // Raster and GPU material brushes need their existing full-view temporary
    // planes; vector contours share the remaining space for immutable tiles.
    void prepare(const PreviewGeometry& geometry, const SkSurface& target, std::uint64_t planeBytes,
                 std::uint64_t vectorScratchBytes, std::uint64_t available) {
        constexpr std::uint64_t mib = 1024 * 1024;
        const auto limit = std::min(32 * mib, available);
        std::size_t vectorCount = 0, legacyCount = 0;
        bool gpu = false, cpu = false, direct = false;
        for (const auto& c : geometry.contours) {
            if (!c.compactConfig || !c.compactChunks || internal::isGpuMaterialContour(c, target)) continue;
            const auto version = c.compactConfig->algorithmVersion;
            if (version == 4) { ++vectorCount; continue; }
            const bool gpuMaterial = version == 5 || version == 6;
            if (planeBytes > (gpuMaterial ? 16 : 8) * mib) { direct = true; continue; }
            ++legacyCount;
            gpu |= gpuMaterial;
            cpu |= !gpuMaterial;
        }
        const auto active = [&](std::uint64_t session, bool vector) {
            return std::any_of(geometry.contours.begin(), geometry.contours.end(), [&](const auto& c) {
                return c.session == session && c.compactConfig && c.compactChunks &&
                       !internal::isGpuMaterialContour(c, target) && (c.compactConfig->algorithmVersion == 4) == vector;
            });
        };
        std::erase_if(entries, [&](const auto& entry) { return !active(entry.first, false); });
        std::erase_if(v4, [&](const auto& entry) { return !active(entry.first, true); });

        constexpr std::uint64_t directTileBytes = 256 * 256 * 4;
        temporaryBytes = vectorScratchBytes + (unsigned(cpu) + unsigned(gpu)) * planeBytes +
                         (direct ? directTileBytes : 0);
        legacySlots = temporaryBytes < limit ? std::min<std::size_t>(legacyCount, (limit-temporaryBytes)/planeBytes) : 0;
        if (!legacySlots && legacyCount) {
            // No room for a full frame stable/temporary pair. The existing
            // clipped Direct route uses one device coverage tile.
            temporaryBytes = vectorScratchBytes + directTileBytes;
            gpu = false;
        }
        if (!gpu) scratch.reset();
        while (entries.size() > legacySlots) entries.erase(entries.begin());

        const auto used = temporaryBytes + planeBytes * legacySlots;
        const auto tileSpace = limit - std::min(limit, used);
        const auto perSession = vectorCount ? std::min(24 * mib, tileSpace) / vectorCount : 0;
        for (const auto& c : geometry.contours) {
            if (c.compactConfig && c.compactConfig->algorithmVersion == 4 && c.compactChunks)
                v4[c.session].setByteLimit(perSession);
        }
    }
    std::uint64_t retainedBytes(std::uint64_t planeBytes) const {
        auto bytes = planeBytes * entries.size();
        if (prefix) bytes += prefix->bytes();
        for (const auto& [session, coverage] : v4) bytes += coverage.bytes();
        return bytes;
    }
};
void SkiaRenderer::clearCompactCache() noexcept {
    std::lock_guard lock(compactInvalidationMutex_);
    compactInvalidAll_ = true;
    compactInvalidCount_ = 0;
}

void SkiaRenderer::invalidateCompactSession(std::uint64_t session) noexcept {
    std::lock_guard lock(compactInvalidationMutex_);
    const auto end = compactInvalidSessions_.begin() + compactInvalidCount_;
    if (compactInvalidAll_ || std::find(compactInvalidSessions_.begin(), end, session) != end) return;
    if (compactInvalidCount_ == compactInvalidSessions_.size()) {
        compactInvalidAll_ = true;
        compactInvalidCount_ = 0;
    } else {
        compactInvalidSessions_[compactInvalidCount_++] = session;
    }
}

bool SkiaRenderer::compactReleasePending() const noexcept {
    std::lock_guard lock(compactInvalidationMutex_);
    return compactInvalidAll_ || compactInvalidCount_ != 0;
}

void SkiaRenderer::updateCompactWork() noexcept {
    compactWork_.retainedBytes = materialCache_ ? materialCache_->retainedBytes() : 0;
    compactWork_.temporaryBytes = materialCache_ ? materialCache_->temporaryBytes() : 0;
    if (compactCache_) {
        const auto planeBytes = std::uint64_t(compactCache_->width) * compactCache_->height * 4;
        compactWork_.retainedBytes += compactCache_->retainedBytes(planeBytes);
        compactWork_.temporaryBytes += compactCache_->temporaryBytes;
    }
}

bool SkiaRenderer::applyCompactInvalidations(const SkiaSurfaceProvider* provider, const void* context) noexcept {
    std::lock_guard lock(compactInvalidationMutex_);
    if (!compactInvalidAll_ && !compactInvalidCount_) return true;
    const auto sessions = std::span(compactInvalidSessions_).first(compactInvalidCount_);
    if (compactInvalidAll_) {
        compactCache_.reset();
    } else if (compactCache_) {
        const auto invalid = [&](const auto& stamp) {
            return std::find(sessions.begin(), sessions.end(), stamp.session) != sessions.end();
        };
        if (auto& prefix = compactCache_->prefix; prefix &&
            ((prefix->tail && invalid(*prefix->tail)) ||
             std::any_of(prefix->stamps.begin(), prefix->stamps.end(), invalid))) prefix.reset();
        for (const auto session : sessions) {
            compactCache_->v4.erase(session);
            compactCache_->entries.erase(session);
        }
        if (!compactCache_->prefix && compactCache_->entries.empty() && compactCache_->v4.empty()) compactCache_.reset();
    }
    if (materialCache_) {
        const bool affected = compactInvalidAll_ || std::any_of(sessions.begin(), sessions.end(),
            [&](auto session) { return materialCache_->contains(session); });
        if (affected) {
            if (!materialCache_->context->abandoned() &&
                (&materialCache_->provider != provider || materialCache_->context.get() != context)) {
                updateCompactWork();
                return false;
            }
            if (!compactInvalidAll_) for (auto session : sessions) materialCache_->erase(session);
            if (compactInvalidAll_ || materialCache_->empty()) materialCache_.reset();
        }
    }
    compactInvalidAll_ = false;
    compactInvalidCount_ = 0;
    updateCompactWork();
    return true;
}

bool SkiaRenderer::releaseRetiredCompactResources(SkiaSurfaceProvider& provider) noexcept {
    if (applyCompactInvalidations(nullptr, nullptr)) return true;
    if (&materialCache_->provider != &provider) return false;
    const auto acquired = provider.acquire();
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || !acquired.frame.surface) return false;
    const auto released = applyCompactInvalidations(&provider, acquired.frame.surface->recordingContext());
    if (gpuRetirements_) gpuRetirements_->service();
    provider.release();
    return released;
}

void SkiaRenderer::serviceCompactRetirements() noexcept {
    if (!applyCompactInvalidations(nullptr, nullptr))
        (void)releaseRetiredCompactResources(materialCache_->provider);
}

void SkiaRenderer::closeCompactResources(bool acquireProvider) noexcept {
    recentCoverage_.reset();
    clearCompactCache();
    if (acquireProvider) serviceCompactRetirements();
    if (!materialCache_) {
        (void)applyCompactInvalidations(nullptr, nullptr);
        return;
    }
    // Only OpenGL requires a thread-current context to delete textures.
    // If a closing owner has lost access to it, no future frame can reuse
    // this budget or qualify the abandoned commands as completed.
    if (materialCache_->context->backend() == GrBackendApi::kOpenGL && !materialCache_->context->abandoned()) {
        if (gpuRetirements_) gpuRetirements_->abandonOwner();
        if (resourceBudget_) resourceBudget_->close();
        materialCache_->context->abandonContext();
    }
    (void)applyCompactInvalidations(&materialCache_->provider, materialCache_->context.get());
}

namespace {
// One connected mesh, including its edge fringe and end caps. Adjacent samples
// share coverage: per-segment round caps would accumulate alpha into dark dots.
void drawFadingTrail(SkCanvas& canvas,const ink::FadingTrailPreview& input,SkColor4f paintColor){
    const float pixelsPerUnit = std::max(1e-5F, canvas.getTotalMatrix().getMaxScale());
    const auto points = ink::tessellateFadingTrail(input, pixelsPerUnit);
    if(points.empty())return;
    const auto colorAt=[&](float opacity){auto color=paintColor;color.fA*=std::clamp(opacity,0.0F,1.0F);return color.toSkColor();};
    SkPaint paint;paint.setAntiAlias(true);paint.setColor(SK_ColorWHITE);
    if(points.size()==1){paint.setColor(colorAt(points[0].opacity));canvas.drawCircle(float(points[0].x),float(points[0].y),points[0].width*.5F,paint);return;}
    struct Vertex {SkPoint position;SkColor color;};
    std::vector<SkPoint> positions;std::vector<SkColor> colors;
    positions.reserve(points.size()*18+216);colors.reserve(points.size()*18+216);
    const auto triangle=[&](Vertex a,Vertex b,Vertex c){for(const auto v:{a,b,c}){positions.push_back(v.position);colors.push_back(v.color);}};
    const auto quad=[&](Vertex a,Vertex b,Vertex c,Vertex d){triangle(a,b,c);triangle(b,d,c);};
    const auto direction=[&](std::size_t from,std::size_t to){const auto dx=float(points[to].x-points[from].x),dy=float(points[to].y-points[from].y);const auto length=std::hypot(dx,dy);return SkPoint::Make(dx/length,dy/length);};
    const float fringe=1.0F/pixelsPerUnit;
    std::vector<std::array<Vertex,4>> sections;sections.reserve(points.size());
    for(std::size_t i=0;i<points.size();++i){
        const auto previous=direction(i?i-1:i,i?i:i+1);
        const auto next=direction(i+1<points.size()?i:i-1,i+1<points.size()?i+1:i);
        float nx=-(previous.y()+next.y()),ny=previous.x()+next.x();
        const auto length=std::hypot(nx,ny);
        if(length>1e-5F){nx/=length;ny/=length;}else{nx=-next.y();ny=next.x();}
        const float miter=1.0F/std::max(.5F,std::abs(nx*-next.y()+ny*next.x()));
        const auto& point=points[i];const float radius=point.width*.5F;
        const float inner=std::max(0.0F,radius-fringe*.5F),outer=radius+fringe*.5F;
        const auto vertex=[&](float offset,SkColor color){return Vertex{SkPoint::Make(float(point.x)+nx*miter*offset,float(point.y)+ny*miter*offset),color};};
        const auto solid=colorAt(point.opacity*std::min(1.0F,point.width/fringe)),clear=colorAt(0);
        sections.push_back({vertex(outer,clear),vertex(inner,solid),vertex(-inner,solid),vertex(-outer,clear)});
        if(i)for(std::size_t j=0;j<3;++j)quad(sections[i-1][j],sections[i-1][j+1],sections[i][j],sections[i][j+1]);
    }
    constexpr unsigned capSteps=12;
    for(const bool head:{false,true}){
        const auto index=head?points.size()-1:0;const auto& point=points[index];
        const auto tangent=head?direction(index-1,index):direction(0,1);
        const float base=std::atan2(tangent.x(),-tangent.y());
        const auto solid=colorAt(point.opacity*std::min(1.0F,point.width/fringe)),clear=colorAt(0);
        const Vertex center{SkPoint::Make(float(point.x),float(point.y)),solid};
        const float inner=std::max(0.0F,point.width*.5F-fringe*.5F),outer=point.width*.5F+fringe*.5F;
        auto lastInner=sections[index][1],lastOuter=sections[index][0];
        for(unsigned k=1;k<=capSteps;++k){
            const float angle=base+(head?-1:1)*3.14159265358979323846F*float(k)/capSteps;
            Vertex nextInner{SkPoint::Make(float(point.x)+std::cos(angle)*inner,float(point.y)+std::sin(angle)*inner),solid};
            Vertex nextOuter{SkPoint::Make(float(point.x)+std::cos(angle)*outer,float(point.y)+std::sin(angle)*outer),clear};
            if(k==capSteps){nextInner=sections[index][2];nextOuter=sections[index][3];}
            triangle(center,lastInner,nextInner);quad(lastInner,lastOuter,nextInner,nextOuter);
            lastInner=nextInner;lastOuter=nextOuter;
        }
    }
    const auto mesh=SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode,static_cast<int>(positions.size()),positions.data(),nullptr,colors.data());
    if(mesh)canvas.drawVertices(mesh,SkBlendMode::kModulate,paint);
}
constexpr SkColor kSelectionBlue = SkColorSetRGB(0x5E, 0x6A, 0xD2);
void drawAcquisition(SkCanvas& canvas,const EditingOverlay& overlay) {
    SkPaint paint;paint.setAntiAlias(true);paint.setStrokeWidth(1.5F);
    const auto drawOutline=[&](const SelectionOutline& outline,bool candidate) {
        if (!outline.visible) return;
        SkPathBuilder path;path.moveTo(outline.corners[0].x,outline.corners[0].y);
        for (std::size_t i=1;i<4;++i) path.lineTo(outline.corners[i].x,outline.corners[i].y);
        path.close();const auto polygon=path.detach();
        if (candidate) {paint.setStyle(SkPaint::kFill_Style);paint.setColor(SkColorSetA(kSelectionBlue, 24));canvas.drawPath(polygon,paint);}
        paint.setStyle(SkPaint::kStroke_Style);paint.setColor(SkColorSetA(kSelectionBlue, candidate ? 140 : 255));canvas.drawPath(polygon,paint);
    };
    for (const auto& outline:overlay.readOnlyOutlines) drawOutline(outline,false);
    for (const auto& outline:overlay.candidateOutlines) drawOutline(outline,true);
    if (overlay.acquisitionOutline.size()<2) return;
    SkPathBuilder path;path.setFillType(SkPathFillType::kEvenOdd);
    path.moveTo(overlay.acquisitionOutline[0].x,overlay.acquisitionOutline[0].y);
    for (std::size_t i=1;i<overlay.acquisitionOutline.size();++i) path.lineTo(overlay.acquisitionOutline[i].x,overlay.acquisitionOutline[i].y);
    path.close();const auto polygon=path.detach();
    paint.setStyle(SkPaint::kFill_Style);paint.setColor(SkColorSetA(kSelectionBlue, 20));canvas.drawPath(polygon,paint);
    paint.setStyle(SkPaint::kStroke_Style);paint.setColor(kSelectionBlue);canvas.drawPath(polygon,paint);
}
}

namespace internal {
void drawEditingOverlayToSkCanvas(SkCanvas& canvas, const SurfaceMetrics& metrics, const EditingOverlay& overlay) {
    canvas.save();
    canvas.scale(metrics.physicalWidth / metrics.logicalWidth,
                  metrics.physicalHeight / metrics.logicalHeight);
    drawAcquisition(canvas,overlay);
    if (overlay.textBox) {
        const auto& q=*overlay.textBox;
        SkPathBuilder path;path.moveTo(q[0],q[1]);
        for(std::size_t i=1;i<4;++i)path.lineTo(q[i*2],q[i*2+1]);
        path.close();
        SkPaint paint;paint.setAntiAlias(true);paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1);paint.setColor4f({.50F,.45F,1,.75F},nullptr);
        constexpr SkScalar dashes[]{7,5};
        paint.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(dashes,2),0));
        canvas.drawPath(path.detach(),paint);
    }
    if(overlay.textCaret){
        SkPaint paint;paint.setAntiAlias(true);paint.setColor4f({0.12F,0.45F,0.9F,0.25F},nullptr);
        const auto draw=[&](const auto& quad){SkPathBuilder path;path.moveTo(quad[0],quad[1]);for(std::size_t i=1;i<4;++i)path.lineTo(quad[i*2],quad[i*2+1]);path.close();canvas.drawPath(path.detach(),paint);};
        for(const auto& quad:overlay.textSelection)draw(quad);
        if (overlay.textCaretVisible) {
            paint.setColor4f({0.05F,0.12F,0.2F,1},nullptr);draw(*overlay.textCaret);
        }
    }
    SkPaint guidePaint;
    guidePaint.setAntiAlias(true);
    guidePaint.setStyle(SkPaint::kStroke_Style);
    guidePaint.setStrokeWidth(1.0F);
    guidePaint.setColor(SkColorSetARGB(0xC7, 0x67, 0x61, 0xF8));
    for (const auto& guide : overlay.guides()) {
        canvas.drawLine(guide.start.x, guide.start.y, guide.end.x, guide.end.y,
                         guidePaint);
    }
    SkPaint attachmentPaint;
    attachmentPaint.setAntiAlias(true);
    for (const auto& point : overlay.attachmentPoints()) {
        if (!point.active) continue;
        const auto [x, y] = point.center;
        // Attachment controls are in logical screen pixels, independently of
        // the document zoom. Include the stroke in the 24 px diameter.
        constexpr float radius = 11.25F;
        attachmentPaint.setStyle(SkPaint::kFill_Style);
        attachmentPaint.setColor(point.hovered ? SkColorSetRGB(0x67, 0x61, 0xF8) : SK_ColorWHITE);
        canvas.drawCircle(x, y, radius, attachmentPaint);
        attachmentPaint.setStyle(SkPaint::kStroke_Style);
        attachmentPaint.setStrokeWidth(1.5F);
        attachmentPaint.setColor(SkColorSetRGB(0x67, 0x61, 0xF8));
        canvas.drawCircle(x, y, radius, attachmentPaint);
        attachmentPaint.setColor(point.hovered ? SK_ColorWHITE : SkColorSetRGB(0x67, 0x61, 0xF8));
        attachmentPaint.setStrokeWidth(2.0F);
        canvas.drawLine(x - 5.0F, y, x + 5.0F, y, attachmentPaint);
        canvas.drawLine(x, y - 5.0F, x, y + 5.0F, attachmentPaint);
    }
    if(overlay.connectorFeedbackVisible()){
        SkPaint p;p.setAntiAlias(true);p.setColor(SkColorSetRGB(0x67,0x61,0xF8));
        if(!overlay.connectorTargetOutline.empty()){
            const auto& points=overlay.connectorTargetOutline;
            SkPathBuilder path;path.moveTo(points.front().x,points.front().y);
            for(const auto& v:points)path.lineTo(v.x,v.y);
            path.close();p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(2.f);
            canvas.drawPath(path.detach(),p);
        }
        if(overlay.connectorTargetPorts) {
            for(const auto center:*overlay.connectorTargetPorts) {
                p.setStyle(SkPaint::kFill_Style);p.setColor(SK_ColorWHITE);
                canvas.drawCircle(center.x,center.y,3,p);
                p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(1.25f);p.setColor(SkColorSetRGB(0x99,0x96,0xE5));
                canvas.drawCircle(center.x,center.y,3,p);
            }
        }
        const auto grip=[&](ScreenPoint center,bool attached,float radius){
            p.setStyle(SkPaint::kFill_Style);p.setColor(SK_ColorWHITE);canvas.drawCircle(center.x,center.y,radius,p);
            p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(1.6f);p.setColor(SkColorSetRGB(0x67,0x61,0xF8));
            canvas.drawCircle(center.x,center.y,radius,p);
            if(attached){p.setStyle(SkPaint::kFill_Style);canvas.drawCircle(center.x,center.y,radius*.49f,p);}
        };
        if(overlay.connectorMiddleGrip)grip(*overlay.connectorMiddleGrip,false,4.5f);
        if(overlay.connectorTargetPort)grip(*overlay.connectorTargetPort,true,6);
        if(overlay.connectorGrips)for(const auto& handle:*overlay.connectorGrips)
            if(handle.visible)grip(handle.center,handle.attached,4.5f);
    }
    if (overlay.selectionOutline().visible) {
        SkPaint chrome;
        chrome.setAntiAlias(true);
        chrome.setStyle(SkPaint::kStroke_Style);
        chrome.setStrokeWidth(1.25F);
        chrome.setColor(kSelectionBlue);
        const auto& outline = overlay.selectionOutline();
        SkPathBuilder path;
        path.moveTo(outline.corners[0].x, outline.corners[0].y);
        path.lineTo(outline.corners[1].x, outline.corners[1].y);
        path.lineTo(outline.corners[2].x, outline.corners[2].y);
        path.lineTo(outline.corners[3].x, outline.corners[3].y);
        path.close();
        canvas.drawPath(path.detach(), chrome);
        // Four quiet corner grips; edge midpoint hit targets retain single-axis
        // resizing without adding more dots to the selection outline.
        for (const auto kind : {HandleKind::kTopLeft, HandleKind::kTopRight,
                                HandleKind::kBottomRight, HandleKind::kBottomLeft}) {
            const auto& handle = overlay.handle(kind);
            if (handle.kind == HandleKind::kNone) continue;
            const auto bounds = SkRect::MakeLTRB(
                handle.center.x - handle.visualRadius, handle.center.y - handle.visualRadius,
                handle.center.x + handle.visualRadius, handle.center.y + handle.visualRadius);
            SkPaint fill;
            fill.setAntiAlias(true);
            fill.setColor(SK_ColorWHITE);
            canvas.drawRoundRect(bounds, 2.0F, 2.0F, fill);
            canvas.drawRoundRect(bounds, 2.0F, 2.0F, chrome);
        }
    }
    canvas.restore();
}
}

BackendSubmissionResult SkiaRenderer::renderFrame(
    SkiaSurfaceProvider& provider, const FramePlan& plan,
    const EditingOverlay* selectionOverlay, const RenderPreparationBudget* preparation) {
    return renderCanonical(provider,plan,selectionOverlay,preparation,{});
}

namespace {
void drawTemporaryBounds(SkCanvas& canvas, const SurfaceMetrics& metrics,
                         const WorldToViewAffine& camera, const TemporaryBoundsList& bounds,
                         SkiaTextResources& textResources) {
    canvas.save();
    canvas.resetMatrix();
    canvas.scale(metrics.physicalWidth / metrics.logicalWidth,
                 metrics.physicalHeight / metrics.logicalHeight);
    canvas.clipRect(SkRect::MakeWH(metrics.logicalWidth, metrics.logicalHeight));
    const auto point = [&](double x, double y) {
        return SkPoint::Make(static_cast<float>(camera.a*x + camera.c*y + camera.tx),
                             static_cast<float>(camera.b*x + camera.d*y + camera.ty));
    };
    struct DisplayItem { const TemporaryBounds* value; SkPoint anchor; SkPath path; };
    std::vector<DisplayItem> display;
    display.reserve(bounds.size());
    std::vector<internal::TemporaryLayoutRect> tips;
    for (const auto& item : bounds) {
        const auto p0=point(item.left,item.top),p1=point(item.right,item.top);
        const auto p2=point(item.right,item.bottom),p3=point(item.left,item.bottom);
        if (!std::isfinite(p0.x()) || !std::isfinite(p0.y())) continue;
        SkPath path;
        if (item.contour && !item.cursor) {
            const auto& contour=*item.contour;
            SkPath local;
            if (contour.nativeOutline) local=contour.nativeOutline->path;
            else if (contour.ovalWidth>0 && contour.ovalHeight>0)
                local=SkPath::Oval(SkRect::MakeWH(static_cast<float>(contour.ovalWidth),static_cast<float>(contour.ovalHeight)));
            else local=internal::semanticPath(contour.path);
            const auto& t=contour.transform;
            const SkMatrix matrix=SkMatrix::MakeAll(
                static_cast<float>(camera.a*t.a+camera.c*t.b),static_cast<float>(camera.a*t.c+camera.c*t.d),static_cast<float>(camera.a*t.tx+camera.c*t.ty+camera.tx),
                static_cast<float>(camera.b*t.a+camera.d*t.b),static_cast<float>(camera.b*t.c+camera.d*t.d),static_cast<float>(camera.b*t.tx+camera.d*t.ty+camera.ty),0,0,1);
            path=local.makeTransform(matrix);
        } else {
            SkPathBuilder builder;
            if (item.cursor) {
                builder.moveTo(p0);builder.lineTo(p0.x()+5,p0.y()+17);
                builder.lineTo(p0.x()+8,p0.y()+11);builder.lineTo(p0.x()+14,p0.y()+9);builder.close();
                tips.push_back({p0.x()-3,p0.y()-3,p0.x()+18,p0.y()+21});
            } else {
                if (!std::isfinite(p1.x()) || !std::isfinite(p1.y()) || !std::isfinite(p2.x()) ||
                    !std::isfinite(p2.y()) || !std::isfinite(p3.x()) || !std::isfinite(p3.y())) continue;
                builder.moveTo(p0);builder.lineTo(p1);builder.lineTo(p2);builder.lineTo(p3);builder.close();
            }
            path=builder.detach();
        }
        if (!path.isFinite()) continue;
        display.push_back({&item,p0,std::move(path)});
    }
    // Paint wider lanes first. A narrow white separator keeps even identical
    // colors distinguishable. Clip the inside so the rings do not cover content.
    std::vector<const DisplayItem*> highlights;
    for (const auto& item : display) if (item.value->target) highlights.push_back(&item);
    std::stable_sort(highlights.begin(),highlights.end(),[](const auto* a,const auto* b){
        return a->value->lane>b->value->lane;
    });
    for (const auto* item : highlights) {
        SkPaint paint;paint.setAntiAlias(true);paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeJoin(SkPaint::kRound_Join);
        const float width=4.0F+6.0F*static_cast<float>(item->value->lane);
        canvas.save();canvas.clipPath(item->path,SkClipOp::kDifference,true);
        paint.setStrokeWidth(width+2);paint.setColor(SK_ColorWHITE);canvas.drawPath(item->path,paint);
        paint.setStrokeWidth(width);paint.setColor(0xff000000U|item->value->color);canvas.drawPath(item->path,paint);
        canvas.restore();
    }
    for (const auto& item : display) {
        if (item.value->target) continue;
        SkPaint paint;paint.setAntiAlias(true);paint.setColor(0xff000000U|item.value->color);
        paint.setStyle(SkPaint::kStroke_Style);paint.setStrokeWidth(2);
        if (item.value->cursor) {
            paint.setStyle(SkPaint::kFill_Style);canvas.drawPath(item.path,paint);
            paint.setStyle(SkPaint::kStroke_Style);paint.setColor(SK_ColorWHITE);paint.setStrokeWidth(1);
        }
        canvas.drawPath(item.path,paint);
    }
    std::vector<internal::TemporaryLabelRequest> requests;
    std::vector<const DisplayItem*> labelled;
    for (const auto& item : display) {
        const auto& label=item.value->label;
        if (!label || label->runs.empty()) continue;
        if (item.value->cursor && (item.anchor.x()<0 || item.anchor.y()<0 ||
            item.anchor.x()>metrics.logicalWidth || item.anchor.y()>metrics.logicalHeight)) continue;
        requests.push_back({item.anchor.x(),item.anchor.y(),
            std::clamp(label->localBounds.right+12.0F,std::min(12.0F,metrics.logicalWidth),metrics.logicalWidth),
            std::min(metrics.logicalHeight,std::max(18.0F,label->localBounds.bottom+4.0F)),item.value->cursor});
        labelled.push_back(&item);
    }
    const auto placements=internal::placeTemporaryLabels(requests,tips,metrics.logicalWidth,metrics.logicalHeight);
    for (std::size_t i=0;i<labelled.size();++i) {
        if (!placements[i]) continue;
        const auto& rect=*placements[i];const auto& item=*labelled[i];
        const auto box=SkRect::MakeLTRB(rect.left,rect.top,rect.right,rect.bottom);
        SkPaint background;background.setAntiAlias(true);background.setColor(SK_ColorWHITE);
        canvas.drawRoundRect(box,4,4,background);
        background.setStyle(SkPaint::kStroke_Style);background.setStrokeWidth(1);background.setColor(0xff000000U|item.value->color);
        canvas.drawRoundRect(box,4,4,background);
        canvas.save();canvas.clipRect(SkRect::MakeLTRB(rect.left+4,rect.top,std::max(rect.left+4,rect.right-4),rect.bottom));
        canvas.translate(rect.left+6,rect.top+2);textResources.draw(canvas,*item.value->label);canvas.restore();
    }
    canvas.restore();
}
} // namespace

BackendSubmissionResult SkiaRenderer::renderRetainedFrame(
    SkiaSurfaceProvider& provider, const std::shared_ptr<const FramePlan>& demand,
    const EditingOverlay* selectionOverlay, const RenderPreparationBudget* preparation, const CommittedErase* erase) {
    if (!demand) return BackendSubmissionResult::rejected("missing retained frame");
    return renderCanonical(provider,*demand,selectionOverlay,preparation,demand,erase);
}

BackendSubmissionResult SkiaRenderer::renderCanonical(
    SkiaSurfaceProvider& provider, const FramePlan& plan,
    const EditingOverlay* selectionOverlay, const RenderPreparationBudget* preparation,
    const std::shared_ptr<const FramePlan>& demand, const CommittedErase* erase) {
    G5_SCOPE(g5Render,g5::Tag::material,g5::Purpose::none);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
    ObservationCounters observationCounters{*this};
#endif
    G5_ROUTE(g5Route,g5::Route::canonical_prepared);
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::canonical_basis,true,plan.frame.viewId.value(),plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.camera.generation.value(),plan.frame.surfaceGeneration.value(),plan.frame.metricsGeneration.value(),resourceEpoch_,renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes);

    AXIOM_FRAME_TIMING_SCOPE(renderTiming,render);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    PostworkerRenderObservation postworkerObservation{*this,resourceBudget_};
#endif
    const auto& metrics=plan.frame.metrics;
    if(!std::isfinite(metrics.logicalWidth)||!std::isfinite(metrics.logicalHeight)||
       metrics.logicalWidth<=0||metrics.logicalHeight<=0||!metrics.physicalWidth||!metrics.physicalHeight)
        return BackendSubmissionResult::rejected("invalid frame surface metrics");
    AXIOM_FRAME_TIMING_SCOPE(acquireTiming,acquire);
    const auto acquired = provider.acquire();
    AXIOM_FRAME_TIMING_END(acquireTiming);
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return acquired.code == SkiaSurfaceAcquireCode::kUnavailable
            ? BackendSubmissionResult::retry(acquired.message)
            : BackendSubmissionResult::rejected(acquired.message);
    }
    if (acquired.frame.generation != plan.frame.surfaceGeneration.value()) {
        provider.release();
        return BackendSubmissionResult::rejected("stale Skia surface generation");
    }
    if(acquired.frame.surface->width()!=static_cast<int>(metrics.physicalWidth)||
       acquired.frame.surface->height()!=static_cast<int>(metrics.physicalHeight)){
        provider.release();return BackendSubmissionResult::rejected("frame target dimensions differ");
    }
    // These objects may release GPU surfaces. Select the owning provider's
    // context before dropping the previous disposable frame or polling leases.
    partialEraseFrame_.reset();transientDisplay_.reset();
    discardEraseOverview();
    if (overviewPreparation_ && !overviewPreparation_->sameScene(provider, plan, resourceEpoch_) &&
        !overviewPreparation_->possibleInkInsert(provider, plan.frame, plan.background, resourceEpoch_))
        overviewPreparation_.reset();
    pollGpuRetirements();
    if (plan.referenceDrawList.frame.surfaceGeneration != plan.frame.surfaceGeneration ||
        plan.referenceDrawList.frame.frameId != plan.frame.frameId ||
        plan.referenceDrawList.frame.sceneGeneration != plan.frame.sceneGeneration) {
        provider.release();
        return BackendSubmissionResult::rejected("inconsistent FramePlan identity");
    }
    // A long canonical draw may need hundreds of slices. Only the immutable
    // FramePlan itself (same address and shared owner) proves the traversal,
    // identities and masks identical. Keep checking the target on every call.
    const auto priorDemand = validatedDemand_.lock();
    const bool retained = preparation && demand && renderCacheOptions_.enabled;
    const bool reuse = retained && priorDemand == demand &&
        !priorDemand.owner_before(demand) && !demand.owner_before(priorDemand);
    if (!reuse) {
        validatedDemand_.reset();
        std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> uniqueSources;
        for(const auto& entry:plan.referenceDrawList.entries)
            if(entry.record.objectId.isZero()||!uniqueSources.insert(entry.record.objectId).second){
                provider.release();return BackendSubmissionResult::rejected("invalid or duplicated render source identity");
            }
        const auto validation=internal::validateReferencePlan(plan,validationService(),internal::HistoryValidationPolicy::kPublishedImmutable);
        if(validation.code!=BackendSubmissionCode::kAccepted){provider.release();return validation;}
        if (retained) validatedDemand_ = demand;
    }
    try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    }catch(const std::bad_alloc&){provider.release();return BackendSubmissionResult::retry("derived completion metadata unavailable");}
    auto* gpuContext=GrAsDirectContext(acquired.frame.surface->recordingContext());
    const auto targetInfo = provider.describe();
    internal::RenderExecutionScope execution(internal::ExecutionPurpose::kCanonical,plan,
        *acquired.frame.surface,&provider,resourceEpoch_,renderCacheOptions_.gpuCoverageCandidate,
        renderCacheOptions_.sharedMaxBytes,executionWork_,targetInfo.kind);
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
    if(internal::temporaryRetirementFault)internal::temporaryRetirementFault(*gpuRetirements_,resourceBudget_);
#endif
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,gpuContext,
        internal::GpuResourceRetirement::canonicalAllocations,internal::GpuResourceRetirement::canonicalReads,internal::validationPressure(validationProofs_,resourceBudget_));
    gpu.bindFrame(plan.frame,resourceEpoch_);
    if(execution.rejected()){provider.release();return BackendSubmissionResult::rejected("provider target kind does not match actual surface");}
    if(gpuContext&&(!gpu.ready()||gpuRetirements_->blocked())){
        const auto completion=provider.gpuCompletionService();
        const bool permanent=!completion||!completion->state()||completion->state()->abandoned.load()||gpuRetirements_->blocked();
        internal::ExecutionDecision unavailable;
        execution.unavailable(unavailable,permanent?internal::ExecutionReason::kMissingCompletion:internal::ExecutionReason::kAllocationDenied,permanent);
        provider.release();return permanent?BackendSubmissionResult::rejected("GPU completion service unavailable"):BackendSubmissionResult::retry("GPU completion metadata pending");
    }
    const bool cachedGpuSafe=!gpuContext||gpu.ready();
    internal::SkiaRenderCache* cache=nullptr;
    if(!cachedGpuSafe)clearRenderCache();
    if(cachedGpuSafe)try {
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if (!renderCache_) renderCache_=std::make_shared<internal::SkiaRenderCache>();
        if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
        if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
        preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
        if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
        eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setRetentionPool(sourceRetention_);(void)validationService();renderCache_->maskHistory=eraseQueries_;
        renderCache_->sourcePool=sourceRetention_;renderCache_->preparedGeometry=preparedGeometry_;renderCache_->validationProofs=validationProofs_;
        renderCache_->budget=resourceBudget_;
        renderCache_->options=renderCacheOptions_;
        AXIOM_FRAME_TIMING_SCOPE(beginTiming,cache_begin);
        renderCache_->begin(plan,&provider,*acquired.frame.surface,resourceEpoch_,
            selectionOverlay?selectionOverlay->selectedObject():foundation::ObjectId{},false,targetInfo.backend,
            retained ? demand : std::shared_ptr<const FramePlan>{});
        cache=renderCache_.get();execution.bindTargets(cache->executionTargets());
    } catch(const std::bad_alloc&) {clearRenderCache();}
    if(!cache&&renderCacheOptions_.enabled&&renderCacheOptions_.gpuCoverageCandidate&&gpuContext&&
       std::any_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[](const auto& e){const auto* c=std::get_if<CompactStrokeReferenceCommand>(&e.command);return c&&c->content.get().stroke.config.algorithmVersion==4;})){
        provider.release();return BackendSubmissionResult::retry("canonical prepared owner unavailable");
    }
    // An acquisition frame replays the exact body under the selection
    // chrome. The release can reuse that body if the paint inputs agree.
    const auto retainedAcquisition = cache && navigationCache_ && navigationCache_->usedForAcquisition &&
        navigationCache_->matchesScenePixels(provider, plan, *cache, resourceEpoch_)
        ? navigationCache_ : nullptr;
    // The group ledger has compared every surviving paint input and its
    // relative order. An adjacent identical opaque image adds no new pixels,
    // even when the ink above it is translucent. Issue a fresh presentation
    // and new selection chrome without rebuilding those thousands of strokes.
    const auto repeatedPlane = [&]() -> std::shared_ptr<NavigationCache> {
        if (!cache || !images_ || !navigationCache_ || !preparation || retainedAcquisition ||
            !cache->localDamage().repeatedImage ||
            navigationCache_->sceneCacheFrame != cache->frameSequence() - 1 ||
            navigationCache_->context != gpuContext || !navigationCache_->frame ||
            navigationCache_->frame->camera != plan.frame.camera ||
            navigationCache_->frame->sceneReadToken >= plan.frame.sceneReadToken ||
            !navigationCache_->valid.full(navigationCache_->worldBounds()) ||
            !navigationCache_->inkReplayBasis(provider, plan, *acquired.frame.surface->getCanvas(), resourceEpoch_) ||
            navigationCache_->inkIsolation != internal::requiresInkIsolation(plan)) return {};
        const auto image = images_->resolve(*cache->localDamage().repeatedImage);
        return image->state == ImageResourceState::kReady && image->opaque ? navigationCache_ : nullptr;
    }();
    const auto reusePlane = retainedAcquisition ? retainedAcquisition : repeatedPlane;
    // CPU streaming owns a completed canonical plane even without a Ganesh
    // recording context. Reclaim it only for a proven image-only transition.
    // The provider's last display stays intact until preparation completes.
    auto retired = std::move(retiredImagePlane_);
    auto& imageSource = retired ? retired : navigationCache_;
    if (!reusePlane && cache && preparation && !gpuContext && targetInfo.backend == RenderTargetBackend::kRaster &&
        imageSource && cache->localDamage().bounded && cache->localDamage().imageOnly) {
        const auto& damage = cache->localDamage();
        const auto& prior = *imageSource;
        if (prior.sharesRasterPixels(*acquired.frame.surface)) {
            // The snapshot aliases the actual destination. Release it before
            // the resident-crop path writes, avoiding a full copy on write.
            imageSource.reset();
        } else if (prior.prepared && prior.prepared->raster && damage.imageCount &&
            prior.sceneCacheFrame + 1 == cache->frameSequence() && prior.frame &&
            prior.frame->camera == plan.frame.camera &&
            (prior.frame->sceneReadToken < plan.frame.sceneReadToken ||
             (retired && prior.frame->sceneReadToken == plan.frame.sceneReadToken)) &&
            prior.valid.full(prior.worldBounds()) && prior.inkIsolation == internal::requiresInkIsolation(plan) &&
            prior.inkReplayBasis(provider, plan, *acquired.frame.surface->getCanvas(), resourceEpoch_)) {
            std::array<SkIRect, std::tuple_size_v<decltype(damage.imageBounds)>> rects;
            std::size_t count = 0;
            for (; count < damage.imageCount; ++count) {
                const auto rect = prior.inkClip(plan, damage.imageBounds[count]);
                if (!rect) break;
                rects[count] = *rect;
            }
            SkRegion region;
            if (count == damage.imageCount && region.setRects(rects.data(), int(count)) &&
                !region.contains(SkIRect::MakeWH(prior.image->width(), prior.image->height()))) {
                auto backing = prior.prepared->raster;
                imageSource.reset();
                // Reader aliases, including navigation fallback, prohibit a
                // write. In that case leave normal cold preparation in charge.
                (void)cache->resumeRasterPlane(plan, std::move(backing), region);
            }
        }
    }
    // A full canonical plane and its isolated scratch must fit while the
    // preceding image is still in use. Switch before optional crops consume
    // that headroom, even if the entry count has not reached its limit.
    const auto planeBytes=std::uint64_t(metrics.physicalWidth)*metrics.physicalHeight*4;
    const bool stageAppend=cache && preparation && gpuContext && resourceBudget_ &&
        !cache->stagedBodies() && planeBytes<=renderCacheOptions_.sharedMaxBytes/2 &&
        resourceBudget_->reserveAvailability(resources::ResourceClass::kCanonicalFrame,
            std::size_t(planeBytes*2),true)!=resources::ResourceBudgetManager::ReserveAvailability::kAvailable;
    const auto entryCount=plan.referenceDrawList.entries.size();
    const bool canReplay=cache&&preparation&&gpuContext&&renderCacheOptions_.enabled&&
        renderCacheOptions_.gpuCoverageCandidate&&!renderCacheOptions_.tileCandidate&&!reusePlane;
    const auto replaySource=canReplay&&
        (entryCount>renderCacheOptions_.maxEntries ||
         (navigationCache_ && (navigationCache_->capturedEntries==entryCount ||
          cache->firstRoundRepair(navigationCache_->sceneCacheFrame) ||
          ((stageAppend || cache->streamedInkAppend()) && cache->appendedTo(navigationCache_->sceneCacheFrame)))))?navigationCache_:nullptr;
    auto inkReplay=replaySource?replaySource->canonicalInkReplay(
        provider,plan,*acquired.frame.surface->getCanvas(),resourceEpoch_,*cache):std::nullopt;
    const bool localMask=inkReplay && inkReplay->localMask;
    const bool countChanged=canReplay && navigationCache_ && entryCount<=renderCacheOptions_.maxEntries &&
        navigationCache_->capturedEntries!=entryCount;
    // A count change is only a hint. Revalidate every ordered paint source
    // and mask before using a previous plane. Hold it across optional cache
    // reclamation because InkReplay borrows the image during preparation.
    std::shared_ptr<NavigationCache> historyPlane;
    if((localMask || countChanged) && entryCount && navigationFallback_ && navigationFallback_->sources &&
       navigationFallback_->sources->entries.size()==entryCount &&
       navigationFallback_->context==acquired.frame.surface->recordingContext()){
        const auto prior=navigationFallback_->canonicalInkReplay(
            provider,plan,*acquired.frame.surface->getCanvas(),resourceEpoch_,*cache);
        if(prior && prior->first==entryCount){
            historyPlane=navigationFallback_;
            inkReplay=prior;
        }
    }
    const bool dense=canReplay && navigationCache_ && entryCount>renderCacheOptions_.maxEntries &&
        entryCount<=internal::kMaxAppendWitnessEntries;
    const bool pop=dense && navigationCache_->capturedEntries==entryCount+1;
    if(dense && navigationFallback_ && navigationFallback_->context==acquired.frame.surface->recordingContext() &&
       (pop || (navigationCache_->capturedEntries+1==entryCount &&
                navigationFallback_->capturedEntries==entryCount))){
        if(auto prior=navigationFallback_->denseInkHistory(provider,plan,
                *acquired.frame.surface->getCanvas(),resourceEpoch_)){
            historyPlane=navigationFallback_;
            inkReplay=prior;
        }
    }
    if(stageAppend && replaySource && inkReplay && inkReplay->first && inkReplay->first<entryCount &&
       cache->appendedTo(replaySource->sceneCacheFrame) &&
       std::holds_alternative<CompactStrokeReferenceCommand>(plan.referenceDrawList.entries.back().command))
        cache->stageInkAppend(plan);
    AXIOM_PREPARED_TRACE(preparedTrace,preparedGeometry_,"canonical");
    internal::PreparationAllowance allowance(preparation?*preparation:RenderPreparationBudget{});
    if (cpuPendingOpportunity_ && cpuPendingOpportunity_->sharesCanonicalBudget)
        allowance.start = cpuPendingOpportunity_->start;
    // One optional display per immutable demand. Never complete a
    // canonical receipt or advance the working-set cursor with it.
    const auto feedbackSource = retained && !reuse && erase && erase->cuts &&
        entryCount > renderCacheOptions_.maxEntries ? (navigationCache_ ? navigationCache_ : eraseInkSource_) : nullptr;
    if (feedbackSource && !reusePlane &&
        (!selectionOverlay || feedbackBare(selectionOverlay)) &&
        feedbackSource->context == gpuContext &&
        feedbackSource->inkReplayBasis(provider, plan, *acquired.frame.surface->getCanvas(), resourceEpoch_,
                                       NavigationCache::ReplayMapping::SubpixelFeedback)) {
        bool drawn = false;
        try {
            drawn = feedbackSource->drawCommittedErase(*erase, plan,
                *acquired.frame.surface->getCanvas(), *this, gpu, allowance);
        } catch (const std::bad_alloc&) {
            // Optional feedback must not reject an accepted operation.
        }
        if (drawn && !execution.pending() && !execution.rejected()) {
            provider.release();
            if (!gpu.finish()) return BackendSubmissionResult::rejected("erase feedback GPU submission failed");
            const auto result = provider.present();
            if (result.code != BackendSubmissionCode::kAccepted) return result;
            return BackendSubmissionResult::retry("committed erase displayed, canonical working set pending");
        }
    }
    if(cache&&!reusePlane){
        const auto bodies=cache->prepareBodies(*acquired.frame.surface->getCanvas(),plan,allowance);
        AXIOM_IF_EVENT("nc_prepare role=canonical phase=bodies code=%u steps=%llu max_groups=%llu elapsed_us=%llu",unsigned(bodies),(unsigned long long)allowance.steps,(unsigned long long)allowance.limits.maxGroups,(unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-allowance.start).count());
        if(bodies!=internal::SkiaRenderCache::Preparation::kReady){
            provider.release();return bodies==internal::SkiaRenderCache::Preparation::kRejected?BackendSubmissionResult::rejected("canonical body cannot fit preparation capacity"):BackendSubmissionResult::retry("canonical body preparation pending");
        }
    }
    if(cache&&cache->stagedBodies()&&!reusePlane){
        // The provider owns the last successful display. This obsolete
        // disposable attempt is not an input to staged composition. Dropping
        // it before admission avoids a third full plane; its lease remains
        // charged until its real prior GPU epoch completes.
        transientDisplay_.reset();
#if !defined(AXIOM_DISABLE_SPARSE_ERASE_REPLAY)
        if (!inkReplay && retained && replaySource && targetInfo.backend == RenderTargetBackend::kWebGL2 &&
            entryCount > internal::kMaxAppendWitnessEntries && entryCount > renderCacheOptions_.maxEntries)
            inkReplay = replaySource->repairInkReplay(provider, demand, *acquired.frame.surface->getCanvas(),
                                                      resourceEpoch_, resourceBudget_);
#endif
        const auto staged=cache->prepareWorkingSet(*acquired.frame.surface->getCanvas(),plan,allowance,
            images_,&textResources_,false,nullptr,inkReplay?&*inkReplay:nullptr);
        if(staged!=internal::SkiaRenderCache::Preparation::kReady){
            provider.release();return staged==internal::SkiaRenderCache::Preparation::kRejected?BackendSubmissionResult::rejected("canonical working set cannot fit staging capacity"):BackendSubmissionResult::retry("canonical working set pending");
        }
    }
    if(preparation && cache&&!cache->stagedBodies()&&!reusePlane){
        auto* target=acquired.frame.surface->getCanvas();target->save();
        target->scale(metrics.physicalWidth/metrics.logicalWidth,metrics.physicalHeight/metrics.logicalHeight);
        const auto& clip=plan.referenceDrawList.viewportClip;
        target->clipRect(SkRect::MakeLTRB(clip.left,clip.top,clip.right,clip.bottom));
        auto prepared=internal::SkiaRenderCache::Preparation::kFallback;
        const auto beforePreparation=cache->work.rasterizedGroups;
        try{
            // Reclaim only after an actual optional-record admission failure.
            // The pending job owns a weak navigation reference, not this renderer.
            const auto navigation=std::weak_ptr<internal::SkiaNavigationTiles>(navigationTiles_);
            cache->reclaimRecorded=[navigation,budget=resourceBudget_,limit=renderCacheOptions_.maxBytes,frame=plan.frame,providerIdentity=&provider,resource=resourceEpoch_](std::size_t bytes){
                if(const auto tiles=navigation.lock())tiles->reclaimForExact(budget,limit,bytes,frame,providerIdentity,resource);
            };
            cache->reclaimPreparation=[this,navigation,frame=plan.frame,providerIdentity=&provider](std::size_t bytes){
                // Already-released scratch/frame bytes can cover this minimum.
                // Wait for their real completion before sacrificing feedback.
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                overviewPreparation_.reset();
                eraseInkSource_.reset();
                navigationFallback_.reset();
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                navigationCache_.reset();
                // Retiring the optional whole frame may itself be sufficient.
                // Keep useful navigation cells while that GPU read finishes.
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                if(const auto tiles=navigation.lock())tiles->reclaimForExact(resourceBudget_,
                    renderCacheOptions_.sharedMaxBytes,bytes,frame,providerIdentity,resourceEpoch_,true);
            };
            AXIOM_FRAME_TIMING_SCOPE(prepareTiming,cache_prepare);
            prepared=cache->prepare(*target,plan,*preparation,images_,&textResources_,&allowance,
                                    inkReplay?&*inkReplay:nullptr,
                                    navigationCache_ && navigationCache_->transform!=plan.referenceDrawList.worldToView);
            AXIOM_IF_EVENT("nc_prepare role=canonical phase=material code=%u steps=%llu max_groups=%llu elapsed_us=%llu",unsigned(prepared),(unsigned long long)allowance.steps,(unsigned long long)allowance.limits.maxGroups,(unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-allowance.start).count());
        }
        catch(const std::bad_alloc&){cache->clear();prepared=internal::SkiaRenderCache::Preparation::kResourcePending;}
        target->restore();
        rasterizations_+=cache->work.rasterizedGroups-beforePreparation;
        if(prepared==internal::SkiaRenderCache::Preparation::kRejected){
            provider.release();return BackendSubmissionResult::rejected("canonical work buffers exceed shared resource capacity");
        }
        if(prepared==internal::SkiaRenderCache::Preparation::kPending ||
           prepared==internal::SkiaRenderCache::Preparation::kResourcePending){
            provider.release();
            if(prepared==internal::SkiaRenderCache::Preparation::kResourcePending&&gpuRetirements_->blocked())return BackendSubmissionResult::rejected("unqualified abandoned GPU quota blocks canonical preparation");
            return execution.rejected()?BackendSubmissionResult::rejected("execution target rejected"):BackendSubmissionResult::retry("exact cache preparation pending");
        }
    }
    if(!renderCache_){cache=nullptr;execution.unbindTargets();}
    const auto beforeRaster=cache?cache->work.rasterizedGroups:0;
    AXIOM_FRAME_TIMING_SCOPE(sceneTiming,scene_draw);
    if(gpu.ready())gpu.touch();
    auto& sceneCanvas = *acquired.frame.surface->getCanvas();
    if (reusePlane && !(repeatedPlane && repeatedPlane->sharesRasterPixels(*acquired.frame.surface)))
        reusePlane->drawScenePixels(sceneCanvas);
    const auto result = (reusePlane || (cache && (preparation||cache->stagedBodies()) && cache->compositePreparedFrame(sceneCanvas)) ||
        (cache && preparation && navigationCache_ &&
         navigationCache_->replayLocalEdit(sceneCanvas,provider,plan,*cache,resourceEpoch_,images_,&textResources_)))
        ? BackendSubmissionResult::accepted() : internal::drawReferencePlanToSkCanvas(
        sceneCanvas, plan, images_, &textResources_,true,cache,nullptr,validationProofs_.get());
    AXIOM_FRAME_TIMING_END(sceneTiming);
    if(execution.pending()||execution.rejected()){
        provider.release();return execution.rejected()?BackendSubmissionResult::rejected("execution target rejected"):BackendSubmissionResult::retry("coverage target pending");
    }
    if(result.code==BackendSubmissionCode::kAccepted && !retainedAcquisition){
        eraseInkSource_.reset();
        AXIOM_FRAME_TIMING_SCOPE(snapshotTiming,navigation_snapshot);
        try {
            const auto bytes=std::uint64_t(metrics.physicalWidth)*metrics.physicalHeight*4;
            const bool fullViewport = plan.referenceDrawList.viewportClip ==
                foundation::WorldRect{0,0,metrics.logicalWidth,metrics.logicalHeight};
            if(cachedGpuSafe && resourceBudget_ && renderCacheOptions_.enabled && (!selectionOverlay || (!selectionOverlay->creationPreview() && !selectionOverlay->textCaret)) &&
               !plan.transparentBackground && (!hasBackgroundPattern(plan.background) || fullViewport)){
                const auto previous=navigationCache_;
                navigationCache_.reset();
                const auto shared = repeatedPlane ? repeatedPlane->prepared :
                    (preparation && cache ? cache->completedFrame() : nullptr);
                const auto reservation=!shared&&bytes<=renderCacheOptions_.maxBytes
                    ?resourceBudget_->reserve(resources::ResourceClass::kNavigation,bytes,true):std::optional<std::uint64_t>{};
                // This retained navigation snapshot is optional. Denial must
                // not throw out the already drawn canonical frame/receipt.
                // In particular,WASM consumers need an explicit branch here.
                if(shared||reservation){
                    resources::ResourceLease lease(resourceBudget_,reservation.value_or(0));
                    auto candidate=std::make_shared<NavigationCache>();candidate->lease=std::move(lease);candidate->prepared=shared;
                    candidate->context=acquired.frame.surface->recordingContext();
                    candidate->provider=&provider;candidate->image=shared?shared->image:acquired.frame.surface->makeImageSnapshot();
                    candidate->frame=std::make_unique<FrameState>(plan.frame);
                    candidate->transform=plan.referenceDrawList.worldToView;
                    candidate->background=plan.background;
                    candidate->valid.reset(candidate->worldBounds());
                    candidate->proofSemantic=plan.frame.sceneGeneration.value();candidate->proofScene=plan.frame.sceneReadToken.value();
                    candidate->resource=resourceEpoch_;candidate->isolate=plan.isolateEraseMasks;
                    candidate->inkIsolation=internal::requiresInkIsolation(plan);
                    candidate->capturedFullViewport=fullViewport;
                    candidate->inkPlaneColor=plan.colorMode;
                    if (cache) candidate->sceneCacheFrame = cache->frameSequence();
                    candidate->capturedEntries = plan.referenceDrawList.entries.size();
                    if(fullViewport)
                        candidate->sources=internal::NavigationSourceSnapshot::capture(
                            plan.referenceDrawList.entries,renderCacheOptions_,resourceBudget_,sourceRetention_,
                            std::max(renderCacheOptions_.maxEntries,internal::kMaxAppendWitnessEntries));
                    // Dense frames exceed the navigation witness limit. Never
                    // raise that limit or copy their traversal for feedback.
                    if (fullViewport && retained && cache && !candidate->sources &&
                        entryCount > internal::kMaxAppendWitnessEntries &&
                        (targetInfo.backend == RenderTargetBackend::kWebGL2 ||
                         targetInfo.backend == RenderTargetBackend::kD3D12 ||
                         (targetInfo.backend == RenderTargetBackend::kMetal &&
                          NavigationCache::independentInk(plan.referenceDrawList.entries)))) {
                        bool denied = false;
                        candidate->eraseSource = cache->pinEraseSource(plan, &denied);
                        if (denied && targetInfo.backend != RenderTargetBackend::kWebGL2) {
                            candidate->groupOwner = renderCache_;
                            candidate->groupSurface = acquired.frame.surface;
                            candidate->groupFrame = candidate->sceneCacheFrame;
                        }
                    }
                    // Keep one previous qualified plane for a resumed gesture.
                    // A narrow sharp zoom-in must not erase all wider coverage.
                    // These are existing admitted images, never another copy or pool.
                    std::shared_ptr<NavigationCache> fallback;
                    bool fallbackIsOverview = false;
                    const auto consider=[&](const std::shared_ptr<NavigationCache>& old){
                        if (!old || !old->valid.count || !old->sameTarget(&provider, plan.frame) ||
                            old->resource != resourceEpoch_ || old->background != candidate->background ||
                            old->isolate != candidate->isolate) return;
                        const bool matches = old->matches(&provider, plan.frame);
                        // Preserve an immutable overview for prefix validation across
                        // an edit. It cannot be drawn until the scene stamps match.
                        const bool overview = old->overviewPlan && !old->presentation.owner &&
                            (matches || !old->overviewCut) && old->valid.full(old->worldBounds());
                        if (!overview && ((!matches && !old->sources) || old->transform == candidate->transform ||
                            !old->worldBounds().intersects(candidate->worldBounds()))) return;
                        if (!fallback || (!fallbackIsOverview && (overview || old->worldArea()>fallback->worldArea()))) {
                            fallback=old;
                            fallbackIsOverview=overview;
                        }
                    };
                    if (pendingNavigation_ && pendingNavigation_->context == acquired.frame.surface->recordingContext() &&
                        pendingNavigation_->matches(&provider, plan.frame))
                        consider(pendingNavigation_);
                    consider(previous);consider(navigationFallback_);
                    // Reuse the existing slot only on a mask edit, removal
                    // or exact restoration. Pending GPU releases stay charged.
                    const bool removed=countChanged && previous && previous->capturedEntries>entryCount;
                    const bool grew=dense && previous && inkReplay && inkReplay->first &&
                        inkReplay->first==previous->capturedEntries && previous->capturedEntries<entryCount;
                    if(!fallback && (localMask || removed || historyPlane || grew || pop) && resourceBudget_ &&
                       previous && previous->sources && candidate->sources &&
                       // A deletion retains an already charged image. Optional
                       // crops may fill the pool until they retire. Keep the
                       // old image reclaimable in the existing fallback slot
                       // if the pool can hold both images, scratch and output.
                       ((removed && planeBytes<=renderCacheOptions_.sharedMaxBytes/4) ||
                        resourceBudget_->reserveAvailability(resources::ResourceClass::kCanonicalFrame,
                            std::size_t(2*planeBytes),true)!=resources::ResourceBudgetManager::ReserveAvailability::kUnavailable))
                        fallback=previous;
                    if (previous) previous->eraseTail.reset();
                    navigationFallback_=std::move(fallback);
                    navigationCache_=std::move(candidate);
                }
            }else{navigationCache_.reset();navigationFallback_.reset();}
        }catch(const std::bad_alloc&){navigationCache_.reset();navigationFallback_.reset();}
    }
    if (result.code == BackendSubmissionCode::kAccepted && selectionOverlay != nullptr) {
        G5_TARGET(acquired.frame.surface,true);
        auto* canvas = acquired.frame.surface->getCanvas();
        if (selectionOverlay->creationPreview()) {
            internal::drawTransientObjectToSkCanvas(*canvas, plan, *selectionOverlay->creationPreview(),selectionOverlay->creationRoute());
            internal::drawInkEntriesToSkCanvas(*canvas, plan, images_, &textResources_,cache);
        }
        internal::drawTransientChrome(*canvas, plan, *selectionOverlay);
    }
    if (result.code == BackendSubmissionCode::kAccepted && !temporaryBounds_.empty()) {
        drawTemporaryBounds(*acquired.frame.surface->getCanvas(), plan.frame.metrics,
                            plan.referenceDrawList.worldToView, temporaryBounds_,textResources_);
    }
    provider.release();
    if (result.code != BackendSubmissionCode::kAccepted) {clearRenderCache();return result;}
    if(!gpu.finish()){clearRenderCache();return BackendSubmissionResult::rejected("canonical GPU submission failed");}
    ++submissions_;
    rasterizations_+=cache?cache->work.rasterizedGroups-beforeRaster:1;
    AXIOM_FRAME_TIMING_SCOPE(presentTiming,provider_present);
    G5_SCOPE(g5Present,g5::Tag::provider,g5::Purpose::none);
    const auto presented=provider.present();
    G5_SCOPE_END(g5Present);
    G5_OBSERVE(g5::Kind::Submit,g5::Tag::provider,true,plan.frame.viewId.value(),plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.surfaceGeneration.value(),plan.frame.metricsGeneration.value(),static_cast<unsigned>(presented.code));
    AXIOM_FRAME_TIMING_END(presentTiming);
    if(presented.code!=BackendSubmissionCode::kAccepted)clearRenderCache();
    else {
        if (retainedAcquisition) {
            retainedAcquisition->sceneCacheFrame = cache->frameSequence();
            retainedAcquisition->usedForAcquisition = false;
        }
        pendingNavigation_.reset();feedbackMisses_.clear();feedbackMissMetadata_.reset();
    }
    return presented;
}

BackendSubmissionResult SkiaRenderer::renderNavigation(SkiaSurfaceProvider& provider,
    const CanonicalViewportTransform& camera,const FrameState& current,
    const EditingOverlay* selectionOverlay){
    G5_ROUTE(g5NavRoute,g5::Route::nav_unprepared);
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::navigation_basis,true,current.viewId.value(),current.sceneGeneration.value(),current.sceneReadToken.value(),current.surfaceGeneration.value(),current.metricsGeneration.value(),resourceEpoch_,g5::bits(camera.scale),g5::bits(camera.translationX),g5::bits(camera.translationY));

    const auto cache=navigationCache_;
    if(!cache || !cache->image || cache->provider!=&provider || !cache->frame || hasBackgroundPattern(cache->background) ||
       cache->frame->viewId!=current.viewId || cache->frame->sceneGeneration!=current.sceneGeneration ||
       cache->frame->sceneReadToken!=current.sceneReadToken || cache->frame->metrics!=current.metrics ||
       cache->frame->metricsGeneration!=current.metricsGeneration ||
       cache->frame->surfaceGeneration!=current.surfaceGeneration ||
       !std::isfinite(camera.scale)||camera.scale<=0 ||
       !std::isfinite(camera.translationX)||!std::isfinite(camera.translationY))
        return BackendSubmissionResult::retry("navigation source unavailable");
    const auto acquired=provider.acquire();
    if(acquired.code!=SkiaSurfaceAcquireCode::kAcquired || !acquired.frame.surface)
        return BackendSubmissionResult::retry("navigation target unavailable");
    if(acquired.frame.generation!=current.surfaceGeneration.value()){
        provider.release();return BackendSubmissionResult::rejected("stale navigation surface");
    }
    transientDisplay_.reset();
    pollGpuRetirements();
    if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,
        GrAsDirectContext(acquired.frame.surface->recordingContext()),resources::kPixelResourceClasses,
        resources::kPixelResourceClasses&~resources::resourceClassMask(resources::ResourceClass::kCanonicalFrame)&
        ~resources::resourceClassMask(resources::ResourceClass::kNavigation),internal::validationPressure(validationProofs_,resourceBudget_));
    gpu.bindFrame(current,resourceEpoch_);
    if(!gpu.ready()){provider.release();return BackendSubmissionResult::retry("navigation completion unavailable");}
    gpu.touch();
    const auto& old=cache->transform;
    if(old.a<=0 || old.d!=old.a || old.b!=0 || old.c!=0){
        provider.release();return BackendSubmissionResult::retry("navigation transform ineligible");
    }
    const float ratio=static_cast<float>(camera.scale/old.a);
    const float sx=current.metrics.physicalWidth/current.metrics.logicalWidth;
    const float sy=current.metrics.physicalHeight/current.metrics.logicalHeight;
    G5_TARGET(acquired.frame.surface,true);
    auto* canvas=acquired.frame.surface->getCanvas();
    canvas->save();canvas->resetMatrix();canvas->clear(backgroundColor(cache->background));
    canvas->translate(static_cast<SkScalar>((camera.translationX-ratio*old.tx)*sx),static_cast<SkScalar>((camera.translationY-ratio*old.ty)*sy));
    canvas->scale(ratio,ratio);
    if(cache->prepared)cache->prepared->markGpuUse();
    (void)cache->lease.markGpuUse();
    G5_ROUTE(g5Retained,g5::Route::nav_retained);
    G5_TARGET(acquired.frame.surface,true);
    canvas->drawImage(cache->image,0,0,SkSamplingOptions(SkFilterMode::kLinear));
    canvas->restore();
    if (!temporaryBounds_.empty())
        drawTemporaryBounds(*canvas,current.metrics,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY},temporaryBounds_,textResources_);
    if(selectionOverlay){
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        const auto started=std::chrono::steady_clock::now();
#endif
        internal::drawEditingOverlayToSkCanvas(*canvas,current.metrics,*selectionOverlay);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        if(navigationTiles_)navigationTiles_->work.overlayNanoseconds+=
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
#endif
    }
    provider.release();
    if(!gpu.finish())return BackendSubmissionResult::rejected("navigation GPU submission failed");
    return provider.present();
}
bool SkiaRenderer::canReuseNavigationBackdrop(const SkiaSurfaceProvider& provider,
        const FrameState& frame, const NavigationBackdrop& backdrop) const noexcept {
    const auto& cache = navigationCache_;
    return cache && !pendingNavigation_ && !cache->insertedInk && !cache->display &&
        cache->capturedFullViewport && cache->matches(&provider, frame) &&
        cache->frame->sceneGeneration == frame.sceneGeneration &&
        cache->frame->sceneReadToken == frame.sceneReadToken &&
        provider.generation() == frame.surfaceGeneration.value() && cache->resource == resourceEpoch_ &&
        !cache->isolate && cache->inkPlaneColor == backdrop.colorMode &&
        cache->background == backdrop.background && backdrop.background.color[3] == 1 &&
        !hasBackgroundPattern(backdrop.background) && cache->valid.full(cache->worldBounds());
}

BackendSubmissionResult SkiaRenderer::renderNavigation(SkiaSurfaceProvider& provider,
    const CanonicalViewportTransform& camera,const FrameState& current,const NavigationSourceQuery& query,bool allowPrewarm,
    const EditingOverlay* selectionOverlay,const NavigationBackgroundQuery& backgroundOnly,const FramePlan* currentComposition,
    bool prepareOnly, const FramePlan* frozenErasePreview, const TransientDisplayIdentity& identity,
    const foundation::WorldRect* frozenEraseWorldBounds, const NavigationBackdrop* backdrop){
    const auto navigationStarted=PC_NAV_NOW();
    G5_ROUTE(g5NavRoute,g5::Route::nav_unprepared);
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::navigation_basis,true,current.viewId.value(),current.sceneGeneration.value(),current.sceneReadToken.value(),current.surfaceGeneration.value(),current.metricsGeneration.value(),resourceEpoch_,g5::bits(camera.scale),g5::bits(camera.translationX),g5::bits(camera.translationY));

    // Navigation may discard a prior edit attempt and obsolete work buffers
    // before the tile renderer acquires its final target. Bind their actual
    // provider context for that preparation as well as for the later draw.
    const auto preparedTarget=provider.acquire();
    if(preparedTarget.code!=SkiaSurfaceAcquireCode::kAcquired||!preparedTarget.frame.surface)
        return BackendSubmissionResult::retry("navigation preparation target unavailable");
    if(preparedTarget.frame.generation!=current.surfaceGeneration.value()){
        provider.release();return BackendSubmissionResult::rejected("stale navigation preparation surface");
    }
    struct PreparationTargetRelease {
        SkiaSurfaceProvider& provider;bool active=true;
        ~PreparationTargetRelease(){if(active)provider.release();}
    } preparationTarget{provider};
    const auto overview = frozenErasePreview ? pendingOverview_ : navigationFallback_;
    const bool eraseOverview = overview && (!frozenErasePreview
        ? bool(overview->overviewCut)
        : feedbackBare(selectionOverlay) && overview->matches(&provider, frozenErasePreview->frame) &&
          overview->presentation.matches(identity) && overview->background == frozenErasePreview->background &&
          overview->isolate == frozenErasePreview->isolateEraseMasks &&
          !frozenErasePreview->transparentBackground && frozenErasePreview->frame.camera == current.camera);
    const bool qualifiedEraseOverview = !prepareOnly && !allowPrewarm && eraseOverview && currentComposition &&
        (!selectionOverlay || feedbackBare(selectionOverlay)) && currentComposition->frame == current &&
        overview->matches(&provider, current) && overview->resource == resourceEpoch_ &&
        overview->valid.full(overview->worldBounds()) && overview->background == currentComposition->background &&
        overview->isolate == currentComposition->isolateEraseMasks && !currentComposition->transparentBackground;
    // Canonical tiles cannot replace a cut that is still pending. Once the
    // Scene commits it, the overview can fill gaps behind sharper sources.
    if (frozenErasePreview && qualifiedEraseOverview) {
        provider.release();
        preparationTarget.active = false;
        if (!navigationTiles_) navigationTiles_ = std::make_shared<internal::SkiaNavigationTiles>();
        navigationTiles_->work.presented = false;
        if (presentNavigationPlane(provider, camera, current, backgroundOnly, overview))
            return BackendSubmissionResult::accepted();
        const auto again = provider.acquire();
        if (again.code != SkiaSurfaceAcquireCode::kAcquired || again.frame.surface != preparedTarget.frame.surface ||
            again.frame.generation != preparedTarget.frame.generation) {
            if (again.code == SkiaSurfaceAcquireCode::kAcquired) provider.release();
            return BackendSubmissionResult::retry("navigation overview target changed");
        }
        preparationTarget.active = true;
    }
    const auto feedback = frozenErasePreview ? pendingNavigation_ : nullptr;
    std::optional<foundation::WorldRect> eraseArea;
    if (frozenErasePreview) {
        // Canonical tiles carry the newly exposed world outside the cut.
        // The retained preview must prove every pixel inside the cut region.
        if (!currentComposition || !feedback || !feedback->display || !feedbackBare(selectionOverlay) ||
            !feedback->sameTarget(&provider, current) || feedback->context != preparedTarget.frame.surface->recordingContext() ||
            feedback->resource != resourceEpoch_ || feedback->proofSemantic != current.sceneGeneration.value() ||
            feedback->proofScene != current.sceneReadToken.value() ||
            !std::isfinite(camera.scale) || camera.scale <= 0 ||
            feedback->background != currentComposition->background || feedback->isolate != currentComposition->isolateEraseMasks ||
            frozenErasePreview->frame.sceneReadToken != current.sceneReadToken || frozenErasePreview->frame.sceneGeneration != current.sceneGeneration ||
            frozenErasePreview->frame.viewId != current.viewId || frozenErasePreview->frame.metricsGeneration != current.metricsGeneration ||
            frozenErasePreview->frame.surfaceGeneration != current.surfaceGeneration || frozenErasePreview->frame.metrics != current.metrics ||
            frozenErasePreview->background != feedback->background || frozenErasePreview->transparentBackground ||
            frozenErasePreview->isolateEraseMasks != feedback->isolate ||
            frozenErasePreview->referenceDrawList.viewportClip != currentComposition->referenceDrawList.viewportClip ||
            frozenErasePreview->referenceDrawList.worldToView != currentComposition->referenceDrawList.worldToView)
            return BackendSubmissionResult::retry("frozen erase navigation basis changed");
        const auto& metrics = current.metrics;
        const foundation::WorldRect visible{-camera.translationX / camera.scale, -camera.translationY / camera.scale,
            (metrics.logicalWidth-camera.translationX) / camera.scale,
            (metrics.logicalHeight-camera.translationY) / camera.scale};
        eraseArea = feedback->frozenEraseArea(*frozenErasePreview, identity, frozenEraseWorldBounds, visible);
        if (!eraseArea) return BackendSubmissionResult::retry("frozen erase pixels unproven");
    }
    const bool committedEraseOnTarget = !frozenErasePreview && pendingNavigation_ &&
        pendingNavigation_->context == preparedTarget.frame.surface->recordingContext() &&
        pendingNavigation_->resource == resourceEpoch_ && pendingNavigation_->matches(&provider, current);
    if(!frozenErasePreview&&!prepareOnly&&currentComposition&&pendingNavigation_&&
       !committedEraseOnTarget&&(!selectionOverlay||feedbackBare(selectionOverlay))){
        provider.release();preparationTarget.active=false;
        if(!navigationTiles_)navigationTiles_=std::make_shared<internal::SkiaNavigationTiles>();
        navigationTiles_->work.presented=false;
        if(presentPendingNavigation(provider,camera,current,backgroundOnly,*currentComposition,{},true))return BackendSubmissionResult::accepted();
        const auto again=provider.acquire();if(again.code!=SkiaSurfaceAcquireCode::kAcquired||again.frame.surface!=preparedTarget.frame.surface||again.frame.generation!=preparedTarget.frame.generation){if(again.code==SkiaSurfaceAcquireCode::kAcquired)provider.release();return BackendSubmissionResult::retry("navigation retained target changed");}
        preparationTarget.active=true;
    }
    transientDisplay_.reset();
    pollGpuRetirements();
    if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
        resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
    if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
        if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
        preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
    if(!navigationTiles_)navigationTiles_=std::make_shared<internal::SkiaNavigationTiles>();
    // Composition authority is a validated current plan, independent of cached
    // exact pixels. Unknown policy cannot authorize regional reuse.
    foundation::DocumentBackground background{};
    bool isolation=false;
    if (backdrop) {
        // Selection geometry is rebuilt for this camera and drawn after
        // composition. It never enters the retained canonical image.
        if (currentComposition || frozenErasePreview || prepareOnly ||
            (selectionOverlay && (selectionOverlay->creationPreview() || selectionOverlay->textCaret)) ||
            !canReuseNavigationBackdrop(provider, current, *backdrop) ||
            navigationCache_->context != preparedTarget.frame.surface->recordingContext())
            return BackendSubmissionResult::retry("navigation backdrop changed");
        background = backdrop->background;
    } else if(currentComposition){
        const auto& p=*currentComposition;
        if(p.frame!=current||provider.generation()!=current.surfaceGeneration.value()||
           internal::validateNavigationReferencePlan(p,validationService()).code!=BackendSubmissionCode::kAccepted||
           p.transparentBackground||
           p.background.color[3]!=1.0F||p.referenceDrawList.viewportClip!=foundation::WorldRect{0,0,current.metrics.logicalWidth,current.metrics.logicalHeight})
            return BackendSubmissionResult::retry("current navigation composition unproven");
        background=p.background;isolation=p.isolateEraseMasks;
        G5_OBSERVE(g5::Kind::Basis,g5::Tag::composition_proof,true,current.viewId.value(),current.sceneGeneration.value(),current.sceneReadToken.value(),current.camera.generation.value(),current.surfaceGeneration.value(),current.metricsGeneration.value(),resourceEpoch_,backgroundColor(background),isolation);
    }else if(navigationCache_&&navigationCache_->matches(&provider,current)){
        if(hasBackgroundPattern(navigationCache_->background))
            return BackendSubmissionResult::retry("navigation pattern requires a current frame plan");
        background=navigationCache_->background;isolation=navigationCache_->isolate;
    }
    const bool patterned=hasBackgroundPattern(background);
    const auto compatibleBackdrop=[&](const std::shared_ptr<NavigationCache>& cache){
        // A retained frame contains the pattern at its original zoom. A zoom
        // change uses transparent world tiles over the current background.
        return cache && cache->background==background && cache->isolate==isolation &&
            (!patterned || cache->transform.a==camera.scale);
    };
    // Keep same-demand exact work;discard only obsolete offscreen preparation.
    // Its leases still wait for actual GPU completion before becoming reusable.
    if(renderCache_)renderCache_->releaseIdleWorkBuffers(current,
        {camera.scale,0,0,camera.scale,camera.translationX,camera.translationY},&provider,resourceEpoch_);
    auto options=renderCacheOptions_;
    // Exposure work has a larger cooperative slice so a dense edge can
    // produce usable coverage. Source queries, GPU queues and publication
    // still obey their own caps.
    const auto translated = [&](const auto& old) {
        return old.a == camera.scale &&
               (old.tx != camera.translationX || old.ty != camera.translationY);
    };
    const bool provenComposition = currentComposition || backdrop;
    const bool exposingEdges = provenComposition && navigationCache_ && navigationCache_->sameTarget(&provider, current) &&
        (camera.scale < navigationCache_->transform.a || translated(navigationCache_->transform));
    // Metal's drawable submission is part of the scheduler's measured
    // display cost. Leave room to refine during pinch-in as well as pan/out.
    if (prepareOnly || exposingEdges || provider.describe().backend == RenderTargetBackend::kMetal)
        options.navigationMicroseconds = std::max<std::uint64_t>(8000, options.navigationMicroseconds);
    if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
    eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(options).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(options).exact:internal::maskResidencyPolicy(options).drawing);eraseQueries_->setRetentionPool(sourceRetention_);
    std::size_t maskSteps=0;
    const auto historiesReady=[&](std::span<const ReferenceTraversalEntry> entries){
        for(const auto& e:entries)if(!e.record.eraseMasks.empty()){
            if(maskSteps>=renderCacheOptions_.navigationMaxSteps||
               PC_NAV_NOW()-navigationStarted>=std::chrono::microseconds(options.navigationMicroseconds))return false;
            const auto history=eraseQueries_->requestNavigationHistory(e.record.eraseMasks,resourceBudget_,options.maskHistoryMaxBytes());
            if(!history)return false;
            if(history->ready)continue;
            ++maskSteps;
            if(eraseQueries_->advanceNavigationHistory(history)!=internal::EraseMaskPathCache::NavigationMaskStatus::kReady)return false;
        }
        return true;
    };
    internal::RetainedNavigationSource retained,fallback;
    const auto proofStart=navigationStarted;
    bool invalidQueryBinding=false;
    const auto revalidate=[&](const std::shared_ptr<NavigationCache>& cache){
        if(!compatibleBackdrop(cache)||!cache->sameTarget(&provider,current)||cache->resource!=resourceEpoch_)return;
        if(cache->matches(&provider,current))return;
        // FrameState-only compatibility callers still need a current plane.
        // New callers supply the independently validated current FramePlan.
        const auto basis=navigationCache_;
        if(!currentComposition&&(!basis||!basis->matches(&provider,current)))return;
        if(!cache->sources||cache->proofSemantic>current.sceneGeneration.value()||cache->proofScene>current.sceneReadToken.value()||
           !query||!options.navigationMaxQueries||
           PC_NAV_NOW()-proofStart>=std::chrono::microseconds(options.navigationMicroseconds))return;
        --options.navigationMaxQueries;++navigationTiles_->work.queries;++navigationTiles_->work.regionalPlaneQueries;
        try{
        std::vector<ReferenceTraversalEntry> entries;NavigationSourceDiagnostics diagnostics;
        const auto start=std::chrono::steady_clock::now();
        const bool queried=query(cache->worldBounds(),entries,diagnostics);
        navigationTiles_->work.queryNanoseconds+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
        const auto reject=[&]{++navigationTiles_->work.regionalPlaneRejects;};
        if(!queried||!diagnostics.sceneStamped||diagnostics.semanticGeneration!=current.sceneGeneration.value()||diagnostics.sceneRevision!=current.sceneReadToken.value()){invalidQueryBinding=true;reject();return;}
        ReferenceDrawList validation{.frame=current,.entries={},.canonicalBytes={},.digest={}};validation.viewportClip=current.viewportClip.isFiniteAndOrdered()?current.viewportClip:foundation::WorldRect{0,0,current.metrics.logicalWidth,current.metrics.logicalHeight};
        if(!historiesReady(entries)){reject();return;}
        validation.entries=entries;
        if(internal::validateNavigationReferencePlan(FramePlan{current,std::move(validation)},validationService()).code!=BackendSubmissionCode::kAccepted){reject();return;}
        const auto difference=internal::navigationPixelDamage(cache->sources->entries,entries,true);
        if(!difference){++navigationTiles_->work.regionalPlaneBodyRejects;reject();return;}
        auto regions=cache->valid;
        for(std::size_t i=0;i<difference->count;++i){
            const auto damage=internal::maskSamplingDamage(difference->areas[i],cache->density(),cache->worldBounds());
            if(!damage||!regions.subtract(*damage)){reject();return;}
        }
        auto sources=internal::NavigationSourceSnapshot::capture(
            entries,renderCacheOptions_,resourceBudget_,sourceRetention_,
            std::max(renderCacheOptions_.maxEntries,internal::kMaxAppendWitnessEntries));
        if(!sources){++navigationTiles_->work.regionalPlaneAdmissionRejects;reject();return;}
        cache->sources=std::move(sources);cache->valid=regions;cache->needsEditProof=false;
        cache->sceneCacheFrame=0; // Snapshot now proves only the remaining navigation regions.
        // Captured FrameState stays immutable. Only this derived region proof
        // advances; it never enters canonical presentation/receipt tracking.
        cache->proofSemantic=current.sceneGeneration.value();cache->proofScene=current.sceneReadToken.value();
        cache->backgroundProofRejected=false;++navigationTiles_->work.regionalPlaneProofs;
        }catch(const std::bad_alloc&){++navigationTiles_->work.regionalPlaneRejects;}
    };
    const bool committedErase = committedEraseOnTarget && compatibleBackdrop(pendingNavigation_);
    if (!committedErase) revalidate(navigationCache_);
    // The current complete plane has first claim on this opportunity's query
    // allowance. An optional older fallback must not consume the fourth strip
    // proof on every settled zoom-out before visible coverage is considered.
    if(!committedErase && (!provenComposition||!backgroundOnly||!compatibleBackdrop(navigationCache_)||
       !navigationCache_->matches(&provider,current)||!navigationCache_->valid.full(navigationCache_->worldBounds())))
        revalidate(navigationFallback_);
    // A rejected cross-Scene query cannot authorize new tiles under this
    // invocation either. Keep earlier prepared work private until a current
    // query binds it; a faster complete job must not bypass this admission.
    if(invalidQueryBinding)return BackendSubmissionResult::retry("navigation query binding unavailable");
    // A zoom into a region invalidated by an edit also exposes missing
    // pixels. Give it the same foreground slice used for newly uncovered
    // edges, so tile setup and presentation can both fit in an opportunity.
    if (navigationCache_ && navigationCache_->matches(&provider,current) &&
        camera.scale > navigationCache_->transform.a &&
        !navigationCache_->valid.full(navigationCache_->worldBounds()))
        options.navigationMicroseconds = std::max<std::uint64_t>(8000, options.navigationMicroseconds);
    const auto proofUs=std::chrono::duration_cast<std::chrono::microseconds>(PC_NAV_NOW()-proofStart).count();
    options.navigationMaxSteps=maskSteps>=options.navigationMaxSteps?0:options.navigationMaxSteps-maskSteps;
    options.navigationMicroseconds=proofUs>=std::int64_t(options.navigationMicroseconds)?0:options.navigationMicroseconds-proofUs;
    navigationTiles_->work.retainedValidRegions=0;
    bool mainInkReady = false;
    const auto bindRetained=[&](const std::shared_ptr<NavigationCache>& cache,internal::RetainedNavigationSource& retained){
      if(compatibleBackdrop(cache)&&cache->resource==resourceEpoch_&&cache->matches(&provider,current)&&
         (!cache->display||cache->context==preparedTarget.frame.surface->recordingContext())){
        const auto& old=cache->transform;
        const auto covered = cache->worldBounds();
        retained.bounds = covered;
        const bool canPatch = cache == navigationCache_ && currentComposition && !prepareOnly &&
            !frozenErasePreview && cache->insertedInk.has_value();
        if (canPatch) retained.completeWithInk = [&, cache](SkCanvas& target, internal::SkiaGpuLifetime& gpu) {
            try { mainInkReady = cache->prepareInkPatch(target, gpu, *currentComposition, resourceBudget_, options); }
            catch (const std::bad_alloc&) { mainInkReady = false; }
            return mainInkReady;
        };
        retained.regions={cache->valid.areas.data(),cache->valid.count};
        navigationTiles_->work.retainedValidRegions+=cache->valid.count;
        retained.translated = translated(old);
        retained.density=cache->density();
        const bool full = cache->valid.full(covered);
        // Runtime supplied the union of all Scene records. Its proof
        // applies only to the original immutable projection and stamp.
        const bool wholeDocument = full && cache->coversDocument &&
            cache->frame->sceneGeneration == current.sceneGeneration &&
            cache->frame->sceneReadToken == current.sceneReadToken;
        retained.wholeDocument = wholeDocument;
        if (canPatch || full) retained.extend=[&,cache,covered,full,wholeDocument]{
            if (!full && !mainInkReady) return false;
            if (wholeDocument) return true;
            const auto& metrics = current.metrics;
            const foundation::WorldRect visible{
                -camera.translationX / camera.scale, -camera.translationY / camera.scale,
                (metrics.logicalWidth - camera.translationX) / camera.scale,
                (metrics.logicalHeight - camera.translationY) / camera.scale};
            internal::NavigationRegions exposed;
            exposed.reset(visible);
            if (!visible.isFiniteAndOrdered() || !exposed.subtract(covered)) return false;
            if (!exposed.count) return true;
            if (!backgroundOnly || cache->backgroundProofRejected ||
                exposed.count > options.navigationMaxQueries) return false;
            const float gutter = 2 * std::max(metrics.logicalWidth / static_cast<float>(metrics.physicalWidth),
                                              metrics.logicalHeight / static_cast<float>(metrics.physicalHeight)) / camera.scale;
            for (std::size_t i = 0; i < exposed.count; ++i) {
                const auto& strip = exposed.areas[i];
                // Keep the filter gutter on the exposed side of every edge
                // where this strip meets the already proven retained plane.
                const foundation::WorldRect queryRegion{
                    strip.left >= covered.right ? std::max(covered.right, strip.left - gutter) : strip.left - gutter,
                    strip.top >= covered.bottom ? std::max(covered.bottom, strip.top - gutter) : strip.top - gutter,
                    strip.right <= covered.left ? std::min(covered.left, strip.right + gutter) : strip.right + gutter,
                    strip.bottom <= covered.top ? std::min(covered.top, strip.bottom + gutter) : strip.bottom + gutter};
                --options.navigationMaxQueries;
                ++navigationTiles_->work.queries;
                const auto started = std::chrono::steady_clock::now();
                const bool empty = backgroundOnly(queryRegion);
                navigationTiles_->work.queryNanoseconds += std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - started).count();
                if (!empty) {
                    cache->backgroundProofRejected = true;
                    return false;
                }
            }
            return true;
        };
        retained.draw=[cache,camera,current,patterned,canPatch,&mainInkReady](SkCanvas& canvas,const foundation::WorldRect& area){
            cache->drawNavigationPixels(canvas, camera, current.metrics, area, patterned, canPatch && mainInkReady);
        };
      }
    };
    bindRetained(committedErase ? pendingNavigation_ : navigationCache_,retained);
    bindRetained(navigationFallback_,fallback);
    const auto fallbackDisplay = fallback.draw ? navigationFallback_->display : nullptr;
    if(!retained.draw)retained=std::move(fallback);
    else if(fallback.draw)retained.fallback=&fallback;
    const auto eraseDisplay = feedback ? feedback->display : committedErase ? pendingNavigation_->display : nullptr;
    const auto drawOverlay=[&](SkCanvas& canvas, std::uint64_t gpuEpoch){
        if (fallbackDisplay) {
            (void)fallbackDisplay->pixels.markGpuUse();
            fallbackDisplay->epoch = gpuEpoch;
        }
        if (eraseDisplay) {
            (void)eraseDisplay->pixels.markGpuUse();
            eraseDisplay->epoch = gpuEpoch;
        }
        if (feedback) feedback->drawNavigationPixels(canvas, camera, current.metrics, *eraseArea, false, false);
        if (!temporaryBounds_.empty())
            drawTemporaryBounds(canvas,current.metrics,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY},temporaryBounds_,textResources_);
        if(selectionOverlay){
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            const auto started=std::chrono::steady_clock::now();
#endif
            internal::drawEditingOverlayToSkCanvas(canvas,current.metrics,*selectionOverlay);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            navigationTiles_->work.overlayNanoseconds+=
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
#endif
        }
    };
    try{
        if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
        AXIOM_PREPARED_TRACE(preparedTrace,preparedGeometry_,"navigation");
        provider.release();preparationTarget.active=false;
        (void)validationService();
        if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();eraseQueries_->setRetentionPool(sourceRetention_);
        // This invocation also replaces transient pixels. A new frame can
        // carry the same camera transform, so the tile demand alone cannot
        // decide whether the qualified composition needs to be presented.
        if (feedback) navigationTiles_->requestPresentation();
        const auto result=navigationTiles_->render(provider,camera,current,query,resourceEpoch_,options,
            resourceBudget_,allowPrewarm,retained.draw?&retained:nullptr,&textResources_,images_,drawOverlay,
            sourceRetention_,gpuRetirements_,preparedGeometry_,backgroundColor(background),validationProofs_,
            provenComposition,renderCache_?renderCache_->navigationBodies():nullptr,backgroundOnly,
            eraseQueries_,patterned?currentComposition:nullptr,prepareOnly);
        if (!frozenErasePreview && qualifiedEraseOverview && result.code != BackendSubmissionCode::kRejected &&
            !navigationTiles_->work.presented && !navigationTiles_->work.coverageComplete &&
            presentNavigationPlane(provider, camera, current, backgroundOnly, overview)) {
            // Continue preparing tiles even when the overview was sufficient
            // to keep this camera visible on its own.
            navigationTiles_->work.pending = true;
            return BackendSubmissionResult::accepted();
        }
        if(result.code==BackendSubmissionCode::kRejected)navigationTiles_.reset();
        return result;
    }catch(const std::bad_alloc&){return BackendSubmissionResult::retry("world navigation allocation failure");}
}
void SkiaRenderer::cancelNavigationWork() noexcept {if(navigationTiles_)navigationTiles_->cancelWork();}
NavigationWork SkiaRenderer::navigationWork() const noexcept {
    return navigationTiles_?navigationTiles_->work:NavigationWork{};
}
bool SkiaRenderer::setRenderCacheOptions(RenderCacheOptions options) {
    // An isolated executor still owns capacity in this budget. Never issue a
    // replacement manager while its permit could remain in use.
    if(!cpuGrants_.empty())return false;
    clearCompactCache();
    serviceCompactRetirements();
    if (compactReleasePending()) return false;
    // Reconfiguration starts a new budget. An old material plane can still be
    // charged to a finished callback or a held epoch after its owner is gone.
    pollGpuRetirements();
    if (resourceBudget_ &&
        (resourceBudget_->snapshot(resources::ResourceClass::kRaster).pendingRelease ||
         resourceBudget_->snapshot(resources::ResourceClass::kScratch).pendingRelease)) return false;
    feedbackMisses_.clear();feedbackMissMetadata_.reset();localSelection_.clear();localExact_.reset();cpuPathHandoffs_.clear();eraseQueries_.reset();clearRenderCache();if(resourceBudget_)resourceBudget_->close();gpuRetirements_.reset();resourceBudget_.reset();sourceRetention_.reset();preparedGeometry_.reset();renderCacheOptions_=options;
    return true;
}
void SkiaRenderer::invalidateImages(std::span<const foundation::ObjectId> ids) noexcept {
    if (renderCache_ && renderCache_->invalidateImages(ids) && navigationCache_ &&
        navigationCache_->prepared && navigationCache_->prepared->raster)
        retiredImagePlane_ = std::move(navigationCache_);
    if (navigationTiles_) navigationTiles_->invalidateImages(ids);
    const auto invalidate = [&](auto& plane) {
        if (!plane) return;
        const auto sources = plane->eraseBasis();
        // Partial feedback and planes without complete source evidence cannot
        // justify reuse after publication of an existing image.
        if (sources.size() != plane->capturedEntries || plane->presentation.owner ||
            std::any_of(sources.begin(), sources.end(), [&](const auto& e) {
                const auto* image = std::get_if<ImageReferenceCommand>(&e.command);
                return image && std::find(ids.begin(), ids.end(), image->content.get().resource_id.value) != ids.end();
            }))
            plane.reset();
    };
    invalidate(navigationCache_);
    invalidate(navigationFallback_);
    invalidate(pendingOverview_);
    invalidate(pendingNavigation_);
    invalidate(eraseInkSource_);
    validatedDemand_.reset();
    overviewPreparation_.reset();
    partialEraseFrame_.reset();
    transientDisplay_.reset();
    discardEraseOverview();
}

void SkiaRenderer::refreshImageAndFontResources() noexcept {
    refreshImageAndFontResources(nullptr);
}
void SkiaRenderer::refreshImageAndFontResources(const FrameState* presented) noexcept {
    // Adding an image invalidates all resource-dependent pixels. The last
    // presented dense ink-only frame has no external image/font inputs.
    // Transfer its existing leases, without allocating or promoting it to
    // a valid navigation plane in the new epoch.
    auto ink = std::move(eraseInkSource_);
    if (ink && (ink->eraseSource || ink->inkGroups)) {
        // A borrowed source is useful only while those exact pixels remain
        // displayed. A partial paper, unlike the ink, can contain resources.
        ink->underlay = {};
        if (!presented || !ink->frame || *ink->frame != *presented) ink.reset();
    }
    if (navigationCache_ && navigationCache_->sceneCacheFrame &&
        navigationCache_->capturedEntries > renderCacheOptions_.maxEntries &&
        !navigationCache_->eraseTail && !navigationCache_->eraseBackdrop.ready &&
        !navigationCache_->eraseBackdrop.building) {
        try {
            if ((navigationCache_->sources && NavigationCache::independentInk(navigationCache_->sources->entries)) ||
                navigationCache_->presentedInk(presented, resourceEpoch_) ||
                navigationCache_->takeDisplayedGroups(presented, *this))
                ink = std::move(navigationCache_);
        } catch (const std::bad_alloc&) {}
    }
    invalidatePresentationResources();
    // Previously mandatory records now serve disposable feedback. Recheck
    // optional capacity after dropping all other invalidated allocations.
    if (ink && ink->inkGroups && !ink->inkGroups->admit(resourceBudget_)) ink.reset();
    if (ink) ink->resource = resourceEpoch_;
    eraseInkSource_ = std::move(ink);
}

void SkiaRenderer::clearRenderCache() noexcept {
    retiredImagePlane_.reset();
    ++executionWork_.fullClears;
    eraseInkSource_.reset();
    validatedDemand_.reset();
    overviewPreparation_.reset();
    discardEraseOverview();
    if(validationProofs_)validationProofs_->clear();feedbackMisses_.clear();feedbackMissMetadata_.reset();localSelection_.clear();if(!cpuPendingPreparation_)localExact_.reset();if(gpuRetirements_)gpuRetirements_->invalidateDisplays();if(!preserveWorldPreparation_&&!cpuPendingPreparation_)eraseQueries_.reset();partialEraseFrame_.reset();transientDisplay_.reset();pendingNavigation_.reset();navigationTiles_.reset();navigationCache_.reset();navigationFallback_.reset();if(renderCache_)renderCache_->clear();if(preparedGeometry_&&!preserveWorldPreparation_)preparedGeometry_->clear();}
void SkiaRenderer::clearCpuLocalSelection()noexcept{localSelection_.clear();}
bool SkiaRenderer::cpuLocalSelectionPending()const noexcept{return !localSelection_.empty();}
SkiaRenderer::ExactQueryCohort::ExactQueryCohort(std::shared_ptr<internal::EraseMaskPathCache> owner,std::function<void()> pressure)noexcept:owner_(std::move(owner)){if(owner_)owner_->beginCohort(std::move(pressure));}
SkiaRenderer::ExactQueryCohort::~ExactQueryCohort(){if(owner_)owner_->endCohort();}
SkiaRenderer::ExactQueryCohort SkiaRenderer::exactQueryCohort(bool active)const noexcept{
    if(!active)return ExactQueryCohort({});
    if(renderCacheOptions_.enabled&&!eraseQueries_)try{eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();}catch(const std::bad_alloc&){}
    const auto cache=std::weak_ptr<internal::SkiaRenderCache>(renderCache_);
    try{return ExactQueryCohort(eraseQueries_,[cache]{if(const auto owner=cache.lock())owner->retireIdleHistoryPreparation();});}
    catch(const std::bad_alloc&){return ExactQueryCohort(eraseQueries_);}
}
void SkiaRenderer::discardEraseQueryPreparation()noexcept{if(eraseQueries_)eraseQueries_->discardQueryPrefixes();}
std::uint64_t SkiaRenderer::reserveCpuWorkerGrant(std::uint64_t executor,std::size_t bytes)noexcept{
    if(!executor||!bytes||bytes>RenderCacheOptions::maxWorkerGrantBytes||nextCpuGrant_==UINT64_MAX||
       cpuGrants_.size()>=renderCacheOptions_.workerGrantLimit())return 0;
    try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        auto token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);
        if(!token&&validationProofs_){validationProofs_->reclaimFor(resourceBudget_);token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);}
        if(!token){
            // Real denial: release only reconstructible derived sources. GPU
            // leases stay charged until their existing completion callbacks.
            if(renderCache_)renderCache_->releaseMaterialSources();
            overviewPreparation_.reset();
            eraseInkSource_.reset();navigationFallback_.reset();navigationCache_.reset();
            if(preparedGeometry_)while(preparedGeometry_->reclaimUnused()){}
            if(gpuRetirements_)gpuRetirements_->service();
            token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);
        }
        if(!token)return 0;
        resources::ResourceLease lease(resourceBudget_,*token);
        static std::atomic<std::uint64_t> serial{0};
        auto previous=serial.load();do{if(previous==UINT64_MAX)return 0;}while(!serial.compare_exchange_weak(previous,previous+1));
        const auto id=previous+1;nextCpuGrant_=id;
        cpuGrants_.emplace(id,CpuGrant{executor,std::move(lease),bytes});return id;
    }catch(...){return 0;}
}
bool SkiaRenderer::releaseCpuWorkerGrant(std::uint64_t executor,std::uint64_t token)noexcept{
    const auto it=cpuGrants_.find(token);if(it==cpuGrants_.end()||it->second.executor!=executor)return false;cpuGrants_.erase(it);return true;
}
std::size_t SkiaRenderer::cpuWorkerGrantBytes()const noexcept{std::size_t bytes=0;for(const auto& entry:cpuGrants_)bytes+=entry.second.bytes;return bytes;}
SelectionGeometryHit SkiaRenderer::intersectEraseGeometry(const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& geometry)const noexcept{
    if(!renderCacheOptions_.enabled)return canvas::render::intersectEraseGeometry(record,geometry);
    try{
        // Exact Up may precede any surface paint after restore. Admit derived
        // query state in this same renderer owner rather than repeatedly using
        // the uncached full-history evaluator until a render happens to run.
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
        if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
        preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
        if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
        eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setRetentionPool(sourceRetention_);(void)validationService();
        const auto capacity=renderCacheOptions_.maskHistoryMaxBytes();
        return eraseQueries_->query(record,geometry,resourceBudget_,capacity,preparedGeometry_.get(),&renderCacheOptions_);
    }catch(const std::bad_alloc&){return canvas::render::intersectEraseGeometry(record,geometry);}
}
void SkiaRenderer::beginCpuPendingOpportunity(bool hasPendingWork) noexcept {
    if (cpuPendingPreparation_)
        cpuPendingOpportunity_ = CpuPendingOpportunity{std::chrono::steady_clock::now(), hasPendingWork};
}
std::vector<std::uint8_t> SkiaRenderer::encodeCpuPendingRequest(
 const semantic::EraseMaskGeometry& geometry,const std::array<std::uint64_t,8>& identity)const{
 internal::CpuRequest request;request.identity.words=identity;request.geometry=geometry;
 return internal::cpuEncodeRequest(request);
}
std::optional<resources::ResourceLease> SkiaRenderer::reserveCpuPendingMetadata(std::size_t bytes)noexcept{
 try{
  if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
      resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
  auto token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);
  if(!token&&validationProofs_){
   validationProofs_->reclaimFor(resourceBudget_);
   token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);
  }
  if(!token)return {};
  return resources::ResourceLease(resourceBudget_,*token);
 }catch(...){return {};}
}
void SkiaRenderer::setCpuPendingPreparation(bool value)noexcept{
 cpuPendingPreparation_=value;
 if(!value)cpuPendingOpportunity_.reset();
 if(eraseQueries_){eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(value?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);}
}
SkiaRenderer::CpuPathPin SkiaRenderer::lookupCpuPendingPath(const semantic::EraseMaskGeometry& g)const noexcept{
 return eraseQueries_?eraseQueries_->lookup(g):CpuPathPin{};
}
SkiaRenderer::CpuDecisionPin SkiaRenderer::requestCpuLocalExact(const RuntimeSceneRecord& r,const semantic::EraseMaskGeometry& g)const{
 if(!resourceBudget_)return {};
 if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
 if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
 preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
 if(!localExact_)localExact_=std::make_shared<internal::LocalExactCache>();
 (void)validationService();
 auto index=localExact_->request(g,resourceBudget_,renderCacheOptions_.maxEntryBytes);if(!index)return {};
 return std::make_shared<internal::LocalExactJob>(r,std::move(index),*localExact_,*preparedGeometry_,renderCacheOptions_,resourceBudget_);
}
internal::LocalExactStatus SkiaRenderer::advanceCpuLocalExact(const CpuDecisionPin& p)const{
 if(!p)return internal::LocalExactStatus::kPending;
 internal::PreparationAllowance allowance;
 if(cpuPendingOpportunity_)allowance.start=cpuPendingOpportunity_->start;
 const auto status=p->advance(allowance);
 if(status==internal::LocalExactStatus::kMiss&&feedbackMisses_.size()<64&&std::find(feedbackMisses_.begin(),feedbackMisses_.end(),p)==feedbackMisses_.end()){
  if(!feedbackMissMetadata_)feedbackMissMetadata_=const_cast<SkiaRenderer*>(this)->reserveCpuPendingMetadata(64*sizeof(CpuDecisionPin)+256);
  if(feedbackMissMetadata_)feedbackMisses_.push_back(p);
 }
 return status;
}
std::vector<std::uint8_t> SkiaRenderer::encodeCpuLocalExact(const CpuDecisionPin& p,const std::array<std::uint64_t,8>& token)const{return p?p->encode(token):std::vector<std::uint8_t>{};}
bool SkiaRenderer::importCpuLocalExact(const CpuDecisionPin& p,std::span<const std::uint8_t> bytes,const std::array<std::uint64_t,8>& token,bool* pending)const{return p&&p->import(bytes,token,pending);}
std::vector<std::uint8_t> SkiaRenderer::encodeCpuPendingContinuation(
 const semantic::EraseMaskGeometry& geometry,const std::array<std::uint64_t,8>& identity,
 const semantic::EraseMaskGeometry& witness,const CpuPathPin& opaque,std::size_t* prefix)const{
 internal::CpuRequest request;request.identity.words=identity;request.geometry=geometry;
 const auto pin=std::static_pointer_cast<const internal::EraseMaskPathCache::Entry>(opaque);
 const auto* full=std::get_if<semantic::SweptCircleMask>(&geometry);
 const auto* prior=std::get_if<semantic::SweptCircleMask>(&witness);
 if(pin&&internal::EraseMaskPathCache::readyMatches(pin,witness)&&full&&prior&&
    prior->segments.size()<=full->segments.size()&&std::equal(prior->segments.begin(),prior->segments.end(),full->segments.begin())){
  request.prefixWitness=witness;request.prefixCount=prior->segments.size();request.prefixPath=internal::EraseMaskPathCache::readyPath(pin);
  auto bytes=internal::cpuEncodeRequest(request);
  if(!bytes.empty()){if(prefix)*prefix=request.prefixCount;return bytes;}
 }
 if(prefix)*prefix=0;request.prefixWitness.reset();request.prefixCount=0;request.prefixPath=SkPath{};
 return internal::cpuEncodeRequest(request);
}
SkiaRenderer::CpuPathPin SkiaRenderer::importCpuPendingPath(
 const semantic::EraseMaskGeometry& geometry,std::span<const std::uint8_t> bytes,
 const std::array<std::uint64_t,8>& identity,bool* resourcePending)const noexcept{
 if(resourcePending)*resourcePending=false;
 try{
  if(bytes.size()<internal::cpuHeaderSize||bytes.size()>internal::cpuOutputLimit)return {};
  const auto word32=[&](std::size_t p){std::uint32_t n=0;for(unsigned i=0;i<4;++i)n|=std::uint32_t(bytes[p+i])<<(8*i);return n;};
  const auto word64=[&](std::size_t p){std::uint64_t n=0;for(unsigned i=0;i<8;++i)n|=std::uint64_t(bytes[p+i])<<(8*i);return n;};
  if(word32(0)!=0x31525043||word32(4)!=1||word32(96)!=bytes.size()-128||word32(100)!=2)return {};
  const auto build=internal::cpuKernelId();if(!std::equal(build.begin(),build.end(),bytes.begin()+16))return {};
  for(unsigned i=0;i<8;++i)if(word64(32+i*8)!=identity[i])return {};
  for(unsigned i=104;i<128;++i)if(bytes[i])return {};
  if(!resourceBudget_)return {};
  // Precharge the entire allowed import footprint BEFORE the decoder can
  // allocate. Worker heap custody does not cover the main module's heap.
  constexpr std::size_t importLimit=8U*1024U*1024U;
  auto token=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kRecorded,importLimit,true,0);
  if(!token){if(resourcePending)*resourcePending=true;return {};}
  resources::ResourceLease pin(resourceBudget_,*token);
  auto path=internal::cpuDecodePath(bytes.subspan(128));if(!path)return {};
  const auto footprint=path->approximateBytesUsed()+4096;
  if(footprint>importLimit)return {};
  if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
  if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
  preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
  if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
  eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setRetentionPool(sourceRetention_);(void)validationService();
  eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);
  return eraseQueries_->publishFinished(geometry,*path,resourceBudget_,renderCacheOptions_.maskHistoryMaxBytes());
 }catch(...){return {};}
}
SelectionGeometryHit SkiaRenderer::confirmCpuPendingErase(const RuntimeSceneRecord& record,
 const semantic::EraseMaskGeometry& geometry,const CpuPathPin& pin)const noexcept{
 try{
  if(!pin||!eraseQueries_||!resourceBudget_)return SelectionGeometryHit::kInvalid;
  // All live history paths mustbe ready BEFORE the originalexact evaluator.
  // These strongpins survive temporaryallocations/evictions duringthis call.
  if(record.eraseMasks.size()>512)return SelectionGeometryHit::kInvalid;
  auto metadataToken=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kScratch,4096+record.eraseMasks.size()*sizeof(CpuPathPin));
  if(!metadataToken)return SelectionGeometryHit::kInvalid;
  resources::ResourceLease metadata(resourceBudget_,*metadataToken);
  std::vector<CpuPathPin> history;history.reserve(record.eraseMasks.size());
  for(const auto& mask:record.eraseMasks){auto p=lookupCpuPendingPath(mask.geometry);if(!p)return SelectionGeometryHit::kInvalid;history.push_back(std::move(p));}
  const auto entry=std::static_pointer_cast<const internal::EraseMaskPathCache::Entry>(pin);
  if(!internal::EraseMaskPathCache::readyMatches(entry,geometry))return SelectionGeometryHit::kInvalid;
  return eraseQueries_->query(record,geometry,resourceBudget_,renderCacheOptions_.maskHistoryMaxBytes(),preparedGeometry_.get(),&renderCacheOptions_,&internal::EraseMaskPathCache::readyPath(entry),true);
 }catch(...){return SelectionGeometryHit::kInvalid;}
}
SelectionGeometryHit SkiaRenderer::intersectCpuPendingErase(const RuntimeSceneRecord& record,
 const semantic::EraseMaskGeometry& geometry,std::span<const std::uint8_t> bytes,
 const std::array<std::uint64_t,8>& identity)const noexcept{
 const auto pin=importCpuPendingPath(geometry,bytes,identity);
 return confirmCpuPendingErase(record,geometry,pin);
}
bool SkiaRenderer::retainCpuPendingHandoff(std::uint64_t serial,const std::vector<CpuPathPin>& pins)noexcept{
 try{
  if(!serial||!resourceBudget_||cpuPathHandoffs_.size()>=128)return false;
  const auto bytes=sizeof(CpuPathHandoff)+256+pins.size()*sizeof(CpuPathPin);
  auto token=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kRecorded,bytes);if(!token)return false;
  CpuPathHandoff h;h.metadata=resources::ResourceLease(resourceBudget_,*token);h.pins=pins;
  cpuPathHandoffs_.insert_or_assign(serial,std::move(h));return true;
 }catch(...){return false;}
}
void SkiaRenderer::retireCpuPendingHandoff(std::uint64_t serial)noexcept{cpuPathHandoffs_.erase(serial);}
void SkiaRenderer::retireAllCpuPendingHandoffs()noexcept{cpuPathHandoffs_.clear();}
// Match point selection's raster query, but test the actual footprint of the
// eraser. A texture brush's bounds include transparent pixels and old cuts.
SelectionGeometryHit internal::materialEraseHit(
    const RuntimeSceneRecord& record, foundation::WorldPoint point, double radius,
    const semantic::Transform2D& grid) noexcept {
    using Hit = SelectionGeometryHit;
    try {
        const auto x = point.x * grid.a + grid.tx, y = point.y * grid.d + grid.ty;
        const auto rx = radius * grid.a, ry = radius * grid.d;
        if (!(rx > 0 && ry > 0 && grid.b == 0 && grid.c == 0 &&
              std::isfinite(x) && std::isfinite(y) && std::isfinite(rx) && std::isfinite(ry)))
            return Hit::kInvalid;

        const auto& b = record.worldBounds;
        constexpr int extent = 48, margin = 2;
        const auto left = std::floor(std::max(x - rx, b.left * grid.a + grid.tx - margin));
        const auto top = std::floor(std::max(y - ry, b.top * grid.d + grid.ty - margin));
        const auto width = std::ceil(std::min(x + rx, b.right * grid.a + grid.tx + margin)) - left;
        const auto height = std::ceil(std::min(y + ry, b.bottom * grid.d + grid.ty + margin)) - top;
        if (width <= 0 || height <= 0) return Hit::kMiss;
        if (!(width <= INT_MAX && height <= INT_MAX)) return Hit::kInvalid;

        const auto t = scene::composeTransform(grid, record.transform);
        const auto matrix = SkMatrix::MakeAll(SkScalar(t.a), SkScalar(t.c), SkScalar(t.tx),
                                              SkScalar(t.b), SkScalar(t.d), SkScalar(t.ty), 0, 0, 1);
        if (!matrix.isFinite()) return Hit::kInvalid;

        // Reject only disjoint drawPressureMaterialCoverage segment bounds.
        // Intersecting bounds alone never prove a hit.
        const auto& stroke = std::get<semantic::CompactStrokeContent>(record.content.get()).stroke;
        const auto clip = SkRect::MakeXYWH(float(left), float(top), float(width), float(height))
                              .makeOutset(margin, margin);
        bool possible = false;
        double probeX = x, probeY = y;
        for (std::size_t i = 0; i < stroke.knots.size(); ++i) {
            const auto& a = stroke.knots[i ? i - 1 : 0];
            const auto& z = stroke.knots[i];
            const auto r = std::max(ink::compactRadius(stroke.config, a.pressure),
                                    ink::compactRadius(stroke.config, z.pressure));
            const auto box = SkRect::MakeLTRB(float(std::min(a.x, z.x) - r), float(std::min(a.y, z.y) - r),
                                              float(std::max(a.x, z.x) + r), float(std::max(a.y, z.y) + r));
            if (SkRect::Intersects(matrix.mapRect(box), clip)) {
                possible = true;
                // Try a small patch near the centreline first. This proposes
                // pixels to inspect, never a geometry-only positive result.
                const auto ax = t.a * a.x + t.c * a.y + t.tx;
                const auto ay = t.b * a.x + t.d * a.y + t.ty;
                const auto dx = t.a * (z.x - a.x) + t.c * (z.y - a.y);
                const auto dy = t.b * (z.x - a.x) + t.d * (z.y - a.y);
                const auto len2 = dx * dx + dy * dy;
                const auto u = len2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0., 1.) : 0.;
                probeX = ax + u * dx;
                probeY = ay + u * dy;
                break;
            }
        }
        if (!possible) return Hit::kMiss;
        auto command = DirectReferenceSource::presentationCommand(record);
        if (!command) return Hit::kInvalid;
        ReferenceTraversalEntry entry{};
        entry.record = record;
        entry.command = std::move(command.value());
        // Limit temporary storage even for wide tools and large zoom factors.
        std::array<std::uint8_t, (extent + 2 * margin) * (extent + 2 * margin) * 4> pixels;
        const auto inspect = [&](double px, double py, int w, int h) {
            const auto info = SkImageInfo::Make(w + 2 * margin, h + 2 * margin,
                                                kRGBA_8888_SkColorType, kPremul_SkAlphaType);
            auto canvas = SkCanvas::MakeRasterDirect(info, pixels.data(), info.minRowBytes());
            if (!canvas) return Hit::kInvalid;
            canvas->clear(SK_ColorTRANSPARENT);
            auto local = matrix;
            local.setTranslateX(SkScalar(t.tx + margin - px));
            local.setTranslateY(SkScalar(t.ty + margin - py));
            canvas->setMatrix(local);
            CompactRasterWork work;
            drawInkBodyToSkCanvas(*canvas, entry, nullptr, nullptr, nullptr, &work, false, nullptr, true);
            if (work.resourcePending) return Hit::kInvalid;
            drawEraseMasksToSkCanvas(*canvas, entry);
            for (int v = 0; v < h; ++v) {
                for (int u = 0; u < w; ++u) {
                    if (!pixels[(v + margin) * info.minRowBytes() + (u + margin) * 4 + 3]) continue;
                    const auto dx = std::max(0., std::abs(px + u + .5 - x) - .5) / rx;
                    const auto dy = std::max(0., std::abs(py + v + .5 - y) - .5) / ry;
                    if (dx * dx + dy * dy <= 1) return Hit::kHit;
                }
            }
            return Hit::kMiss;
        };
        // Keep the full, pixel-aligned fallback for grain gaps, old cuts,
        // tapered ends, and strokes hit by only the edge of the eraser.
        const double u = std::floor(probeX) - 1, v = std::floor(probeY) - 1;
        if (u >= left && v >= top && u + 3 <= left + width && v + 3 <= top + height) {
            const auto hit = inspect(u, v, 3, 3);
            if (hit != Hit::kMiss) return hit;
        }
        for (std::int64_t j = 0; j < height; j += extent) {
            for (std::int64_t i = 0; i < width; i += extent) {
                const auto hit = inspect(left + i, top + j, std::min(extent, int(width - i)),
                                         std::min(extent, int(height - j)));
                if (hit != Hit::kMiss) return hit;
            }
        }
        return Hit::kMiss;
    } catch (const std::exception&) {
        return Hit::kInvalid;
    }
}

SelectionGeometryHit SkiaRenderer::hitTestInkPoint(const ReferenceTraversalEntry& entry,
    foundation::WorldPoint point, const semantic::Transform2D& worldToDevice) const noexcept {
    try {
        // Replay only this source at the pixel under the pointer. The surrounding pixels
        // preserve antialiasing and linear coverage sampling; only the central alpha is tested.
        constexpr int side = 3, center = side / 2;
        std::array<std::uint8_t, side * side * 4> pixels{};
        auto probe = worldToDevice;
        probe.tx += center - std::floor(worldToDevice.a*point.x + worldToDevice.c*point.y + worldToDevice.tx);
        probe.ty += center - std::floor(worldToDevice.b*point.x + worldToDevice.d*point.y + worldToDevice.ty);
        const auto t = scene::composeTransform(probe, entry.record.transform);
        const auto matrix = SkMatrix::MakeAll(SkScalar(t.a), SkScalar(t.c), SkScalar(t.tx),
                                              SkScalar(t.b), SkScalar(t.d), SkScalar(t.ty), 0, 0, 1);
        if (!matrix.isFinite()) return SelectionGeometryHit::kInvalid;
        const auto info = SkImageInfo::Make(side, side, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
        auto canvas = SkCanvas::MakeRasterDirect(info, pixels.data(), info.minRowBytes());
        if (!canvas) return SelectionGeometryHit::kInvalid;
        canvas->setMatrix(matrix);
        const auto body = preparedGeometry_ ? preparedGeometry_->lookup(entry, internal::PreparedConsumer::kExact) : nullptr;
        internal::CompactRasterWork work;
        internal::drawInkBodyToSkCanvas(*canvas, entry, nullptr, nullptr, nullptr, &work, false, nullptr, true, body.get());
        if (work.resourcePending) return SelectionGeometryHit::kInvalid;
        internal::drawEraseMasksToSkCanvas(*canvas, entry);
        internal::drawPresentationEraseMasksToSkCanvas(*canvas, entry);
        return pixels[(center * side + center) * 4 + 3] ? SelectionGeometryHit::kHit : SelectionGeometryHit::kMiss;
    } catch (const std::exception&) {
        return SelectionGeometryHit::kInvalid;
    }
}
SelectionGeometryHit SkiaRenderer::intersectSelectionGeometry(const RuntimeSceneRecord& record,
    std::span<const foundation::WorldPoint> points,bool* pending)const noexcept{
    if(pending)*pending=false;
    const auto* localCompact=std::get_if<semantic::CompactStrokeContent>(&record.content.get());
    if(cpuPendingPreparation_&&pending&&localCompact&&localCompact->stroke.config.algorithmVersion==4&&
       (localCompact->stroke.config.family==foundation::InkFamily::kRound||localCompact->stroke.config.family==foundation::InkFamily::kMarker))try{
        const auto& t=record.transform;const double det=t.a*t.d-t.b*t.c;
        if(points.size()<3||!std::isfinite(det)||std::abs(det)<1e-12)return SelectionGeometryHit::kInvalid;
        semantic::FilledPathMask geometry;geometry.path.fill_rule=semantic::FillRule::kEvenOdd;
        for(std::size_t i=0;i<points.size();++i){const double x=points[i].x-t.tx,y=points[i].y-t.ty;
            const semantic::Vec2 p{float((t.d*x-t.c*y)/det),float((t.a*y-t.b*x)/det)};
            if(i)geometry.path.commands.push_back(semantic::LineTo{p});else geometry.path.commands.push_back(semantic::MoveTo{p});
        }
        geometry.path.commands.push_back(semantic::ClosePath{});
        auto found=localSelection_.find(record.objectId);
        if(found==localSelection_.end()){
            if(localSelection_.size()>=512){
                // Only completed decisions may be retired. Their observable
                // result can be recomputed from shared ready geometry; keep
                // every unfinished cursor so quota pressure cannot reset it.
                auto old=std::find_if(localSelection_.begin(),localSelection_.end(),[](const auto& v){return v.second.complete;});
                if(old==localSelection_.end()){*pending=true;return SelectionGeometryHit::kInvalid;}
                localSelection_.erase(old);
            }
            auto token=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kRecorded,sizeof(CpuLocalSelection)+256+points.size()*sizeof(foundation::WorldPoint));
            if(!token){*pending=true;return SelectionGeometryHit::kInvalid;}
            CpuLocalSelection candidate;candidate.lease=resources::ResourceLease(resourceBudget_,*token);
            found=localSelection_.emplace(record.objectId,std::move(candidate)).first;
        }
        auto& slot=found->second;
        if(!slot.job||slot.points.size()!=points.size()||!std::equal(slot.points.begin(),slot.points.end(),points.begin(),[](const auto& a,const auto& b){return a.x==b.x&&a.y==b.y;})||!slot.job->matches(record,geometry)){
            if(slot.points.size()<points.size()){
                auto token=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kRecorded,sizeof(CpuLocalSelection)+256+points.size()*sizeof(foundation::WorldPoint));
                if(!token){*pending=true;return SelectionGeometryHit::kInvalid;}
                slot.lease=resources::ResourceLease(resourceBudget_,*token);
            }
            slot.points.assign(points.begin(),points.end());slot.job=requestCpuLocalExact(record,geometry);
            slot.complete=false;
            if(slot.job){SkPaint paint;paint.setStyle(SkPaint::kStroke_Style);paint.setStrokeWidth(2e-4F);paint.setStrokeJoin(SkPaint::kRound_Join);
                slot.job->setSelectionContact(skpathutils::FillPathWithPaint(internal::cpuExactFilledPath(geometry.path),paint));}
        }
        internal::PreparationAllowance allowance;if(cpuPendingOpportunity_)allowance.start=cpuPendingOpportunity_->start;
        using S=internal::LocalExactStatus;
        while(slot.job&&!allowance.exhausted()){
            const auto state=slot.job->advance(allowance);
            if(state==S::kHit){slot.complete=true;return SelectionGeometryHit::kHit;}
            if(state==S::kMiss){slot.complete=true;return SelectionGeometryHit::kMiss;}
            if(state==S::kInvalid){slot.complete=true;return SelectionGeometryHit::kInvalid;}
            if(state==S::kNeedFull){if(!slot.job->advanceSelectionFallback(allowance))break;continue;}
            if(state==S::kNeedPiece){if(!slot.job->advanceLocalPiece(allowance))break;}
            else break;
        }
        *pending=true;return SelectionGeometryHit::kInvalid;
    }catch(const std::bad_alloc&){*pending=true;return SelectionGeometryHit::kInvalid;}
    if(!resourceBudget_||!preparedGeometry_)return canvas::render::intersectVisibleSelectionGeometry(record,points);
    try{
        if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
        eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);
        return eraseQueries_->selectionQuery(record,points,resourceBudget_,
            renderCacheOptions_.maskHistoryMaxBytes(),preparedGeometry_.get(),&renderCacheOptions_);
    }catch(const std::bad_alloc&){return canvas::render::intersectVisibleSelectionGeometry(record,points);}
}
RenderCacheWork SkiaRenderer::renderCacheWork()const noexcept{auto result=renderCache_?renderCache_->work:RenderCacheWork{};internal::copyExecutionCounters(result,executionWork_);
    result.fullClears=executionWork_.fullClears;
    if(preparedGeometry_){const auto s=preparedGeometry_->statistics();result.preparedBodyBuilds=s.builds;result.preparedBodyHits=s.hits;
        result.preparedIdentityHits=s.identityHits;result.preparedHashBytes=s.fingerprintBytes;result.preparedContentComparisons=s.contentComparisons;
        result.preparedIndexQueries=s.indexLookups;result.preparedNavigationQueries=s.navigationQueries;result.preparedInkQueries=s.retainedInkQueries;
        result.preparedCanonicalQueries=s.canonicalQueries;result.preparedDirectQueries=s.directQueries;
        result.preparedJobAdmissions=s.jobAdmissions;result.preparedAdvances=s.advances;result.preparedSupportKnots=s.supportKnots;
        result.preparedDistanceInputs=s.distanceInputs;result.preparedCompileInputs=s.compileInputs;result.preparedPathPrimitives=s.pathPrimitives;result.preparedMaxAdvanceKnots=s.maxAdvanceKnots;
        result.preparedAliases=s.aliases;result.preparedIndexReservationBytes=s.indexReservationBytes;result.preparedSourceFootprintEvaluations=s.sourceFootprintEvaluations;}
    if(eraseQueries_){result.maskHistory=eraseQueries_->work().history;const auto s=eraseQueries_->work().exact;result.exactFullValidations=s.fullValidations;result.exactValidationKnots=s.validationKnots;result.exactCompileCalls=s.compileCalls;result.exactCompileInputs=s.compileInputs;result.exactConstructedComponents=s.constructedComponents;result.exactBodyUses=s.bodyUses;}
    return result;}
RenderDamage SkiaRenderer::renderDamage()const{return renderCache_?renderCache_->damage:RenderDamage{};}
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS) || defined(AXIOM_G5_UR0_DIAGNOSTICS)
internal::ObjectInteractionWork SkiaRenderer::objectInteractionWork()const noexcept {
    return renderCache_?renderCache_->objectWork:internal::ObjectInteractionWork{};
}
#endif

namespace {
bool feedbackBare(const EditingOverlay* overlay){return overlay&&!overlay->connectorFeedbackVisible()&&!overlay->selectionOutline().visible&&!overlay->creationPreview()&&!overlay->creationHover()&&!overlay->textBox&&!overlay->textCaret&&overlay->textSelection.empty()&&overlay->readOnlyOutlines.empty()&&overlay->candidateOutlines.empty()&&overlay->acquisitionOutline.empty()&&overlay->guides().empty()&&overlay->attachmentPoints().empty();}
bool feedbackBodyEqual(const ReferenceTraversalEntry& a,const ReferenceTraversalEntry& b,
                       bool comparePaintLayout){
    const auto& x=a.record;const auto& y=b.record;
    const auto xa=x.content.shared(),ya=y.content.shared();
    if(xa.get()!=ya.get()||xa.owner_before(ya)||ya.owner_before(xa))return false;
    const auto basis = [](const auto& r) {
        return std::tie(r.objectId,r.kind,r.kindVersion,r.placement,r.transform,r.properties,r.derivedGeometry,
            r.geometryBounds,r.visualBounds,r.worldBounds,r.referenceGeometryDigest,r.directDependencies,
            r.geometryChunks,r.hierarchyOrder);
    };
    if (basis(x) != basis(y) || a.contributesPixels != b.contributesPixels ||
        a.presentationOpacity != b.presentationOpacity) return false;
    if (!comparePaintLayout) return x.textLayout == y.textLayout && a.command == b.command;
    // Only the disposable eraser backdrop qualifies rebuilt wrappers by
    // their complete paint identity, including fonts and active cells.
    return internal::samePaintLayout(x.textLayout, y.textLayout) &&
        internal::samePaintCommand(a.command, b.command);
}
// Full bounded value proof, not mask count/semantic generation/bounds equality.
// Unknown content allocations decline instead of scanning long stroke bodies.
bool committedFeedbackEqual(std::span<const ReferenceTraversalEntry> before,std::span<const ReferenceTraversalEntry> after,std::span<const SkiaRenderer::CpuDecisionPin> misses){
    if(before.size()!=after.size()||before.size()>64)return false;
    std::size_t remaining=8U*1048576U;
    for(std::size_t i=0;i<before.size();++i){const auto& a=before[i];const auto& b=after[i];
        if(!feedbackBodyEqual(a,b)||b.presentationEraseActive||!b.presentationEraseMasks.empty())return false;
        const bool unchanged=b.record.eraseMasks.storage()==a.record.eraseMasks.storage();
        if(unchanged&&!a.presentationEraseMasks.empty()){
            for(const auto& mask:a.presentationEraseMasks)if(std::none_of(misses.begin(),misses.end(),[&](const auto& p){return p&&p->provesMiss(a.record,mask.geometry);}))return false;
            continue;
        }
        if(b.record.eraseMasks.size()!=a.record.eraseMasks.size()+a.presentationEraseMasks.size())return false;
        std::size_t oldIndex=0,newIndex=0;
        for(const auto& y:b.record.eraseMasks){
            const bool old=oldIndex<a.record.eraseMasks.size()&&a.record.eraseMasks[oldIndex].id==y.id;
            if(!old&&std::any_of(a.record.eraseMasks.begin(),a.record.eraseMasks.end(),[&](const auto& x){return x.id==y.id;}))return false;
            if(!old&&newIndex>=a.presentationEraseMasks.size())return false;
            const auto& x=old?a.record.eraseMasks[oldIndex++]:a.presentationEraseMasks[newIndex++];
            if(x.geometry.index()!=y.geometry.index())return false;
            const auto cost=std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.size()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.size()*sizeof(semantic::PathCommand);},x.geometry);
            if(cost>remaining)return false;remaining-=cost;
            if(x.geometry!=y.geometry)return false;
        }
        if(oldIndex!=a.record.eraseMasks.size()||newIndex!=a.presentationEraseMasks.size())return false;
    }
    return true;
}
}
bool SkiaRenderer::promoteLiveEraseOverview(const TransientDisplayIdentity& identity,
        const semantic::AddEraseMasksOp& op, std::span<const RuntimeSceneRecord> targets,
        std::span<const foundation::ObjectId> misses, const foundation::WorldRect& bounds,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept {
    const auto& base = navigationFallback_;
    const auto& live = liveEraseOverview_;
    if (!base || !base->overviewInk || !base->overviewPlan || !live || !live->snapshot ||
        live->base.lock() != base || !live->identity.matches(identity) ||
        base->proofSemantic != beforeSemantic || base->proofScene != beforeScene ||
        base->resource != resourceEpoch_ || !base->valid.full(base->worldBounds())) return false;

    const auto damage = internal::maskSamplingDamage(bounds, base->density(), base->worldBounds());
    if (!damage) return false;

    // The Runtime receipt binds this entire A8 sweep to the frozen contact
    // used for the operation, including its radius. The retained overview's
    // source order is unchanged by the mask-only Scene publication. Check the
    // poses of all committed sources and require a qualified miss for any
    // other painted ink inside the conservatively padded sweep.
    std::size_t matched = 0;
    for (const auto& entry : base->eraseSources()) {
        if (!entry.contributesPixels || !internal::isInkReference(entry)) continue;
        const auto id = entry.record.objectId;
        const auto item = std::lower_bound(op.items.begin(), op.items.end(), id,
            [](const auto& value, auto key) { return value.object_id < key; });
        if (item == op.items.end() || item->object_id != id) {
            if (entry.record.worldBounds.intersects(*damage) &&
                std::find(misses.begin(), misses.end(), id) == misses.end()) return false;
            continue;
        }
        const auto target = std::find_if(targets.begin(), targets.end(),
            [id](const auto& record) { return record.objectId == id; });
        if (target == targets.end() || target->transform != entry.record.transform) return false;
        ++matched;
    }
    if (matched != op.items.size()) return false;

    base->overviewCut = std::move(live->snapshot);
    base->overviewCutLease = std::move(live->lease);
    base->proofSemantic = afterSemantic;
    base->proofScene = afterScene;
    base->backgroundProofRejected = false;
    return true;
}

void SkiaRenderer::noteVerifiedMaskAddition(const TransientDisplayIdentity& identity, const semantic::AddEraseMasksOp& op,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept {
    if (op.items.empty() || afterSemantic <= beforeSemantic || afterSemantic != beforeSemantic+1 || afterScene <= beforeScene)
        return;
    if (const auto& base = navigationCache_; base && base->eraseBasisAt(beforeSemantic, beforeScene)) {
        // Scene has verified a mask-only commit. A new brush can temporarily
        // invalidate the display identity without changing that fact. Keep
        // the revision chain for collectErasePreview's full entry check.
        // The shortcut still requires an unbroken, owner-qualified proof.
        if (!base->verifiedCuts.advance(identity.owner, beforeSemantic, beforeScene,
                                        afterSemantic, afterScene, op, resourceBudget_))
            base->verifiedCuts = {};
        base->eraseSemantic = afterSemantic;
        base->eraseScene = afterScene;
    }
}
void SkiaRenderer::noteFrozenEraseCommit(const TransientDisplayIdentity& identity, const semantic::AddEraseMasksOp& op,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene, const foundation::WorldRect* frozenWorldHull,
        std::span<const RuntimeSceneRecord> targets,
        std::optional<std::span<const foundation::ObjectId>> nativeMisses) noexcept {
    if (op.items.empty() || afterSemantic <= beforeSemantic || afterSemantic != beforeSemantic+1 || afterScene <= beforeScene)
        return;
    noteVerifiedMaskAddition(identity, op, beforeSemantic, beforeScene, afterSemantic, afterScene);
    // Runtime supplies the original gesture and the verified pre-commit poses
    // used to construct its masks. Even if preview equivalence fails, this
    // proof advances pixels outside the padded footprint of the atomic edit.
    const auto committedBounds = frozenWorldHull && op.items.size() == targets.size()
        ? internal::translatedSweepBounds(*frozenWorldHull, targets) : std::nullopt;
    const bool livePromoted = nativeMisses && committedBounds &&
        promoteLiveEraseOverview(identity, op, targets, *nativeMisses, *committedBounds,
                                 beforeSemantic, beforeScene, afterSemantic, afterScene);
    if (committedBounds) {
        for (const auto& old : {navigationCache_, navigationFallback_}) {
            if (!old || !old->frame || !old->valid.count || old->needsEditProof || old->resource != resourceEpoch_ ||
                old->proofSemantic != beforeSemantic || old->proofScene != beforeScene) continue;
            const auto damage = internal::maskSamplingDamage(*committedBounds, old->density(), old->worldBounds());
            if (!damage || !old->valid.subtract(*damage)) continue;
            old->insertedInk.reset();
            old->proofSemantic = afterSemantic;
            old->proofScene = afterScene;
            old->backgroundProofRejected = false;
        }
        if (navigationTiles_) navigationTiles_->retainTilesOutsideEdit(beforeSemantic, beforeScene, afterScene, *committedBounds, true);
    }
    const auto promote = [&](const std::shared_ptr<NavigationCache>& cache) {
        if (!cache || identity.contributionCount != 1 || !cache->presentation.matches(identity) ||
            cache->proofSemantic != beforeSemantic || cache->proofScene != beforeScene || cache->resource != resourceEpoch_ ||
            op.items.size() > cache->eraseSources().size()) return false;

        // Use the entire original source list here: an edge source could have
        // left the viewport since the last pan. Its retained witness is already
        // bounded by the preview admission budget.
        auto bounds = frozenWorldHull
            ? internal::translatedSweepBounds(*frozenWorldHull, cache->eraseSources(), {}) : std::nullopt;
        if (!bounds) bounds = internal::presentationMaskBounds(cache->eraseSources());
        if (!bounds) return false;
        const auto damage = internal::maskSamplingDamage(*bounds, cache->density(), cache->worldBounds());
        if (!damage) return false;

        // Check the actual atomic operation. A missing target, a second input or
        // a different suffix cannot promote pixels from an earlier preview.
        // PreparedEraseOperation keeps its items sorted by ObjectId.
        std::size_t matched = 0;
        for (const auto& entry : cache->eraseSources()) {
            const auto item = std::lower_bound(op.items.begin(), op.items.end(), entry.record.objectId,
                [](const auto& value, auto id) { return value.object_id < id; });
            if (item != op.items.end() && item->object_id == entry.record.objectId) {
                if (item->masks.size() != 1 || entry.presentationEraseMasks.size() != 1 ||
                    item->masks[0].geometry != entry.presentationEraseMasks[0].geometry) return false;
                ++matched;
            } else if (!entry.presentationEraseMasks.empty() && entry.record.worldBounds.intersects(*damage)) {
                if (nativeMisses && std::find(nativeMisses->begin(), nativeMisses->end(), entry.record.objectId)
                    != nativeMisses->end()) continue;
                for (const auto& mask : entry.presentationEraseMasks) {
                    if (std::none_of(feedbackMisses_.begin(), feedbackMisses_.end(), [&](const auto& job) {
                            return job && job->provesMiss(entry.record, mask.geometry);
                        })) return false;
                }
            }
        }
        if (matched != op.items.size()) return false;
        cache->proofSemantic = afterSemantic;
        cache->proofScene = afterScene;
        cache->valid.reset(cache->worldBounds());
        cache->backgroundProofRejected = false;
        if (!committedBounds && navigationTiles_)
            navigationTiles_->retainTilesOutsideEdit(beforeSemantic, beforeScene, afterScene, *bounds, true);
        return true;
    };
    (void)promote(pendingNavigation_);
    if (!livePromoted && promote(pendingOverview_)) {
        pendingOverview_->presentation = {};
        pendingOverview_->overviewPlan.reset();
        pendingOverview_->feedbackPayloads.clear();
        pendingOverview_->feedbackMetadata.reset();
        navigationFallback_ = std::move(pendingOverview_);
    } else pendingOverview_.reset();
    discardEraseOverview();
}

void SkiaRenderer::noteIndependentInkInsert(foundation::ObjectId id, const foundation::WorldRect& bounds,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept {
    if (!bounds.isFiniteAndOrdered() || afterSemantic != beforeSemantic + 1 || afterScene <= beforeScene)
        return;
    for (const auto& cache : {navigationCache_, navigationFallback_}) {
        if (!cache || !cache->frame || cache->needsEditProof || !cache->valid.count ||
            cache->proofSemantic != beforeSemantic || cache->proofScene != beforeScene ||
            cache->resource != resourceEpoch_) continue;
        // Leave the original pixels and stamp together. An overview is
        // advanced only after checking the next plan's entire prefix.
        if (cache->overviewPlan && !cache->overviewCut) continue;
        cache->overviewPlan.reset();
        const auto covered = cache->worldBounds();
        const bool complete = cache->valid.full(covered);
        cache->insertedInk.reset();
        const auto damage = internal::maskSamplingDamage(bounds, cache->density(), covered);
        if (!damage || !cache->valid.subtract(*damage)) continue;
        if (cache == navigationCache_ && complete && damage->left >= covered.left && damage->right <= covered.right &&
            damage->top >= covered.top && damage->bottom <= covered.bottom)
            cache->insertedInk.emplace(NavigationCache::InkPatch{id,*damage,afterSemantic,afterScene,0,0,{},{}});

        cache->proofSemantic = afterSemantic;
        cache->proofScene = afterScene;
        cache->backgroundProofRejected = false;
    }
    if (navigationTiles_)
        navigationTiles_->retainTilesOutsideEdit(beforeSemantic, beforeScene, afterScene, bounds);
}

void SkiaRenderer::transferTransientDisplayIdentity(const TransientDisplayIdentity& before,const TransientDisplayIdentity& after)noexcept{
    // Up moves the identical final active trace into its frozen owner; no new
    // points, mask, pose, roster or pixels are created by this transfer.
    if(pendingNavigation_&&pendingNavigation_->presentation.matches(before))pendingNavigation_->presentation=after;
}
bool SkiaRenderer::presentPendingNavigation(SkiaSurfaceProvider& provider,const CanonicalViewportTransform& camera,
    const FrameState& current,const NavigationBackgroundQuery& backgroundOnly,const FramePlan& plan,
    const TransientDisplayIdentity& identity,bool canonical){
    const auto cache=pendingNavigation_;
    if(cache)cache->feedbackExposureRejected=false;
    [[maybe_unused]] const auto declined=[&]([[maybe_unused]] const char* reason){
AXIOM_IF_EVENT("ien_reuse reason=%s canonical=%u camera=%llu",reason,unsigned(canonical),(unsigned long long)current.camera.generation.value());return false;};
    if(!cache||!cache->sameTarget(&provider,current)||cache->resource!=resourceEpoch_||
       !cache->display||plan.background.mode!=foundation::BackgroundMode::kPlain||plan.transparentBackground||
       plan.background.color[3]!=1||plan.isolateEraseMasks!=cache->isolate)return declined("basis");
    if(plan.background!=cache->background)return declined("background");
    if(canonical){
        const auto& entries=plan.referenceDrawList.entries;
        const bool qualified=cache->committedSources&&cache->committedSources->entries.size()==entries.size()&&std::equal(entries.begin(),entries.end(),cache->committedSources->entries.begin(),[](const auto& a,const auto& b){return feedbackBodyEqual(a,b)&&a.record.eraseMasks.storage()==b.record.eraseMasks.storage()&&!a.presentationEraseActive&&a.presentationEraseMasks.empty();});
        if(!qualified){
            if(!committedFeedbackEqual(cache->feedbackSources,entries,feedbackMisses_))return declined("commit-mask");
            cache->committedSources=internal::NavigationSourceSnapshot::capture(entries,renderCacheOptions_,resourceBudget_,sourceRetention_);
        }
    }
    else {
        AXIOM_FRAME_TIMING_SCOPE(feedbackMaskCompareTiming,feedback_mask_compare);
        if(!cache->presentation.matches(identity)||cache->proofSemantic!=current.sceneGeneration.value()||cache->proofScene!=current.sceneReadToken.value()||cache->feedbackSources.size()!=plan.referenceDrawList.entries.size())return declined("contribution");
        std::size_t remaining=8U*1048576U;
        for(std::size_t i=0;i<cache->feedbackSources.size();++i){const auto& a=cache->feedbackSources[i];const auto& b=plan.referenceDrawList.entries[i];
            if(!feedbackBodyEqual(a,b)||a.presentationEraseActive!=b.presentationEraseActive||a.record.eraseMasks.storage()!=b.record.eraseMasks.storage())return declined("body-or-pose");
            // Identity is necessary but never substitutes for complete suffix
            // values. Bound full comparisons by the existing 8MiB allowance.
            std::size_t bytes=0;for(const auto& m:a.presentationEraseMasks)bytes+=std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.size()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.size()*sizeof(semantic::PathCommand);},m.geometry);
            if(bytes>remaining||a.presentationEraseMasks!=b.presentationEraseMasks)return declined("mask-values");remaining-=bytes;}

    }
    const auto shown = presentNavigationPlane(provider, camera, current, backgroundOnly, cache);
    if (shown) ZQ_PRESENT(&provider,current,camera,resourceEpoch_,canonical?"navigation-erase-handoff":"pending-navigation",resourceBudget_,false);
    return shown;
}

bool SkiaRenderer::presentNavigationPlane(SkiaSurfaceProvider& provider, const CanonicalViewportTransform& camera,
    const FrameState& current, const NavigationBackgroundQuery& backgroundOnly,
    const std::shared_ptr<NavigationCache>& cache, const LiveEraseOverview* live,
    const foundation::WorldRect* frozenEraseBounds) {
    const auto& old=cache->transform;const double ratio=camera.scale/old.a;
    if(!std::isfinite(ratio)||ratio<=0)return false;
    const double x=camera.translationX-ratio*old.tx,y=camera.translationY-ratio*old.ty;
    const double width=current.metrics.logicalWidth,height=current.metrics.logicalHeight;
    const double right=x+cache->frame->metrics.logicalWidth*ratio,bottom=y+cache->frame->metrics.logicalHeight*ratio;
    const auto l=std::clamp(x,0.,width),t=std::clamp(y,0.,height),r=std::clamp(right,0.,width),b=std::clamp(bottom,0.,height);
    unsigned queries=0;const auto started=std::chrono::steady_clock::now();
    const auto empty=[&](double left,double top,double right,double bottom){
        if(right<=left||bottom<=top)return true;
        if(!backgroundOnly||++queries>renderCacheOptions_.navigationMaxQueries||
            std::chrono::steady_clock::now()-started>=std::chrono::microseconds(renderCacheOptions_.navigationMicroseconds))return false;
        const double pad=2*width/current.metrics.physicalWidth;
        return backgroundOnly({float((left-pad-camera.translationX)/camera.scale),float((top-pad-camera.translationY)/camera.scale),float((right+pad-camera.translationX)/camera.scale),float((bottom+pad-camera.translationY)/camera.scale)});
    };
    const bool covered = (r<=l||b<=t) ? empty(0,0,width,height) :
        empty(0,0,l,height)&&empty(r,0,width,height)&&empty(l,0,r,t)&&empty(l,b,r,height);
    cache->feedbackExposureRejected = !covered;
    if (!covered) return false;
    const auto acquired=provider.acquire();if(acquired.code!=SkiaSurfaceAcquireCode::kAcquired||!acquired.frame.surface)return false;
    if(!acquired.frame.surface||acquired.frame.generation!=current.surfaceGeneration.value()||
       (cache->display&&cache->context!=acquired.frame.surface->recordingContext())||
       acquired.frame.surface->width()!=int(current.metrics.physicalWidth)||acquired.frame.surface->height()!=int(current.metrics.physicalHeight)){provider.release();return false;}
    pollGpuRetirements();
    if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,GrAsDirectContext(acquired.frame.surface->recordingContext()),resources::kPixelResourceClasses,resources::kPixelResourceClasses,internal::validationPressure(validationProofs_,resourceBudget_));
    gpu.bindFrame(current,resourceEpoch_);if(!gpu.ready()){provider.release();return false;}
    gpu.touch();
    if (cache->display) {
        cache->display->pixels.markGpuUse();
        cache->display->epoch = gpu.epoch();
    }
    auto* canvas=acquired.frame.surface->getCanvas();G5_TARGET(acquired.frame.surface,true);
    canvas->clear(backgroundColor(cache->background));
    if (live) (void)live->lease.markGpuUse();
    cache->drawNavigationPixels(*canvas, camera, current.metrics, current.worldViewport, false, false,
                               live ? live->snapshot.get() : nullptr);
    // A single frozen sweep only changes pixels inside its padded footprint.
    // The qualified canonical plane can sharpen the surrounding area while
    // the cut itself stays on the live overview until the Scene commits it.
    const auto& exact = navigationCache_;
    if (live && frozenEraseBounds && exact && exact->matches(&provider, current) &&
        exact->resource == resourceEpoch_ && exact->background == cache->background &&
        exact->isolate == cache->isolate && exact->density() > cache->density() &&
        (!exact->display || exact->context == acquired.frame.surface->recordingContext())) {
        const auto damage = internal::maskSamplingDamage(*frozenEraseBounds, cache->density(), exact->worldBounds());
        auto valid = exact->valid;
        if (damage && valid.subtract(*damage)) {
            if (exact->display) {
                (void)exact->display->pixels.markGpuUse();
                exact->display->epoch = gpu.epoch();
            }
            const auto& view = current.worldViewport;
            for (std::size_t i = 0; i < valid.count; ++i) {
                const auto& region = valid.areas[i];
                const foundation::WorldRect patch{std::max(region.left, view.left), std::max(region.top, view.top),
                    std::min(region.right, view.right), std::min(region.bottom, view.bottom)};
                if (patch.right > patch.left && patch.bottom > patch.top)
                    exact->drawNavigationPixels(*canvas, camera, current.metrics, patch, false, false);
            }
        }
    }
    if (!temporaryBounds_.empty())
        drawTemporaryBounds(*canvas,current.metrics,{camera.scale,0,0,camera.scale,camera.translationX,camera.translationY},temporaryBounds_,textResources_);
    provider.release();if(!gpu.finish())return false;
    const auto presented=provider.present();if(presented.code!=BackendSubmissionCode::kAccepted)return false;
    if(navigationTiles_){navigationTiles_->work.presented=true;navigationTiles_->work.coverageComplete=true;navigationTiles_->work.pending=false;}
    ++submissions_;
    return true;
}
BackendSubmissionResult SkiaRenderer::renderTransientOverlay(SkiaSurfaceProvider& provider,const FramePlan& plan,
    const EditingOverlay* overlay,const TransientDisplayIdentity& identity,bool retainSelectionTransform){
    AXIOM_FRAME_TIMING_SCOPE(feedbackEntryTiming,feedback_entry);
    const auto old=pendingNavigation_;
    if(identity.owner&&feedbackBare(overlay)&&old&&old->sameTarget(&provider,plan.frame)&&old->resource==resourceEpoch_&&old->frame->camera.generation!=plan.frame.camera.generation){
        const auto& affine=plan.referenceDrawList.worldToView;
        const NavigationBackgroundQuery empty=[&](const foundation::WorldRect& region){return std::none_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[&](const auto& e){return e.contributesPixels&&e.record.worldBounds.intersects(region);});};
        if(presentPendingNavigation(provider,{float(affine.a),float(affine.tx),float(affine.ty)},plan.frame,empty,plan,identity,false))return BackendSubmissionResult::accepted();
        // Reuse a stable device grid only for unchanged complete source roster.
        // Full latest masks are prepared in scratch, never shown at old camera.
        bool same=old->feedbackSources.size()==plan.referenceDrawList.entries.size();
        for(std::size_t i=0;same&&i<old->feedbackSources.size();++i){const auto& a=old->feedbackSources[i];const auto& b=plan.referenceDrawList.entries[i];same=feedbackBodyEqual(a,b)&&a.record.eraseMasks.storage()==b.record.eraseMasks.storage();}
        if(same&&!old->feedbackExposureRejected){
            const auto& f=plan.frame;const auto& prior=*old->frame;
            FrameState fixed{f.viewId,prior.camera,prior.worldViewport,f.metrics,f.sceneGeneration,f.sceneReadToken,f.surfaceGeneration,f.metricsGeneration,f.frameId,f.viewportClip};
            auto draw=plan.referenceDrawList;ReferenceDrawList stable{.frame=fixed,.entries={},.canonicalBytes={},.digest={}};stable.entries=std::move(draw.entries);stable.viewportClip=plan.referenceDrawList.viewportClip;stable.worldToView=old->transform;
            FramePlan prepared{fixed,std::move(stable),plan.background,plan.transparentBackground,plan.isolateEraseMasks,plan.colorMode};EditingOverlay bare{fixed};
            const auto result=prepareTransientFrame(provider,prepared,&bare,identity,false);
            if(result.code==BackendSubmissionCode::kAccepted&&presentPendingNavigation(provider,{float(affine.a),float(affine.tx),float(affine.ty)},plan.frame,empty,plan,identity,false))return BackendSubmissionResult::accepted();
            return result.code==BackendSubmissionCode::kRejected?result:BackendSubmissionResult::retry("current pending feedback preparation");
        }
    }
    return prepareTransientFrame(provider,plan,overlay,identity,true,retainSelectionTransform);
}
BackendSubmissionResult SkiaRenderer::prepareTransientFrame(
    SkiaSurfaceProvider& provider, const FramePlan& plan,
    const EditingOverlay* selectionOverlay,const TransientDisplayIdentity& identity,bool publish,bool retainSelectionTransform,
    const std::shared_ptr<const FramePlan>& frozen) {
    AXIOM_FRAME_TIMING_SCOPE(feedbackTotalTiming,feedback_total);
    AXIOM_FRAME_TIMING_SET(feedback_publish_requested,publish);
    AXIOM_FRAME_TIMING_ADD(feedback_entries,plan.referenceDrawList.entries.size());
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    PostworkerRenderObservation postworkerObservation{*this,resourceBudget_};
#endif
    G5_SCOPE(g5Render,g5::Tag::material,g5::Purpose::none);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
    ObservationCounters observationCounters{*this};
#endif
    G5_ROUTE(g5Route,g5::Route::edit_plain);
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::transient,true,plan.frame.viewId.value(),plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.camera.generation.value(),plan.frame.surfaceGeneration.value(),plan.frame.metricsGeneration.value(),resourceEpoch_);

    internal::PreparationAllowance allowance;
    // Match the canonical owner: an idle queue did not spend this slice.
    // Charging list construction to an idle contact can starve every dirty
    // retry before it has drawn even the first affected stroke.
    if(cpuPendingOpportunity_ && cpuPendingOpportunity_->sharesCanonicalBudget)
        allowance.start=cpuPendingOpportunity_->start;
    const auto previousErase=partialEraseFrame_;
    pollGpuRetirements();
    if (selectionOverlay == nullptr) {
        return clearPreview(provider, SurfaceGeneration{provider.generation()});
    }
    AXIOM_FRAME_TIMING_SCOPE(feedbackAcquireTiming,feedback_acquire);
    const auto acquired = provider.acquire();
    AXIOM_FRAME_TIMING_END(feedbackAcquireTiming);
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return BackendSubmissionResult::rejected(acquired.message);
    }
    G5_TARGET(acquired.frame.surface,true);
    auto* canvas = acquired.frame.surface->getCanvas();
    auto* const visibleCanvas=canvas;
    const auto visibleContents=acquired.frame.surface->generationID();
    const auto visiblePresents=provider.presentCount();
    if(acquired.frame.generation!=plan.frame.surfaceGeneration.value()||
       acquired.frame.surface->width()!=int(plan.frame.metrics.physicalWidth)||
       acquired.frame.surface->height()!=int(plan.frame.metrics.physicalHeight)){
        provider.release();return BackendSubmissionResult::rejected("stale transient target");
    }
    AXIOM_FRAME_TIMING_SCOPE(feedbackValidationTiming,feedback_validation);
    const auto prior = validatedFrozenErase_.lock();
    const bool ownsFrozenPlan = frozen.get() == &plan;
    if (eraseInkSource_ && eraseInkSource_->inkGroups &&
        !eraseInkSource_->inkGroups->admit(resourceBudget_)) eraseInkSource_.reset();
    const bool localContact = publish && identity.directPartialContact && !pendingNavigation_ &&
        !navigationCache_ && eraseInkSource_ && (eraseInkSource_->eraseSource || eraseInkSource_->inkGroups) &&
        feedbackBare(selectionOverlay) && temporaryBounds_.empty() && renderCacheOptions_.enabled;
    const bool validated = ownsFrozenPlan && prior == frozen &&
        !prior.owner_before(frozen) && !frozen.owner_before(prior);
    // Streaming a dense, changed contact through the small proof cache
    // evicts each entry before its next use. Run the same complete validation
    // directly and leave canonical validation proofs intact.
    const auto validation = validated ? BackendSubmissionResult::accepted() :
        internal::validateReferencePlan(plan, localContact ? nullptr : validationService(),
                                        internal::HistoryValidationPolicy::kPublishedImmutable);
    if (ownsFrozenPlan && validation.code == BackendSubmissionCode::kAccepted) validatedFrozenErase_ = frozen;
    AXIOM_FRAME_TIMING_END(feedbackValidationTiming);
    if(validation.code!=BackendSubmissionCode::kAccepted){provider.release();return validation;}
    if(!identity.owner&&pendingNavigation_)pendingNavigation_.reset();
    const auto targetInfo = provider.describe();
    internal::RenderExecutionScope execution(internal::ExecutionPurpose::kFullTransientEdit,plan,
        *acquired.frame.surface,&provider,resourceEpoch_,renderCacheOptions_.gpuCoverageCandidate,
        renderCacheOptions_.sharedMaxBytes,executionWork_,targetInfo.kind);
    if(execution.rejected()){provider.release();return BackendSubmissionResult::rejected("provider target kind does not match actual surface");}
    if(publish&&identity.owner&&feedbackBare(selectionOverlay)&&pendingNavigation_&&pendingNavigation_->frame->camera.generation!=plan.frame.camera.generation){
        const auto& affine=plan.referenceDrawList.worldToView;
        const NavigationBackgroundQuery empty=[&](const foundation::WorldRect& region){
            return std::none_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[&](const auto& e){return e.contributesPixels&&e.record.worldBounds.intersects(region);});};
        provider.release();
        if(presentPendingNavigation(provider,{float(affine.a),float(affine.tx),float(affine.ty)},plan.frame,empty,plan,identity,false))return BackendSubmissionResult::accepted();
        const auto again=provider.acquire();if(again.code!=SkiaSurfaceAcquireCode::kAcquired||again.frame.surface!=acquired.frame.surface||again.frame.generation!=acquired.frame.generation){if(again.code==SkiaSurfaceAcquireCode::kAcquired)provider.release();return BackendSubmissionResult::retry("transient retained target changed");}
    }
    // A complete moved-selection frame can supply navigation pixels once
    // the new Scene independently verifies its sources. Draw its screen-space
    // selection chrome only on the visible target, never into the saved plane.
    const bool keepTransformScene = retainSelectionTransform && publish && !identity.contributionCount && !pendingNavigation_ &&
        renderCacheOptions_.enabled && selectionOverlay->selectionOutline().visible &&
        !selectionOverlay->creationPreview() && !selectionOverlay->creationHover() &&
        !plan.transparentBackground && plan.background.color[3] == 1 &&
        visibleCanvas->getTotalMatrix().isIdentity() && visibleCanvas->isClipRect() &&
        visibleCanvas->getDeviceClipBounds() == SkIRect::MakeWH(acquired.frame.surface->width(),acquired.frame.surface->height()) &&
        plan.referenceDrawList.viewportClip == foundation::WorldRect{0,0,plan.frame.metrics.logicalWidth,plan.frame.metrics.logicalHeight};
    // Release our snapshot before reusing its surface. The normal GPU epoch
    // check below still fences any outstanding reads of the previous image.
    if (transientDisplay_ && navigationFallback_ && navigationFallback_->display == transientDisplay_)
        navigationFallback_.reset();
    const bool gpuLiveV4=renderCacheOptions_.gpuCoverageCandidate&&canvas->recordingContext()&&std::any_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[](const auto& e){const auto* c=std::get_if<CompactStrokeReferenceCommand>(&e.command);return e.presentationEraseActive&&c&&c->content.get().stroke.config.algorithmVersion==4;});
    if(gpuLiveV4){
        // Retire obsolete masked material before starting a GPU read epoch.
        // Keep navigation planes/tiles and their regional validity witnesses:
        // live feedback does not invalidate pixels outside the changed mask.
        // Mandatory preparation already reclaims navigation on actual denial;
        // optional body layers must yield rather than destroy that coverage.
        // begin() qualifies retained canonical material against source and target
        // dependencies; active presentation masks do not invalidate it.
    }
    try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    }catch(const std::bad_alloc&){provider.release();return BackendSubmissionResult::retry("derived completion metadata unavailable");}
    AXIOM_FRAME_TIMING_SCOPE(feedbackGpuSetupTiming,feedback_gpu_setup);
    auto* gpuContext=GrAsDirectContext(acquired.frame.surface->recordingContext());
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
    if(internal::temporaryRetirementFault)internal::temporaryRetirementFault(*gpuRetirements_,resourceBudget_);
#endif
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,gpuContext,
        internal::GpuResourceRetirement::canonicalAllocations,internal::GpuResourceRetirement::canonicalReads,internal::validationPressure(validationProofs_,resourceBudget_));
    gpu.bindFrame(plan.frame,resourceEpoch_);
    if(gpuContext&&(!gpu.ready()||gpuRetirements_->blocked())){
        const auto completion=provider.gpuCompletionService();
        const bool permanent=!completion||!completion->state()||completion->state()->abandoned.load()||gpuRetirements_->blocked();
        internal::ExecutionDecision unavailable;
        execution.unavailable(unavailable,permanent?internal::ExecutionReason::kMissingCompletion:internal::ExecutionReason::kAllocationDenied,permanent);
        provider.release();return permanent?BackendSubmissionResult::rejected("GPU completion service unavailable"):BackendSubmissionResult::retry("GPU completion metadata pending");
    }
    #if defined(AXIOM_TRANSIENT_DISPLAY_TESTS) || defined(AXIOM_G5_UR0_DIAGNOSTICS)
    internal::transientDisplayBudget=resourceBudget_;
#endif
    AXIOM_FRAME_TIMING_END(feedbackGpuSetupTiming);
    AXIOM_FRAME_TIMING_SET(feedback_target_gpu,gpuContext!=nullptr);
    const bool cachedGpuSafe=!gpuContext||gpu.ready();
    internal::SkiaRenderCache* cache=nullptr;
    if(!cachedGpuSafe)clearRenderCache();
    // A direct eraser can use the last qualified native image before
    // begin() invalidates an unrelated in-progress canonical working set.
    // Recheck the entire ordered scene, plus every live and committed cut.
    if (localContact && cachedGpuSafe && gpuContext &&
        (targetInfo.backend == RenderTargetBackend::kMetal ||
         targetInfo.backend == RenderTargetBackend::kD3D12)) {
        const auto source = eraseInkSource_;
        if (source && source->context == canvas->recordingContext() &&
            source->inkReplayBasis(provider, plan, *canvas, resourceEpoch_,
                                   NavigationCache::ReplayMapping::SubpixelFeedback)) {
            NavigationCache::ErasePreview preview;
            auto ready = NavigationCache::BackdropResult::Unavailable;
            try {
                ready = source->prepareContact(plan, *canvas, *this, gpu, allowance, preview);
            } catch (const std::bad_alloc&) {
                source->underlay = {};
            }
            if (ready != NavigationCache::BackdropResult::Unavailable &&
                source == eraseInkSource_ && !execution.rejected() && !execution.pending()) {
                if (ready == NavigationCache::BackdropResult::Pending) {
                    provider.release();
                    return BackendSubmissionResult::retry("erase backdrop preparation pending");
                }
                const auto completion = provider.gpuCompletionService();
                if (provider.generation() != acquired.frame.generation ||
                    (completion && completion->state() && completion->state()->abandoned.load())) {
                    provider.release();
                    return BackendSubmissionResult::rejected("transient target changed before publication");
                }
                if (internal::transientPublicationRefused() || visibleContents != acquired.frame.surface->generationID() ||
                    visiblePresents != provider.presentCount()) {
                    provider.release();
                    return BackendSubmissionResult::retry("transient display changed during preparation");
                }
                partialEraseFrame_.reset();
                gpu.touch();
                source->drawScenePixels(*canvas);
                {
                    SkAutoCanvasRestore restore(canvas, true);
                    canvas->clipIRect(source->underlay.clip);
                    source->setInkTransform(*canvas, plan.referenceDrawList.worldToView);
                    preview.draw(*canvas, backgroundColor(source->background), source->underlay.paper.ready);
                }
                provider.release();
                if (!gpu.finish()) return BackendSubmissionResult::rejected("transient GPU submission failed");
                const auto result = provider.present();
                if (result.code == BackendSubmissionCode::kAccepted) ++submissions_;
                return result;
            }
            if (execution.rejected() || execution.pending()) source->underlay = {};
        }
    }

    AXIOM_FRAME_TIMING_SCOPE(feedbackCacheBeginTiming,feedback_cache_begin);
    if(cachedGpuSafe)try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!renderCache_)renderCache_=std::make_shared<internal::SkiaRenderCache>();
        if(!sourceRetention_)sourceRetention_=std::make_shared<internal::SourceRetentionPool>();
        if(!preparedGeometry_)preparedGeometry_=std::make_shared<internal::PreparedGeometryCache>();
        preparedGeometry_->setRetentionPool(sourceRetention_);
        (void)validationService();
        if(!eraseQueries_)eraseQueries_=std::make_shared<internal::EraseMaskPathCache>();
        eraseQueries_->setDrawingResidency(internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setResidentUpperBound(cpuPendingPreparation_?internal::maskResidencyPolicy(renderCacheOptions_).exact:internal::maskResidencyPolicy(renderCacheOptions_).drawing);eraseQueries_->setRetentionPool(sourceRetention_);(void)validationService();renderCache_->maskHistory=eraseQueries_;
        renderCache_->sourcePool=sourceRetention_;renderCache_->preparedGeometry=preparedGeometry_;renderCache_->validationProofs=validationProofs_;
        renderCache_->budget=resourceBudget_;renderCache_->options=renderCacheOptions_;
        renderCache_->begin(plan,&provider,*acquired.frame.surface,resourceEpoch_,
            selectionOverlay?selectionOverlay->selectedObject():foundation::ObjectId{},true,targetInfo.backend,frozen);
        cache=renderCache_.get();execution.bindTargets(cache->executionTargets());
        if(gpuLiveV4){
            const auto navigation=std::weak_ptr<internal::SkiaNavigationTiles>(navigationTiles_);
            cache->reclaimPreparation=[this,navigation,frame=plan.frame,providerIdentity=&provider](std::size_t bytes){
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                // Live feedback reclaims only after a real admission denial.
                // Prefer disposable tiles to qualified wide-view planes.
                eraseInkSource_.reset();
                if(const auto tiles=navigation.lock())tiles->reclaimForExact(resourceBudget_,
                    renderCacheOptions_.sharedMaxBytes,bytes,frame,providerIdentity,resourceEpoch_,true);
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                navigationFallback_.reset();
                if(internal::releasedQuotaSatisfies(*resourceBudget_,renderCacheOptions_.sharedMaxBytes,bytes))return;
                navigationCache_.reset();
            };
        }
    }catch(const std::bad_alloc&){clearRenderCache();}
    AXIOM_FRAME_TIMING_END(feedbackCacheBeginTiming);
    if(!renderCache_){cache=nullptr;execution.unbindTargets();}
    if(!cache&&renderCacheOptions_.enabled&&renderCacheOptions_.gpuCoverageCandidate&&gpuContext&&
       std::any_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[](const auto& e){const auto* c=std::get_if<CompactStrokeReferenceCommand>(&e.command);return c&&c->content.get().stroke.config.algorithmVersion==4;})){
        provider.release();return BackendSubmissionResult::retry("transient prepared owner unavailable");
    }
    // This is a transient approximation on opaque paper. It cannot be a
    // navigation source or advance a canonical receipt. Locked or transformed
    // ink, unsupported objects and masks take the ordered path below.
    NavigationCache::ErasePreview preview;
    internal::VerifiedEraseCuts proof;
    bool backdropPending = false;
    const auto canPreview = [&] {
        const bool queued = identity.owner && identity.contributionCount;
        if (!publish || !cache || (!queued && !identity.directPartialContact) ||
            (targetInfo.backend != RenderTargetBackend::kWebGL2 &&
             targetInfo.backend != RenderTargetBackend::kD3D12) || !feedbackBare(selectionOverlay) ||
            pendingNavigation_ || plan.background.color[3] != 1)
            return false;
        // Preparation can reclaim navigation on an allocation failure. Pin
        // the source while using it, then recheck ownership before publishing.
        const auto base = navigationCache_;
        const auto mapping = queued && identity.submittedNavigation &&
            targetInfo.backend == RenderTargetBackend::kWebGL2
                ? NavigationCache::ReplayMapping::ProjectedErase : NavigationCache::ReplayMapping::Exact;
        if (!base || base->context != canvas->recordingContext() ||
            !base->inkReplayBasis(provider, plan, *canvas, resourceEpoch_, mapping)) return false;
        try {
            if (!base->collectErasePreview(plan, *this, preview) ||
                !base->prepareEraseTail(*canvas, *this, *cache, gpu, allowance)) return false;
            const auto result = base->prepareEraseBackdrop(preview, plan, *canvas, *this, gpu, allowance);
            if (result != NavigationCache::BackdropResult::Ready) {
                backdropPending = result == NavigationCache::BackdropResult::Pending && navigationCache_ == base;
                return false;
            }
            // A backdrop belongs to this exact source and resource epoch.
            // Subsequent moves can reuse it with the same mask-only proof.
            if (queued && targetInfo.backend == RenderTargetBackend::kWebGL2) {
                proof.owner = identity.owner;
                proof.generation = plan.frame.sceneGeneration.value();
                proof.scene = plan.frame.sceneReadToken.value();
                for (std::size_t i=0; i<preview.committed; ++i) {
                    if (!proof.retain(*preview.cuts[i], resourceBudget_)) {
                        proof = {};
                        break;
                    }
                }
            }
            if (base->eraseTail) base->eraseTail->plane.reset();
            return navigationCache_ == base;
        } catch (const std::bad_alloc&) {
            base->eraseTail.reset();
            return false;
        }
    };
    if (canPreview()) {
        const auto completion = provider.gpuCompletionService();
        if (provider.generation() != acquired.frame.generation ||
            (completion && completion->state() && completion->state()->abandoned.load())) {
            provider.release();
            return BackendSubmissionResult::rejected("transient target changed before publication");
        }
        if (internal::transientPublicationRefused() || visibleContents != acquired.frame.surface->generationID() ||
            visiblePresents != provider.presentCount()) {
            provider.release();
            return BackendSubmissionResult::retry("transient display changed during preparation");
        }
        partialEraseFrame_.reset();
        gpu.touch();
        navigationCache_->drawErasePreview(*canvas, preview);
        if (!temporaryBounds_.empty())
            drawTemporaryBounds(*canvas,plan.frame.metrics,plan.referenceDrawList.worldToView,temporaryBounds_,textResources_);
        navigationCache_->verifiedCuts = std::move(proof);
        provider.release();
        if (!gpu.finish()) return BackendSubmissionResult::rejected("transient GPU submission failed");
        const auto result = provider.present();
        if (result.code == BackendSubmissionCode::kAccepted) {
            cache->acknowledgeTransient();
            ++submissions_;
        }
        return result;
    }
    if (backdropPending) {
        provider.release();
        return BackendSubmissionResult::retry("erase backdrop preparation pending");
    }
    if (publish && cache && identity.contributionCount == 0 && !selectionOverlay->acquisitionOutline.empty() &&
        !selectionOverlay->creationPreview() && navigationCache_ &&
        navigationCache_->matchesScenePixels(provider, plan, *cache, resourceEpoch_)) {
        const auto completion = provider.gpuCompletionService();
        if (provider.generation() != acquired.frame.generation ||
            (completion && completion->state() && completion->state()->abandoned.load())) {
            provider.release();
            return BackendSubmissionResult::rejected("transient target changed before publication");
        }
        if (internal::transientPublicationRefused() || visibleContents != acquired.frame.surface->generationID() ||
            visiblePresents != provider.presentCount()) {
            provider.release();
            return BackendSubmissionResult::retry("transient display changed during preparation");
        }
        partialEraseFrame_.reset();
        gpu.touch();
        navigationCache_->drawScenePixels(*canvas);
        if (!temporaryBounds_.empty())
            drawTemporaryBounds(*canvas,plan.frame.metrics,plan.referenceDrawList.worldToView,temporaryBounds_,textResources_);
        internal::drawTransientChrome(*canvas, plan, *selectionOverlay);
        provider.release();
        if (!gpu.finish()) return BackendSubmissionResult::rejected("transient GPU submission failed");
        const auto result = provider.present();
        if (result.code == BackendSubmissionCode::kAccepted) {
            navigationCache_->sceneCacheFrame = cache->frameSequence();
            navigationCache_->usedForAcquisition = true;
            cache->acknowledgeTransient();
            ++submissions_;
        }
        return result;
    }
    AXIOM_PREPARED_TRACE(preparedTrace,preparedGeometry_,"edit");
    AXIOM_FRAME_TIMING_SCOPE(feedbackPrepareTiming,feedback_prepare);
    if(cache){
        const auto bodies=cache->prepareBodies(*canvas,plan,allowance);
        AXIOM_IF_EVENT("nc_prepare role=transient phase=bodies code=%u steps=%llu max_groups=%llu elapsed_us=%llu",unsigned(bodies),(unsigned long long)allowance.steps,(unsigned long long)allowance.limits.maxGroups,(unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-allowance.start).count());
        if(bodies!=internal::SkiaRenderCache::Preparation::kReady){
            provider.release();return bodies==internal::SkiaRenderCache::Preparation::kRejected?BackendSubmissionResult::rejected("transient body cannot fit preparation capacity"):BackendSubmissionResult::retry("transient body preparation pending");
        }
    }
    std::optional<internal::SkiaRenderCache::InkReplay> liveReplay;
    if(cache&&cache->stagedBodies()){
        // Staged composition replaces the disposable attempt, not the provider
        // display. Its real GPU epoch still owns any in-flight pixel lease.
        transientDisplay_.reset();
        const auto base=navigationCache_;
        if(base&&publish&&!keepTransformScene&&gpuLiveV4&&temporaryBounds_.empty()&&feedbackBare(selectionOverlay)&&cache->eraseDamage().active){
            const auto& change=cache->eraseDamage();
            // Later moves only replace the new damage in a proven previous
            // display. A lost/failed target must first restore all live masks.
            if(change.continuous&&previousErase&&provider.describe().capabilities.supportsPartialUpdate&&
               previousErase->matches(provider,*acquired.frame.surface,plan,*cache,resourceEpoch_)&&
               base->inkReplayBasis(provider,plan,*canvas,resourceEpoch_)&&base->matches(&provider,plan.frame)&&
               base->valid.full(base->worldBounds())){
                const auto clip=change.bounds?base->inkClip(plan,*change.bounds):std::optional{SkIRect::MakeEmpty()};
                if(clip)liveReplay=internal::SkiaRenderCache::InkReplay{base->image.get(),*clip,0,true};
            }
            if(!liveReplay)liveReplay=base->liveInkReplay(provider,plan,*canvas,resourceEpoch_,*cache);
            if(liveReplay)allowance.limits.maxGroups=64;
        }
        const auto staged=cache->prepareWorkingSet(*canvas,plan,allowance,images_,&textResources_,true,
            keepTransformScene?nullptr:selectionOverlay,liveReplay?&*liveReplay:nullptr);
        if(staged!=internal::SkiaRenderCache::Preparation::kReady){
            provider.release();return staged==internal::SkiaRenderCache::Preparation::kRejected?BackendSubmissionResult::rejected("transient working set cannot fit staging capacity"):BackendSubmissionResult::retry("transient working set pending");
        }
    }
    if(gpuLiveV4&&renderCacheOptions_.enabled&&cache&&!cache->stagedBodies()){
        const auto material=cache->prepareTransientMaterial(*canvas,plan,allowance,images_,&textResources_);
        AXIOM_IF_EVENT("nc_prepare role=transient phase=material code=%u steps=%llu max_groups=%llu elapsed_us=%llu",unsigned(material),(unsigned long long)allowance.steps,(unsigned long long)allowance.limits.maxGroups,(unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-allowance.start).count());
        if(material!=internal::SkiaRenderCache::Preparation::kReady){
            provider.release();return material==internal::SkiaRenderCache::Preparation::kRejected?
                BackendSubmissionResult::rejected("transient material capacity rejected"):
                BackendSubmissionResult::retry("transient material preparation pending");
        }
    }
    AXIOM_FRAME_TIMING_END(feedbackPrepareTiming);
    if(gpu.ready())gpu.touch();
    AXIOM_FRAME_TIMING_SCOPE(feedbackDamageTiming,feedback_damage);
    // Selection/creation transient presentation is a complete replacement
    // frame for the overlay window.  Drawing only the moved object on a
    // transparent surface leaves the old canonical pixels visible underneath
    // it, which looks like a duplicated object during a drag.  The reference
    // plan already contains any transient transform overrides, so render the
    // whole scene first and then add the editing chrome.
    const auto includeInk=!selectionOverlay->creationPreview().has_value();
    const bool bareOverlay=!selectionOverlay->selectionOutline().visible&&!selectionOverlay->creationPreview()&&
        !selectionOverlay->connectorFeedbackVisible()&&!selectionOverlay->creationHover()&&!selectionOverlay->textBox&&!selectionOverlay->textCaret&&
        selectionOverlay->textSelection.empty()&&selectionOverlay->readOnlyOutlines.empty()&&
        selectionOverlay->candidateOutlines.empty()&&selectionOverlay->acquisitionOutline.empty()&&
        selectionOverlay->guides().empty()&&selectionOverlay->attachmentPoints().empty();
    const bool compactInkOnly=std::none_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[](const auto& entry){
        return std::holds_alternative<VectorStrokeReferenceCommand>(entry.command)||std::holds_alternative<DabStrokeReferenceCommand>(entry.command)||
            std::holds_alternative<BrushStrokeReferenceCommand>(entry.command)||std::holds_alternative<DabBrushStrokeReferenceCommand>(entry.command);
    });
    const bool persistentErase=temporaryBounds_.empty()&&compactInkOnly&&cache&&(!cache->stagedBodies()||liveReplay)&&renderCacheOptions_.enabled&&bareOverlay&&cache->eraseDamage().active&&
        !renderCacheOptions_.tileCandidate&&canvas->getTotalMatrix().isIdentity()&&
        canvas->isClipRect()&&canvas->getDeviceClipBounds()==SkIRect::MakeWH(acquired.frame.surface->width(),acquired.frame.surface->height())&&
        provider.describe().capabilities.supportsPartialUpdate;
    bool incremental=persistentErase&&!cache->stagedBodies()&&cache->eraseDamage().continuous&&previousErase&&
        previousErase->matches(provider,*acquired.frame.surface,plan,*cache,resourceEpoch_);
    // A fresh eraser contact has no preceding feedback frame. A proven
    // canonical plane can supply everything outside the complete live mask.
    // Keep its owner alive through scratch admission and the final copy.
    const auto seed=(!incremental && persistentErase && publish && !keepTransformScene &&
        !cache->stagedBodies() && gpuContext && (plan.referenceDrawList.entries.size()>renderCacheOptions_.maxEntries ||
         std::uint64_t(acquired.frame.surface->width())*acquired.frame.surface->height()*16<=renderCacheOptions_.sharedMaxBytes))
        ?navigationCache_:nullptr;
    std::optional<internal::SkiaRenderCache::InkReplay> initialErase;
    if(seed && (!renderCacheOptions_.roundTextureBytes || seed->context==canvas->recordingContext()) &&
       std::all_of(plan.referenceDrawList.entries.begin(),plan.referenceDrawList.entries.end(),[](const auto& entry){
        const auto* stroke=std::get_if<CompactStrokeReferenceCommand>(&entry.command);
        if(!stroke || entry.geometryChunked || entry.presentationOpacity!=1)return false;
        const auto& config=stroke->content.get().stroke.config;
        return config.algorithmVersion==1 && config.family==foundation::InkFamily::kRound;
    })){
        initialErase=seed->liveInkReplay(provider,plan,*canvas,resourceEpoch_,*cache);
        incremental=initialErase.has_value();
    }
    if(incremental&&!cache->prepareEraseDamage(*canvas,gpuLiveV4)){
        if(gpuLiveV4){provider.release();return BackendSubmissionResult::retry("live erase work surface unavailable");}
        initialErase.reset();
        incremental=false;
    }
    // Preserve the full frame's coverage tile origin and dimensions. A narrow
    // clip changes how many tiles are needed, never their AA/noise sampling grid.
    SkIRect originalClip;
    {SkAutoCanvasRestore restore(canvas,true);
        const auto& m=plan.frame.metrics;
        canvas->scale(static_cast<float>(m.physicalWidth)/m.logicalWidth,
                      static_cast<float>(m.physicalHeight)/m.logicalHeight);
        const auto& c=plan.referenceDrawList.viewportClip;canvas->clipRect(SkRect::MakeLTRB(c.left,c.top,c.right,c.bottom));
        originalClip=canvas->getDeviceClipBounds();}
    const internal::CompactDeviceGrid deviceGrid{originalClip.left(),originalClip.top(),originalClip.right(),originalClip.bottom()};
    const bool staged=cache&&cache->stagedBodies();
    AXIOM_FRAME_TIMING_END(feedbackDamageTiming);
    AXIOM_FRAME_TIMING_SCOPE(feedbackTargetTiming,feedback_target);
    if(!staged){
        const auto compatible=[&]{return transientDisplay_&&(!pendingNavigation_||pendingNavigation_->display!=transientDisplay_)&&transientDisplay_->surface&&
            transientDisplay_->surface->imageInfo()==acquired.frame.surface->imageInfo()&&
            transientDisplay_->surface->recordingContext()==acquired.frame.surface->recordingContext()&&
            (!transientDisplay_->epoch||resourceBudget_->gpuEpochRetired(transientDisplay_->epoch));};
        if(!compatible())transientDisplay_.reset();
        if(!transientDisplay_){
            AXIOM_FRAME_TIMING_ADD(feedback_surface_allocations,1);
            AXIOM_FRAME_TIMING_ADD(feedback_allocated_bytes,std::uint64_t(acquired.frame.surface->width())*acquired.frame.surface->height()*4);
            const auto bytes=sizeof(internal::TransientDisplaySurface)+128;
            const auto token=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kRecorded,bytes);
            if(!token){provider.release();return BackendSubmissionResult::retry("transient display metadata pending");}
            resources::ResourceLease metadata(resourceBudget_,*token);
            try{transientDisplay_=std::make_shared<internal::TransientDisplaySurface>();}
            catch(const std::bad_alloc&){provider.release();return BackendSubmissionResult::retry("transient display metadata unavailable");}
            transientDisplay_->metadata=std::move(metadata);
            if(cache){
                if(!cache->acquireTransientSurface(*canvas,transientDisplay_->surface,transientDisplay_->pixels)){
                    transientDisplay_.reset();provider.release();return BackendSubmissionResult::retry("transient display target pending");
                }
            }else{
                const auto info=acquired.frame.surface->imageInfo();const auto pixelBytes=std::size_t(info.width())*info.height()*4;
                const auto pixels=internal::reserveWithValidationReclaim(resourceBudget_,validationProofs_.get(),resources::ResourceClass::kCanonicalFrame,pixelBytes);
                if(!pixels){transientDisplay_.reset();provider.release();return BackendSubmissionResult::retry("transient display target pending");}
                transientDisplay_->pixels=resources::ResourceLease(resourceBudget_,*pixels);
                transientDisplay_->surface=canvas->makeSurface(info);
                if(!transientDisplay_->surface){transientDisplay_.reset();provider.release();return BackendSubmissionResult::retry("transient display target unavailable");}
            }
        }
        (void)transientDisplay_->pixels.markGpuUse();transientDisplay_->epoch=gpu.epoch();
        // The damage attempt must inherit a complete frame before clipping.
        // A retained image has a different charged surface, never hidden COW.
        if(initialErase){
            seed->drawScenePixels(*transientDisplay_->surface->getCanvas());
        }else if(incremental&&pendingNavigation_&&pendingNavigation_->display!=transientDisplay_){
            AXIOM_FRAME_TIMING_SCOPE(feedbackInheritTiming,feedback_inherit);
            AXIOM_FRAME_TIMING_ADD(feedback_inherit_bytes,std::uint64_t(acquired.frame.surface->width())*acquired.frame.surface->height()*4);
            auto* into=transientDisplay_->surface->getCanvas();into->resetMatrix();
            pendingNavigation_->display->pixels.markGpuUse();pendingNavigation_->display->epoch=gpu.epoch();
            SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);into->drawImage(pendingNavigation_->image,0,0,SkSamplingOptions{},&copy);
        }
        canvas=transientDisplay_->surface->getCanvas();
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS) || defined(AXIOM_G5_UR0_DIAGNOSTICS)
        internal::transientDisplayAttempt=transientDisplay_;
#endif
    }
    AXIOM_FRAME_TIMING_END(feedbackTargetTiming);
    SkAutoCanvasRestore damageRestore(canvas,false);
    if(staged)incremental=false;
    if(incremental) {
        canvas->save();canvas->resetMatrix();
        SkIRect clip=SkIRect::MakeEmpty();
        if(initialErase)clip=initialErase->clip;
        else if(const auto& bounds=cache->eraseDamage().bounds) {
            const auto& v=plan.referenceDrawList.worldToView;const auto& m=plan.frame.metrics;
            const double sx=static_cast<float>(m.physicalWidth)/m.logicalWidth;
            const double sy=static_cast<float>(m.physicalHeight)/m.logicalHeight;
            SkMatrix matrix;matrix.setAll(static_cast<SkScalar>(v.a*sx),static_cast<SkScalar>(v.c*sx),
                static_cast<SkScalar>(v.tx*sx),static_cast<SkScalar>(v.b*sy),
                static_cast<SkScalar>(v.d*sy),static_cast<SkScalar>(v.ty*sy),0,0,1);
            auto area=matrix.mapRect(SkRect::MakeLTRB(bounds->left,bounds->top,bounds->right,bounds->bottom));
            area.outset(3,3); // Include stroke AA and inverse-affine rounding.
            if(!area.isFinite()){damageRestore.restore();incremental=false;}
            else if(area.intersect(SkRect::Make(canvas->getDeviceClipBounds())))area.roundOut(&clip);
        }
        if(incremental)canvas->clipIRect(clip);
    }
    const bool stagedDelta=liveReplay&&liveReplay->damageOnly;
    if(cache&&cache->eraseDamage().active) {
        if(incremental||stagedDelta){
            const auto clip=stagedDelta?liveReplay->clip:canvas->getDeviceClipBounds();
            ++cache->work.eraseDamageFrames;
            cache->work.eraseDamagePixels+=std::uint64_t(clip.width())*clip.height();}
        else ++cache->work.eraseFullFrames;
    }
    AXIOM_FRAME_TIMING_SET(feedback_incremental,incremental||stagedDelta);
    AXIOM_FRAME_TIMING_SCOPE(feedbackSceneTiming,feedback_scene);
    BackendSubmissionResult scene=BackendSubmissionResult::accepted();
    const auto sceneSaveCount=canvas->getSaveCount();
    try {
        if(!incremental||!canvas->getDeviceClipBounds().isEmpty()) {
            if(staged){if(!cache->completedFrame())scene=BackendSubmissionResult::retry("transient staged frame unavailable");}
            else if(cache){if(!cache->drawTransientScene(*canvas,plan,images_,&textResources_,includeInk,incremental,&deviceGrid,
                selectionOverlay->active() && selectionOverlay->selectionOutline().visible &&
                !selectionOverlay->creationPreview() && !selectionOverlay->connectorFeedbackVisible()&&!selectionOverlay->creationHover() &&
                !selectionOverlay->textCaret && !selectionOverlay->textBox &&
                selectionOverlay->readOnlyOutlines.empty() && selectionOverlay->candidateOutlines.empty() &&
                selectionOverlay->acquisitionOutline.empty()))
                scene=BackendSubmissionResult::retry("erase feedback allocation unavailable");}
            else scene=internal::drawReferencePlanToSkCanvas(*canvas,plan,images_,&textResources_,includeInk,nullptr,nullptr,validationProofs_.get());
        }
    }catch(const std::bad_alloc&){
        canvas->restoreToCount(sceneSaveCount);clearRenderCache();
        scene=BackendSubmissionResult::retry("transient scene allocation unavailable");
    }
    if(execution.pending()||execution.rejected())scene=execution.rejected()?BackendSubmissionResult::rejected("execution target rejected"):BackendSubmissionResult::retry("coverage target pending");
    if (scene.code != BackendSubmissionCode::kAccepted) {
        damageRestore.restore();
        provider.release();
        return scene;
    }
    if (selectionOverlay->creationPreview()&&(!cache||!cache->stagedBodies())) {
        internal::drawTransientObjectToSkCanvas(*canvas, plan,
                                                 *selectionOverlay->creationPreview(),selectionOverlay->creationRoute());
        internal::drawInkEntriesToSkCanvas(*canvas, plan, images_, &textResources_,cache,true);
    }
    if(!staged && !keepTransformScene)internal::drawTransientChrome(*canvas,plan,*selectionOverlay);
    const auto publicationClip=canvas->getDeviceClipBounds();
    damageRestore.restore();
    AXIOM_FRAME_TIMING_END(feedbackSceneTiming);
    AXIOM_FRAME_TIMING_SCOPE(feedbackSnapshotTiming,feedback_snapshot);
    sk_sp<SkImage> completed;
    if(staged){const auto prepared=cache->completedFrame();prepared->markGpuUse();completed=prepared->image;}
    else completed=transientDisplay_->surface->makeImageSnapshot();
    AXIOM_FRAME_TIMING_END(feedbackSnapshotTiming);
    if(!completed){provider.release();return BackendSubmissionResult::retry("transient display snapshot pending");}
    if(internal::transientPublicationRefused()){
        provider.release();return BackendSubmissionResult::retry("transient publication refused before target write");
    }
    const auto completion=provider.gpuCompletionService();
    if(provider.generation()!=acquired.frame.generation||
       (completion&&completion->state()&&completion->state()->abandoned.load())){
        partialEraseFrame_.reset();provider.release();return BackendSubmissionResult::rejected("transient target changed before publication");
    }
    if(visibleContents!=acquired.frame.surface->generationID()||visiblePresents!=provider.presentCount()){
        partialEraseFrame_.reset();provider.release();return BackendSubmissionResult::retry("transient display changed during preparation");
    }
    if(!publish){
        provider.release();
        {AXIOM_FRAME_TIMING_SCOPE(feedbackFinishTiming,feedback_finish);if(!gpu.finish())return BackendSubmissionResult::rejected("pending feedback preparation GPU failure");}
        try{
            AXIOM_FRAME_TIMING_SCOPE(feedbackRetentionTiming,feedback_retention);
            std::size_t bytes=sizeof(NavigationCache)+128;for(const auto& e:plan.referenceDrawList.entries)bytes+=sizeof(ReferenceTraversalEntry)+internal::frameSourceMetadataBytes(e)+8*sizeof(internal::SourceRetentions::value_type);
            if(!identity.owner||!transientDisplay_||bytes>std::min<std::size_t>(8U*1048576U,renderCacheOptions_.maxEntryBytes))return BackendSubmissionResult::retry("pending feedback witness capacity");
            const auto token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true);if(!token)return BackendSubmissionResult::retry("pending feedback witness quota");
            resources::ResourceLease metadata(resourceBudget_,*token);auto hold=std::make_shared<NavigationCache>();hold->feedbackMetadata=std::move(metadata);
            for(const auto& e:plan.referenceDrawList.entries){auto pins=sourceRetention_->getFrame(e,resourceBudget_,true);if(!pins)return BackendSubmissionResult::retry("pending feedback payload quota");hold->feedbackPayloads.insert(hold->feedbackPayloads.end(),pins->begin(),pins->end());}
            hold->provider=&provider;hold->display=transientDisplay_;hold->image=completed;hold->context=acquired.frame.surface->recordingContext();hold->frame=std::make_unique<FrameState>(plan.frame);hold->transform=plan.referenceDrawList.worldToView;hold->presentation=identity;hold->resource=resourceEpoch_;hold->proofSemantic=plan.frame.sceneGeneration.value();hold->proofScene=plan.frame.sceneReadToken.value();hold->isolate=plan.isolateEraseMasks;hold->background=plan.background;hold->feedbackSources=plan.referenceDrawList.entries;pendingNavigation_=std::move(hold);
            if(cache)cache->acknowledgeTransient();
            return BackendSubmissionResult::accepted();
        }catch(const std::bad_alloc&){return BackendSubmissionResult::retry("pending feedback witness allocation");}
    }
    // The only provider write in this function. The complete pixels are ready,
    // using the same physical grid and Src (not another opacity application).
    {AXIOM_FRAME_TIMING_SCOPE(feedbackPublishTiming,feedback_publish);
        SkAutoCanvasRestore restoreVisibleCanvas(visibleCanvas,true);visibleCanvas->resetMatrix();
        if(stagedDelta)visibleCanvas->clipIRect(liveReplay->clip);
        // A seeded frame replaces stale chrome and old feedback as well.
        else if(incremental&&!initialErase)visibleCanvas->clipIRect(publicationClip);
        SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
        visibleCanvas->drawImage(completed,0,0,SkSamplingOptions{},&paint);
        if (keepTransformScene) internal::drawTransientChrome(*visibleCanvas,plan,*selectionOverlay);
    }
    if (!temporaryBounds_.empty())
        drawTemporaryBounds(*visibleCanvas,plan.frame.metrics,plan.referenceDrawList.worldToView,temporaryBounds_,textResources_);
    std::shared_ptr<PartialEraseFrame> candidate;
    if(persistentErase)try {
        const auto token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,sizeof(PartialEraseFrame)+128,true);
        if(token){resources::ResourceLease metadata(resourceBudget_,*token);
        candidate=std::make_shared<PartialEraseFrame>(plan);candidate->metadata=std::move(metadata);candidate->provider=&provider;
        candidate->surface=acquired.frame.surface;candidate->cache=cache;
        candidate->sequence=cache->frameSequence();candidate->resource=resourceEpoch_;
        candidate->contents=acquired.frame.surface->generationID();}
    }catch(const std::bad_alloc&){} // Optional validity; next frame fully replaces.
    provider.release();
    {AXIOM_FRAME_TIMING_SCOPE(feedbackFinishTiming,feedback_finish);
        if(!gpu.finish()){partialEraseFrame_.reset();return BackendSubmissionResult::rejected("transient GPU submission failed");}}
    AXIOM_FRAME_TIMING_SCOPE(feedbackPresentTiming,feedback_present);
    G5_SCOPE(g5Present,g5::Tag::provider,g5::Purpose::none);
    const auto presented=provider.present();
    G5_SCOPE_END(g5Present);
    AXIOM_FRAME_TIMING_END(feedbackPresentTiming);
    G5_OBSERVE(g5::Kind::Submit,g5::Tag::provider,true,plan.frame.viewId.value(),plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.surfaceGeneration.value(),plan.frame.metricsGeneration.value(),static_cast<unsigned>(presented.code));
    if(presented.code==BackendSubmissionCode::kAccepted){
        ++submissions_;++rasterizations_;
        if(cache)cache->acknowledgeTransient();
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
        std::uint64_t prefix=0,targets=0;
        for(const auto& entry:plan.referenceDrawList.entries)if(entry.presentationEraseActive&&!entry.presentationEraseMasks.empty()){
            ++targets;
            for(const auto& mask:entry.presentationEraseMasks)if(const auto* sweep=std::get_if<semantic::SweptCircleMask>(&mask.geometry)){
                auto count=static_cast<std::uint64_t>(sweep->segments.size()+1);
                if(sweep->segments.size()==1){const auto& tap=sweep->segments.front();if(tap.p0==tap.p1&&tap.control1==tap.p0.position&&tap.control2==tap.p0.position)count=1;}
                prefix=std::max(prefix,count);
            }
        }
        const auto work=renderCacheWork();
        G5_OBSERVE(g5::Kind::Submit,g5::Tag::moving_erase_progress,true,plan.frame.viewId.value(),plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value(),plan.frame.camera.generation.value(),plan.frame.surfaceGeneration.value(),plan.frame.metricsGeneration.value(),resourceEpoch_,prefix,targets,work.preparedBodyBuilds,work.preparationCoverageSteps,work.gpuCoverageTiles,work.cpuCoverageTiles);
#endif
        if (keepTransformScene && !incremental) try {
            const auto sources = internal::NavigationSourceSnapshot::capture(
                plan.referenceDrawList.entries,renderCacheOptions_,resourceBudget_,sourceRetention_);
            const auto token = sources ? resourceBudget_->reserve(resources::ResourceClass::kRecorded,
                sizeof(NavigationCache) + sizeof(FrameState) + 128, false) : std::nullopt;
            if (token) {
                resources::ResourceLease metadata(resourceBudget_, *token);
                auto held = std::make_shared<NavigationCache>();
                held->feedbackMetadata = std::move(metadata);
                held->provider = &provider;
                held->image = completed;
                held->frame = std::make_unique<FrameState>(plan.frame);
                held->transform = plan.referenceDrawList.worldToView;
                held->resource = resourceEpoch_;
                held->background = plan.background;
                held->isolate = plan.isolateEraseMasks;
                held->proofSemantic = plan.frame.sceneGeneration.value();
                held->proofScene = plan.frame.sceneReadToken.value();
                held->needsEditProof = true;
                held->sources = sources;
                held->valid.reset(held->worldBounds());
                if (staged) held->prepared = cache->completedFrame();
                else held->display = transientDisplay_;
                navigationFallback_ = std::move(held);
            }
        } catch (const std::bad_alloc&) { /* The published preview remains valid. */ }
        if(identity.owner&&bareOverlay&&!staged&&transientDisplay_&&plan.background.mode==foundation::BackgroundMode::kPlain&&!plan.transparentBackground&&plan.background.color[3]==1&&
           plan.referenceDrawList.viewportClip==foundation::WorldRect{0,0,plan.frame.metrics.logicalWidth,plan.frame.metrics.logicalHeight})try{
            AXIOM_FRAME_TIMING_SCOPE(feedbackRetentionTiming,feedback_retention);
            AXIOM_FRAME_TIMING_ADD(feedback_retained_bytes,std::uint64_t(acquired.frame.surface->width())*acquired.frame.surface->height()*4);
            std::size_t bytes=sizeof(NavigationCache)+128;for(const auto& e:plan.referenceDrawList.entries)bytes+=sizeof(ReferenceTraversalEntry)+internal::frameSourceMetadataBytes(e)+8*sizeof(internal::SourceRetentions::value_type);
            if(bytes<=std::min<std::size_t>(8U*1048576U,renderCacheOptions_.maxEntryBytes))if(const auto token=resourceBudget_->reserve(resources::ResourceClass::kRecorded,bytes,true)){
                resources::ResourceLease metadata(resourceBudget_,*token);
                auto hold=std::make_shared<NavigationCache>();hold->feedbackMetadata=std::move(metadata);bool retained=true;
                for(const auto& e:plan.referenceDrawList.entries){auto pins=sourceRetention_->getFrame(e,resourceBudget_,true);if(!pins){retained=false;break;}hold->feedbackPayloads.insert(hold->feedbackPayloads.end(),pins->begin(),pins->end());}
                if(retained){hold->provider=&provider;hold->display=transientDisplay_;hold->image=completed;hold->context=acquired.frame.surface->recordingContext();hold->frame=std::make_unique<FrameState>(plan.frame);hold->transform=plan.referenceDrawList.worldToView;hold->presentation=identity;hold->resource=resourceEpoch_;hold->proofSemantic=plan.frame.sceneGeneration.value();hold->proofScene=plan.frame.sceneReadToken.value();hold->isolate=plan.isolateEraseMasks;hold->background=plan.background;hold->feedbackSources=plan.referenceDrawList.entries;pendingNavigation_=std::move(hold);}
            }
        }catch(const std::bad_alloc&){} // Optional feedback; dirty exact retry remains.
        if(candidate)candidate->presents=provider.presentCount();partialEraseFrame_=std::move(candidate);
    }else partialEraseFrame_.reset();
    // Pixel publication has priority. CPU-only exact preparation may consume
    // only the remainder of this same invocation's existing allowance, even
    // when no coverage step was needed. It never delays publication readiness.
    AXIOM_FRAME_TIMING_SCOPE(feedbackQueryTiming,feedback_query);
    if(presented.code==BackendSubmissionCode::kAccepted&&eraseQueries_&&!cpuPendingPreparation_)
        eraseQueries_->prepareQueryPrefixes(plan.referenceDrawList.entries,resourceBudget_,
            renderCacheOptions_.maskHistoryMaxBytes(),allowance);
    return presented;
}

namespace {
bool drawSingleRoundCap(SkCanvas& canvas, const PreviewGeometry::Contour& contour,
                        const PreviewStyleOverride& style) {
    const auto& config = *contour.compactConfig;
    const auto& chunk = *contour.compactChunks;
    if (config.family != foundation::InkFamily::kRound ||
        config.materialVersion >= 3 || chunk.previous ||
        !chunk.contour.patches.empty() || chunk.contour.caps.size() != 1 ||
        style.blendMode > static_cast<unsigned>(SkBlendMode::kSrcOver)) return false;
    const auto& cap = chunk.contour.caps.front();
    const auto x = static_cast<float>(cap.x);
    const auto y = static_cast<float>(cap.y);
    const auto radius = static_cast<float>(cap.radius);
    if (!(radius > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius)) return false;
    const auto device = canvas.getTotalMatrix().mapRect(SkRect::MakeLTRB(x-radius,y-radius,x+radius,y+radius));
    // Limit direct cold drawing to a small cap including its AA fringe.
    if (!device.isFinite() || device.width()+4 > 64 || device.height()+4 > 64) return false;
    if (auto* cs = canvas.imageInfo().colorSpace(); cs && !cs->isSRGB()) return false;
    const auto effective = internal::previewCompactConfig(config, style);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor4f({float(effective.color[0]), float(effective.color[1]), float(effective.color[2]),
                      float(effective.color[3]*effective.opacity)}, nullptr);
    canvas.clear(SK_ColorTRANSPARENT);
    canvas.drawCircle(x, y, radius, paint);
    return true;
}
}

bool SkiaRenderer::prepareMaterialPreview(SkiaSurfaceProvider& provider,
                                          const foundation::InkBrushConfig& config) noexcept {
    const bool textured = (config.family == foundation::InkFamily::kChalk && config.algorithmVersion == 6) ||
        (config.family == foundation::InkFamily::kCrayon && config.algorithmVersion == 5);
    if (!textured || config.materialVersion >= 32 || !renderCacheOptions_.enabled) return false;
    const auto completion = provider.gpuCompletionService();
    const auto context = completion ? completion->state() : nullptr;
    if (!context || context->abandoned.load()) return false;

    // Skia caches programs on the physical context. Brush size, color,
    // pressure and seed are uniforms, not additional shader variants.
    auto& warm = previewWarmup_;
    if (warm.lifetime != context->lifetime) warm = PreviewWarmup{context->lifetime};
    const auto key = std::uint32_t{1} << config.materialVersion;
    if (warm.completed & key) return false;
    using Step = PreviewWarmup::Step;
    if (warm.selected != key) {
        // Give selection / first presentation an opportunity to reach the
        // browser before recording any optional work.
        warm.selected = key;
        warm.step = Step::Copy;
        return true;
    }

    // One attempt per variant and context. Failure just leaves the regular
    // preview path to compile on demand, without keeping the frame pump busy.
    warm.completed |= key;
    try {
        const auto acquired = provider.acquire();
        if (acquired.code != SkiaSurfaceAcquireCode::kAcquired) return false;
        struct Release {
            SkiaSurfaceProvider& provider;
            ~Release() { provider.release(); }
        } release{provider};
        auto* surface = acquired.frame.surface;
        if (!surface || acquired.frame.generation != provider.generation()) return false;
        auto* direct = GrAsDirectContext(surface->recordingContext());
        if (!direct || direct->abandoned()) return false;
        const auto info = surface->imageInfo().makeWH(32, 32);
        const auto bytes = 2 * info.computeMinByteSize();
        if (bytes > renderCacheOptions_.maxEntryBytes) return false;
        if (!resourceBudget_) resourceBudget_ = std::make_shared<resources::ResourceBudgetManager>(
            resources::BudgetLimits{renderCacheOptions_.maxBytes, renderCacheOptions_.sharedMaxBytes});
        if (!gpuRetirements_) gpuRetirements_ = std::make_shared<internal::GpuResourceRetirement>();
        const auto token = resourceBudget_->reserve(resources::ResourceClass::kScratch, bytes, false);
        if (!token) return false;
        resources::ResourceLease lease(resourceBudget_, *token);
        internal::SkiaGpuLifetime gpu(*gpuRetirements_, resourceBudget_, provider, direct,
            resources::resourceClassMask(resources::ResourceClass::kScratch), 0);
        if (!gpu.ready()) return false;
        auto source = surface->makeSurface(info);
        auto target = surface->makeSurface(info);
        if (!source || !target || !lease.markGpuUse()) return false;
        // Exercise the same copy, coverage and material shaders in separate
        // idle frames. Neither the provider's pixels nor a contact's retained
        // coverage are touched, and no presentation receipt is generated.
        gpu.touch(true);
        source->getCanvas()->clear(SK_ColorBLACK);
        auto* canvas = target->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        if (warm.step == Step::Coverage) {
            const std::array<foundation::InkKnot, 2> knots{{{5, 5, 32768}, {10, 11, 32768}}};
            internal::drawCompactCoverageToSkCanvas(*canvas, config, knots, 0, ink::compactLength(knots), 1);
        } else {
            const auto image = source->makeTemporaryImage();
            if (!image) return false;
            if (warm.step == Step::Copy) canvas->drawImage(image, 0, 0);
            else internal::compositeCompactCoverageToSkCanvas(*canvas, *image, config, 1);
        }
        if (!gpu.finish()) return false;
        if (warm.step != Step::Composite) {
            warm.completed &= ~key;
            warm.step = warm.step == Step::Copy ? Step::Coverage : Step::Composite;
        }
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const std::runtime_error&) {
        return false;
    }
}

BackendSubmissionResult SkiaRenderer::renderPreview(
    SkiaSurfaceProvider& provider, const PreviewGeometry& geometry,
    const PreviewStyleOverride& style) {
    G5_SCOPE(g5Preview,g5::Tag::preview,g5::Purpose::none);
    G5_ROUTE(g5Route,g5::Route::preview_tail);

    if (geometry.revision == 0U || geometry.surfaceGeneration.value() == 0U ||
        !std::isfinite(geometry.viewport.scale) || geometry.viewport.scale <= 0.0F ||
        !std::isfinite(geometry.viewport.translationX) ||
        !std::isfinite(geometry.viewport.translationY) ||
        !std::isfinite(geometry.logicalToPhysicalX) || geometry.logicalToPhysicalX <= 0.0F ||
        !std::isfinite(geometry.logicalToPhysicalY) || geometry.logicalToPhysicalY <= 0.0F ||
        provider.generation() != geometry.surfaceGeneration.value()) {
        return BackendSubmissionResult::rejected("invalid preview geometry or surface generation");
    }
    if (materialCache_ && &materialCache_->provider != &provider) {
        clearCompactCache();
        serviceCompactRetirements();
        if (materialCache_) return BackendSubmissionResult::retry("previous preview context unavailable");
    }
    const auto acquired = provider.acquire();
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return acquired.code == SkiaSurfaceAcquireCode::kUnavailable
            ? BackendSubmissionResult::retry(acquired.message)
            : BackendSubmissionResult::rejected(acquired.message);
    }
    if (acquired.frame.generation != geometry.surfaceGeneration.value()) {
        provider.release();
        return BackendSubmissionResult::rejected("stale preview surface generation");
    }
    auto& surface = *acquired.frame.surface;
    const bool hasMaterials = std::any_of(geometry.contours.begin(), geometry.contours.end(),
        [&](const auto& c) { return internal::isGpuMaterialContour(c, surface); });
    if (materialCache_ && (!hasMaterials || !materialCache_->matches(surface, geometry))) {
        if (materialCache_->context.get() == surface.recordingContext() || materialCache_->context->abandoned())
            materialCache_.reset();
        else
            clearCompactCache();
    }
    if (!applyCompactInvalidations(&provider, surface.recordingContext())) {
        provider.release();
        return BackendSubmissionResult::retry("preview context retirement pending");
    }
    pollGpuRetirements();
    try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    }catch(const std::bad_alloc&){provider.release();return BackendSubmissionResult::retry("preview completion metadata unavailable");}
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,GrAsDirectContext(acquired.frame.surface->recordingContext()),resources::kPixelResourceClasses,resources::kPixelResourceClasses,internal::validationPressure(validationProofs_,resourceBudget_));
    if(!gpu.ready()){provider.release();return BackendSubmissionResult::rejected("preview GPU completion unavailable");}
    internal::MaterialPreviewFrame materialFrame;
    if (hasMaterials) {
        try {
            if (!materialCache_) materialCache_ = std::make_shared<internal::MaterialPreviewCache>(provider, surface, geometry);
            // A mixed frame may also need the v4 local scratch and a legacy
            // Direct tile. Leave room for that work when admitting full-view planes.
            auto matrix = surface.getCanvas()->getTotalMatrix();
            matrix.preScale(geometry.logicalToPhysicalX, geometry.logicalToPhysicalY);
            matrix.preTranslate(geometry.viewport.translationX, geometry.viewport.translationY);
            matrix.preScale(geometry.viewport.scale, geometry.viewport.scale);
            const auto scratch = internal::CompactPreviewCoverage::scratchSize(
                geometry, matrix, surface.getCanvas()->getDeviceClipBounds());
            const bool legacy = std::any_of(geometry.contours.begin(), geometry.contours.end(), [&](const auto& c) {
                return c.compactChunks && c.compactConfig && c.compactConfig->algorithmVersion != 4 &&
                       !internal::isGpuMaterialContour(c, surface);
            });
            const auto otherScratch = std::size_t(scratch.width()) * scratch.height() * 4 + (legacy ? 256*256*4 : 0);
            const auto admission = materialCache_->prepare(surface, geometry, style, renderCacheOptions_, resourceBudget_,
                                                            otherScratch, materialFrame);
            updateCompactWork();
            if (admission.code != BackendSubmissionCode::kAccepted) {
                provider.release();
                return admission;
            }
        } catch (const std::bad_alloc&) {
            provider.release();
            return BackendSubmissionResult::retry("material preview preparation unavailable");
        }
    }
    G5_OBSERVE(g5::Kind::Basis,g5::Tag::preview,true,geometry.documentEpoch,geometry.session,geometry.sessionGeneration,geometry.revision,geometry.surfaceGeneration.value(),resourceEpoch_,g5::bits(geometry.viewport.scale),g5::bits(geometry.viewport.translationX),g5::bits(geometry.viewport.translationY),static_cast<std::uint64_t>(acquired.frame.surface->width()),static_cast<std::uint64_t>(acquired.frame.surface->height()),g5::bits(geometry.logicalToPhysicalX),g5::bits(geometry.logicalToPhysicalY));
    gpu.touch();
    G5_TARGET(acquired.frame.surface,true);
    auto* canvas = acquired.frame.surface->getCanvas();
    const bool soleV4 = geometry.contours.size() == 1 && geometry.contours.front().compactChunks &&
        geometry.contours.front().compactConfig && geometry.contours.front().compactConfig->algorithmVersion == 4;
    canvas->save();
    canvas->scale(geometry.logicalToPhysicalX, geometry.logicalToPhysicalY);
    canvas->translate(geometry.viewport.translationX, geometry.viewport.translationY);
    canvas->scale(geometry.viewport.scale, geometry.viewport.scale);
    const bool direct = soleV4 && drawSingleRoundCap(*canvas, geometry.contours.front(), style);
    if (direct) {
        // The direct frame has no coverage-cache display witness. A following
        // curve must replace it through the regular complete-geometry path.
        compactCache_.reset();
        updateCompactWork();
        compactWork_.generatedKnots += geometry.contours.front().compactChunks->knots.size();
    } else if (!drawPreviewContours(provider, *acquired.frame.surface, geometry, style, soleV4, materialFrame)) {
        canvas->restore();
        provider.release();
        return BackendSubmissionResult::retry("preview coverage unavailable");
    }
    canvas->restore();
    const auto contents = soleV4 ? acquired.frame.surface->generationID() : 0;
    provider.release();
    if(!gpu.finish())return BackendSubmissionResult::rejected("preview GPU submission failed");
    ++submissions_;
    ++rasterizations_;
    const auto result = provider.present();
    if (soleV4 && !direct && result.code == BackendSubmissionCode::kAccepted)
        compactCache_->v4.at(geometry.contours.front().session).presented(provider, contents);
    return result;
}

void SkiaRenderer::takePreviewCoverage(SkiaRenderer& preview) noexcept {
    // Caller holds the preview render lock. Move only unsubmitted CPU
    // coverage. Neither context nor an in-flight display crosses owners.
    if(!preview.recentCoverage_ || preview.recentCoverage_->empty())return;
    try {
        if(!renderCache_)renderCache_=std::make_shared<internal::SkiaRenderCache>();
        if(renderCacheOptions_.roundTextureBytes && renderCache_->previewCoverage)preview.recentCoverage_->inherit(*renderCache_->previewCoverage);
        renderCache_->previewCoverage=std::move(preview.recentCoverage_);
    }catch(const std::bad_alloc&){}
}

bool SkiaRenderer::drawPreviewContours(SkiaSurfaceProvider& provider, SkSurface& surface,
                                       const PreviewGeometry& geometry, const PreviewStyleOverride& style,
                                       bool soleV4, const internal::MaterialPreviewFrame& materialFrame) {
    auto* canvas = surface.getCanvas();
    const auto scratchSize = internal::CompactPreviewCoverage::scratchSize(
        geometry, canvas->getTotalMatrix(), canvas->getDeviceClipBounds());
    const auto info = surface.imageInfo();
    const auto planeBytes = std::uint64_t(info.width()) * info.height() * 4;
    const bool hasCompact = std::any_of(geometry.contours.begin(), geometry.contours.end(),
        [&](const auto& c) { return c.compactConfig && c.compactChunks && !internal::isGpuMaterialContour(c, surface); });
    bool retainPrefix = false;
    bool partial = false;
    bool preserveSurface = false;
    auto bounds = SkIRect::MakeWH(info.width(), info.height());
    auto prefixBytes = planeBytes;
    if (hasCompact) {
        if (!compactCache_ || compactCache_->generation != geometry.surfaceGeneration.value() ||
            compactCache_->scale != geometry.viewport.scale || compactCache_->x != geometry.viewport.translationX ||
            compactCache_->y != geometry.viewport.translationY || compactCache_->px != geometry.logicalToPhysicalX ||
            compactCache_->py != geometry.logicalToPhysicalY || compactCache_->width != info.width() ||
            compactCache_->height != info.height()) {
            compactCache_ = std::make_shared<CompactCache>();
            compactCache_->generation = geometry.surfaceGeneration.value();
            compactCache_->scale = geometry.viewport.scale;
            compactCache_->x = geometry.viewport.translationX;
            compactCache_->y = geometry.viewport.translationY;
            compactCache_->px = geometry.logicalToPhysicalX;
            compactCache_->py = geometry.logicalToPhysicalY;
            compactCache_->width = info.width();
            compactCache_->height = info.height();
        }
        const auto capacity = std::min(renderCacheOptions_.maxBytes, renderCacheOptions_.sharedMaxBytes);
        const auto materialBytes = materialCache_ ? materialCache_->retainedBytes() + materialCache_->temporaryBytes() : 0;
        const auto scratchBytes = std::uint64_t(scratchSize.width()) * scratchSize.height() * 4;
        const auto available = std::min<std::uint64_t>(32U << 20, capacity - std::min(capacity, materialBytes));
        // Keep the same legacy coverage path: at <=8 MiB a stable and a
        // temporary plane must still fit. Larger views use clipped tiles.
        const auto legacyBytes = planeBytes <= (8U << 20) ? 2 * planeBytes : 256U * 256 * 4;
        const auto target = provider.describe();
        // Android presents from a persistent offscreen surface. Preserve only
        // the pixels under the mutable contour, even on a 4K display.
        partial = target.backend == RenderTargetBackend::kOpenGL &&
            target.capabilities.supportsPartialUpdate && target.profileId == "native-gles-preview" &&
            planeBytes > (8U << 20);
        retainPrefix = renderCacheOptions_.enabled && geometry.contours.size() >= 2 &&
            geometry.contours.size() <= 128 && canvas->isClipRect() &&
            canvas->getDeviceClipBounds() == SkIRect::MakeWH(info.width(), info.height()) &&
            (partial || target.backend == RenderTargetBackend::kD3D12) && surface.recordingContext() &&
            std::all_of(geometry.contours.begin(), geometry.contours.end(), [](const auto& c) {
                return c.compactChunks && c.compactConfig && (c.compactConfig->algorithmVersion == 1 ||
                                                             c.compactConfig->algorithmVersion == 4);
            });
        if (retainPrefix && partial) {
            bounds = internal::CompactPreviewCoverage::tailDamage(
                geometry.contours.back(), canvas->getTotalMatrix(), bounds);
            prefixBytes = std::uint64_t(bounds.width()) * bounds.height() * 4;
        }
        retainPrefix = retainPrefix && prefixBytes && prefixBytes <= renderCacheOptions_.maxEntryBytes &&
            prefixBytes + scratchBytes + legacyBytes <= available;
        auto& prior = compactCache_->prefix;
        if (prior && (!retainPrefix || partial != prior->tail.has_value() ||
            prior->bytes() + scratchBytes + legacyBytes > available ||
            (partial && (!prior->contents || prior->contents != surface.generationID())) ||
            !prior->matches(provider, surface, geometry, style) || !prior->lease.markGpuUse())) {
            prior.reset();
        }
        preserveSurface = partial && prior.has_value();
        // The previous patch may be larger than its replacement. The lease
        // manager also accounts for pending GPU reads after replacement.
        const auto reserved = retainPrefix ? std::max(prefixBytes, prior ? prior->bytes() : 0) : 0;
        compactCache_->prepare(geometry, surface, planeBytes, scratchBytes, available - reserved);
    } else {
        compactCache_.reset();
    }
    sk_sp<SkSurface> v4Scratch;
    if (!scratchSize.isEmpty()) {
        v4Scratch = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(scratchSize.width(), scratchSize.height()));
        if (!v4Scratch) {
            return false;
        }
    }
    if (!soleV4) {
        if (!preserveSurface) canvas->clear(SK_ColorTRANSPARENT);
        if (compactCache_) for (auto& [session, coverage] : compactCache_->v4) coverage.invalidateDisplay();
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kFill_Style);
    const auto blend = style.blendMode == 0U ? SkBlendMode::kSrcOver
                                              : static_cast<SkBlendMode>(style.blendMode);
    paint.setBlendMode(blend);
    // The preview contract defines opacityMultiplier as the effective
    // overlay opacity. The RGBA style alpha is descriptive metadata.
    const float alpha = style.overrideOpacity
        ? std::clamp(style.opacityMultiplier, 0.0F, 1.0F)
        : 1.0F;
    // The default PreviewStyleOverride is an amber transient tint;
    // callers such as the partial eraser can still provide an explicit color.
    const auto displayPaint = [&](float red, float green, float blue, float opacity) {
        const auto rgba = foundation::boardColor(style.colorMode, std::array{red, green, blue, opacity});
        return SkColor4f{rgba[0], rgba[1], rgba[2], rgba[3]};
    };
    paint.setColor4f(displayPaint(style.overrideColor ? style.red : 1.0F,
                                  style.overrideColor ? style.green : 0.62F,
                                  style.overrideColor ? style.blue : 0.04F, alpha), nullptr);
    auto drawOutline = [&](const auto& outline, const SkPaint& outlinePaint) {
        if (outline.empty()) return;
        canvas->drawPath(buildVectorBrushOutlineSkPath(
            std::span<const std::remove_cvref_t<decltype(outline.front())>>(
                outline.data(), outline.size())), outlinePaint);
    };
    auto drawDabs = [&](const auto& dabs, const SkPaint& dabPaint) {
        if constexpr (std::is_same_v<std::decay_t<decltype(dabs)>,
                                     std::vector<canvas::ink::BrushDab>>) {
            const auto materialRevision = dabs.empty() ? 0U : dabs.front().materialRevision;
            const auto materialMode = dabs.empty() ? 0U : dabs.front().materialMode;
            if (materialMode == 4U) {
                internal::drawPreviewMembraneDabsToSkCanvas(*canvas, dabs,
                    dabPaint.getColor4f().fR, dabPaint.getColor4f().fG,
                    dabPaint.getColor4f().fB, dabPaint.getColor4f().fA);
            } else if (materialRevision >= 3U) {
                internal::drawPreviewChalkDabsToSkCanvas(*canvas, dabs,
                    dabPaint.getColor4f().fR, dabPaint.getColor4f().fG,
                    dabPaint.getColor4f().fB, dabPaint.getColor4f().fA, materialRevision);
            } else {
                internal::drawPreviewDabsToSkCanvas(*canvas, dabs,
                    dabPaint.getColor4f().fR, dabPaint.getColor4f().fG,
                    dabPaint.getColor4f().fB, dabPaint.getColor4f().fA);
            }
        }
    };
    std::size_t materialIndex = 0;
    auto drawContour = [&](const PreviewGeometry::Contour& contour) {
        if(contour.compactConfig&&contour.compactChunks){
            const auto config = internal::previewCompactConfig(*contour.compactConfig, style);
            if (internal::isGpuMaterialContour(contour, surface)) {
                compactWork_.generatedKnots += materialCache_->draw(*canvas, geometry, contour, config, materialFrame.contours[materialIndex++]);
                return;
            }
            auto& cache = *compactCache_;
            if (config.algorithmVersion == 4) {
                auto& coverage = cache.v4.at(contour.session);
                if (v4Scratch) {
                    coverage.draw(provider, surface, geometry, contour,
                                  config, soleV4, *v4Scratch, compactWork_);
                } else {
                    coverage = internal::CompactPreviewCoverage{};
                    if (soleV4) canvas->clear(SK_ColorTRANSPARENT);
                }
                return;
            }
            // Persistent coverage is view-bounded and disposable. Large hosts
            // fall back to clipped reconstruction rather than exceed budget.
            const bool gpuMaterial=config.algorithmVersion==5||config.algorithmVersion==6;
            // Keep a 2x 1000x650 view incremental: two view surfaces fit the
            // existing 32MiB aggregate budget. Oversized views stay bounded.
            const std::uint64_t surfaceLimit=gpuMaterial?16*1024*1024:8*1024*1024;
            if(planeBytes>surfaceLimit || !cache.legacySlots){
                std::vector<const ink::BrushPreviewDelta::Chunk*> chunks;
                for(auto c=contour.compactChunks.get();c;c=c->previous.get())chunks.push_back(c);
                std::vector<foundation::InkKnot> knots;
                for(auto i=chunks.rbegin();i!=chunks.rend();++i)knots.insert(knots.end(),(*i)->knots.begin(),(*i)->knots.end());
                compactWork_.generatedKnots+=knots.size();
                internal::V1Coverage* stage=nullptr;
                if(config.algorithmVersion==1 && config.family==foundation::InkFamily::kRound &&
                   canvas->recordingContext() && renderCacheOptions_.enabled && knots.size()<=4096){
                    try {
                        if(!recentCoverage_)recentCoverage_=std::make_shared<internal::V1CoverageCache>();
                        stage=recentCoverage_->stage(contour.compactSeed,*contour.compactConfig,knots,
                            canvas->getTotalMatrix(),renderCacheOptions_,resourceBudget_);
                    }catch(const std::bad_alloc&){}
                }
                internal::drawCompactStrokeToSkCanvas(*canvas,config,knots,contour.compactSeed,nullptr,nullptr,
                    nullptr,false,nullptr,nullptr,nullptr,false,foundation::BoardColorMode::kLight,stage);
                return;
            }
            if (!cache.entries.contains(contour.session) && cache.entries.size() >= cache.legacySlots)
                cache.entries.erase(cache.entries.begin());
            auto& entry=cache.entries[contour.session];
            auto prefix=contour.compactChunks->previous;
            std::vector<const ink::BrushPreviewDelta::Chunk*> added;
            auto c=prefix;
            while(c&&c!=entry.prefix){added.push_back(c.get());c=c->previous;}
            if(!entry.surface||c!=entry.prefix||entry.config!=config){
                entry.surface=gpuMaterial?surface.makeSurface(info):SkSurfaces::Raster(info);
                if(!entry.surface)return;
                entry.surface->getCanvas()->clear(SK_ColorBLACK);entry.prefix.reset();added.clear();
                for(auto v=prefix;v;v=v->previous)added.push_back(v.get());
            }
            auto* stable=entry.surface->getCanvas();stable->save();
            stable->scale(geometry.logicalToPhysicalX,geometry.logicalToPhysicalY);
            stable->translate(geometry.viewport.translationX,geometry.viewport.translationY);stable->scale(geometry.viewport.scale,geometry.viewport.scale);
            for(auto i=added.rbegin();i!=added.rend();++i){compactWork_.generatedKnots+=(*i)->knots.size();internal::drawCompactCoverageToSkCanvas(*stable,config,(*i)->knots,(*i)->startDistance,contour.compactChunks->totalDistance,contour.compactSeed);}
            stable->restore();entry.prefix=prefix;entry.config=config;
            // Use the target backend, retaining one disposable scratch. A CPU
            // Raster here interprets every procedural shader pixel on Web.
            if(gpuMaterial&&!cache.scratch)cache.scratch=surface.makeSurface(info);
            auto combined=gpuMaterial?cache.scratch:SkSurfaces::Raster(info);if(!combined)return;
            auto* temporary=combined->getCanvas();temporary->resetMatrix();temporary->clear(SK_ColorBLACK);
            temporary->drawImage(entry.surface->makeImageSnapshot(),0,0);
            temporary->scale(geometry.logicalToPhysicalX,geometry.logicalToPhysicalY);
            temporary->translate(geometry.viewport.translationX,geometry.viewport.translationY);temporary->scale(geometry.viewport.scale,geometry.viewport.scale);
            compactWork_.generatedKnots+=contour.compactChunks->knots.size();
            internal::drawCompactCoverageToSkCanvas(*temporary,config,contour.compactChunks->knots,contour.compactChunks->startDistance,contour.compactChunks->totalDistance,contour.compactSeed);
            compositePreview(*canvas,*combined->makeImageSnapshot(),config,contour.compactSeed);
            return;
        }
        SkPaint contourPaint = paint;
        if (contour.hasPaint && style.preferCapturedPaint) {
            const float effectiveAlpha = std::clamp(contour.alpha * contour.opacity, 0.0F, 1.0F);
            contourPaint.setColor4f(displayPaint(contour.red, contour.green, contour.blue, effectiveAlpha), nullptr);
        }
        if (contour.fadingTrail) {
            drawFadingTrail(*canvas,*contour.fadingTrail,
                displayPaint(contour.red,contour.green,contour.blue,std::clamp(contour.alpha*contour.opacity,0.0F,1.0F)));
        } else if (contour.roundStroke) {
            const auto& stroke = *contour.roundStroke;
            if (stroke.points.empty() || !std::isfinite(stroke.radius) || stroke.radius <= 0) return;
            contourPaint.setStyle(SkPaint::kStroke_Style);
            contourPaint.setStrokeWidth(static_cast<float>(2 * stroke.radius));
            contourPaint.setStrokeCap(SkPaint::kRound_Cap);
            contourPaint.setStrokeJoin(SkPaint::kRound_Join);
            SkPathBuilder path;
            path.moveTo(static_cast<float>(stroke.points.front().x), static_cast<float>(stroke.points.front().y));
            bool hasLength = false;
            for (const auto& point : stroke.points) {
                path.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
                hasLength |= point.x != stroke.points.front().x || point.y != stroke.points.front().y;
            }
            if (hasLength) canvas->drawPath(path.detach(), contourPaint);
            else {
                contourPaint.setStyle(SkPaint::kFill_Style);
                canvas->drawCircle(static_cast<float>(stroke.points.front().x),
                    static_cast<float>(stroke.points.front().y), static_cast<float>(stroke.radius), contourPaint);
            }
        } else if (contour.dabs.empty()) drawOutline(contour.outline, contourPaint);
        else drawDabs(contour.dabs, contourPaint);
    };
    if (!geometry.contours.empty()) {
        std::size_t first = 0;
        if (retainPrefix && compactCache_->prefix) {
            const auto& prior = *compactCache_->prefix;
            // An append can keep the entire prior frame. On replacement,
            // restore the saved region before drawing the new tail.
            if (preserveSurface && prior.tail->matches(geometry.contours[prior.stamps.size()], style)) {
                first = prior.stamps.size() + 1;
            } else {
                SkAutoCanvasRestore restore(canvas, true);
                canvas->resetMatrix();
                SkPaint copy;
                copy.setBlendMode(SkBlendMode::kSrc);
                canvas->drawImage(prior.pixels, static_cast<SkScalar>(prior.bounds.left()),
                                  static_cast<SkScalar>(prior.bounds.top()), SkSamplingOptions{}, &copy);
                first = prior.stamps.size();
            }
        }
        for (auto i = first; i < geometry.contours.size(); ++i) {
            if (retainPrefix && i + 1 == geometry.contours.size()) {
                const auto& prior = compactCache_->prefix;
                if (!prior || prior->stamps.size() != i || prior->bounds != bounds)
                    compactCache_->rememberPrefix(provider, surface, geometry, style, resourceBudget_, prefixBytes, bounds);
            }
            drawContour(geometry.contours[i]);
        }
        if (partial && compactCache_->prefix) {
            compactCache_->prefix->contents = surface.generationID();
            compactCache_->prefix->tail = CompactCache::Stamp::capture(geometry.contours.back(), style);
        }
    } else {
        if (geometry.dabs.empty()) drawOutline(geometry.outline, paint);
        else drawDabs(geometry.dabs, paint);
    }
    updateCompactWork();
    return true;
}

BackendSubmissionResult SkiaRenderer::clearPreview(
    SkiaSurfaceProvider& provider, SurfaceGeneration generation) {
    if (generation.value() == 0U || provider.generation() != generation.value()) {
        return BackendSubmissionResult::rejected("stale preview clear generation");
    }
    const auto acquired = provider.acquire();
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return BackendSubmissionResult::rejected(acquired.message);
    }
    if (acquired.frame.generation != generation.value()) {
        provider.release();
        return BackendSubmissionResult::rejected("stale preview clear surface generation");
    }
    pollGpuRetirements();
    try{
        if(!resourceBudget_)resourceBudget_=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{renderCacheOptions_.maxBytes,renderCacheOptions_.sharedMaxBytes});
        if(!gpuRetirements_)gpuRetirements_=std::make_shared<internal::GpuResourceRetirement>();
    }catch(const std::bad_alloc&){provider.release();return BackendSubmissionResult::retry("preview clear completion metadata unavailable");}
    internal::SkiaGpuLifetime gpu(*gpuRetirements_,resourceBudget_,provider,GrAsDirectContext(acquired.frame.surface->recordingContext()),resources::kPixelResourceClasses,resources::kPixelResourceClasses,internal::validationPressure(validationProofs_,resourceBudget_));
    if(!gpu.ready()){provider.release();return BackendSubmissionResult::rejected("preview clear GPU completion unavailable");}
    gpu.touch();
    acquired.frame.surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    provider.release();
    if(!gpu.finish())return BackendSubmissionResult::rejected("preview clear GPU submission failed");
    ++submissions_;
    ++rasterizations_;
    auto result = provider.present();
    if (result.code == BackendSubmissionCode::kAccepted) {
        clearCompactCache();
        (void)releaseRetiredCompactResources(provider);
    }
    return result;
}

BackendSubmissionResult SkiaRenderer::renderPrimitives(
    SkiaSurfaceProvider& provider,
    std::span<const canvas::ink::BrushPrimitive> primitives,
    float scale, float translationX, float translationY) {
    if (!std::isfinite(scale) || scale <= 0.0F || !std::isfinite(translationX) || !std::isfinite(translationY)) {
        return BackendSubmissionResult::rejected("invalid Skia viewport transform");
    }
    const auto acquired = provider.acquire();
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return BackendSubmissionResult::rejected(acquired.message);
    }
    G5_TARGET(acquired.frame.surface,true);
    auto* canvas = acquired.frame.surface->getCanvas();
    canvas->clear(SK_ColorWHITE);
    canvas->save();
    canvas->translate(translationX, translationY);
    canvas->scale(scale, scale);
    internal::drawBrushPrimitivesToSkCanvas(*canvas, primitives);
    canvas->restore();
    provider.release();
    ++submissions_;
    ++rasterizations_;
    return provider.present();
}

BackendSubmissionResult SkiaRenderer::renderBrushPoints(
    SkiaSurfaceProvider& provider, std::span<const BrushRenderPoint> points,
    float scale, float translationX, float translationY) {
    std::vector<canvas::ink::BrushPrimitive> primitives;
    primitives.reserve(points.size());
    for (const auto& point : points) {
        canvas::ink::BrushPrimitive primitive;
        primitive.x = point.x;
        primitive.y = point.y;
        primitive.size = point.size;
        primitive.rotation = point.rotation;
        primitive.opacity = point.opacity;
        primitive.representation = static_cast<canvas::ink::BrushRepresentation>(point.representation);
        primitives.push_back(primitive);
    }
    return renderPrimitives(provider, primitives, scale, translationX, translationY);
}

BackendSubmissionResult SkiaRenderer::renderStrokes(
    SkiaSurfaceProvider& provider,
    std::span<const std::vector<CanonicalStrokePoint>> strokes,
    float scale, float translationX, float translationY) {
    if (!std::isfinite(scale) || scale <= 0.0F || !std::isfinite(translationX) || !std::isfinite(translationY)) {
        return BackendSubmissionResult::rejected("invalid Skia viewport transform");
    }
    const auto acquired = provider.acquire();
    if (acquired.code != SkiaSurfaceAcquireCode::kAcquired || acquired.frame.surface == nullptr) {
        return BackendSubmissionResult::rejected(acquired.message);
    }
    G5_TARGET(acquired.frame.surface,true);
    auto* canvas = acquired.frame.surface->getCanvas();
    canvas->clear(SK_ColorWHITE);
    canvas->save();
    canvas->translate(translationX, translationY);
    canvas->scale(scale, scale);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(SK_ColorBLUE);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setStrokeWidth(3.0F);
    for (const auto& stroke : strokes) {
        if (stroke.empty()) continue;
        if (stroke.size() == 1U) { canvas->drawCircle(stroke.front().x, stroke.front().y, 1.5F, paint); continue; }
        SkPathBuilder path;
        path.moveTo(stroke.front().x, stroke.front().y);
        if (stroke.size() == 2U) path.lineTo(stroke.back().x, stroke.back().y);
        else for (std::size_t i = 0; i + 1U < stroke.size(); ++i) {
            const auto& p0 = stroke[i == 0U ? i : i - 1U];
            const auto& p1 = stroke[i];
            const auto& p2 = stroke[i + 1U];
            const auto& p3 = stroke[i + 2U < stroke.size() ? i + 2U : i + 1U];
            path.cubicTo(p1.x + (p2.x - p0.x) / 6.0F, p1.y + (p2.y - p0.y) / 6.0F,
                         p2.x - (p3.x - p1.x) / 6.0F, p2.y - (p3.y - p1.y) / 6.0F, p2.x, p2.y);
        }
        canvas->drawPath(path.detach(), paint);
    }
    canvas->restore();
    provider.release();
    ++submissions_;
    ++rasterizations_;
    return provider.present();
}

} // namespace canvas::render
