#pragma once
#include "canvas/render/render_cache.hpp"
#include "canvas/render/render_target.hpp"
#include "compact_raster_internal.hpp"
#include "v1_coverage.hpp"
#include "canvas/render/render_group_manager.hpp"
#include "canvas/render/frame_plan.hpp"
#include "canvas/render/editing_overlay.hpp"
#include "canvas/render/tile/tile_grid.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkRegion.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPicture.h"
#include "canvas/resources/resource_budget_manager.hpp"
#include "source_retention.hpp"
#include "skia_ink_layers.hpp"
#include "canvas/scheduling/runtime_scheduler.hpp"
#include <list>
#include <unordered_map>

namespace canvas::render::internal {
class ReferenceValidationCache;
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS)
class GpuResourceRetirement;
// Native-only fault seam for the existing renderer queue; absent from SDKs.
inline thread_local std::function<void(GpuResourceRetirement&,
    const std::shared_ptr<resources::ResourceBudgetManager>&)> temporaryRetirementFault;
inline thread_local std::function<void()> temporaryRetirementReserveDenied;
#endif
// Private qualification counters. Updates and observation APIs are compiled
// out of normal consumers; this value is never part of a consumer DTO.
struct ObjectInteractionWork final {
    std::uint64_t builds=0,hits=0,invalidations=0,fullSceneDraws=0,activeDraws=0;
    std::uint64_t retries=0,gpuLeaseMarks=0,denials=0;
    std::size_t leaseBytes=0;
};
// Ganesh may keep one scratch texture per isolated layer until a flush.
// Bound queued V1 layer area on native GL. The limit is a scheduling hint,
// not a byte estimate (drivers can round the texture extent up). Never split
// a stroke or flush merely because the last layer reached the limit.
struct V1LayerBatch final {
    static constexpr std::uint64_t maxPixels = 2U * 1024U * 1024U;
    bool enabled = false;
    std::uint64_t pixels = 0;

    bool startLayer(const SkIRect& clip) noexcept {
        if (!enabled || clip.isEmpty()) return false;
        const auto area = std::uint64_t(clip.width()) * std::uint64_t(clip.height());
        const bool flush = pixels != 0 && pixels + area > maxPixels;
        pixels = flush ? area : pixels + area;
        return flush;
    }
};

// Immutable completed pixels shared by exact presentation and navigation.
// Both aliases retain this one charged allocation; no framebuffer recapture.
// The completed CPU composite and its existing charge. The SkImage release
// callback owns a reference until every reader of these pixels is gone.
struct RasterPlane final : SkRefCnt {
    sk_sp<SkSurface> surface;
    resources::ResourceLease pixels;
};
struct PreparedFrameImage final {
    sk_sp<RasterPlane> raster;
    sk_sp<SkImage> image;
    resources::ResourceLease pixels,metadata;
    void markGpuUse()const noexcept{(void)pixels.markGpuUse();}
};
// Bounds in physical pixels, using the same object transform and paint
// expansion as the reference renderer. Empty/unknown extents stay Direct.
SkRect objectDeviceBounds(const ReferenceTraversalEntry&, const SkMatrix& world, const SkMatrix& device);

