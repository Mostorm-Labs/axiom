#pragma once

#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/resource_binding.hpp"
#include "canvas/runtime/scene_adapter.hpp"
#include "canvas/runtime/runtime_facade.hpp"
#include "canvas/runtime/runtime_composition.hpp"
#include "canvas/runtime/internal/audited_design_text.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string_view>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>
#include <thread>
#include <type_traits>
#include <utility>

namespace canvas::render { class ImageResourceResolver; }
namespace canvas::text { class RichTextLayoutService; }

namespace canvas::runtime {
enum class ManagedFontBinding;
struct ManagedFontInfo;
struct ManagedFontPlan;
class CanvasRuntimeFacade;
class MultiSelectionPort;

enum class RuntimeCompositionState : std::uint8_t {
  kCreated,
  kBound,
  kReady,
  kLost,
  kRecovering,
  kStopping,
  kQuiescent,
  kClosed,
};

struct RuntimeCompositionReceipt final {
  RuntimeCompositionState state = RuntimeCompositionState::kCreated;
  std::uint64_t lifetimeGeneration = 1;
  std::uint64_t ownerPumpCount = 0;
  std::size_t lastOwnerControlCount = 0;
  std::uint64_t resourceRevision = 0;
  std::uint64_t sceneRevision = 0;
  std::uint64_t semanticGeneration = 0;
  std::size_t pendingNotifications = 0;
  bool canonicalSubmitted = false;
  bool canonicalDemand = false;
};

// Platform echoes the original work value; per-view frame counters alone
// cannot identify an execution across Runtime instances or binding lifetimes.
struct CanonicalWork final {
  std::uint64_t runtimeInstanceId = 0;
  std::uint64_t lifetimeGeneration = 0;
  std::uint64_t attachmentEpoch = 0;
  std::uint64_t workId = 0;
  render::RuntimeFrameIdentity frame{};
  bool operator==(const CanonicalWork&) const = default;
};

struct CanonicalCompletion final {
  CanonicalWork work{};
  render::PresentOutcome outcome = render::PresentOutcome::kUnknown;
  render::PresentEvidenceKind evidence = render::PresentEvidenceKind::kNone;
  std::optional<std::uint64_t> presentedTimeNs;
};

struct RuntimeFrameOpportunity final {
  bool needsPaint = false;
  bool transientRetry = false;
  bool canonicalRequested = false;
  bool navigationPending = false;
  bool restoredNavigationPending = false;
  bool previewWarmupPending = false;
  bool navigationPresented = false;
  bool previewActive = false;
  bool previewDirty = false;
  std::size_t pendingCanonicalHandoff = 0;
  std::uint64_t previewSurfaceGeneration = 0;
  std::uint64_t previewRevision = 0;
  std::optional<render::RuntimeFrameIdentity> canonicalFrame;
  std::optional<CanonicalWork> canonicalWork;
  bool previewRendered = false;
  struct PreviewWork final {
    std::uint64_t runtimeInstanceId = 0;
    std::uint64_t viewId = 0;
    std::uint64_t lifetimeGeneration = 0;
    std::uint64_t workId = 0;
    std::uint64_t contentRevision = 0;
    std::uint64_t surfaceGeneration = 0;
    std::uint64_t metricsGeneration = 0;
    std::uint64_t displayRevision = 0;
    std::uint64_t attachmentEpoch = 0;
    bool operator==(const PreviewWork&) const = default;
  };
  std::optional<PreviewWork> previewWork;
};

struct RuntimeFrameCompletion final {
  std::optional<RuntimeFrameOpportunity::PreviewWork> previewWork;
  bool platformPresented = false;
};

// Private platform handshake. Only exact work issued by this Composition can
// be superseded; an unknown or altered value remains invalid.
enum class RuntimePreviewWorkState : std::uint8_t { kInvalid, kCurrent, kSuperseded };

// Composition-owned, read-only surface identity.  This deliberately mirrors
// only the public surface facts needed by platform hosts and diagnostics; it
// does not expose CanvasEditingRuntime's interaction types.
struct RuntimeSurfaceSnapshot final {
  render::ViewId viewId{};
  std::uint64_t surfaceGeneration = 0;
  std::uint64_t metricsGeneration = 0;
  float logicalWidth = 0.0F;
  float logicalHeight = 0.0F;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  float devicePixelRatio = 1.0F;
  float displayScale = 1.0F;
  bool available = false;
  render::RenderTargetBackend backend = render::RenderTargetBackend::kRaster;
};

class RuntimeCompositionCore final {
  friend class CanvasRuntimeFacade;
  friend class MultiSelectionPort;
  friend class RuntimePlatformAccess;
  friend class RuntimeComposition;
  [[nodiscard]] bool setSessionFramePublication(interaction::internal::SessionFramePublication*) noexcept;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  friend class canvas::qualification::Access;
#endif
 public:
  explicit RuntimeCompositionCore(render::ViewId viewId = render::ViewId{1});
  ~RuntimeCompositionCore();
  RuntimeCompositionCore(const RuntimeCompositionCore&) = delete;
  RuntimeCompositionCore& operator=(const RuntimeCompositionCore&) = delete;

