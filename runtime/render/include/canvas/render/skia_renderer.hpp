#pragma once
#include "canvas/render/skia_text_resources.hpp"

#include "canvas/render/brush_render_point.hpp"
#include "canvas/render/skia_surface_provider.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/preview_surface.hpp"
#include "canvas/render/editing_overlay.hpp"
#include "canvas/render/frame_plan.hpp"
#include "canvas/render/render_cache.hpp"
#include "canvas/render/selection_region_geometry.hpp"
#include "canvas/render/navigation_sources.hpp"
#include "canvas/render/temporary_overlay.hpp"
#include "canvas/resources/resource_budget_manager.hpp"
#include "canvas/render/damage_tracker.hpp"
#include "canvas/ink/programmable_brush.hpp"

#include <cstdint>
#include <chrono>
#include <optional>
#include <span>
#include <vector>
#include <map>

#include <mutex>

class SkCanvas;
namespace canvas::semantic { struct AddEraseMasksOp; }
namespace canvas::interaction { class CanvasEditingRuntime; }

namespace canvas::render {
namespace internal {class V1CoverageCache;struct TransientDisplaySurface;class SkiaRenderCache;class SkiaNavigationTiles;class SourceRetentionPool;class PreparedGeometryCache;class GpuResourceRetirement;class EraseMaskPathCache;}
namespace internal {struct ObjectInteractionWork;class ReferenceValidationCache;class MaterialPreviewCache;struct MaterialPreviewFrame;}
namespace internal {class CpuCandidateExecutor;class LocalExactJob;class LocalExactCache;
enum class LocalExactStatus {kPending,kNeedPiece,kNeedFull,kHit,kMiss,kInvalid};}

struct CanonicalStrokePoint;
struct CanonicalViewportTransform;
// Private/source lifecycle hint; not a JS/DLL consumer capability.
enum class ResourceServiceMode { kOwnerOpportunity, kBeginSurfaceTransition, kEndSurfaceTransition };

// The only common drawing adapter. It consumes runtime-owned render data and
// submits Skia draw calls to a platform-owned SkiaSurfaceProvider.
// SDK-internal immutable presentation owner stamp, never a canonical receipt.
struct TransientDisplayIdentity final {
    std::shared_ptr<const void> owner;
    std::uint64_t revision=0,inputRevision=0;
    struct Contribution {std::uint64_t session=0,samples=0;bool operator==(const Contribution&)const=default;};
    std::array<Contribution,RenderCacheOptions::maxPendingIntents> contributions{};
    std::size_t contributionCount=0;
    // A synchronous contact has no pending queue identity. It can use a
    // fully revalidated backdrop, never a retained identity shortcut.
    bool directPartialContact=false;
    // A navigation projection is eligible only after the canvas and any
    // visible brush layer agree on the requested viewport.
    bool submittedNavigation=false;
    bool matches(const TransientDisplayIdentity& b)const noexcept {
        return owner&&owner.get()==b.owner.get()&&!owner.owner_before(b.owner)&&!b.owner.owner_before(owner)&&((contributionCount||b.contributionCount)?contributionCount==b.contributionCount&&contributions==b.contributions:revision==b.revision&&inputRevision==b.inputRevision);
    }
};
// A camera change can reuse the validated backdrop of an unchanged canonical
// frame. Tile contents and exposed regions still require their own proofs.
struct NavigationBackdrop {
    foundation::DocumentBackground background;
    foundation::BoardColorMode colorMode;
};

class SkiaRenderer final {
  public:
    void setTemporaryBounds(TemporaryBoundsList values);
    SkiaRenderer();
    ~SkiaRenderer();
    SkiaRenderer(const SkiaRenderer&)=delete;
    SkiaRenderer& operator=(const SkiaRenderer&)=delete;
    // Private/source owner opportunity only; no GPU handle or consumer API.
    void serviceResourceRetirements(ResourceServiceMode = ResourceServiceMode::kOwnerOpportunity)noexcept;
    [[nodiscard]] bool resourceRetirementPending()const noexcept;
    explicit SkiaRenderer(ImageResourceResolver* images) : SkiaRenderer() { images_ = images; }
    void invalidatePresentationResources() noexcept { ++resourceEpoch_; clearRenderCache(); }
    void setImageResolver(ImageResourceResolver* images) noexcept { images_ = images; invalidatePresentationResources(); }
    void refreshImageAndFontResources() noexcept;
    void invalidateImages(std::span<const foundation::ObjectId>) noexcept;
    [[nodiscard]] BackendSubmissionResult renderFrame(
        SkiaSurfaceProvider& provider, const FramePlan& plan,
        const EditingOverlay* selectionOverlay = nullptr,
        const RenderPreparationBudget* preparation = nullptr);
    // Borrowed proof for an uninterrupted run of local partial cuts. The
    // continuation remains on the independent ink preview until receipt.
    struct CommittedErase {
        std::size_t cuts = 0, targets = 0;
        foundation::ObjectId continuation{};
    };
    // Deferred canonical slices only. A borrowed plan is never a retry proof.
    [[nodiscard]] BackendSubmissionResult renderRetainedFrame(
        SkiaSurfaceProvider&, const std::shared_ptr<const FramePlan>&,
        const EditingOverlay*, const RenderPreparationBudget*, const CommittedErase* = nullptr);
    // Approximate navigation feedback only; never a canonical coverage receipt.
    [[nodiscard]] BackendSubmissionResult renderNavigation(
        SkiaSurfaceProvider&, const CanonicalViewportTransform&, const FrameState&,
        const EditingOverlay* selectionOverlay=nullptr);
    // Idle preparation can admit complete world tiles without presenting.
    [[nodiscard]] BackendSubmissionResult renderNavigation(
        SkiaSurfaceProvider&, const CanonicalViewportTransform&, const FrameState&,
        const NavigationSourceQuery&, bool allowPrewarm=false,
        const EditingOverlay* selectionOverlay=nullptr,
        const NavigationBackgroundQuery& backgroundOnly={},
        const FramePlan* currentComposition=nullptr,
        bool prepareOnly=false, const FramePlan* frozenErasePreview=nullptr,
        const TransientDisplayIdentity& identity={},
        const foundation::WorldRect* frozenEraseWorldBounds=nullptr,
        const NavigationBackdrop* backdrop=nullptr);
    [[nodiscard]] NavigationWork navigationWork() const noexcept;
    void cancelNavigationWork() noexcept;
    [[nodiscard]] BackendSubmissionResult renderTransientOverlay(
        SkiaSurfaceProvider& provider, const FramePlan& plan,
        const EditingOverlay* selectionOverlay,
        const TransientDisplayIdentity& identity = {}, bool retainSelectionTransform = false);
    // A local, atomically applied mask addition. Only disposable navigation
    // coverage can advance; a canonical frame still has to be submitted.
    void noteVerifiedMaskAddition(const TransientDisplayIdentity&, const semantic::AddEraseMasksOp&,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept;
    void noteFrozenEraseCommit(const TransientDisplayIdentity&, const semantic::AddEraseMasksOp&,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene,
        const foundation::WorldRect* frozenWorldHull = nullptr,
        std::span<const RuntimeSceneRecord> targets = {},
        // Engaged only for a native commit from the single matching frozen
        // contact at beforeScene. The span can be empty if every candidate hit.
        std::optional<std::span<const foundation::ObjectId>> nativeMisses = std::nullopt) noexcept;
    void noteIndependentInkInsert(foundation::ObjectId id, const foundation::WorldRect& bounds,
        std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept;
    void transferTransientDisplayIdentity(const TransientDisplayIdentity&,const TransientDisplayIdentity&)noexcept;
    [[nodiscard]] BackendSubmissionResult renderPreview(
        SkiaSurfaceProvider& provider, const PreviewGeometry& geometry,
        const PreviewStyleOverride& style = {});
    [[nodiscard]] BackendSubmissionResult clearPreview(
        SkiaSurfaceProvider& provider, SurfaceGeneration generation);
    [[nodiscard]] BackendSubmissionResult renderPrimitives(
        SkiaSurfaceProvider& provider,
        std::span<const canvas::ink::BrushPrimitive> primitives,
        float scale = 1.0F, float translationX = 0.0F,
        float translationY = 0.0F);
    [[nodiscard]] BackendSubmissionResult renderBrushPoints(
        SkiaSurfaceProvider& provider,
        std::span<const BrushRenderPoint> points,
        float scale = 1.0F, float translationX = 0.0F,
        float translationY = 0.0F);
    [[nodiscard]] BackendSubmissionResult renderStrokes(
        SkiaSurfaceProvider& provider,
        std::span<const std::vector<CanonicalStrokePoint>> strokes,
        float scale = 1.0F, float translationX = 0.0F,
        float translationY = 0.0F);

    [[nodiscard]] std::uint64_t submissionCount() const noexcept { return submissions_; }
    [[nodiscard]] std::uint64_t rasterizationCount() const noexcept { return rasterizations_; }
    struct CompactWork final {std::uint64_t generatedKnots=0,retainedBytes=0,temporaryBytes=0;};
    [[nodiscard]] CompactWork compactWork()const noexcept{return compactWork_;}
    void clearCompactCache() noexcept;
    bool setRenderCacheOptions(RenderCacheOptions options);
    [[nodiscard]] const RenderCacheOptions& renderCacheOptions() const noexcept {
        return renderCacheOptions_;
    }
    [[nodiscard]] std::size_t managedResourceBytes() const noexcept {
        return resourceBudget_ ? resourceBudget_->used() : 0;
    }
    void clearRenderCache() noexcept;
    [[nodiscard]] RenderCacheWork renderCacheWork() const noexcept;
#if defined(AXIOM_TRANSIENT_DISPLAY_TESTS) || defined(AXIOM_G5_UR0_DIAGNOSTICS)
    [[nodiscard]] internal::ObjectInteractionWork objectInteractionWork() const noexcept;
#endif
    // Owner-thread derived exact-query reuse. Returns only a value decision;
    // canonical target selection still belongs to the interaction owner.
    [[nodiscard]] SelectionGeometryHit intersectEraseGeometry(const RuntimeSceneRecord&,
        const semantic::EraseMaskGeometry&) const noexcept;
    [[nodiscard]] std::vector<std::uint8_t> encodeCpuPendingRequest(
        const semantic::EraseMaskGeometry&,const std::array<std::uint64_t,8>&)const;
    void beginCpuPendingOpportunity(bool hasPendingWork = true) noexcept;
    void setCpuPendingPreparation(bool value)noexcept;
    std::optional<resources::ResourceLease> reserveCpuPendingMetadata(std::size_t)noexcept;
    using CpuPathPin=std::shared_ptr<const void>;
    using CpuDecisionPin=std::shared_ptr<internal::LocalExactJob>;
    [[nodiscard]] CpuDecisionPin requestCpuLocalExact(const RuntimeSceneRecord&,const semantic::EraseMaskGeometry&)const;
    [[nodiscard]] internal::LocalExactStatus advanceCpuLocalExact(const CpuDecisionPin&)const;
    [[nodiscard]] std::vector<std::uint8_t> encodeCpuLocalExact(const CpuDecisionPin&,const std::array<std::uint64_t,8>&)const;
    bool importCpuLocalExact(const CpuDecisionPin&,std::span<const std::uint8_t>,const std::array<std::uint64_t,8>&,bool*)const;
    void clearCpuLocalSelection()noexcept;
    [[nodiscard]] bool cpuLocalSelectionPending()const noexcept;
    [[nodiscard]] std::vector<std::uint8_t> encodeCpuPendingContinuation(
        const semantic::EraseMaskGeometry&,const std::array<std::uint64_t,8>&,
        const semantic::EraseMaskGeometry&,const CpuPathPin&,std::size_t* prefix=nullptr)const;
    [[nodiscard]] CpuPathPin lookupCpuPendingPath(const semantic::EraseMaskGeometry&)const noexcept;
    [[nodiscard]] CpuPathPin importCpuPendingPath(const semantic::EraseMaskGeometry&,
        std::span<const std::uint8_t>,const std::array<std::uint64_t,8>&,bool* resourcePending=nullptr)const noexcept;
    [[nodiscard]] SelectionGeometryHit confirmCpuPendingErase(const RuntimeSceneRecord&,
        const semantic::EraseMaskGeometry&,const CpuPathPin&)const noexcept;
    bool retainCpuPendingHandoff(std::uint64_t,const std::vector<CpuPathPin>&)noexcept;
    void retireCpuPendingHandoff(std::uint64_t)noexcept;
    void retireAllCpuPendingHandoffs()noexcept;
    // Private same-build result consumer; bytes stay pinned by the owner until
    // this decision returns. No raw Skia object crosses the transport.
    [[nodiscard]] SelectionGeometryHit intersectCpuPendingErase(const RuntimeSceneRecord&,
        const semantic::EraseMaskGeometry&,std::span<const std::uint8_t>,
        const std::array<std::uint64_t,8>&) const noexcept;
    class ExactQueryCohort final {
        friend class SkiaRenderer;
        std::shared_ptr<internal::EraseMaskPathCache> owner_;
        explicit ExactQueryCohort(std::shared_ptr<internal::EraseMaskPathCache>,std::function<void()> = {}) noexcept;
      public:
        ~ExactQueryCohort();
        ExactQueryCohort(const ExactQueryCohort&)=delete;
        ExactQueryCohort& operator=(const ExactQueryCohort&)=delete;
    };
    // Private source profile only; not installed/exported in consumer SDKs.
    [[nodiscard]] ExactQueryCohort exactQueryCohort(bool active=true) const noexcept;
    // Existing interaction owner cancels disposable partial exact preparation.
    void discardEraseQueryPreparation() noexcept;
    // Private platform quota forwarding. No manager/context is returned.
    std::uint64_t reserveCpuWorkerGrant(std::uint64_t executor,std::size_t bytes) noexcept;
    bool releaseCpuWorkerGrant(std::uint64_t executor,std::uint64_t token) noexcept;
    std::size_t cpuWorkerGrantBytes() const noexcept;
    [[nodiscard]] SelectionGeometryHit hitTestInkPoint(const ReferenceTraversalEntry&,
        foundation::WorldPoint, const semantic::Transform2D& worldToDevice) const noexcept;
    [[nodiscard]] SelectionGeometryHit intersectSelectionGeometry(const RuntimeSceneRecord&,
        std::span<const foundation::WorldPoint>,bool* pending=nullptr) const noexcept;
    [[nodiscard]] RenderDamage renderDamage() const;

  private:
    void refreshImageAndFontResources(const FrameState* presented) noexcept;
    TemporaryBoundsList temporaryBounds_;
    [[nodiscard]] std::shared_ptr<internal::CpuCandidateExecutor> startCpuCandidateExecutor(
        bool native, bool& retry) noexcept;
    bool drawPreviewContours(SkiaSurfaceProvider&, SkSurface&, const PreviewGeometry&,
                            const PreviewStyleOverride&, bool soleV4, const internal::MaterialPreviewFrame&);
    [[nodiscard]] BackendSubmissionResult renderCanonical(
        SkiaSurfaceProvider&, const FramePlan&, const EditingOverlay*,
        const RenderPreparationBudget*, const std::shared_ptr<const FramePlan>&, const CommittedErase* = nullptr);
    std::weak_ptr<const FramePlan> validatedDemand_, validatedFrozenErase_;
    internal::ReferenceValidationCache* validationService() const noexcept;
    mutable std::shared_ptr<internal::ReferenceValidationCache> validationProofs_;
    std::shared_ptr<internal::GpuResourceRetirement> gpuRetirements_;
    std::shared_ptr<internal::SkiaNavigationTiles> navigationTiles_;
    struct PartialEraseFrame;
    std::shared_ptr<PartialEraseFrame> partialEraseFrame_;
    std::shared_ptr<internal::TransientDisplaySurface> transientDisplay_;
    BackendSubmissionResult prepareTransientFrame(SkiaSurfaceProvider&,const FramePlan&,const EditingOverlay*,const TransientDisplayIdentity&,bool publish=true,bool retainSelectionTransform=false,
        const std::shared_ptr<const FramePlan>& frozen = {});
    struct NavigationCache;
    struct OverviewPreparation;
    std::shared_ptr<OverviewPreparation> overviewPreparation_;
    [[nodiscard]] BackendSubmissionResult prepareNavigationOverview(
        SkiaSurfaceProvider&, const FrameState&, const foundation::WorldRect& documentBounds,
        const foundation::DocumentBackground&, const std::function<std::optional<FramePlan>(const FrameState&)>&,
        const TransientDisplayIdentity& = {},
        std::optional<std::chrono::steady_clock::time_point> strokeDeadline = {});
    void cancelNavigationOverview() noexcept { overviewPreparation_.reset(); }
    std::shared_ptr<NavigationCache> pendingOverview_;
    struct LiveEraseOverview;
    std::shared_ptr<LiveEraseOverview> liveEraseOverview_;
    bool presentLiveEraseOverview(SkiaSurfaceProvider&, const FrameState&,
        const CanonicalViewportTransform&, const foundation::DocumentBackground&,
        const TransientDisplayIdentity&, const EditingOverlay*, const NavigationBackgroundQuery&,
        const std::function<semantic::EraseCubicSegment(std::size_t)>&,
        const foundation::WorldRect* frozenEraseBounds);
    void discardEraseOverview() noexcept;
    bool promoteLiveEraseOverview(const TransientDisplayIdentity&, const semantic::AddEraseMasksOp&,
        std::span<const RuntimeSceneRecord>, std::span<const foundation::ObjectId>,
        const foundation::WorldRect&, std::uint64_t beforeSemantic, std::uint64_t beforeScene,
        std::uint64_t afterSemantic, std::uint64_t afterScene) noexcept;
    bool retireOptionalEraseWork(std::size_t bytes) noexcept;
    bool presentNavigationPlane(SkiaSurfaceProvider&, const CanonicalViewportTransform&,
        const FrameState&, const NavigationBackgroundQuery&, const std::shared_ptr<NavigationCache>&,
        const LiveEraseOverview* = nullptr, const foundation::WorldRect* frozenEraseBounds = nullptr);
    std::shared_ptr<NavigationCache> pendingNavigation_;
    bool presentPendingNavigation(SkiaSurfaceProvider&,const CanonicalViewportTransform&,const FrameState&,const NavigationBackgroundQuery&,const FramePlan&,const TransientDisplayIdentity&,bool canonical);
    std::shared_ptr<NavigationCache> navigationCache_;
    // Removed from display/navigation immediately. Only the next canonical
    // image repair can reclaim the old CPU pixels under the group ledger.
    std::shared_ptr<NavigationCache> retiredImagePlane_;
    // Only the already charged ink plane may survive an image/font refresh.
    // Never eligible for navigation, canonical replay or receipts.
    std::shared_ptr<NavigationCache> eraseInkSource_;
    std::shared_ptr<NavigationCache> navigationFallback_;
    mutable std::shared_ptr<resources::ResourceBudgetManager> resourceBudget_;
    struct CpuGrant {std::uint64_t executor;resources::ResourceLease lease;std::size_t bytes;};
    std::map<std::uint64_t,CpuGrant> cpuGrants_;
    std::uint64_t nextCpuGrant_=0;
    mutable std::shared_ptr<internal::EraseMaskPathCache> eraseQueries_;
    mutable std::shared_ptr<internal::LocalExactCache> localExact_;
    struct CpuLocalSelection {std::vector<foundation::WorldPoint> points;CpuDecisionPin job;resources::ResourceLease lease;bool complete=false;};
    mutable std::map<foundation::ObjectId,CpuLocalSelection> localSelection_;
    mutable std::vector<CpuDecisionPin> feedbackMisses_;
    mutable std::optional<resources::ResourceLease> feedbackMissMetadata_;
    mutable std::shared_ptr<internal::SourceRetentionPool> sourceRetention_;
    mutable std::shared_ptr<internal::PreparedGeometryCache> preparedGeometry_;
    ImageResourceResolver* images_ = nullptr;
    SkiaTextResources textResources_;
    std::uint64_t submissions_ = 0;
    std::uint64_t rasterizations_ = 0;
    RenderCacheWork executionWork_;
    friend class PreviewSurfaceController;
    friend class canvas::interaction::CanvasEditingRuntime;
    friend struct HidpiPreviewQualification;
    bool canReuseNavigationBackdrop(const SkiaSurfaceProvider&, const FrameState&,
                                    const NavigationBackdrop&) const noexcept;
    void invalidateCompactSession(std::uint64_t) noexcept;
    bool applyCompactInvalidations(const SkiaSurfaceProvider*, const void* context) noexcept;
    void serviceCompactRetirements() noexcept;
    void pollGpuRetirements() noexcept;
    bool releaseRetiredCompactResources(SkiaSurfaceProvider&) noexcept;
    bool compactReleasePending() const noexcept;
    void closeCompactResources(bool acquireProvider = true) noexcept;
    void updateCompactWork() noexcept;

    // The input owner can invalidate a session while the render pump is drawing.
    // Only the provider owner applies these requests to actual Skia resources.
    mutable std::mutex compactInvalidationMutex_;
    std::array<std::uint64_t, 8> compactInvalidSessions_{};
    std::size_t compactInvalidCount_ = 0;
    bool compactInvalidAll_ = false;
    std::shared_ptr<internal::MaterialPreviewCache> materialCache_;
    struct PreviewWarmup {
        enum class Step { Copy, Coverage, Composite };
        std::uint64_t lifetime = 0;
        std::uint32_t completed = 0, selected = 0;
        Step step = Step::Copy;
    } previewWarmup_;
    bool prepareMaterialPreview(SkiaSurfaceProvider&, const foundation::InkBrushConfig&) noexcept;
    std::shared_ptr<internal::V1CoverageCache> recentCoverage_;
    void takePreviewCoverage(SkiaRenderer&) noexcept;
    struct CompactCache;
    std::shared_ptr<CompactCache> compactCache_;
    CompactWork compactWork_{};
    std::shared_ptr<internal::SkiaRenderCache> renderCache_;
    RenderCacheOptions renderCacheOptions_{};
    std::uint64_t resourceEpoch_=0;
    bool preserveWorldPreparation_=false;
    bool cpuPendingPreparation_=false;
    struct CpuPathHandoff {std::vector<CpuPathPin> pins;resources::ResourceLease metadata;};
    std::map<std::uint64_t,CpuPathHandoff> cpuPathHandoffs_;
    struct CpuPendingOpportunity {
        std::chrono::steady_clock::time_point start;
        bool sharesCanonicalBudget;
    };
    std::optional<CpuPendingOpportunity> cpuPendingOpportunity_;
};

} // namespace canvas::render