class SkiaRenderCache final {
    friend struct DisplayedInkGroups;
    friend struct TemporaryRetirementWaitProbe; // Private native qualification, no consumer API/state.
  public:
    std::shared_ptr<resources::ResourceBudgetManager> budget;
    std::shared_ptr<SourceRetentionPool> sourcePool;
    std::shared_ptr<ReferenceValidationCache> validationProofs;
    std::shared_ptr<PreparedGeometryCache> preparedGeometry;
    std::shared_ptr<EraseMaskPathCache> maskHistory;
    std::function<void(std::size_t)> reclaimRecorded;
    std::function<void(std::size_t)> reclaimPreparation;
    RenderCacheOptions options{};
    RenderCacheWork work{};
    RenderDamage damage{};
    ObjectInteractionWork objectWork{};
    struct ObjectPixelWork {
        std::uint64_t builds=0, hits=0, reusedObjects=0, evictions=0, denials=0;
        std::size_t bytes=0;
    } objectPixels;
    bool drawObjectRun(SkCanvas&, const FramePlan&, std::size_t& index, std::size_t end,
                       const SkMatrix& world, ImageResourceResolver*, SkiaTextResources*);
    void begin(const FramePlan&, const void* target, SkSurface&, std::uint64_t resourceEpoch,
               foundation::ObjectId activeSource = {}, bool transient = false,
               RenderTargetBackend backend = RenderTargetBackend::kPlatform,
               const std::shared_ptr<const FramePlan>& retainedPlan = {});
    CompactCoverageTargets& executionTargets() noexcept {coverageTargets_.budget=budget;return coverageTargets_;}
    void beginMaskLayer(SkCanvas&, const foundation::InkBrushConfig&);
    std::shared_ptr<V1CoverageCache> previewCoverage;
    V1Coverage* roundCoverage(SkCanvas&, const ReferenceTraversalEntry&, bool admit);
    bool canRetainCompact(const SkCanvas&,const ReferenceTraversalEntry&) const noexcept;
    // Called only after full plan validation. False executes permanent Direct.
    bool draw(SkCanvas&,const FramePlan&,const ReferenceTraversalEntry&,bool isolated,bool composite=true,bool allowBuild=true);
    enum class Preparation { kReady, kPending, kFallback, kResourcePending, kRejected };
    Preparation prepareBodies(SkCanvas&,const FramePlan&,PreparationAllowance&);
    struct InkReplay {
        SkImage* base;
        SkIRect clip;
        std::size_t first=0;
        // A proven previous display supplies all pixels outside the clip.
        // Never retain this result as a complete scene or navigation plane.
        bool damageOnly=false;
        bool sparse=false;
        bool localMask=false;
        // Borrowed only for this opportunity. A suffix paints over the
        // repaired prefix without the damage clip.
        const SkRegion* damage=nullptr;
        std::size_t prefix=0;
    };
    Preparation prepare(SkCanvas&,const FramePlan&,const RenderPreparationBudget&,ImageResourceResolver*,
                        SkiaTextResources*,PreparationAllowance* shared=nullptr,const InkReplay* replay=nullptr,
                        bool changedView=false);
    Preparation prepareWorkingSet(SkCanvas&,const FramePlan&,PreparationAllowance&,ImageResourceResolver*,SkiaTextResources*,bool direct,
                                  const EditingOverlay* overlay=nullptr,const InkReplay* replay=nullptr);
    bool stagedBodies()const noexcept{return stagedBodies_ || stagedTextureErase_;}
    bool needsPreparedBody(const ReferenceTraversalEntry&)const noexcept;
    Preparation prepareBody(const ReferenceTraversalEntry&,PreparationAllowance&);
    std::shared_ptr<const PreparedNavigationGeometry> readyBody(const ReferenceTraversalEntry& e,PreparedConsumer c){
        if(!needsPreparedBody(e))return nullptr;
        auto discovered=preparedGeometry->lookup(e,c);
        const auto found=bodyDependencies_.find(e.record.objectId);
        if(found!=bodyDependencies_.end()&&sameBodyIdentity(found->second.identity,preparedBodyIdentity(e.command))&&
           found->second.body&&found->second.body->ready())return found->second.body;
        return discovered;
    }
    bool hasPixels(const ReferenceTraversalEntry&)const;
    // Cold transient material uses this same cooperative canonical preparation.
    Preparation prepareTransientMaterial(SkCanvas&,const FramePlan&,PreparationAllowance&,ImageResourceResolver*,SkiaTextResources*);
    bool compositePreparedFrame(SkCanvas&);
    [[nodiscard]] std::shared_ptr<const PreparedFrameImage> completedFrame()const noexcept{return preparedFrame_;}
    // Retained ordered compact runs qualify approximate editing only. Exact
    // frames still consume per-object/streamed composition in original order.
    bool drawTransientScene(SkCanvas&,const FramePlan&,ImageResourceResolver*,SkiaTextResources*,bool includeInk,bool damageOnly=false,const CompactDeviceGrid* grid=nullptr,bool objectTransform=false);
    [[nodiscard]] const RenderGroupManager::EraseDamage& eraseDamage()const noexcept{return eraseDamage_;}
    void acknowledgeTransient() noexcept {pendingErase_={};hasPendingErase_=false;}
    bool acquireTransientSurface(SkCanvas& canvas,sk_sp<SkSurface>& surface,resources::ResourceLease& lease){return acquireWorkSurface(canvas,surface,lease,true,resources::ResourceClass::kCanonicalFrame);}
    [[nodiscard]] std::uint64_t frameSequence()const noexcept{return tick_;}
    // Keep the already admitted immutable source for optional, disposable
    // masking only. It is not an append/navigation witness or a receipt.
    [[nodiscard]] std::shared_ptr<const FramePlan> pinEraseSource(const FramePlan&, bool* denied = nullptr) const noexcept;
    [[nodiscard]] bool sameInkPlane(std::uint64_t frame)const noexcept{
        return frame && frame==inkPlaneFrame_ && sourceAdmission_;
    }
    [[nodiscard]] const SkIRect* firstRoundRepair(std::uint64_t frame) const noexcept {
        return frame && frame==roundBase_ && sourceAdmission_ ? &roundClip_ : nullptr;
    }
    [[nodiscard]] const SkRegion* maskRepair(std::uint64_t frame)const noexcept {
        return frame && frame==maskBaseFrame_ && sourceAdmission_ ? &maskRegion_ : nullptr;
    }
    // Byte pressure can force a streamed retry below the entry limit.
    // Keep a chosen replay stable even when binding it resets admission.
    [[nodiscard]] bool streamedInkAppend() const noexcept {
        return streamFrame_ || stagedBodies_ || replayFirst_;
    }
    void stageInkAppend(const FramePlan&) noexcept;
    bool resumeRasterPlane(const FramePlan&, sk_sp<RasterPlane>, const SkRegion&);
    [[nodiscard]] bool appendedTo(std::uint64_t frame) const noexcept {
        return frame && appendBaseFrame_ && frame>=appendBaseFrame_ && frame<identicalSince_ && sourceAdmission_;
    }
    [[nodiscard]] bool scenePixelsUnchanged() const noexcept { return scenePixelsUnchanged_; }
    [[nodiscard]] const RenderGroupManager::LocalDamage& localDamage() const noexcept { return localDamage_; }
    [[nodiscard]] const foundation::WorldRect* imageRepair(std::uint64_t frame) const noexcept {
        return frame && frame == imageDamageBase_ && sourceAdmission_ && stagedBodies_ &&
            localDamage_.bounded && localDamage_.imageOnly && localDamage_.bounds ? &*localDamage_.bounds : nullptr;
    }
    bool prepareEraseDamage(SkCanvas& canvas,bool mandatory=false){return (sourceAdmission_||mandatory)&&ensureScratch(canvas,mandatory);}
    enum class InkDraw {kSkipped,kDrawn,kRetry};
    InkDraw drawDamagedInk(SkCanvas&,const FramePlan&,const ReferenceTraversalEntry&,ImageResourceResolver*,SkiaTextResources*,const CompactDeviceGrid*);
    bool compositeRetainedRun(SkCanvas&,const FramePlan&,std::size_t& index,bool inkPass=false);
    std::size_t drawHistoricalMasks(SkCanvas&,const ReferenceTraversalEntry&,const SkIRect* inkPixels=nullptr,
                                    bool countSubmissions=false,const SkIRect* patch=nullptr);
    std::shared_ptr<SkiaInkLayers> navigationBodies()const{return inkLayers_;}
    void clear() noexcept;
    bool invalidateImages(std::span<const foundation::ObjectId> ids) noexcept {
        if (!groups_.invalidateImages(ids)) return false;
        admittedPlan_.reset();
        invalidateStaticScene();
        resetPreparation("image resource changed");
        return true;
    }
    // Entering live erasure changes the useful representation. Retire old
    // complete masked sources before the next GPU epoch pins their leases.
    void releaseMaterialSources(bool releaseWorkSurfaces=true)noexcept;
    std::size_t retireIdleHistoryPreparation() noexcept {return inkLayers_->retireIdleHistoryPreparation();}
    // Keep matching exact work resumable; obsolete camera/target work cannot
    // reserve the buffers needed by a renewed navigation demand.
    bool releaseIdleWorkBuffers(const FrameState&,const WorldToViewAffine&,
        const void* target,std::uint64_t resourceEpoch)noexcept;
    void releaseIdleScratch() noexcept {
        if (pending_ || (composite_ && !compositeReady_)) return;
        scratch_.reset();
        scratchLease_.reset();
        coverageTargets_.clear();
    }
    void noteDirect() noexcept {++work.directGroups;++work.rasterizedGroups;}
  private:
    // The existing group manager owns immutable source identity. Retain
    // only revision stamps and final transparent pixels in this LRU.
    struct ObjectStamp {
        foundation::ObjectId id;
        RenderGroupRevisions revisions;
        foundation::WorldRect visual, geometry;
        foundation::BoardColorMode mode;
        std::uint32_t imageId;
        bool operator==(const ObjectStamp&) const = default;
    };
    struct ObjectRun {
        resources::ResourceLease metadata, pixels;
        std::vector<ObjectStamp> stamps;
        sk_sp<SkImage> image;
        SkIRect crop;
        SkMatrix matrix;
        bool hasText;
        std::size_t bytes;
        std::uint64_t used;
    };
    std::list<ObjectRun> objectRuns_;
    static constexpr std::size_t kObjectRunLength = 32;
    bool canonicalObjects_ = false;
    bool settlingRuns_ = false;
    foundation::BoardColorMode boardMode_ = foundation::BoardColorMode::kLight;
    const GrRecordingContext* objectContext_ = nullptr;
    SkImageInfo objectInfo_;
    SkSurfaceProps objectProps_;
    void clearObjectRuns() noexcept;
    void pruneObjectRuns() noexcept;
    void discardObjectRun(std::list<ObjectRun>::iterator) noexcept;
    bool scenePixelsUnchanged_ = false;
    std::uint64_t inkPlaneFrame_=0;
    std::uint64_t maskBaseFrame_=0;
    SkRegion maskRegion_;
    resources::ResourceLease maskRegionLease_;
    void resetMaskRegion() noexcept;
    void updateMaskRegion(const FramePlan&,SkCanvas&,const RenderGroupManager::Update&);
    std::uint64_t appendBaseFrame_=0,identicalSince_=0;
    RenderGroupManager::LocalDamage localDamage_;
    std::uint64_t imageDamageBase_ = 0;
    SkRegion rasterImageClip_;
    // A range ending before the last entry leaves an ordered tail (usually ink)
    // to draw live. With repair, one plane holds the unchanged opaque scene,
    // including the foreground, without a second premultiplied color rounding.
    struct StaticSceneRange final {
        std::size_t first=0,end=0,limit=0;
        bool repair=false;
        bool operator==(const StaticSceneRange&) const = default;
        bool moving(const ReferenceTraversalEntry&,std::size_t,foundation::ObjectId) const;
    };
    struct StaticSceneStamp final {
        foundation::ObjectId id{};
        RenderGroupRevisions revisions{};
        float opacity=1.0F;
        bool contributes=false;
        foundation::WorldRect visualBounds{},worldBounds{};
        bool moving=false;
        bool operator==(const StaticSceneStamp&) const = default;
    };
    struct StaticSceneCache final {
        const void* target=nullptr;
        const void* context=nullptr;
        const SkSurface* surface=nullptr;
        std::uint64_t resourceEpoch=0,targetEpoch=0;
        FrameState frame{};
        WorldToViewAffine transform{};
        foundation::DocumentBackground background{};
        bool transparent=false,isolate=false,includeInk=true;
        foundation::ObjectId active{};
        StaticSceneRange range;
        std::vector<StaticSceneStamp> stamps;
        sk_sp<SkImage> prefix,suffix;
        resources::ResourceLease pixelLease,metadataLease;
        std::size_t leaseBytes=0;
        StaticSceneCache(const void* t,const void* c,std::uint64_t resource,
            std::uint64_t epoch, const FrameState& f,const WorldToViewAffine& x,
            const foundation::DocumentBackground& bg,bool clear,bool isolate,
            bool ink,foundation::ObjectId id,StaticSceneRange parts)
            :target(t),context(c),resourceEpoch(resource),targetEpoch(epoch),frame(f),
             transform(x),background(bg),transparent(clear),isolate(isolate),includeInk(ink),
             active(id),range(parts) {}
        bool valid() const noexcept { return prefix != nullptr; }
    };
    std::shared_ptr<StaticSceneCache> staticScene_;
    void invalidateStaticScene(bool count=true) noexcept;
    bool staticSceneBasisMatches(const FramePlan&,StaticSceneRange) const noexcept;
    bool buildStaticScene(SkCanvas&,const FramePlan&,StaticSceneRange,ImageResourceResolver*,SkiaTextResources*,const CompactDeviceGrid*);
    bool drawStaticPatch(SkCanvas&,const FramePlan&,const StaticSceneCache&,ImageResourceResolver*,SkiaTextResources*,bool,const CompactDeviceGrid*);
    struct BodyDependency {
        ImmutableSourceIdentity identity;
        std::shared_ptr<const PreparedNavigationGeometry> body;
        resources::ResourceLease metadata;
        std::uint64_t seen=0;
    };
    std::map<foundation::ObjectId,BodyDependency> bodyDependencies_;
    // Local raster support survives eviction of both the prepared geometry and
    // the pixels. Only whole strokes with a known coverage evaluator qualify.
    struct InkSupport {
        SkRect local;
        std::uint64_t content;
        resources::ResourceLease metadata;
    };
    std::map<foundation::ObjectId,InkSupport> inkSupport_;
    void rememberSupport(const ReferenceTraversalEntry&,const SkRect&);
    bool outsideInkClip(SkCanvas&,const FramePlan&,const ReferenceTraversalEntry&,const SkIRect&,const SkRegion* region=nullptr)const;
    bool stagedBodies_=false,stagedMaterial_=false;
    bool stagedTextureErase_=false;
    // An active mask may reuse resident immutable bodies without inheriting
    // the previous whole-frame pixel working-set admission failure.
    bool movingEraseBodies_=false;
    bool liveCoverageReady_=false; // current transient attempt only, never canonical admission
    std::size_t stagedDemand_=0;
    std::optional<semantic::ObjectRecord> stagedCreation_;
    std::optional<scene::ConnectorGeometry> stagedCreationRoute_;
    resources::ResourceLease stagedCreationLease_;
    static bool sameBodyIdentity(const ImmutableSourceIdentity& a,const ImmutableSourceIdentity& b){
        const ImmutableSourceIdentityLess less;return !less(a,b)&&!less(b,a);
    }
    SourceRetentions groupSourceLeases_;
    std::weak_ptr<const FramePlan> admittedPlan_;
    // Static facts from the admitted source list. No pixel, lease, or body
    // readiness is implied. Only a canonical retry may skip classification.
    struct SourceSummary {
        bool canonical=false;
        bool inkPlane=false;
        bool webGL=false;
        std::size_t contourCount=0;
        std::size_t directTexturePaths=0;
    } sources_;
    void classifySources(const FramePlan&, bool owned, bool transient, bool webGL);
    resources::ResourceLease groupMetadataLease_;
    std::weak_ptr<resources::ResourceBudgetManager> groupMetadataOwner_;
    std::size_t groupMetadataBytes_ = 0;
    bool sourceAdmission_=true;
    struct RunStamp {foundation::ObjectId id;RenderGroupRevisions revisions;bool operator==(const RunStamp&)const=default;};
    struct RetainedRun {
        std::size_t begin=0,end=0,next=0;
        std::vector<RunStamp> stamps;
        sk_sp<SkSurface> building,prefix;
        sk_sp<SkImage> image,prefixImage;
        resources::ResourceLease lease;
        std::size_t bytes=0;
    };
    std::vector<RetainedRun> runs_;
    foundation::ObjectId activeSource_{};
    void planRuns(SkCanvas&,const FramePlan&);
    void captureRunEntry(const FramePlan&,std::size_t,const sk_sp<SkImage>&,int x=0,int y=0);
    bool validRun(const RetainedRun&,const FramePlan&)const;
    struct Material final {
        std::shared_ptr<const PreparedNavigationGeometry> body;
        ReferenceCommand command;
        scene::SharedVector<semantic::EraseMaskRecord> masks;
        semantic::Transform2D transform;
        semantic::PropertyBag properties;
        foundation::BoardColorMode colorMode=foundation::BoardColorMode::kLight;
        bool coverageMaterial=false;
        SourceRetentions sources;
        resources::ResourceLease pixels,metadata;
        std::uint64_t targetEpoch=0,resourceEpoch=0;
    };
    // The clean crop and its original raster lease belong to one V1 entry.
    // They cannot outlive the material or be shared with a different object.
    struct CleanCrop {sk_sp<SkImage> image;resources::ResourceLease pixels;};
    struct Entry {RenderCacheValidity validity;sk_sp<SkImage> image;SkIRect bounds;std::size_t bytes=0;std::uint64_t used=0;
        std::shared_ptr<Material> material;resources::ResourceLease metadata;CleanCrop clean{};};
    bool sameMaskSource(const ReferenceTraversalEntry&,const Entry&)const;
    bool canReuseCleanCrop(const ReferenceTraversalEntry&,const Entry&)const;
    SkIRect materialDamage(const ReferenceTraversalEntry&,const Entry&,const SkMatrix&)const;
    bool equivalentMaterial(const ReferenceTraversalEntry&,const ReferenceTraversalEntry&);
    bool aliasMaterial(const ReferenceTraversalEntry&,const RenderCacheValidity&,const SkIRect&,foundation::ObjectId);
    void eraseEntry(std::unordered_map<foundation::ObjectId,Entry,foundation::ObjectIdHash>::iterator);
    std::unordered_map<foundation::ObjectId,Entry,foundation::ObjectIdHash> entries_;
    // One most-recent complete isolated body material, before permanent or
    // presentation masks. Same owner and optional budget as material entries.
    struct BodyPixels final {
        sk_sp<SkImage> image;SkIRect crop;
        std::shared_ptr<Material> material;
        std::size_t bytes=0;
    };
    std::optional<BodyPixels> bodyPixels_;
    bool restoreBodyPixels(SkCanvas&,const ReferenceTraversalEntry&,const SkIRect&);
    void retainBodyPixels(SkCanvas&,const ReferenceTraversalEntry&,const SkIRect&);