  [[nodiscard]] bool open() noexcept;
  [[nodiscard]] bool openDocument(semantic::DocumentId id) noexcept;
  [[nodiscard]] bool configureDiagnosticCache(const render::RenderCacheOptions&) noexcept;
  [[nodiscard]] bool configureMultiContactPolicy(interaction::MultiContactPolicy) noexcept;
  [[nodiscard]] const render::RenderCacheOptions& renderCacheOptions() const noexcept;
  [[nodiscard]] std::pair<std::size_t, std::size_t> renderCacheUsage() const noexcept;
  [[nodiscard]] foundation::BoardColorMode boardColorMode() const noexcept;
  [[nodiscard]] bool setBoardColorMode(foundation::BoardColorMode) noexcept;
  [[nodiscard]] std::uint32_t inkPreviewHoldMs() const noexcept;
  [[nodiscard]] bool setInkPreviewHoldMs(std::uint32_t ms) noexcept;
  [[nodiscard]] std::optional<RgbaColor> inkPreviewColor() const noexcept;
  [[nodiscard]] bool setInkPreviewColor(std::optional<RgbaColor>) noexcept;
  [[nodiscard]] semantic::DocumentId documentId() const noexcept;
  // Private composition lifecycle guard; not a consumer admission capability.
  [[nodiscard]] bool firstFrameRequestActive() const noexcept;
  [[nodiscard]] bool setLocalOperationSink(interaction::LocalOperationSink* sink) noexcept;
  [[nodiscard]] semantic::CanonicalCommitStamp canonicalCommitFence() const noexcept;
  [[nodiscard]] DocumentSnapshotResult captureDocumentSnapshot(const DocumentSnapshotRequest& request) noexcept;
  // Synchronous internal restore only. The caller already bound the exact
  // checkpoint manifest. This does not enable normal publication before Ready.
  [[nodiscard]] bool supplyThemeFontBeforeSurface(const semantic::SemanticSnapshot&,
      std::uint64_t resourceBinding, std::vector<std::uint8_t> bytes) noexcept;
  [[nodiscard]] DocumentRestoreStatus restoreSnapshotBeforeSurface(const semantic::SemanticSnapshot& snapshot,
      const semantic::SnapshotBootstrapper::CheckpointBinding& binding, std::uint64_t resourceBinding) noexcept;
  // Reference compatibility only: these overloads mean logical=physical,
  // DPR=1. Platform consumers pass the complete accepted measurements.
  [[nodiscard]] bool bindSurface(std::uint32_t width, std::uint32_t height) noexcept;
  [[nodiscard]] bool bindSurface(const render::SurfaceMetrics& metrics,
                                 bool transparentCanvas = false) noexcept;
  [[nodiscard]] bool resizeSurface(std::uint32_t width, std::uint32_t height) noexcept;
  [[nodiscard]] bool resizeSurface(const render::SurfaceMetrics& metrics) noexcept;
  [[nodiscard]] bool registerSurfaceProvider(
      std::string profileId,
      std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept;
  // Both registration methods stage candidates. bind/resize/rebind commits
  // the complete pair; registration never changes the accepted snapshot.
  [[nodiscard]] bool registerPreviewSurfaceProvider(
      std::string profileId,
      std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept;
  [[nodiscard]] bool bindManifest(const semantic::ResourceManifest& manifest,
                                  std::uint64_t documentBinding) noexcept;
  [[nodiscard]] bool registerSource(input::InputSourceId source) noexcept;
  [[nodiscard]] bool unregisterSource(input::InputSourceId source,
                                      std::uint64_t sequence,
                                      std::uint64_t timestampNs) noexcept;
  [[nodiscard]] bool cancelAllPointers() noexcept;
  // Internal platform receipts. Generation ownership stays in input ingress;
  // native capture loss must echo the accepted full key, never a bare ID.
  [[nodiscard]] std::optional<input::PointerKey> platformKey(
      input::InputSourceId source, input::PointerId pointer) const noexcept;
  [[nodiscard]] bool platformPointerIsInk(const input::PointerKey& key) const noexcept;
  [[nodiscard]] bool cancelPlatformPointer(const input::PointerKey& key,
      std::uint64_t sequence, std::uint64_t timestampNs) noexcept;
  [[nodiscard]] std::size_t semanticObjectCount() const noexcept;
  [[nodiscard]] bool submit(const input::PlatformPointerBatch& batch,
                            bool platformPresentedInk = false) noexcept;
  [[nodiscard]] std::uint32_t selectionCursor(float x, float y) const noexcept;
  [[nodiscard]] bool hoverSelectionAtViewPoint(float x, float y) noexcept;
  [[nodiscard]] semantic::ApplyResult applyExternalOperation(
      const semantic::Operation& operation, semantic::ApplySource source) noexcept;
  [[nodiscard]] bool notifyResource(foundation::ObjectId resourceId) noexcept;
  [[nodiscard]] bool publishResource(foundation::ObjectId resourceId,
                                     std::vector<std::uint8_t> bytes) noexcept;
  [[nodiscard]] bool publishResource(const ResourceBindingToken& token,
                                     std::vector<std::uint8_t> bytes) noexcept;
  [[nodiscard]] bool ownerPump() noexcept;
  // Private synchronous read scope. The callback must return an owned value,
  // must not reconfigure or retain either borrowed service, and must validate
  // font observations and all semantic targets itself. A stale or foreign view
  // discards the entire result. This is not a consumer SDK surface.
  template <typename Callback>
  [[nodiscard]] auto withSemanticTextResources(
      const semantic::SemanticReadView& view, Callback&& callback) noexcept
      -> std::optional<std::invoke_result_t<Callback, text::RichTextLayoutService&, const ResourceProvider&>> {
    using Result = std::invoke_result_t<Callback, text::RichTextLayoutService&, const ResourceProvider&>;
    static_assert(!std::is_void_v<Result> && !std::is_reference_v<Result> && !std::is_pointer_v<Result>);
    if (std::this_thread::get_id() != ownerThread_ || semanticTextResourcesActive_ || auditedDesignTextActive_ ||
        !runtime_ || !provider_ || !textLayoutService_ || !runtime_->ownsSemanticReadView(view) ||
        view.manifest() != &resources_.manifest) return std::nullopt;
    struct Active final {
      bool& active;
      explicit Active(bool& value) : active(value) { active = true; }
      ~Active() { active = false; }
    } active(semanticTextResourcesActive_);
    try {
      Result result = std::forward<Callback>(callback)(*textLayoutService_, *provider_);
      if (!runtime_->ownsSemanticReadView(view) || view.manifest() != &resources_.manifest) return std::nullopt;
      return std::optional<Result>{std::move(result)};
    } catch (...) {
      return std::nullopt;
    }
  }
  // Internal sequential scope: the Runtime's actual present state and live
  // records pass the existing bounded same-graph audit before text resources
  // are used. The callback returns an owned value, must not retain arguments,
  // reenter the owner or publish side effects. Any failed measurement poisons
  // the whole scope, even if the callback ignores it. This is not transaction
  // admission or a consumer SDK entry point.
  template <typename Callback>
  [[nodiscard]] auto withAuditedDesignText(
      const semantic::SemanticReadView& view, Callback&& callback) noexcept
      -> std::optional<std::invoke_result_t<Callback, const semantic::DesignStateV1&,
          std::span<const semantic::ObjectRecord>, AuditedDesignTextMeasurer&>> {
    using Result = std::invoke_result_t<Callback, const semantic::DesignStateV1&,
        std::span<const semantic::ObjectRecord>, AuditedDesignTextMeasurer&>;
    static_assert(!std::is_void_v<Result> && !std::is_reference_v<Result> && !std::is_pointer_v<Result>);
    if (std::this_thread::get_id() != ownerThread_ || auditedDesignTextActive_ || semanticTextResourcesActive_ ||
        !runtime_ || !provider_ || !textLayoutService_ ||
        !runtime_->ownsSemanticReadView(view) || view.manifest() != &resources_.manifest) return std::nullopt;
    struct Active final {
      bool& active;
      explicit Active(bool& value) : active(value) { active = true; }
      ~Active() { active = false; }
    } active(auditedDesignTextActive_);
    try {
      const auto providerEpoch = providerEpoch_;
      const auto resourceBinding = resources_.documentBinding;
      const auto resourceLifetime = resources_.lifetimeGeneration;
      const auto* provider = provider_.get();
      const auto* service = textLayoutService_.get();
      auto read = semantic::internal::readBoundedDesignDocument(view);
      if (read.issue != semantic::internal::DesignDocumentReadIssue::kReady ||
          !runtime_->ownsSemanticReadView(view) || view.manifest() != &resources_.manifest ||
          providerEpoch_ != providerEpoch || resources_.documentBinding != resourceBinding ||
          resources_.lifetimeGeneration != resourceLifetime || provider_.get() != provider ||
          textLayoutService_.get() != service) return std::nullopt;
      const auto* state = view.designState();
      if (!state) return std::nullopt;
      AuditedDesignTextMeasurer measure(view, read.live, resources_.manifest, *provider_, *textLayoutService_);
      Result result = std::forward<Callback>(callback)(*state, std::span<const semantic::ObjectRecord>{read.live}, measure);
      if (!measure.finish() || !runtime_->ownsSemanticReadView(view) || view.designState() != state ||
          view.manifest() != &resources_.manifest || providerEpoch_ != providerEpoch ||
          resources_.documentBinding != resourceBinding || resources_.lifetimeGeneration != resourceLifetime ||
          provider_.get() != provider || textLayoutService_.get() != service) return std::nullopt;
      return std::optional<Result>{std::move(result)};
    } catch (...) { return std::nullopt; }
  }
  // Offscreen owner opportunity: service queued canonical work without
  // manufacturing platform presentation evidence.
  [[nodiscard]] bool headlessOwnerPump() noexcept;
  // The single public frame opportunity. Runtime owns work selection and
  // frame identity; platform hosts only execute/observe the returned work.
  [[nodiscard]] bool serviceFrameOpportunity(bool forceCanonical,
                                              RuntimeFrameOpportunity& out,
                                              bool roundInkCovered = false) noexcept;
  [[nodiscard]] bool resourceRetirementPending() const noexcept;
  void failCpuPendingExecutor()noexcept;
  void suspendCpuPendingExecutor()noexcept;
  bool bindCpuPendingExecutor(std::uint64_t)noexcept;
  std::vector<std::uint8_t> takeCpuPendingRequest()noexcept;
  bool queueCpuPendingCompletion(std::array<std::uint64_t,8>,std::span<const std::uint8_t>,bool,std::uint32_t continuationUs=0)noexcept;
  std::array<std::uint64_t,4> cpuWorkerBasis()const noexcept;
  interaction::PendingLocalValue pendingLocalValue()const;
  interaction::CpuPendingEraseFacts cpuPendingFacts()const noexcept;
  interaction::CpuPendingEraseStatus cpuPendingStatus()const noexcept;
  std::optional<interaction::CpuPendingEraseTerminal> cpuPendingTerminal(std::uint64_t)const noexcept;
  std::uint64_t reserveCpuWorkerGrant(std::uint64_t,std::size_t)noexcept;
  bool releaseCpuWorkerGrant(std::uint64_t,std::uint64_t)noexcept;
  std::size_t cpuWorkerGrantBytes()const noexcept;
  // Completes the Runtime-owned preview handoff after the platform has
  // supplied its real presentation observation. Hosts do not capture or
  // acknowledge preview sessions themselves.
  [[nodiscard]] bool finishFrameOpportunity(
      const RuntimeFrameCompletion& completion) noexcept;
  [[nodiscard]] RuntimePreviewWorkState previewWorkState(
      const RuntimeFrameOpportunity::PreviewWork& work) const noexcept;
  // The composition owns the single control facade and its queue.  Consumers
  // may borrow the stable interface, but must not construct a second facade or
  // attach an alternate owner.
  [[nodiscard]] RuntimeFacade& controlFacade() noexcept;
  [[nodiscard]] const RuntimeFacade& controlFacade() const noexcept;
  [[nodiscard]] MultiSelectionPort& multiSelectionPort() noexcept;
#if defined(AXIOM_RUNTIME_QUALIFICATION)
  [[nodiscard]] bool requestCanonicalFrame(std::uint64_t frameId) noexcept;
#endif
  [[nodiscard]] bool loseSurface() noexcept;
  [[nodiscard]] bool rebindSurface() noexcept;
  [[nodiscard]] bool rebindSurface(const render::SurfaceMetrics& metrics) noexcept;
  // Adopt providers that the platform prepared before entering the composition
  // boundary. This validates the already-live identity without advancing it a
  // second time.
  [[nodiscard]] bool adoptPreparedSurface(std::uint64_t expectedGeneration,
                                          const render::SurfaceMetrics& metrics) noexcept;
  [[nodiscard]] bool receivePlatformPresented(
      const CanonicalCompletion& completion) noexcept;
  [[nodiscard]] bool stop() noexcept;
  [[nodiscard]] bool detach() noexcept;
  [[nodiscard]] bool close() noexcept;
  [[nodiscard]] std::uint64_t canonicalPresentCount() const noexcept;
  [[nodiscard]] RuntimeCompositionReceipt readback() const noexcept;
  [[nodiscard]] RuntimeSurfaceSnapshot surfaceSnapshot() const noexcept;
  [[nodiscard]] std::optional<render::WorldToViewAffine> submittedViewport() const noexcept;
  [[nodiscard]] std::uint64_t previewSurfaceGeneration() const noexcept;
  [[nodiscard]] render::RenderTargetBackend canonicalBackend() const noexcept;
#if defined(AXIOM_RUNTIME_QUALIFICATION)
  [[nodiscard]] std::uint64_t nextCanonicalFrameId() const noexcept;
#endif
  [[nodiscard]] std::uint64_t canonicalContentSerial() const noexcept;
  [[nodiscard]] std::optional<render::RuntimeFrameIdentity> lastSubmittedCanonicalFrame() const noexcept;
  [[nodiscard]] std::optional<CanonicalWork> lastSubmittedCanonicalWork() const noexcept;
  [[nodiscard]] bool canonicalPresentationDirty() const noexcept;
  [[nodiscard]] bool previewActive() const noexcept;
  [[nodiscard]] bool brushPreviewHoldPending() const noexcept;
  [[nodiscard]] const render::SurfaceRenderState& previewRenderState() const noexcept;
  [[nodiscard]] bool readCanonicalRgba(std::span<std::uint8_t> destination) noexcept;
  [[nodiscard]] bool readPreviewRgba(std::span<std::uint8_t> destination) noexcept;
  [[nodiscard]] bool canonicalProviderAvailable() const noexcept;
  [[nodiscard]] bool previewProviderAvailable() const noexcept;
  [[nodiscard]] bool setPlatformPresentationDeferred(
      bool deferred, std::chrono::milliseconds brushPreviewHold = {}) noexcept;
  // Native platform input port; preserves Runtime camera/preview ownership.
  [[nodiscard]] bool applyViewportNavigation(const interaction::ViewportNavigationSample&) noexcept;
  [[nodiscard]] RuntimeCompositionState state() const noexcept { return state_; }
#if defined(AXIOM_RUNTIME_QUALIFICATION)
  // White-box qualification only. Ordinary consumers must use RuntimeFacade,
  // Composition snapshots and platform execution ports.
  [[nodiscard]] interaction::CanvasEditingRuntime& qualificationRuntime() noexcept {
    return *runtime_;
  }
  [[nodiscard]] const interaction::CanvasEditingRuntime& qualificationRuntime() const noexcept {
    return *runtime_;
  }
  [[nodiscard]] interaction::CanvasEditingRuntime& runtime() noexcept {
    return *runtime_;
  }
#endif
  [[nodiscard]] const ResourceBindingSnapshot& resources() const noexcept {
    return resources_;
  }
  [[nodiscard]] std::optional<std::vector<std::uint8_t>>
  readResourceBytes(const ResourceBindingToken&) const noexcept;
  void configureManagedFonts();

  [[nodiscard]] std::vector<ManagedFontInfo> listManagedFonts();
  [[nodiscard]] ManagedFontPlan planManagedFonts(std::optional<std::string_view> key);
  [[nodiscard]] ManagedFontBinding bindManagedFont(foundation::ObjectId, std::vector<std::uint8_t>);
  [[nodiscard]] std::optional<ResourcePortReceipt> resourceReceipt(
      foundation::ObjectId id) const noexcept;
  [[nodiscard]] bool imageResourceDecodeReady(
      foundation::ObjectId id) noexcept;
  [[nodiscard]] std::optional<ResourceBindingToken> currentResourceToken(
      foundation::ObjectId id) const noexcept;
  [[nodiscard]] ResourcePortError lastResourceError() const noexcept {
    return lastResourceError_;
  }

 private:
  [[nodiscard]] bool capturePreviewPresentation(
      interaction::PreviewPresentationCapture& capture) const noexcept;
  [[nodiscard]] bool renderPreviewPresentation(
      const interaction::PreviewPresentationCapture& capture,
      std::uint64_t* presentCount) noexcept;
  [[nodiscard]] bool acknowledgePreviewPresentation(
      const interaction::PreviewPresentationCapture& capture,
      std::uint64_t presentCount) noexcept;
  struct Notification final {
    foundation::ObjectId resourceId{};
    ResourceBindingToken token{};
  };
  bool canMutate() const noexcept;
  bool transition(RuntimeCompositionState next) noexcept;
  bool refreshManifestDerivedState() noexcept;

  std::unique_ptr<interaction::CanvasEditingRuntime> runtime_;
  RuntimeCompositionState state_ = RuntimeCompositionState::kCreated;
  std::uint64_t ownerPumpCount_ = 0;
  std::size_t lastOwnerControlCount_ = 0;
  std::uint64_t providerEpoch_ = 0;
  std::uint64_t nextRequestId_ = 1;
  std::vector<Notification> notifications_;
  std::optional<semantic::SemanticGeneration> restoredResourceGeneration_;
  std::unordered_map<foundation::ObjectId, ResourcePortReceipt,
                     foundation::ObjectIdHash> resourceReceipts_;
  ResourceBindingSnapshot resources_;
  std::unique_ptr<MemoryResourceProvider> provider_;
#if defined(CANVAS_RENDER_HAS_SKIA)
  std::unique_ptr<canvas::render::ImageResourceResolver> imageResolver_;
#endif
  std::unique_ptr<canvas::text::RichTextLayoutService> textLayoutService_;
  [[nodiscard]] bool fontFaceReady(foundation::ObjectId);
  [[nodiscard]] bool fontReady(foundation::ObjectId);
  [[nodiscard]] bool publishResourceData(const ResourceBindingToken&,
      std::shared_ptr<const std::vector<std::uint8_t>>, bool inspectFont) noexcept;
  ResourcePortError lastResourceError_ = ResourcePortError::kNone;
  std::thread::id ownerThread_;
  bool auditedDesignTextActive_ = false;
  bool semanticTextResourcesActive_ = false;
  render::ViewId viewId_{render::ViewId{1}};
  std::unique_ptr<CanvasRuntimeFacade> controlFacade_;
  std::unique_ptr<MultiSelectionPort> multiSelectionPort_;
  std::optional<interaction::PreviewPresentationCapture> pendingPreviewCapture_;
  struct BrushClaimWindow {
    semantic::SemanticGeneration generation;
    std::chrono::steady_clock::time_point sealed;
  };
  std::optional<BrushClaimWindow> brushClaimWindow_;
  std::uint64_t pendingPreviewPresentCount_ = 0;
  std::uint64_t pendingPreviewWorkId_ = 0;
  std::optional<RuntimeFrameOpportunity::PreviewWork> pendingPreviewIdentity_;
  // The platform has one in-flight preview slot. Retain its last superseded
  // identity, without geometry or resources, to distinguish stale from forged.
  std::optional<RuntimeFrameOpportunity::PreviewWork> supersededPreviewIdentity_;
  void retirePreviewCapture() noexcept;
  std::uint64_t nextPreviewWorkId_ = 1;
  std::uint64_t runtimeInstanceId_ = 0;
  std::optional<CanonicalWork> pendingCanonicalWork_;
  std::uint64_t nextCanonicalWorkId_ = 1;
  [[nodiscard]] bool captureCanonicalWork() noexcept;
  std::uint64_t attachmentEpoch_ = 1;
  bool surfaceTransitionActive_ = false;
  [[nodiscard]] bool canAdvanceSurfaceBinding() const noexcept;
  void surfaceBindingChanged() noexcept;
  void refreshControlTarget() noexcept;
};

}  // namespace canvas::runtime