    struct TileEntry {std::uint64_t generation;sk_sp<SkImage> image;SkIRect device;resources::ResourceLease lease;};
    std::map<TileKey,TileEntry> tileEntries_;
    bool tiledFrame_=false;
    foundation::DocumentBackground tileBackground_{};
    foundation::WorldRect tileClip_{};
    bool drawTiles(SkCanvas&,const FramePlan&);
    struct Coverage {RenderGroupRevisions revisions;sk_sp<SkPicture> picture;std::size_t bytes=0;std::uint64_t used=0;resources::ResourceLease lease;};
    std::unordered_map<foundation::ObjectId,Coverage,foundation::ObjectIdHash> coverage_;
    CompactCoverageTargets coverageTargets_;
    V1CoverageCache roundCoverage_;
    V1LayerBatch roundLayers_;
    std::shared_ptr<SkiaInkLayers> inkLayers_=std::make_shared<SkiaInkLayers>();
    struct Pending {foundation::ObjectId id;RenderCacheValidity validity;SkIRect crop;std::unique_ptr<CompactStrokeRasterJob> raster;};
    std::unique_ptr<Pending> pending_;
    enum class AdmissionKind {kRaster,kEmpty,kDirect,kComposite};
    struct Admission {
        SkIRect crop;
        AdmissionKind kind=AdmissionKind::kRaster;
        bool reuseClean=false;
        foundation::ObjectId materialSource{};
        SkIRect patch=SkIRect::MakeEmpty();
        bool streamClean=false;
    };
    std::size_t compactCount_=0,imageCount_=0;
    static constexpr std::size_t kImageBatchThreshold=8;
    struct AdmissionSummary {
        bool isolatedInk=false,hasV3=false,needsScratch=false,needsCoverage=false,runsPlanned=false;
    } admissionSummary_;
    std::unordered_map<foundation::ObjectId,Admission,foundation::ObjectIdHash> admissions_;
    bool admissionReady_=false,streamFrame_=false,compositeReady_=false,settlingObjects_=false;
    std::uint32_t replayBase_=0;
    SkIRect replayClip_=SkIRect::MakeEmpty();
    std::size_t replayFirst_=0;
    bool replayDamageOnly_=false,replaySparse_=false;
    std::size_t replayPrefix_=0;
    sk_sp<SkSurface> composite_;
    resources::ResourceLease compositeLease_;
    std::shared_ptr<const PreparedFrameImage> preparedFrame_;
    foundation::DocumentBackground preparationBackground_{};
    bool preparationTransparent_=false,preparationIsolate_=false;
    void resetPreparation(const char* reason="unspecified");
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    std::uint64_t snrResetSequence_=0;
    void diagnosticProgress(const char* phase,const char* reason,int outcome,const PreparationAllowance* allowance=nullptr)const noexcept;
#endif
    void bindReplay(const InkReplay*);
    bool ensureComposite(SkCanvas&,const FramePlan&,const InkReplay*);
    bool finishComposite();
    bool acquireWorkSurface(SkCanvas&,sk_sp<SkSurface>&,resources::ResourceLease&,bool mandatory,
        resources::ResourceClass kind=resources::ResourceClass::kScratch);
    Preparation allocationFailure_=Preparation::kResourcePending;
    void flushPreparation();
    // A pending stream owns a private composite through [0, preparationCursor_).
    // Repair that prefix under a clip, then resume the suffix without a clip.
    std::size_t roundPrefix_=0;
    std::uint64_t roundBase_=0;
    SkIRect roundClip_=SkIRect::MakeEmpty();
    bool cleanRoundStream_=false;
    static SkIRect roundLayerClip(const FramePlan&,const ReferenceTraversalEntry&);
    SkIRect firstRoundDamage(const FramePlan&,const RenderGroupManager::Update&) const;
    void drawStreamedRound(SkCanvas&,const FramePlan&,const ReferenceTraversalEntry&,
                           ImageResourceResolver*,SkiaTextResources*);
    std::size_t preparationCursor_=0;
    bool ensureScratch(SkCanvas&,bool mandatory=false);
    SkMatrix entryMatrix(SkCanvas&,const FramePlan&,const ReferenceTraversalEntry&)const;
    void configureScratch(SkCanvas&,const FramePlan&,const SkMatrix&);
    bool store(SkCanvas&,const ReferenceTraversalEntry&,const RenderCacheValidity&,const SkIRect&,
               bool composite,bool preservePrepared=false,bool retainClean=false,SkIRect patch=SkIRect::MakeEmpty());
    void noteCoverage(const CompactRasterWork&);
    resources::ResourceLease scratchLease_;
    sk_sp<SkSurface> scratch_;
    std::unique_ptr<TileGrid> tiles_;
    scheduling::RuntimeScheduler scheduler_{8};
    std::uint64_t workId_=0;
    RenderGroupManager groups_;
    RenderGroupManager::EraseDamage eraseDamage_;
    RenderGroupManager::EraseDamage pendingErase_;bool hasPendingErase_=false;
    bool damageOnly_=false,damageFailed_=false;
    const void* target_=nullptr;
    const SkSurface* surface_=nullptr;
    std::unique_ptr<FrameState> frame_;
    WorldToViewAffine transform_{};
    std::uint64_t targetEpoch_=0,tick_=0,resourceEpoch_=0;
    void evict(std::size_t bytes);
    sk_sp<SkPicture> coverage(const ReferenceTraversalEntry&,const RenderGroup&,const SkRect&);
};
}
