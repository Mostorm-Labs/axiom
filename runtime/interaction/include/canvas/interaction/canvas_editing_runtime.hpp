#pragma once
#include "canvas/runtime/connector_sticky_input.hpp"
#include "canvas/runtime/object_clipboard.hpp"
#include "canvas/runtime/programmatic_ink.hpp"
#include "canvas/interaction/internal/cpu_pending_erase.hpp"
#include "canvas/runtime/image_input.hpp"
#include "canvas/ink/laser_trail.hpp"
#include "canvas/runtime/table_input.hpp"
#include "canvas/runtime/appearance.hpp"
#include "canvas/runtime/image_export.hpp"
namespace canvas::runtime { class CanvasRuntimeFacade; class MultiSelectionPort; class RuntimeCompositionCore; }
#include "canvas/interaction/text_edit_session.hpp"
#include "canvas/semantic/snapshot_bootstrap.hpp"

#include "canvas/input/input_router.hpp"
#include "canvas/input/platform_input_contract.hpp"
#include "canvas/ink/ink_engine.hpp"
#include "canvas/ink/preview_model.hpp"
#include "canvas/ink/brush_session.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/brush_render_point.hpp"
#include "canvas/interaction/interaction_runtime.hpp"
#include "canvas/interaction/interaction_dispatch_runtime.hpp"
#include "canvas/interaction/editor_history.hpp"
#include "canvas/interaction/canvas_interaction_coordinator.hpp"
#include "canvas/interaction/viewport_interaction_controller.hpp"
#include "canvas/interaction/viewport_constraints.hpp"
#include "canvas/interaction/selection_session.hpp"
#include "canvas/interaction/region_selection_session.hpp"
#include "canvas/interaction/transform_handle_drag.hpp"
#include "canvas/render/presentation_tracker.hpp"
#include "canvas/render/surface_lifecycle.hpp"
#include "canvas/render/runtime_app_binding.hpp"
#include "canvas/render/runtime_frame_coordinator.hpp"
#include "canvas/render/skia_surface_provider.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/render_view_runtime.hpp"
#include "canvas/render/preview_surface.hpp"
#include "canvas/render/render_backend.hpp"
#include "canvas/interaction/brush_commit_adapter.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/canonical_commit_clock.hpp"
#include "canvas/semantic/semantic_generation.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/semantic/internal/design_document_read.hpp"
#include "canvas/ink/arc_runtime_sinks.hpp"
#include "canvas/scene/scene.hpp"
#include "canvas/scene/scene_binding.hpp"
#include "canvas/scene/connector_router.hpp"
#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/interaction/creation_session.hpp"
#include "canvas/interaction/local_operation_sink.hpp"
#include "canvas/runtime/canvas_control_types.hpp"

#include <cstddef>
#include <cstdint>
#include <chrono>
#include <limits>
#include <string>
#include <string_view>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <functional>
#include <type_traits>

namespace canvas::ink_playground { class InkPlaygroundHistoryTestAccess; }
namespace canvas::render { class ImageResourceResolver; }

namespace canvas::interaction {
namespace internal { class FirstComponentSubmitter; class ThemeSubmitter; class SessionFramePublication; }

enum class SnapshotRestoreOutcome : std::uint8_t { kRestored, kInvalid, kSceneFailed };

struct HudSnapshot final {
  double sampleHz = 0.0;
  std::size_t batch = 0;
  double queueAgeMs = 0.0;
  double inkMs = 0.0;
  std::uint64_t previewRevision = 0;
  std::size_t predictionDepth = 0;
  std::string presentEvidenceKind = "none";
  std::size_t pendingHandoffCount = 0;
  double frameMs = 0.0;
};

struct QualificationObservation final {
  std::uint64_t sceneGeneration = 0;
  std::uint64_t cameraGeneration = 0;
  std::uint64_t candidatesExamined = 0;
  std::uint64_t overlayUpdates = 0;
  std::uint64_t canonicalOperationCount = 0;
  std::uint64_t invalidationRectCount = 0;
  bool fullSceneInvalidation = false;
  double queryMs = 0.0;
  double renderMs = 0.0;
};

struct SurfaceBinding final {
  std::uint64_t generation = 0;
  std::uint64_t metricsGeneration = 0;
  float logicalWidth = 0.0F;
  float logicalHeight = 0.0F;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool available = false;
  float devicePixelRatio = 1.0F;
  float displayScale = 1.0F;
};

struct BaselineTraceSample final {
  std::uint64_t sequence = 0;
  std::uint64_t timestampNs = 0;
  float viewX = 0.0F;
  float viewY = 0.0F;
  float contentX = 0.0F;
  float contentY = 0.0F;
  float pressure = 0.0F;
  input::PointerKey key{};
  input::PointerPhase phase = input::PointerPhase::kMove;
  interaction::ContactDisposition disposition = interaction::ContactDisposition::kIgnored;
  bool viewportClaimed = false;
  std::uint64_t downTimestampNs = 0;
  std::uint64_t downTimeDeltaNs = 0;
};

struct BaselineViewportObservation final {
  std::uint64_t sequence = 0;
  bool claimed = false;
  float scale = 1.0F;
  float translationX = 0.0F;
  float translationY = 0.0F;
};

struct PreviewPresentationCapture final {
  render::PreviewGeometry geometry{};
  render::PreviewStyleOverride style{};
  std::uint64_t contentRevision = 0;
  std::uint64_t surfaceGeneration = 0;
  std::uint64_t displayRevision = 0;
  bool visible = true;
};

// Private composition-to-interaction work binding; never a consumer token.
struct DisplayWorkBasis final {
  std::uint64_t runtime = 0, lifetime = 0, attachment = 0, work = 0;
  bool operator==(const DisplayWorkBasis&) const = default;
};

// Shared editor composition. Existing Semantic/Session/Scene/History/Render
// owners and their lifecycle are composed here; platform Hosts supply resources
// and execution opportunities without implementing tool behavior.
class CanvasEditingRuntime : public interaction::SemanticReadPort,
                                private interaction::TextEditPort,
                                public interaction::SceneQueryPort,
                                public interaction::ViewStatePort,
                                public interaction::OperationSubmitPort,
                                public interaction::HistorySubmitPort,
                                public interaction::TransformSubmitPort,
                                public interaction::TransientPresentationPort,
                                public render::SessionCancelSink,
                                public interaction::InteractionDispatchPort {
  friend class canvas::ink_playground::InkPlaygroundHistoryTestAccess;
  friend class internal::FirstComponentSubmitter;
  friend class internal::ThemeSubmitter;
 public:
  std::uint64_t reserveCpuWorkerGrant(std::uint64_t executor,std::size_t bytes)noexcept;
  bool releaseCpuWorkerGrant(std::uint64_t executor,std::uint64_t token)noexcept;
  std::size_t cpuWorkerGrantBytes()const noexcept;
  bool bindCpuPendingExecutor(std::array<std::uint64_t,4>,std::uint64_t) noexcept;
  void enableNativePendingErase(std::array<std::uint64_t,4>) noexcept;
  std::vector<std::uint8_t> takeCpuPendingRequest() noexcept;
  bool queueCpuPendingCompletion(std::array<std::uint64_t,8>,std::span<const std::uint8_t>,bool success,
                                 std::uint32_t continuationUs=0) noexcept;
  CpuPendingEraseFacts cpuPendingFacts()const noexcept;
  CpuPendingEraseStatus cpuPendingStatus()const noexcept;
  std::optional<CpuPendingEraseTerminal> cpuPendingTerminal(std::uint64_t serial)const noexcept;
  bool cpuPendingBusy()const noexcept;
  void serviceCpuPendingErases()noexcept;
  void serviceCpuActivePrefixes(std::chrono::steady_clock::time_point)noexcept;
  bool competingCanonicalAdmission()const noexcept;
  bool pendingLocalEnabled()const noexcept;
  std::uint64_t lastPendingLocalSerial()const noexcept;
  bool pendingHistoryBarrier()const noexcept;
  bool queuePendingHistory(bool redo)noexcept;
  bool reservePendingLocal(input::PointerKey,std::string_view)noexcept;
  void cancelPendingLocal(input::PointerKey)noexcept;
  bool enqueuePendingImage(runtime::ImageImportRequest,semantic::ObjectRecord)noexcept;
  std::optional<std::pair<std::uint64_t,runtime::ImageImportRequest>> pendingHeadImage()const;
  void completePendingImage(std::uint64_t,bool)noexcept;
  bool enqueuePendingCreate(std::vector<semantic::ObjectRecord>,bool editText=false)noexcept;
  bool enqueuePendingTransform(const semantic::SetTransformsOp&)noexcept;
  bool servicePendingLocalHead()noexcept;
  void failPendingDependents(std::uint64_t serial)noexcept;
  const semantic::ObjectRecord* pendingObject(foundation::ObjectId)const noexcept;
  std::optional<RuntimeSceneRecord> pendingSceneRecord(foundation::ObjectId)const;
  std::optional<semantic::Transform2D> pendingPose(foundation::ObjectId)const;
  bool pendingSelectionCreated()const noexcept;
  PendingLocalValue pendingLocalValue()const;
  bool applyPendingPresentation(render::ReferenceDrawList&)const;
  void selectPendingCreated(foundation::ObjectId)noexcept;
  bool pendingTransformBasisCompatible()const noexcept;

  void failCpuPendingExecutor()noexcept;
  void suspendCpuPendingExecutor()noexcept;

 private:
  [[nodiscard]] bool idleBrushTool() const noexcept;
  [[nodiscard]] bool invalidateViewportChange(std::uint64_t previousGeneration) noexcept;
  friend class canvas::runtime::CanvasRuntimeFacade;
  friend class canvas::runtime::MultiSelectionPort;
  friend class canvas::runtime::RuntimeCompositionCore;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  friend class canvas::qualification::Access;
  std::shared_ptr<canvas::qualification::State> fc08Qualification_;
#endif
  public:
  enum class ToolMode : std::uint8_t { kBrush = 0, kObjectEraser = 1, kPartialEraser = 2 };
  explicit CanvasEditingRuntime(render::ViewId viewId = render::ViewId{1});
  virtual ~CanvasEditingRuntime() = default;
  void close() noexcept;
  [[nodiscard]] bool closed() const noexcept { return closed_; }
  [[nodiscard]] runtime::ClipboardResult clipboardCommand(const runtime::ClipboardRequest&, const runtime::MultiSelectionProjection&);
  [[nodiscard]] bool beginExplicitIntent() noexcept;
  [[nodiscard]] bool prepareExplicitIntent(std::span<const semantic::Operation> operations);
  [[nodiscard]] bool prepareGroupedExplicitIntent(
      semantic::ObjectId groupId, std::span<const semantic::Operation> operations);
  [[nodiscard]] bool prepareGroupedExplicitIntent(
      semantic::ObjectId groupId, semantic::ObjectId batchId,
      std::span<const semantic::Operation> operations);
  [[nodiscard]] bool beginIntentGroup(semantic::ObjectId groupId) noexcept;
  [[nodiscard]] std::optional<runtime::ProgrammaticIntentGroup> readIntentGroup(semantic::ObjectId groupId) const;
  [[nodiscard]] bool finishIntentGroup(semantic::ObjectId groupId) noexcept;
  [[nodiscard]] bool commitExplicitIntent() noexcept;
  void abortExplicitIntent() noexcept;
  [[nodiscard]] bool registerInputSource(input::InputSourceId source,
                                         std::string_view platform) noexcept;
  [[nodiscard]] bool unregisterInputSource(input::InputSourceId source,
                                           std::uint64_t sequence,
                                           std::uint64_t timestampNs) noexcept;
  [[nodiscard]] bool beginStroke(std::uint64_t strokeId) noexcept;
  [[nodiscard]] bool beginStroke(const input::PointerKey& key, std::uint64_t strokeId) noexcept;
  [[nodiscard]] bool accept(const input::PointerSampleBatch& batch,
                            std::uint64_t observationTimeNs);
  [[nodiscard]] bool acceptPlatformBatch(const input::PlatformPointerBatch& batch,
                                         std::uint64_t observationTimeNs,
                                         bool platformPresentedInk = false);
  [[nodiscard]] bool cancelPlatformPointer(const input::PointerKey& key,
                                           std::uint64_t sequence,
                                           std::uint64_t timestampNs) noexcept;
  [[nodiscard]] bool selectCreationPreset(CreationPreset preset) noexcept;
  [[nodiscard]] bool creationPointer(const input::PointerKey& key, input::PointerPhase phase,
                                     float x, float y, bool touch=false) noexcept;
  [[nodiscard]] bool creationActive() const noexcept { return !creations_.empty() || textCreation_.has_value() || placementCreation_.has_value(); }
  [[nodiscard]] CreationPreset creationPreset() const noexcept { return creationPreset_; }
  [[nodiscard]] const CreationPreview& creationPreview() const noexcept { if(placementCreation_)return placementCreation_->preview; static const CreationPreview empty{}; const auto it = creations_.find(latestCreationPointer_); return it == creations_.end() ? empty : it->second.preview(); }
  [[nodiscard]] std::optional<input::PointerKey> platformKey(
      input::InputSourceId source, input::PointerId pointer) const noexcept {
      return appBinding_ == nullptr ? std::nullopt : appBinding_->keyFor(source, pointer);
  }
  [[nodiscard]] std::optional<std::uint64_t> platformStrokeId(
      const input::PointerKey& key) const noexcept {
    const auto it = keyedStrokeIds_.find(key);
    return it == keyedStrokeIds_.end() ? std::nullopt
                                       : std::optional<std::uint64_t>(it->second);
  }
  [[nodiscard]] bool commitStroke(std::uint64_t strokeId,
                                  std::uint64_t operationId) noexcept;
  [[nodiscard]] bool commitStroke(const input::PointerKey& key, std::uint64_t strokeId,
                                  std::uint64_t operationId) noexcept;
  // New Brush Engine composition boundary. Platform code may normalize input
  // and present output, but it cannot own BrushRuntime/BrushDefinition state.
  [[nodiscard]] bool beginBrushSession(std::uint64_t pointerId,
                                       std::uint32_t profile = 1U) noexcept;
  // Internal command path: explicit brush and confirmed document-space samples.
  [[nodiscard]] std::optional<foundation::ObjectId> submitProgrammaticStroke(
      const foundation::InkBrushConfig&, std::span<const ink::BrushSample>,
      std::optional<foundation::ObjectId> = std::nullopt) noexcept;
  [[nodiscard]] bool insertProgrammaticRoundStroke(const runtime::ProgrammaticRoundStrokeInsert&) noexcept;
  [[nodiscard]] std::optional<std::vector<foundation::ObjectId>> applyProgrammaticErasePath(
      std::span<const foundation::WorldPoint>, double diameter, bool* locked = nullptr) noexcept;
  [[nodiscard]] std::optional<foundation::ObjectId> createProgrammaticShape(
      std::uint32_t kind, double x, double y, double width, double height,
      const runtime::CanvasAppearance&, std::optional<foundation::ObjectId> = std::nullopt) noexcept;
  // Private Runtime command, not a consumer SDK entry. The owner reserves
  // all identities; a missing result means no Frame was committed.
  [[nodiscard]] std::optional<foundation::ObjectId> createEmptyFrame(
      const semantic::FrameContentV1&, const semantic::OrderKey&, const semantic::Transform2D&) noexcept;
  [[nodiscard]] bool insertProgrammaticShapesAtomic(
      std::span<const runtime::ProgrammaticShapeRequest>, std::uint64_t generation) noexcept;
  [[nodiscard]] bool insertProgrammaticShapesGrouped(
      std::span<const runtime::ProgrammaticShapeRequest>, std::uint64_t generation,
      semantic::ObjectId groupId, semantic::ObjectId batchId) noexcept;
  [[nodiscard]] std::optional<foundation::ObjectId> createProgrammaticText(
      double x, double y, double width, std::string_view content,
      std::optional<foundation::ObjectId> parent = std::nullopt,
      std::optional<foundation::ObjectId> requestedId = std::nullopt) noexcept;
  [[nodiscard]] std::optional<bool> updateProgrammaticText(
      foundation::ObjectId, std::string_view content) noexcept;
  [[nodiscard]] std::optional<std::string> readProgrammaticText(foundation::ObjectId) const;
  [[nodiscard]] std::optional<bool> updateProgrammaticCell(foundation::ObjectId, foundation::ObjectId, foundation::ObjectId, std::string_view) noexcept;
  [[nodiscard]] std::optional<bool> orderProgrammaticObjects(const std::vector<foundation::ObjectId>&, bool) noexcept;
  [[nodiscard]] std::optional<bool> styleProgrammaticObjects(const std::vector<foundation::ObjectId>&, const runtime::AppearancePatch&) noexcept;
  [[nodiscard]] std::optional<bool> transformProgrammaticObjects(
      std::span<const foundation::ObjectId>, const semantic::Transform2D&, std::uint64_t generation,
      std::optional<semantic::ObjectId> groupId = std::nullopt,
      std::optional<semantic::ObjectId> batchId = std::nullopt, bool preview = false,
      std::vector<runtime::ProgrammaticTextResult::PreviewTransform>* previewValues = nullptr) noexcept;
  [[nodiscard]] std::optional<bool> deleteProgrammaticObjects(
      std::span<const foundation::ObjectId>, std::uint64_t generation) noexcept;
  [[nodiscard]] bool selectTool(ToolMode mode) noexcept;
  [[nodiscard]] bool setPanTool(bool enabled) noexcept;
  [[nodiscard]] bool panTool() const noexcept { return panTool_; }
  [[nodiscard]] bool setSelectionMode(bool enabled) noexcept;
  [[nodiscard]] bool selectionMode() const noexcept { return selectionMode_; }
  [[nodiscard]] bool setSelectionAcquisitionMode(runtime::CanvasSelectionMode) noexcept;
  [[nodiscard]] runtime::CanvasSelectionMode selectionAcquisitionMode() const noexcept { return selectionAcquisitionMode_; }
  [[nodiscard]] bool regionSelectionActive() const noexcept { return regionSelection_.active()||pendingRegionSelection_.has_value(); }
  void servicePendingRegionSelection()noexcept;
  [[nodiscard]] bool pendingViewportGesture() const noexcept {
    return coordinator_ != nullptr && coordinator_->pendingViewportGesture();
  }
  void cancelRegionSelection() noexcept;
  [[nodiscard]] bool selectAtViewPoint(float x, float y) noexcept;
  [[nodiscard]] runtime::SectionOutcome executeSectionIntent(const runtime::SectionIntent&) noexcept;
  [[nodiscard]] runtime::SectionOutcome executeProgrammaticGroup(const runtime::SectionIntent&) noexcept;
  [[nodiscard]] runtime::SectionSnapshot sectionSnapshot(foundation::ObjectId = {}) const;
  [[nodiscard]] runtime::BoardOverview boardOverview() const;
  [[nodiscard]] std::optional<runtime::SectionOutcome> removeSelectedSections() noexcept;
  [[nodiscard]] bool setSelectedObjectSize(double width, double height) noexcept;
  [[nodiscard]] bool patchSelectedProperty(std::uint32_t fieldId,
                                            semantic::PropertyValue value) noexcept;
  [[nodiscard]] bool deleteSelectedObjects() noexcept;
  [[nodiscard]] bool clearCanvas() noexcept;
  [[nodiscard]] bool clearInk() noexcept;
  [[nodiscard]] std::size_t inkStrokeCount() const noexcept { return semanticObjects_.inkStrokeCount(); }
  [[nodiscard]] bool selectedObjectLocked() const noexcept;
  [[nodiscard]] std::optional<semantic::ObjectRecord> selectedObjectRecord() const;
  [[nodiscard]] bool setSelectedTransform(const semantic::Transform2D&) noexcept;
  [[nodiscard]] bool setSelectedOrder(bool front) noexcept;
  [[nodiscard]] bool setFutureAppearance(const runtime::CanvasAppearance&) noexcept;
  [[nodiscard]] bool setSelectedAppearance(const runtime::CanvasAppearance&) noexcept;
  [[nodiscard]] bool setSelectedStrokeWidth(double width) noexcept;
  [[nodiscard]] runtime::CanvasAppearance futureAppearance() const noexcept { return futureAppearance_; }
  [[nodiscard]] bool creationMode() const noexcept { return creationMode_; }
  [[nodiscard]] bool unlockSelectedObjects() noexcept;
  // Qualification/composition seam: toggle an already hit object without
  // introducing a second selection model or changing production pointer
  // routing semantics.
  [[nodiscard]] bool toggleSelectionAtViewPoint(float x, float y) noexcept;
  [[nodiscard]] bool selectionPointer(const input::PointerKey& key, input::PointerPhase phase,
                                      float x, float y) noexcept;
  [[nodiscard]] bool hoverSelectionAtViewPoint(float x, float y) noexcept;
  [[nodiscard]] bool selectionPointer(std::uint64_t pointer, input::PointerPhase phase,
                                      float x, float y) noexcept;
  void cancelSelectionTransform() noexcept;
  [[nodiscard]] bool selectionTransformActive() const noexcept { return transformDrag_.active() || sectionBoundaryDrag_.has_value() || endpointDrag_.has_value(); }
  [[nodiscard]] std::size_t transientTransformCount() const noexcept { return transformOverrides_.size(); }
  void clearSelection() noexcept {
    cancelRegionSelection();
    cancelSelectionTransform();
    selection_.cancel();
    selectionView_.reset();
    snapGuides_.clear();
    canonicalPresentationDirty_ = true;
  }
  [[nodiscard]] std::size_t selectedObjectCount() const noexcept {
    return selection_.selected().size();
  }
  [[nodiscard]] runtime::SelectionSummary selectionSummary() const noexcept;
  [[nodiscard]] foundation::ObjectId selectedPrimaryObject() const noexcept {
    return selection_.primary();
  }
  [[nodiscard]] std::uint64_t selectedPrimaryObjectValue() const noexcept {
    const auto id = selectedPrimaryObject();
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(value); ++i) {
      value |= static_cast<std::uint64_t>(id.bytes[i]) << (i * 8U);
    }
    return value;
  }
  [[nodiscard]] bool renderSelectionOverlay() noexcept;
  // Qualification fixture setup uses the existing semantic operation lane;
  // it never mutates the object store directly.
  [[nodiscard]] std::size_t qualificationObjectCount() const noexcept {
    return semanticObjects_.size();
  }
#if defined(AXIOM_RUNTIME_QUALIFICATION)
  [[nodiscard]] const semantic::ObjectRecord* qualificationObjectRecord(
      semantic::ObjectId id) const noexcept { return semanticObjects_.find(id); }
#endif
  [[nodiscard]] std::uint64_t qualificationSceneGeneration() const noexcept {
    return runtimeSceneHost_ == nullptr ? 0U : runtimeSceneHost_->revision().value();
  }
  // Called only by Composition before the initial document is opened.
  [[nodiscard]] bool setInitialDocumentId(semantic::DocumentId id) noexcept {
    if (id.isZero() || closed_ || surface_.available || semanticObjects_.size() != 0U || semanticObjects_.designState()) return false;
    documentId_ = id; return true;
  }
  [[nodiscard]] semantic::DocumentId documentId() const noexcept { return documentId_; }
  // Composition supplies a fresh origin before open, including checkpoint recovery.
  // Standalone qualification owners retain their deterministic numeric fixture IDs.
  [[nodiscard]] bool setInitialOperationNamespace(foundation::ObjectId origin) noexcept {
    if (origin.isZero() || operationNamespaceBound_ || closed_ || surface_.available ||
        semanticObjects_.size() != 0U || submittedOperationCount_ != 0U) return false;
    operationNamespace_ = origin; operationNamespaceBound_ = true; return true;
  }
  [[nodiscard]] bool snapshotCaptureReady() const noexcept;
  // Startup-only diagnostic policy for the owned canonical and preview renderers.
  [[nodiscard]] bool configureInitialRenderCache(const render::RenderCacheOptions&) noexcept;
  [[nodiscard]] const render::RenderCacheOptions& renderCacheOptions() const noexcept {
    return skiaRenderer_.renderCacheOptions();
  }
  [[nodiscard]] std::pair<std::size_t, std::size_t> renderCacheUsage() const noexcept {
    return {skiaRenderer_.managedResourceBytes(), previewRenderer_.managedResourceBytes()};
  }
  [[nodiscard]] foundation::BoardColorMode boardColorMode() const noexcept { return boardColorMode_; }
  [[nodiscard]] bool setBoardColorMode(foundation::BoardColorMode) noexcept;
  [[nodiscard]] std::optional<runtime::RgbaColor> inkPreviewColor() const noexcept {
    return inkPreviewColor_;
  }
  [[nodiscard]] bool setInkPreviewColor(std::optional<runtime::RgbaColor>) noexcept;
  [[nodiscard]] runtime::ImageExportResult exportImage(const runtime::ImageExportOptions&) noexcept;
  [[nodiscard]] foundation::DocumentBackground documentBackground() const noexcept { return semanticObjects_.documentBackground(); }
  [[nodiscard]] bool setDocumentBackground(const foundation::DocumentBackground&);
  [[nodiscard]] std::vector<semantic::ObjectId> referencedTextFonts() const {
    return semanticObjects_.referencedTextFonts();
  }
  [[nodiscard]] std::vector<semantic::ObjectRecord> snapshotObjects() const { return semanticObjects_.allObjects(); }
  [[nodiscard]] SnapshotRestoreOutcome restoreSnapshotBeforeSurface(const semantic::SemanticSnapshot& snapshot,
      const semantic::SnapshotBootstrapper::CheckpointBinding& binding,
      semantic::ResourceManifest& manifest) noexcept;
  [[nodiscard]] std::uint64_t selectionOverlayUpdates() const noexcept {
    return selectionOverlayUpdates_;
  }
  [[nodiscard]] QualificationObservation qualificationObservation() const noexcept {
    return qualificationObservation_;
  }
  [[nodiscard]] const render::EditingOverlay* selectionOverlay() const noexcept {
    return selectionView_ == nullptr ? nullptr : &selectionView_->editingOverlay();
  }
  // View-only animation, advanced by the Composition frame opportunity.
  // Layout geometry and canonical text remain independent of the blink phase.
  void updateTextCaretPresentation(std::chrono::steady_clock::time_point now) noexcept;
  bool setTextTool(bool value) noexcept {
    if (textTool_ != value) {resetTextTap();(void)clearCreationHover();}
    if (!value && textCreation_) {textCreation_.reset();canonicalPresentationDirty_=true;}
    textTool_=value;
    return true;
  }
  bool textTool() const noexcept {return textTool_;}
  [[nodiscard]] bool selectBrushProfile(std::string_view profileId,
                                        std::uint32_t revision = 1U) noexcept;
  [[nodiscard]] bool configureInkBrush(const foundation::InkBrushConfig&) noexcept;
  void advanceLaserPresentation(std::uint64_t monotonicNs) noexcept;
  [[nodiscard]] bool laserActive()const noexcept{return transientTrails_.activeCount()!=0;}
  [[nodiscard]] std::optional<foundation::InkBrushConfig> inkBrushConfig() const noexcept;
  [[nodiscard]] bool setInkOptions(float size, float red, float green, float blue,
                                   float alpha, float opacity) noexcept;
  void clearInkSizeOverride() noexcept;
  void clearInkColorOverride() noexcept;
  void clearInkOpacityOverride() noexcept;
  [[nodiscard]] bool inkSizeOverridden() const noexcept { return inkSizeOverride_; }
  [[nodiscard]] bool inkColorOverridden() const noexcept { return inkColorOverride_; }
  [[nodiscard]] bool inkOpacityOverridden() const noexcept { return inkOpacityOverride_; }
  void setInkOverrideState(bool size, bool color, bool opacity) noexcept {
    inkSizeOverride_ = size; inkColorOverride_ = color; inkOpacityOverride_ = opacity;
  }
  [[nodiscard]] bool setEraserDiameterLogicalPx(float diameter) noexcept;
  [[nodiscard]] bool setEraserMode(std::uint32_t mode) noexcept;
  [[nodiscard]] bool setEraserOptions(std::uint32_t mode, float diameter) noexcept;
  [[nodiscard]] std::uint32_t eraserMode() const noexcept { return eraserMode_; }
  struct InkDefaults final { float size, red, green, blue, alpha, opacity; };
  [[nodiscard]] std::optional<InkDefaults> brushCatalogDefaults(
      std::string_view profile, std::uint32_t revision) const noexcept;
  [[nodiscard]] float inkSize() const noexcept { return inkSize_; }
  [[nodiscard]] float inkOpacity() const noexcept { return inkOpacity_; }
  [[nodiscard]] std::array<float, 4> inkColor() const noexcept {
    return {inkRed_, inkGreen_, inkBlue_, inkAlpha_};
  }
  [[nodiscard]] float eraserDiameterLogicalPx() const noexcept {
    return eraserDiameterLogicalPx_;
  }
  [[nodiscard]] bool eraserBegin(std::uint64_t pointerId) noexcept;
  [[nodiscard]] bool eraserSample(std::uint64_t pointerId, double x, double y,
                                  bool renderPreview = true) noexcept;
  [[nodiscard]] bool partialEraseFeedbackActive() const noexcept { return (toolMode_==ToolMode::kPartialEraser && !eraserTraces_.empty()) || cpuPendingBusy(); }
  [[nodiscard]] bool objectEraseFeedbackActive() const noexcept { return !objectEraseCandidates_.empty(); }
  void finishObjectEraseFeedback(std::uint64_t pointerId, bool cancel) noexcept;
  [[nodiscard]] bool eraserFinish(std::uint64_t pointerId) noexcept;
  [[nodiscard]] bool eraserCancel(std::uint64_t pointerId) noexcept;
  [[nodiscard]] ToolMode toolMode() const noexcept { return toolMode_; }
  [[nodiscard]] const std::string& selectedBrushProfile() const noexcept {
    return selectedBrushProfile_;
  }
  [[nodiscard]] std::uint32_t selectedBrushRevision() const noexcept {
    return selectedBrushRevision_;
  }
  [[nodiscard]] bool beginBrushSession(std::uint64_t pointerId,
                                       const ink::BrushPackage& package,
                                       std::uint64_t seed) noexcept;
  [[nodiscard]] bool appendBrushSample(std::uint64_t pointerId, double x, double y,
                                       double pressure, std::uint64_t sequence,
                                       bool predicted = false,
                                       bool renderPreview = true) noexcept;
  [[nodiscard]] bool presentBrushPreview() noexcept;
  [[nodiscard]] bool capturePreviewPresentation(
      PreviewPresentationCapture& capture) noexcept;
  [[nodiscard]] bool renderPreviewPresentation(
      const PreviewPresentationCapture& capture,
      std::uint64_t* presentCount = nullptr) noexcept;
  [[nodiscard]] bool acknowledgePreviewPresentation(
      const PreviewPresentationCapture& capture,
      std::uint64_t presentCount) noexcept;
  void setPreviewOverlayVisible(bool visible) noexcept;
  void setPlatformPresentationDeferred(bool deferred) noexcept;
  void setBrushPreviewHold(std::chrono::milliseconds duration) noexcept { defaultBrushPreviewHold_ = duration; }
  [[nodiscard]] std::chrono::milliseconds brushPreviewHold() const noexcept {
    return brushPreviewHoldOverride_.value_or(defaultBrushPreviewHold_);
  }
  [[nodiscard]] bool setInkPreviewHoldMs(std::uint32_t ms) noexcept;
  [[nodiscard]] bool brushPreviewHoldPending() const noexcept { return heldBrushCount_ != 0; }
  [[nodiscard]] bool serviceBrushPreviewHolds(std::chrono::steady_clock::time_point now) noexcept;
  [[nodiscard]] bool platformPresentationDeferred() const noexcept {
    return platformPresentationDeferred_;
  }
  [[nodiscard]] bool finishBrushSession(std::uint64_t pointerId) noexcept;
  [[nodiscard]] bool cancelBrushSession(std::uint64_t pointerId) noexcept;
  [[nodiscard]] std::vector<render::BrushRenderPoint> brushRenderPoints() const;
  [[nodiscard]] std::size_t brushPrimitiveCount() const noexcept { return committedBrushPoints_.size(); }
  [[nodiscard]] std::uint64_t brushDigest() const noexcept { return brushDigest_; }
  [[nodiscard]] std::uint64_t brushResolvedStateDigest() const noexcept {
    return brushResolvedStateDigest_;
  }
  [[nodiscard]] const std::string& brushPackageDigest() const noexcept { return brushPackageDigest_; }
  [[nodiscard]] std::uint64_t brushPreviewDigest() const noexcept { return brushPreviewDigest_; }
  [[nodiscard]] std::uint64_t brushSealedOutlineDigest() const noexcept {
    return brushSealedOutlineDigest_;
  }
  [[nodiscard]] std::uint64_t brushReplayDigest() const noexcept { return brushReplayDigest_; }
  [[nodiscard]] semantic::SemanticGeneration semanticGeneration() const noexcept {
    return semanticGeneration_.current();
  }
  // Owner-thread synchronous borrow; never retain it across mutation or owner
  // destruction. Resource readiness still requires its own validation.
  [[nodiscard]] std::optional<semantic::SemanticReadView> captureSemanticReadView() const noexcept {
    if (closed_ || !surface_.available || !resourceManifestPort_ ||
        std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return std::nullopt;
    return semantic::SemanticReadView(semanticObjects_, documentId_, semanticGeneration_, resourceManifestPort_,
        closed_, publicationCallbackActive_, surface_.available, true, surface_.generation, presentationResourceEpoch_);
  }
  [[nodiscard]] bool ownsSemanticReadView(const semantic::SemanticReadView& view) const noexcept {
    return view.isCurrent() && &view.objects_ == &semanticObjects_ &&
        view.owner_generation_ == &semanticGeneration_ && view.owner_document_ == &documentId_ &&
        view.owner_resource_epoch_ == &presentationResourceEpoch_ &&
        view.owner_manifest_slot_ == &resourceManifestPort_;
  }
  // Internal owner-thread scope. The callback must return an owned value and
  // must not retain any input, reenter this owner, or publish side effects.
  // Rejection and staleness discard the entire callback result. This audit is
  // only a candidate check, not a transaction, provenance or authorization.
  template <typename Callback>
  [[nodiscard]] auto withAuditedDesignDocument(const semantic::SemanticReadView& view, Callback&& callback) const noexcept
      -> std::optional<std::invoke_result_t<Callback, const semantic::DesignStateV1&,
          std::span<const semantic::ObjectRecord>, const semantic::ResourceManifest&>> {
    using Result = std::invoke_result_t<Callback, const semantic::DesignStateV1&,
        std::span<const semantic::ObjectRecord>, const semantic::ResourceManifest&>;
    static_assert(!std::is_void_v<Result> && !std::is_reference_v<Result> && !std::is_pointer_v<Result>);
    if (!ownsSemanticReadView(view)) return std::nullopt;
    try {
      auto read = semantic::internal::readBoundedDesignDocument(view);
      if (read.issue != semantic::internal::DesignDocumentReadIssue::kReady || !ownsSemanticReadView(view)) return std::nullopt;
      const auto* state = view.designState();
      const auto* manifest = view.manifest();
      if (!state || !manifest) return std::nullopt;
      Result result = std::forward<Callback>(callback)(*state, std::span<const semantic::ObjectRecord>{read.live}, *manifest);
      if (!ownsSemanticReadView(view) || view.designState() != state || view.manifest() != manifest) return std::nullopt;
      return std::optional<Result>{std::move(result)};
    } catch (...) {
      return std::nullopt;
    }
  }
  // The resource owner calls this synchronously when bytes change, before any
  // deferred notification is pumped. It does not refresh derived presentation.
  void invalidateResourceReadViews() noexcept {
    if (!closed_ && std::this_thread::get_id() == ownerThread_) { ++presentationResourceEpoch_; resourceSceneInvalid_ = true; }
  }
  [[nodiscard]] std::uint64_t sceneRevision() const noexcept {
    return runtimeSceneHost_ == nullptr ? 0U : runtimeSceneHost_->revision().value();
  }
  [[nodiscard]] std::uint64_t canonicalCommitOrdinal() const noexcept {
    return canonicalCommitClock_.lastCommittedOrdinal().value();
  }
  [[nodiscard]] std::size_t semanticObjectCount() const noexcept {
    return semanticObjects_.size();
  }
  void setArcPreviewSink(ink::ArcPreviewSink* sink) noexcept { arcPreviewSink_ = sink; }
  void setCanonicalVisibilitySink(ink::CanonicalVisibilitySink* sink) noexcept {
    canonicalVisibilitySink_ = sink;
  }
  void setLocalOperationSink(LocalOperationSink* sink) noexcept {
    if (!publicationCallbackActive_ && !emptyFrameRequestActive_ && !frameRecoveryActive_ && !frameCompensationActive_ && !designIdReserved()) {
      localOperationSink_ = sink;
      sessionFramePublication_ = nullptr;
    }
  }
  [[nodiscard]] semantic::CanonicalCommitStamp canonicalCommitFence() const noexcept {
    return {canonicalCommitClock_.runtimeEpoch(), canonicalCommitClock_.lastCommittedOrdinal()};
  }
  [[nodiscard]] semantic::ApplyResult applyExternalOperation(
      const semantic::Operation&, semantic::ApplySource);
  [[nodiscard]] OperationOutcomeSnapshot operationOutcome() const noexcept {
    AxisOperationStatus axis{};
    if (localOperationSink_ != nullptr && lastAppliedCommit_.has_value() &&
        lastAppliedCommit_->source != semantic::ApplySource::kRemoteSync &&
        lastAppliedCommit_->source != semantic::ApplySource::kRestoreReplay) {
      axis = localOperationSink_->status(lastAppliedCommit_->operation_id,
                                         lastAppliedCommit_->commit_stamp);
    }
    if (!surface_.available || lifecycle_ == nullptr ||
        lifecycle_->current().surfaceGeneration != presentedSurfaceGeneration_ ||
        lifecycle_->current().metricsGeneration != presentedMetricsGeneration_) {
      return {lastAppliedCommit_, semantic::SemanticGeneration{}, axis};
    }
    return {lastAppliedCommit_, presentedSemanticGeneration_, axis};
  }
  [[nodiscard]] const std::vector<BaselineTraceSample>& baselineTrace() const noexcept {
    return baselineTrace_;
  }
  [[nodiscard]] const std::vector<BaselineViewportObservation>& baselineViewport() const noexcept {
    return baselineViewport_;
  }
  [[nodiscard]] bool cancelStroke(const input::PointerKey& key) noexcept;
  void cancelAllPointers() noexcept;
  void onSessionCancel(
      const input::PlatformInteractionIngressResult& result) noexcept override;
  [[nodiscard]] interaction::ContactDisposition pointerDisposition(
      const input::PointerKey& key) const noexcept;
  [[nodiscard]] bool viewportGestureClaimed() const noexcept {
    return coordinator_->viewportClaimed();
  }
  [[nodiscard]] const interaction::ViewportGesture& viewportGesture() const noexcept {
    return viewportController_->state();
  }
  [[nodiscard]] bool applyViewportNavigation(
      const interaction::ViewportNavigationSample& sample) noexcept;
  // Set an absolute logical zoom while preserving the content point under a
  // view-space anchor.  This is the owner seam for numeric/anchored UI zoom;
  // gesture navigation continues to use applyViewportNavigation().
  [[nodiscard]] bool setViewportZoomAt(float zoom, float anchorX,
                                       float anchorY) noexcept;
  [[nodiscard]] bool fitViewportToContent(
      const std::optional<foundation::WorldRect>& target = std::nullopt) noexcept;
  [[nodiscard]] bool fitViewportToSelection() noexcept;
  [[nodiscard]] bool fitViewportToObject(foundation::ObjectId objectId) noexcept;
  [[nodiscard]] std::uint64_t cameraGeneration() const noexcept {
    return viewportController_ == nullptr ? 0U : viewportController_->cameraGeneration();
  }
  [[nodiscard]] std::uint64_t snapCandidateCount() const noexcept {
    return snapCandidateCount_;
  }
  [[nodiscard]] std::pair<float, float> viewToContent(float x, float y) const noexcept {
    return viewportController_->viewToContent(x, y);
  }
  [[nodiscard]] interaction::MultiContactPolicy multiContactPolicy() const noexcept {
    return coordinator_->policy();
  }
  [[nodiscard]] bool setMultiContactPolicy(
      interaction::MultiContactPolicy policy) noexcept {
    if (!keyedStrokeIds_.empty()) return false;
    return coordinator_->setPolicy(policy);
  }

  [[nodiscard]] bool bindSurface(std::uint32_t width, std::uint32_t height) noexcept;
  [[nodiscard]] bool bindSurface(const render::SurfaceMetrics& metrics,
                                 bool transparentCanvas = false) noexcept;
  [[nodiscard]] bool resizeSurface(std::uint32_t width, std::uint32_t height) noexcept;
  [[nodiscard]] bool resizeSurface(const render::SurfaceMetrics& metrics) noexcept;
  [[nodiscard]] bool stageSurfaceProvider(std::string profileId,
      std::unique_ptr<render::SkiaSurfaceProvider> provider, bool preview) noexcept;
  [[nodiscard]] bool hasStagedSurfaceProviders() const noexcept {
    return pendingCanonicalProvider_.has_value() || pendingPreviewProvider_.has_value();
  }
  [[nodiscard]] bool loseSurface() noexcept;
  [[nodiscard]] bool rebindSurface() noexcept;
  [[nodiscard]] bool rebindSurface(const render::SurfaceMetrics& metrics) noexcept;
  [[nodiscard]] bool adoptPreparedSurface(const render::SurfaceMetrics& metrics) noexcept;
  [[nodiscard]] bool rebindPreviewSurface() noexcept;
  [[nodiscard]] bool registerSurfaceProvider(std::string profileId,
                                              std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept;
  [[nodiscard]] bool selectCanonicalSurfaceProfile(std::string_view profileId,
                                                    std::uint64_t expectedGeneration,
                                                    render::RenderTargetFormat format =
                                                        render::RenderTargetFormat::kBgra8888) noexcept;
  [[nodiscard]] bool rebindCanonicalSurface(std::uint64_t expectedGeneration) noexcept;
  [[nodiscard]] bool registerPreviewSurfaceProvider(std::string profileId,
                                                    std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept;
  [[nodiscard]] render::SkiaSurfaceProvider* activeSurfaceProvider() noexcept;
  [[nodiscard]] render::SkiaSurfaceProvider* previewSurfaceProvider() noexcept;
  [[nodiscard]] render::CanonicalViewportTransform previewViewport() const noexcept;
  [[nodiscard]] const render::SurfaceRenderState& previewRenderState() const noexcept;
  [[nodiscard]] std::uint64_t previewSurfaceGeneration() const noexcept;
  [[nodiscard]] std::uint64_t previewSubmissionCount() const noexcept;
  [[nodiscard]] std::uint64_t previewPresentCount() const noexcept;
  [[nodiscard]] std::uint64_t resizeEventCount() const noexcept { return resizeEvents_; }
  [[nodiscard]] std::uint64_t surfaceLostCount() const noexcept { return surfaceLostEvents_; }
  [[nodiscard]] std::uint64_t rebindEventCount() const noexcept { return rebindEvents_; }
  [[nodiscard]] bool previewActive() const noexcept;
  [[nodiscard]] std::size_t pendingCanonicalHandoffCount() const noexcept {
    return pendingCanonicalIdentities_.size();
  }
  void registerDisplayWorkOwner(std::uint64_t runtime) noexcept { displayOwner_=runtime; }
  [[nodiscard]] bool bindDisplayWork(const DisplayWorkBasis&, const render::RuntimeFrameIdentity&) noexcept;
  void completeDisplayWork(const DisplayWorkBasis&, const render::RuntimeFrameIdentity&) noexcept;
  [[nodiscard]] bool previewDisplayDirty() const noexcept { return previewDisplayDirty_; }
  [[nodiscard]] std::uint64_t previewDisplayRevision() const noexcept { return previewDisplayRevision_; }
  [[nodiscard]] bool presentCanonicalFrame(std::uint64_t frameId,
                                           double frameMs,
                                           bool retirePreview = true) noexcept;
  // Platform execution feedback is an explicit boundary.  A renderer/provider
  // submission only proves that work was accepted by the local backend; it
  // cannot qualify a frame as physically presented or retire a preview.  The
  // platform must call this seam with the exact frame and live generations
  // after it has an independent PresentedFeedback observation.
  [[nodiscard]] bool receivePlatformPresented(
      const render::PresentedFeedback& feedback) noexcept;
  [[nodiscard]] std::optional<render::RuntimeFrameIdentity>
      lastSubmittedCanonicalFrame() const noexcept;
  [[nodiscard]] std::optional<render::WorldToViewAffine> submittedViewport() const noexcept {
    return submittedViewport_;
  }
  [[nodiscard]] std::uint64_t nextCanonicalFrameId() const noexcept {
    return frameIdHighWater_ == std::numeric_limits<std::uint64_t>::max()
               ? 0U : frameIdHighWater_ + 1U;
  }
  [[nodiscard]] bool presentTransientOverlayFrame(std::uint64_t frameId, bool frameOpportunity = false) noexcept;
  [[nodiscard]] bool retryTransientOverlayFrame() noexcept;
  [[nodiscard]] bool clearTransientOverlay() noexcept;
  [[nodiscard]] bool transientOverlayDirty() const noexcept {
    return transientOverlayDirty_;
  }
  // A pending solve needs another owner opportunity, but its intermediate
  // steps cannot change the image. Publishing a new route dirties the frame.
  [[nodiscard]] bool canonicalPresentationDirty() const noexcept {
    return canonicalFrameRequired() || connectorRoutingPending_;
  }
  [[nodiscard]] bool canonicalFrameRequired() const noexcept {
    return canonicalPresentationDirty_ || connectorPreviewRoutingPending();
  }
  // Shared owner frame opportunity; true holds exact work until navigation settles.
  void serviceResourceRetirements(render::ResourceServiceMode mode=render::ResourceServiceMode::kOwnerOpportunity)noexcept;
  [[nodiscard]] bool resourceRetirementPending() const noexcept;
  bool presentNavigationBeforeBrushCommit(std::chrono::steady_clock::time_point now) noexcept;
  [[nodiscard]] bool serviceIdleBrushPreview() noexcept;
  bool serviceNavigationPresentation(std::chrono::steady_clock::time_point now, bool& presented,
                                      bool prepareRestoredView = false, const render::FramePlan* frozenErasePreview = nullptr) noexcept;
  bool serviceConnectorRouting() noexcept;
  [[nodiscard]] bool connectorPreviewRoutingPending() const noexcept;
  scene::ConnectorGeometry previewConnectorGeometry(const semantic::ObjectRecord&);
  unsigned serviceConnectorPreviewRouting(unsigned quanta);
  [[nodiscard]] bool canonicalPresentationRetryable() const noexcept {
    return canonicalPresentationRetryable_;
  }
  [[nodiscard]] bool previewPresentationRetryable() const noexcept {
    return previewPresentationRetryable_;
  }
  // Owner-side derived resources can invalidate the current pixels without
  // mutating the semantic document or history.
  void markCanonicalPresentationDirty() noexcept { ++presentationResourceEpoch_; invalidateCanonicalPixels(); }
  void cancelConnectorRouting() noexcept;
  void bindResourceServices(render::ImageResourceResolver* images,
                            text::RichTextLayoutService* textService) noexcept;
  void bindResourceManifest(semantic::ResourceManifest* manifest) noexcept {
    ++presentationResourceEpoch_;
    resourceManifestPort_ = manifest == nullptr ? &resourceManifest_ : manifest;
  }
  void refreshResourceManifestServices() noexcept;
  void setManagedTextDefault(semantic::ResourceId font) noexcept;
  [[nodiscard]] bool refreshResourceDerivedState(bool restoredResourcesReady = false) noexcept;
  [[nodiscard]] std::uint64_t canonicalFrameCount() const noexcept {
    return canonicalFrameCount_;
  }
  [[nodiscard]] const SurfaceBinding& surface() const noexcept { return surface_; }
  [[nodiscard]] std::vector<ink::StrokePoint> previewPoints() const;
  // Current render-ready outline produced by the active BrushSession. This is
  // presentation data only; it never mutates canonical state.
  [[nodiscard]] std::vector<ink::reference::StrokeOutlinePoint> brushPreviewOutline() const;
  [[nodiscard]] std::vector<std::vector<ink::reference::StrokeOutlinePoint>>
      brushPreviewOutlines() const;
  [[nodiscard]] std::vector<ink::StrokePoint> transientPreviewPoints() const;
  [[nodiscard]] std::vector<std::vector<ink::StrokePoint>> previewStrokes() const;
  void setRuntimePreviewVisible(bool visible) noexcept { runtimePreviewVisible_ = visible; }
  [[nodiscard]] bool runtimePreviewVisible() const noexcept { return runtimePreviewVisible_; }
  [[nodiscard]] const std::vector<std::vector<ink::StrokePoint>>& canonicalStrokes() const noexcept {
    return committedStrokes_;
  }

  [[nodiscard]] bool productionPathComplete() const noexcept {
    return input_ != nullptr && ink_ != nullptr && preview_ != nullptr &&
           interaction_ != nullptr && lifecycle_ != nullptr && tracker_ != nullptr;
  }
  [[nodiscard]] const HudSnapshot& hud() const noexcept { return hud_; }
  [[nodiscard]] std::size_t submittedOperationCount() const noexcept {
    return submittedOperationCount_;
  }
  [[nodiscard]] bool canUndo() const noexcept {
    // Only the first design entry has an authorized inverse. Later
    // component edits and longer inverse chains need separate witnesses.
    if (acceptedAdoptionEvidence_ && (history_.entries_.size() != 1 ||
        !history_.entries_.front().latestCommitted.empty())) return false;
    return !cpuPendingBusy() && !closed_ && surface_.available && historySceneReady() && !transformDrag_.active() && !coordinator_->viewportClaimed() &&
           brushSessions_.empty() && eraserTraces_.empty() &&
           keyedStrokeIds_.empty() && history_.canUndo();
  }
  [[nodiscard]] bool canRedo() const noexcept {
    return !cpuPendingBusy() && !closed_ && surface_.available && historySceneReady() && !transformDrag_.active() && !coordinator_->viewportClaimed() &&
           brushSessions_.empty() && eraserTraces_.empty() &&
           keyedStrokeIds_.empty() && history_.canRedo();
  }
  [[nodiscard]] bool undo() noexcept {
    if (pendingLocalEnabled() && cpuPendingBusy()) return queuePendingHistory(false);
    if (!recoverHistoryScene() || !canUndo() || !history_.undo()) return false;
    canonicalPresentationDirty_ = true;
    return true;
  }
  [[nodiscard]] bool redo() noexcept {
    if (pendingLocalEnabled() && cpuPendingBusy()) return queuePendingHistory(true);
    if (!recoverHistoryScene() || !canRedo() || !history_.redo()) return false;
    canonicalPresentationDirty_ = true;
    return true;
  }
  void recordPresentation(std::string evidenceKind, std::size_t pendingHandoffs,
                          double frameMs);

 protected:
  [[nodiscard]] interaction::DispatchMode dispatchMode() const noexcept override;
  [[nodiscard]] bool selection(const input::PointerSample&, std::uint64_t) noexcept override;
  [[nodiscard]] bool creation(const input::PointerSample&, std::uint64_t) noexcept override;
  [[nodiscard]] bool pan(const input::PointerSample&, std::uint64_t) noexcept override;
  [[nodiscard]] bool brush(const input::PointerSample&, std::uint64_t) noexcept override;
  [[nodiscard]] bool brushBatch(
      std::span<const input::PointerSample>, std::uint64_t) noexcept override;
  [[nodiscard]] bool appendBrushSamples(
      std::uint64_t pointerId,
      std::span<const ink::BrushSample> confirmed,
      std::span<const ink::BrushSample> predicted,
      bool renderPreview = true) noexcept;
  [[nodiscard]] bool eraser(const input::PointerSample&, std::uint64_t) noexcept override;
  [[nodiscard]] bool cancel(interaction::DispatchMode, const input::PointerSample&,
                            std::uint64_t) noexcept override;
  [[nodiscard]] bool attached() const noexcept override { return true; }
  [[nodiscard]] bool available() const noexcept override { return true; }
  [[nodiscard]] std::uint64_t generation() const noexcept override { return 1; }
  [[nodiscard]] interaction::SubmitResult submit(
      const interaction::OperationRequest&) override;
  [[nodiscard]] interaction::SubmitResult submit(const semantic::SetTransformsOp&) override;
  [[nodiscard]] semantic::OperationId allocateOperationId() override;
  [[nodiscard]] semantic::Operation legacyStrokeOperation(
      const ink::StrokeRecord&, std::uint64_t operationId) const;
  [[nodiscard]] std::uint64_t localOperationOrdinal() const noexcept;
  [[nodiscard]] semantic::OperationId localOperationIdentity(std::uint64_t ordinal) const noexcept;
  // Public owners share one namespace/counter for every automatically allocated
  // object or RichText identity. Unbound qualification fixtures keep numeric IDs.
  [[nodiscard]] foundation::ObjectId allocateObjectIdentity(foundation::ObjectId legacyIdentity) noexcept;
  [[nodiscard]] bool historySceneReady() const noexcept;
  [[nodiscard]] bool readVisibleContentBounds(std::optional<foundation::WorldRect>& bounds) const;
  [[nodiscard]] bool canonicalWriteAdmission() const noexcept;
  void advanceCpuPendingErases(std::chrono::steady_clock::time_point,std::chrono::microseconds,
                               std::uint64_t continuationSerial)noexcept;
  void serviceCpuPendingEraseStep(std::chrono::steady_clock::time_point,std::chrono::microseconds,
                                 bool continuation)noexcept;
  bool bindPendingErase(std::array<std::uint64_t,4>,std::uint64_t) noexcept;
  bool reserveCpuPendingContact(std::uint64_t)noexcept;
  bool freezeCpuPendingContact(std::uint64_t)noexcept;
  void cancelCpuPendingContact(std::uint64_t)noexcept;
  bool applyEraserCommit(std::uint64_t,std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash>,
      std::optional<std::vector<semantic::EraseMaskAddItem>>,bool)noexcept;
  bool commitPartialEraseItems(std::uint64_t,std::vector<semantic::EraseMaskAddItem>)noexcept;
  std::shared_ptr<CpuPendingEraseState> cpuPending_;
  std::optional<RuntimeSceneRecord> editingPendingBasis_;
 private:
  [[nodiscard]] bool beginExplicitIntentInternal(bool selectingTheme) noexcept;
  [[nodiscard]] bool prepareExplicitIntentInternal(std::span<const semantic::Operation>, bool,
      std::optional<semantic::ObjectId> = std::nullopt, bool theme = false);
 protected:
  [[nodiscard]] bool canAppendIntentGroup(semantic::ObjectId, semantic::ObjectId) const noexcept;
  [[nodiscard]] std::optional<std::vector<semantic::ObjectRecord>> prepareProgrammaticShapes(
      std::span<const runtime::ProgrammaticShapeRequest>) const;
  [[nodiscard]] bool submitHistoryIntent(std::span<const semantic::Operation>,
      std::span<const HistoryExpectation>, EditorHistory::IntentCommit, void*);
  bool textReady() const noexcept override;
  std::vector<std::uint32_t> textGraphemes(const std::u16string&) const override;
  runtime::TextGeometrySnapshot textGeometry(const runtime::CanvasTargetKey&);
  std::optional<std::uint32_t> textHit(const semantic::ObjectRecord&,float,float);
  semantic::ObjectId hitTextAtView(float,float);
  [[nodiscard]] runtime::TableResult tableCommand(const runtime::TableRequest&);
  [[nodiscard]] runtime::TableSnapshot tableSnapshot(semantic::ObjectId = {}) const;
  runtime::TableResult createTableObject(const runtime::TableRequest&, const semantic::ObjectRecord* preview = nullptr);
  struct PlacementCreation {
    input::PointerKey key;
    CreationPreview preview;
    std::vector<semantic::ObjectId> rows,columns;
    std::uint64_t generation=0,camera=0,metrics=0,selection=0;
    std::optional<semantic::ObjectId> scope;
    bool dragged=false;
  };
  std::optional<PlacementCreation> placementCreation_;
  std::unordered_set<input::PointerKey,input::PointerKeyHash> placementPointers_;
  bool placementPointer(const input::PointerKey&,input::PointerPhase,float,float) noexcept;
  void cancelPlacementCreation() noexcept;
  bool growTableTextRow(semantic::ObjectId, const semantic::TableContent&, semantic::TableContent&);
  bool tableTargetAt(runtime::TextIntent&, bool updateSelection=true);
  bool tablePointer(const input::PointerKey&,input::PointerPhase,float,float);
  semantic::ObjectId tableObject_{},tableRow_{},tableColumn_{};
  struct TableResize {input::PointerKey key;semantic::ObjectId object,row,column;double start=0,size=0,preview=0;std::uint64_t generation=0;};
  std::optional<TableResize> tableResize_;

  bool enterGroupAtViewPoint(float,float);
  bool textPointer(const input::PointerSample&);
  bool observeTextTap(const input::PointerSample&);
  bool beginSelectedTextEditAt(float, float, semantic::ObjectId);
  void resetTextTap() noexcept;
  void selectCreatedObject(semantic::ObjectId, bool editText = false) noexcept;
  void textFinished(semantic::ObjectId) noexcept override;
  struct TextCreation {
    input::PointerKey key;
    float startX = 0, startY = 0, currentX = 0;
    bool dragged = false;
  };
  std::optional<TextCreation> textCreation_;
  std::optional<std::array<float,8>> textEditingBox();
  bool shapeExpandPointer(const input::PointerSample&);
  std::optional<semantic::Transform2D> fittedShapeLabelTransform(const semantic::ObjectRecord&);
  std::optional<semantic::ObjectRecord> textPresentation();
  bool expandShapeLabel(semantic::ObjectId);
  bool textClosed() const noexcept override { return closed_; }
  [[nodiscard]] std::optional<std::vector<semantic::EraseMaskAddItem>> partialEraseTargets(std::span<const foundation::WorldPoint>, double radius, bool exactHit, bool rejectReadOnly = false, bool* locked = nullptr) const;
  [[nodiscard]] bool applyPartialErasePreview(render::ReferenceDrawList&) const;
  [[nodiscard]] bool appendPartialEraseMasks(std::span<render::ReferenceTraversalEntry>) const;
  bool textWritable(semantic::ObjectId) const noexcept override;
  semantic::ObjectId textSelectedObject() const noexcept override { return selectedObjectCount()==1?selection_.primary():semantic::ObjectId{}; }
  semantic::DocumentId textDocument() const noexcept override { return documentId_; }
  std::uint64_t textGeneration() const noexcept override { return semanticGeneration_.current().value(); }
  const semantic::ObjectRecord* textRecord(semantic::ObjectId id) const noexcept override { return semanticObjects_.find(id); }
  std::vector<std::uint8_t> lastChildOrderBytes(
      const std::optional<semantic::ObjectId>& parent) const override {
    return semanticObjects_.lastChildOrderBytes(parent);
  }
  std::vector<semantic::ObjectRecord> textObjects() const override { return semanticObjects_.allObjects(); }
  std::string textFontName(semantic::ObjectId) const override;
  const semantic::ResourceManifest* textManifest() const noexcept override { return resourceManifestPort_; }
  std::optional<semantic::ResourceId> initialTextFont() const noexcept override;
  semantic::ObjectId allocateTextIdentity() override;
  semantic::OperationId allocateTextOperation() override { return allocateOperationId(); }
  semantic::PrepareResult prepareTextOperation(const semantic::Operation&) const override;
  [[nodiscard]] bool applyResourceManifestOperation(const semantic::Operation&) noexcept;
  bool applyTextOperation(semantic::Operation f,semantic::Operation i) override;
  std::pair<float,float> textContentPoint(float x,float y) const noexcept override { return viewportController_->viewToContent(x,y); }
  void observeApplied(const semantic::Operation&, const semantic::ApplyResult&) noexcept;
  void observeApplied(const semantic::Operation&, semantic::ApplyResult&&) noexcept;
  [[nodiscard]] bool deleteObjectBatch(std::vector<foundation::ObjectId> ids, bool allowCascade = true, bool clearSelection = true);
  [[nodiscard]] bool applyLocalHistoryOperation(
      semantic::Operation forward, semantic::Operation inverse,
      std::span<const std::uint8_t> verifiedBytes = {}) noexcept;
  [[nodiscard]] bool recoverHistoryScene() noexcept;
  [[nodiscard]] interaction::SubmitResult submit(
      std::span<const semantic::Operation> operations,
      semantic::ApplySource source) override;
  [[nodiscard]] interaction::SubmitResult submitConditional(
      std::span<const semantic::Operation> operations, semantic::ApplySource source,
      std::span<const interaction::HistoryExpectation> expectations) override;
  [[nodiscard]] interaction::SubmitResult submitAdmitted(const semantic::Operation&,
      semantic::ApplySource, semantic::OperationAdmission&) override;
  [[nodiscard]] std::optional<semantic::SemanticGeneration> historyAdmissionGeneration() const noexcept override;
  [[nodiscard]] interaction::HistorySubmitPort::DesignSubmitDisposition submitDesignAdmitted(
      const semantic::Operation&, semantic::OperationAdmission&,
      interaction::HistorySubmitPort::DesignCommit, void*) noexcept override;
  [[nodiscard]] interaction::HistorySubmitPort::DesignSubmitDisposition submitDesignCompensation(
      const semantic::Operation&, std::span<const interaction::HistoryExpectation>,
      interaction::HistorySubmitPort::DesignCommit, void*) noexcept override;
  [[nodiscard]] std::unique_ptr<interaction::HistorySubmitPort::DesignOperationIdReservation>
      reserveDesignCompensationId() noexcept override;
  [[nodiscard]] std::optional<semantic::Operation> constructReservedDesignHistoryInverse(
      const semantic::Operation&, const interaction::HistorySubmitPort::DesignOperationIdReservation&) override;
  [[nodiscard]] interaction::HistorySubmitPort::DesignSubmitDisposition submitReservedDesignCompensation(
      const semantic::Operation&, std::span<const interaction::HistoryExpectation>,
      interaction::HistorySubmitPort::DesignOperationIdReservation&,
      interaction::HistorySubmitPort::DesignCommit, void*) noexcept override;
  [[nodiscard]] const semantic::AppliedOperationView* acceptedOperations() const noexcept override;
  [[nodiscard]] std::optional<semantic::Operation> constructDesignHistoryInverse(
      const semantic::Operation&, semantic::OperationId) override;
  void publishAdmitted() noexcept override;
  void cancel(std::uint64_t) noexcept override;

  bool historyPublicationPending_ = false;
  std::unique_ptr<input::InputRouter> input_;
  std::unique_ptr<ink::InkEngine> ink_;
  std::unique_ptr<ink::PreviewModel> preview_;
  std::unique_ptr<interaction::InteractionRuntime> interaction_;
  std::unique_ptr<render::SurfaceLifecycle> lifecycle_;
  std::unique_ptr<render::PresentationTracker> tracker_;
  render::RuntimeFrameCoordinator frameCoordinator_;
  HudSnapshot hud_;
  std::size_t submittedOperationCount_ = 0;
  std::uint64_t strokeStartNs_ = 0;
  SurfaceBinding surface_{};
  std::vector<std::vector<ink::StrokePoint>> committedStrokes_;
  bool runtimePreviewVisible_ = true;
  std::unordered_map<input::PointerKey, std::uint64_t, input::PointerKeyHash> keyedStrokeIds_;
  std::unique_ptr<interaction::CanvasInteractionCoordinator> coordinator_;
  interaction::InteractionDispatchRuntime dispatchRuntime_;
  std::unique_ptr<interaction::ViewportInteractionController> viewportController_;
  std::unique_ptr<render::RuntimeAppBinding> appBinding_;
  std::optional<render::SurfaceProfile> pendingCanonicalProvider_;
  std::optional<render::SurfaceProfile> pendingPreviewProvider_;
  bool surfaceTransitionActive_ = false;
  bool surfaceAbortRequested_ = false;
  [[nodiscard]] bool commitSurfaceBinding(const render::SurfaceMetrics& metrics,
                                           bool restoring) noexcept;
  void publishSurfaceBinding() noexcept;
  render::ViewId viewId_{render::ViewId{1}};
  render::SkiaSurfaceProvider* previewProvider_ = nullptr;
  std::unique_ptr<render::PreviewSurfaceController> previewController_;
  std::unordered_map<std::uint64_t, std::unique_ptr<ink::BrushSession>> brushSessions_;
  ink::BrushPackageCatalog brushCatalog_;
  std::unordered_map<std::uint64_t, ink::BrushPackage> brushSessionPackages_;
  std::unordered_map<std::uint64_t, std::uint64_t> brushSessionSeeds_;
  std::unordered_map<std::uint64_t, std::vector<ink::reference::StrokeOutlinePoint>> brushPreviews_;
  ToolMode toolMode_ = ToolMode::kBrush;
  std::optional<foundation::InkBrushConfig> inkBrushConfig_;
  ink::TransientTrails transientTrails_;
  std::uint64_t laserRevision_=0;
  bool panTool_ = false;
  std::uint32_t eraserMode_ = 1U;
  std::unordered_map<input::PointerKey, std::pair<float, float>, input::PointerKeyHash> panPointers_;
  std::string selectedBrushProfile_ = "vector-solid-v1";
  std::uint32_t selectedBrushRevision_ = 1U;
  float inkSize_ = 16.0F;
  float inkRed_ = 0.05F;
  float inkGreen_ = 0.10F;
  float inkBlue_ = 0.20F;
  float inkAlpha_ = 1.0F;
  float inkOpacity_ = 1.0F;
  bool inkSizeOverride_ = false;
  bool inkColorOverride_ = false;
  bool inkOpacityOverride_ = false;
  float eraserDiameterLogicalPx_ = 18.0F;
  struct LiveErasePreview;
  mutable std::shared_ptr<LiveErasePreview> liveErasePreview_;
  std::unordered_map<std::uint64_t, std::vector<foundation::WorldPoint>> eraserTraces_;
  std::unordered_map<std::uint64_t, std::uint64_t> eraserPreviewRevisions_;
  std::unordered_map<std::uint64_t, std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash>> objectEraseCandidates_;
  std::vector<render::BrushRenderPoint> committedBrushPoints_;
  std::uint64_t brushDigest_ = 0;
  std::uint64_t brushResolvedStateDigest_ = 0;
  std::string brushPackageDigest_;
  std::uint64_t brushPreviewDigest_ = 0;
  mutable std::recursive_mutex previewStateMutex_;
  std::uint64_t brushSealedOutlineDigest_ = 0;
  std::uint64_t brushReplayDigest_ = 0;
  std::vector<BaselineTraceSample> baselineTrace_;
  std::vector<BaselineViewportObservation> baselineViewport_;
  std::unordered_map<input::PointerKey, std::uint64_t, input::PointerKeyHash>
      baselineDownTimestamps_;

  struct PendingBrushCommit final {
    ink::BrushCommitIntent intent{};
    ink::BrushPackage package{};
  };
  semantic::IndexedObjectStore semanticObjects_;
  semantic::AppliedOperationLedger appliedOperations_;
  semantic::SemanticGenerationState semanticGeneration_{semantic::SemanticGeneration{0}};
  semantic::CanonicalCommitClock canonicalCommitClock_{semantic::RuntimeEpoch{1}};
  semantic::OperationEngine operationEngine_;
  semantic::ResourceManifest resourceManifest_{};
  semantic::ResourceManifest* resourceManifestPort_ = &resourceManifest_;
  semantic::DocumentId documentId_{canvas::foundation::ObjectId::fromUint64(1U)};
  std::uint64_t nextHistoryOperationOrdinal_ = (std::uint64_t{1} << 63U);
  foundation::ObjectId operationNamespace_{};
  bool operationNamespaceBound_ = false;
  std::uint64_t nextObjectIdentityOrdinal_ = 1;
 private:
  bool emptyFrameRequestActive_ = false;
  // Borrowed only from a synchronous Frame or component owner request.
  struct FirstFrameReservation {
    const semantic::Operation& operation;
    std::uint64_t objectBasis, operationBasis, nextObject, nextOperation, permission;
    bool committed = false;
  };
  FirstFrameReservation* reservedFirstFrame_ = nullptr;
 protected:
    std::uint64_t nextTextIdentity_ = 1;
  bool textTool_=false;
  runtime::TextSessionToken caretToken_{};
  runtime::TextRange caretSelection_{};
  std::optional<runtime::TextRange> caretPreeditSelection_;
  runtime::TextPhase caretPhase_ = runtime::TextPhase::kClosed;
  std::uint64_t caretInputSequence_ = 0;
  std::chrono::steady_clock::time_point caretBlinkStart_{};
  bool textCaretVisible_ = true;
  input::PointerKey textSelectionPointer_{};
  std::uint32_t textSelectionAnchor_=0;
  std::unordered_set<input::PointerKey,input::PointerKeyHash> textPointerKeys_;
  struct TextTapContact final {
    semantic::ObjectId object{};
    float x = 0.0F, y = 0.0F;
    std::uint64_t timestampNs = 0;
    bool moved = false;
    semantic::ObjectId selectedObject{};
    RegionSelectionContext context{};
    std::uint64_t generation = 0;
  };
  struct CompletedTouchTap final {
    input::PointerKey key{};
    semantic::ObjectId object{};
    float x = 0.0F, y = 0.0F;
    std::uint64_t timestampNs = 0;
  };
  std::unordered_map<input::PointerKey, TextTapContact, input::PointerKeyHash>
      textTapContacts_;
  std::optional<CompletedTouchTap> previousTouchTap_;
  bool textTapMultiContact_ = false;
  std::unordered_set<input::PointerKey,input::PointerKeyHash> shapeExpandPointerKeys_;
  std::unordered_map<std::uint64_t, PendingBrushCommit> pendingBrushCommits_;
  ink::ArcPreviewSink* arcPreviewSink_ = nullptr;
  ink::CanonicalVisibilitySink* canonicalVisibilitySink_ = nullptr;
  LocalOperationSink* localOperationSink_ = nullptr;
 private:
  // Borrowed only from the actual private Session adapter; never serialized or
  // constructed by a caller-provided LocalOperationSink.
  internal::SessionFramePublication* sessionFramePublication_ = nullptr;
 protected:
  std::optional<semantic::CanonicalCommitRecord> lastAppliedCommit_;
  bool sectionDefersPublication_ = false;
  struct SectionBoundaryDrag final {
    foundation::ObjectId object{};
    semantic::SectionContent initial{},preview{};
    semantic::Transform2D world{};
    std::uint64_t generation=0,camera=0,metrics=0;
    bool valid=true;
  };
  std::optional<SectionBoundaryDrag> sectionBoundaryDrag_;
  bool sectionBoundaryPointer(const input::PointerKey&,input::PointerPhase,float,float) noexcept;
  bool placeInContainingSection(semantic::ObjectRecord& worldRecord,std::optional<semantic::ObjectId> preferred={}) const;
  std::optional<interaction::SubmitResult> tryCommitSectionDrop(const semantic::SetTransformsOp&, foundation::WorldPoint release) noexcept;
  runtime::SectionOutcome executeSectionCommand(const runtime::SectionIntent&,const semantic::SetTransformsOp* confirmedDrop, const semantic::PropertyBag* appearance = nullptr, bool preserveSelection = false) noexcept;
  struct SectionTitleEditorFocus final {
    foundation::ObjectId section;
    std::uint64_t selectionRevision;
    runtime::SectionTitleEditorMode mode;
  };
  std::optional<SectionTitleEditorFocus> sectionTitleEditor_;
  bool sectionTitleEditorCurrent() const noexcept;
  void applySectionTitleEditor(render::ReferenceDrawList&) const;
  void applyContainerPreview(render::ReferenceDrawList&);
  void applyAppearancePreview(render::ReferenceDrawList&);
  bool applyAppearanceToRecord(canvas::RuntimeSceneRecord&);
  semantic::SemanticGeneration presentedSemanticGeneration_{};
  render::SurfaceGeneration presentedSurfaceGeneration_{};
  render::MetricsGeneration presentedMetricsGeneration_{};
  std::unique_ptr<canvas::Scene> runtimeSceneHost_;
  std::unique_ptr<canvas::SceneBinding> sceneBinding_;
  std::unique_ptr<canvas::IncrementalRuntimeCoordinator> sceneCoordinator_;
  std::unique_ptr<canvas::ISemanticSceneCompiler> sceneCompiler_;
  text::RichTextLayoutService* textLayoutService_ = nullptr;
  std::optional<semantic::ResourceId> managedTextDefault_;
  render::ImageResourceResolver* imageResolver_ = nullptr;
  bool imageExportActive_ = false;
  std::unique_ptr<render::RenderViewRuntime> selectionView_;
  // Owner-controlled presentation override; never part of Semantic or Scene.
  std::optional<semantic::ObjectRecord> imageCropPresentation_;
  std::function<void(const input::PointerSample&)> imageCropPointer_;
  interaction::EditorHistory history_;
  // Owner-only, same-session evidence. It is not a history receipt or an
  // authorization, and is never serialized or exposed to a caller.
  struct AdoptionEvidence final {
    semantic::DocumentId document{};
    semantic::OperationId operation{};
    semantic::SemanticGeneration generation{};
    std::uint64_t ordinal = 0, resourceEpoch = 0, manifestRevision = 0;
    std::size_t inverseWireBytes = 0;
    const semantic::ResourceManifest* manifest = nullptr;
    std::vector<semantic::ObjectRecord> before;
  };
  [[nodiscard]] std::optional<AdoptionEvidence> prepareAdoptionEvidence(
      const semantic::Operation&, const semantic::ObjectStore& post) const;
  [[nodiscard]] bool adoptionPreimageCurrent(const AdoptionEvidence&) const;
  void retainCommittedAdoptionEvidence(std::optional<AdoptionEvidence>&, const semantic::Operation&,
      const semantic::CanonicalCommitRecord&) noexcept;
  std::optional<AdoptionEvidence> pendingAdoptionEvidence_, acceptedAdoptionEvidence_;
  [[nodiscard]] bool publishFrameIntent(semantic::PreparedOperationIntent&, interaction::HistorySubmitPort::DesignCommit,
      void*, std::optional<AdoptionEvidence>*) noexcept;
 private:
  // Synchronous owner-only recovery borrow. Null object means the verified
  // retired-only first-Frame root; neither callback nor arguments may escape.
  using FirstFrameRecoveryCallback = bool (*)(void*, const semantic::ObjectRecord*,
      const semantic::DesignStateV1&, const semantic::ResourceManifest&, semantic::DocumentId,
      semantic::SemanticGeneration, std::uint64_t, std::uint64_t) noexcept;
  [[nodiscard]] bool withFirstFrameRecovery(FirstFrameRecoveryCallback, void*) noexcept;
  struct DesignIdReservationState;
  class DesignIdReservation;
  std::shared_ptr<DesignIdReservationState> designIdReservation_;
  bool reservedCompensationSubmit_ = false;
  [[nodiscard]] bool designIdReserved() const noexcept;
  [[nodiscard]] bool validDesignIdReservation(
      const interaction::HistorySubmitPort::DesignOperationIdReservation&) const noexcept;
  struct FirstFrameRecoveryProof final {
    semantic::DocumentId document{};
    semantic::SemanticGeneration generation{};
    semantic::OperationId origin{};
    const semantic::ResourceManifest* manifest = nullptr;
    std::uint64_t resourceEpoch = 0, manifestRevision = 0, ordinal = 0, epoch = 0;
    std::uint64_t historyRevision = 0, sceneRevision = 0;
    std::size_t historyCursor = 0;
  };
  std::optional<FirstFrameRecoveryProof> firstFrameRecoveryProof_;
  // A restored projection allows checkpoint reads only. No History evidence.
  std::optional<std::uint64_t> restoredFrameRevision_;
  [[nodiscard]] bool restoredFrameCurrent() const noexcept;
  [[nodiscard]] bool restoredFrameReadable() const noexcept;
  [[nodiscard]] bool editingIdle() const noexcept;
  bool frameRecoveryActive_ = false;
  bool frameCompensationActive_ = false;
 protected:
  std::unique_ptr<semantic::PreparedOperationIntent> explicitIntent_;
  std::optional<interaction::EditorHistory::PreparedEntry> explicitIntentHistory_;
  std::optional<interaction::EditorHistory::PreparedDesignHistoryReservation> explicitDesignHistory_;
  struct DesignIntentBasis final {
    semantic::DocumentId document{};
    semantic::SemanticGeneration generation{};
    std::uint64_t ordinal = 0, resourceEpoch = 0, manifestRevision = 0, surfaceGeneration = 0;
    const semantic::ResourceManifest* manifest = nullptr;
  };
  std::optional<DesignIntentBasis> explicitDesignBasis_;
 private:
  std::optional<DesignIntentBasis> themeSceneBasis_;
  [[nodiscard]] bool themeSceneReady() const noexcept;
  void retainThemeSceneBasis() noexcept;
  [[nodiscard]] bool prepareThemeScene(const semantic::ObjectStore&, const semantic::ResourceManifest&,
      const semantic::ChangeSet*);
  [[nodiscard]] SnapshotRestoreOutcome restoreTheme(const semantic::SemanticSnapshot&,
      const semantic::SnapshotBootstrapper::CheckpointBinding&, semantic::ResourceManifest&);
 protected:
  std::unordered_map<semantic::ObjectId, runtime::ProgrammaticIntentGroup, foundation::ObjectIdHash> intentGroups_;
  std::optional<semantic::ObjectId> pendingIntentGroup_;
  std::optional<runtime::ProgrammaticIntentBatch> pendingIntentBatch_;
  bool explicitIntentActive_ = false;
  render::SkiaRenderer skiaRenderer_;
  std::uint64_t erasePresentationInputRevision_=1;
  [[nodiscard]] render::TransientDisplayIdentity eraseDisplayIdentity()const noexcept;
  render::SkiaRenderer previewRenderer_;
  foundation::BoardColorMode boardColorMode_ = foundation::BoardColorMode::kLight;
  std::optional<runtime::RgbaColor> inkPreviewColor_;
  mutable std::mutex previewRenderMutex_;
  mutable std::mutex previewProviderMutex_;
  std::uint64_t canonicalFrameCount_ = 0;
  std::uint64_t frameIdHighWater_ = 0;
  std::optional<render::RuntimeFrameIdentity> lastSubmittedCanonicalFrame_;
  std::unique_ptr<render::FrameState> lastSubmittedCanonicalFrameState_;
  std::optional<render::RuntimeFrameIdentity> lastPresentedCanonicalFrame_;
  std::unique_ptr<render::FrameState> lastPresentedCanonicalFrameState_;
  // The latest canvas submission can be navigation or editing feedback.
  std::optional<render::WorldToViewAffine> submittedViewport_;
  // All contours on the preview surface share a transform. Only an accepted
  // visible brush preview can advance it ahead of the submitted canvas.
  std::optional<render::WorldToViewAffine> presentedBrushViewport_;
  std::uint64_t navigationCameraGeneration_=0,navigationSubmittedGeneration_=0;
  std::chrono::steady_clock::time_point navigationChangedAt_{};
  bool navigationActive_=false, navigationExactPreparation_=false;
  bool navigationRequested_=false;
  unsigned restoredNavigationOpportunities_ = 0;
  unsigned restoredOverviewOpportunities_ = 0;
  bool restoredNearNavigationReady_ = false;
  std::shared_ptr<const render::FramePlan> exactDemand_;
  const render::SkiaSurfaceProvider* exactDemandProvider_=nullptr;
  semantic::DocumentId exactDemandDocument_{};
  std::uint64_t exactDemandResourceEpoch_=0,presentationResourceEpoch_=0;
  bool resourceSceneInvalid_ = false;
  std::uint64_t exactDemandSelectionRevision_=0;
  // Bounded display metadata, not a second semantic/mask/geometry store.
  enum class DisplayKind : std::uint8_t { kBrush, kErase, kLocal };
  struct DisplayRecord final {
    std::uint64_t serial=0,session=0;
    DisplayKind kind=DisplayKind::kErase;
    bool sealed=false,covered=false;
    input::PointerKey key{};
    semantic::DocumentId document{};
    semantic::OperationId operation{};
    semantic::CanonicalCommitStamp commit{};
    semantic::SemanticGeneration semantic{};
    std::uint64_t scene=0,view=0,surface=0,metrics=0,resource=0,camera=0;
    foundation::ObjectId object{};
  };
  static constexpr std::size_t displayCapacity_=128;
  std::array<DisplayRecord,displayCapacity_> displayRecords_{};
  // Only the overlay survives the receipt. Never retain a display slot, a
  // pending operation or a second copy of the stroke while the desktop catches up.
  struct HeldBrushPreview {
    std::uint64_t session;
    std::chrono::steady_clock::time_point until;
  };
  std::chrono::milliseconds defaultBrushPreviewHold_{};
  std::optional<std::chrono::milliseconds> brushPreviewHoldOverride_;
  std::array<HeldBrushPreview, displayCapacity_> heldBrushPreviews_{};
  std::size_t heldBrushCount_ = 0;
  semantic::SemanticGeneration heldBrushGeneration_{};
  std::uint64_t heldBrushCamera_ = 0;
  [[nodiscard]] bool retirePresentedBrush(std::uint64_t session) noexcept;
  std::uint64_t displayOwner_=0;
  std::uint64_t nextDisplaySerial_=1,previewDisplayRevision_=1;
  bool previewDisplayDirty_=false;
  input::PointerKey displayInputKey_{};
  bool platformPresentedInk_ = false;
  struct DisplayRoster final {
    std::array<std::uint64_t,displayCapacity_> serials{};
    std::array<std::uint8_t,displayCapacity_> outcomes{};
    std::size_t count=0;
    render::RuntimeFrameIdentity frame{};
    semantic::DocumentId document{};
    const render::SkiaSurfaceProvider* provider=nullptr;
    std::uint64_t resource=0,camera=0;
    DisplayWorkBasis work{};
    bool frozen=false,bound=false;
  };
  DisplayRoster exactDisplayRoster_{},submittedDisplayRoster_{};
  [[nodiscard]] DisplayRecord* reserveDisplay(std::uint64_t,DisplayKind) noexcept;
  [[nodiscard]] DisplayRecord* findDisplay(std::uint64_t,DisplayKind) noexcept;
  void cancelDisplay(std::uint64_t,DisplayKind) noexcept;
  void sealDisplay(DisplayRecord&,const semantic::CanonicalCommitRecord&,foundation::ObjectId = {}) noexcept;
  bool brushPreviewAwaitingHandoff() const noexcept;
  void recordSubmittedViewport(const render::WorldToViewAffine&) noexcept;
  void freezeDisplayRoster(const render::FramePlan&) noexcept;
  void coverBrushDisplays(const render::FramePlan&) noexcept;
  void cancelDisplayDemands() noexcept;
  void invalidateCanonicalPixels() noexcept {
    exactDemand_.reset();
    canonicalPresentationDirty_ = true;
    navigationActive_ = false;
    navigationExactPreparation_ = false;
    navigationCameraGeneration_ = cameraGeneration();
  }
  bool canonicalPresentationDirty_ = false;
  bool connectorRoutingPending_ = false;
  [[nodiscard]] bool connectorFollowsTransformPreview(const semantic::ObjectRecord&) const noexcept;
  struct ConnectorEndpointDrag {
    input::PointerKey key{};
    semantic::ObjectId id{};
    bool atStart=false, moved=false, middle=false;
    float downX=0,downY=0;
    std::uint64_t generation=0;
    RegionSelectionContext context{};
    semantic::ObjectRecord candidate{};
    std::optional<semantic::AttachedEndpoint> target;
    semantic::ObjectId nearbyTarget{};
    scene::ConnectorGeometry route;
    std::vector<semantic::ObjectRecord> world;
    std::unique_ptr<scene::ConnectorRouteJob> job;
  };
  std::optional<ConnectorEndpointDrag> endpointDrag_;
  std::optional<semantic::AttachedEndpoint> connectorHover_;
  bool connectorEndpointPointer(const input::PointerSample&);
  bool endpointEditCurrent() const noexcept;
  void clearEndpointEdit(runtime::ConnectorFailureReason = runtime::ConnectorFailureReason::kCancelled) noexcept;
  std::optional<runtime::ConnectorCommandReceipt> lastEndpointEdit_;
  const semantic::ObjectRecord* quickConnectorSibling() const noexcept;
  void applyEndpointPreview(render::ReferenceDrawList&) const;
  void connectorFeedback(render::EditingOverlay&) const;
  void serviceEndpointRoute();
  runtime::ConnectorToolDefaults lineDefaults_{}, connectorDefaults_{semantic::ConnectorRouting::kOrthogonal,false,true};
  bool connectorEndMarkerExplicit_ = false;
  runtime::ConnectorToolDefaults& activeConnectorDefaults() noexcept {
    return creationMode_ && creationPreset_==CreationPreset::kLine ? lineDefaults_ : connectorDefaults_;
  }
  const runtime::ConnectorToolDefaults& activeConnectorDefaults() const noexcept {
    return creationMode_ && creationPreset_==CreationPreset::kLine ? lineDefaults_ : connectorDefaults_;
  }
  [[nodiscard]] runtime::ConnectorToolDefaults resolvedConnectorDefaults(bool connectionTool) const noexcept;
  runtime::ConnectorCommandReceipt commitConnectorContent(semantic::ObjectId,const semantic::ConnectorContent&,std::uint64_t);
  runtime::ConnectorCommandReceipt editConnectorEndpoint(const runtime::ConnectorEndpointRequest&);
  void placeNewConnector(semantic::ObjectRecord&, std::span<const semantic::ObjectRecord> added = {}) const;
  struct ConnectorAttachmentPick {
    std::optional<semantic::AttachedEndpoint> attachment;
    semantic::ObjectId nearby{};
  };
  ConnectorAttachmentPick connectorAttachmentAt(float x,float y,
      const std::optional<semantic::AttachedEndpoint>& previous = {}, bool touch = false) const;

  std::uint64_t connectorRoutingGeneration_ = std::numeric_limits<std::uint64_t>::max();
  std::vector<semantic::ObjectRecord> connectorRoutingSource_;
  std::vector<std::size_t> connectorRoutingQueue_;
  std::size_t connectorRoutingCursor_ = 0;
  std::unique_ptr<scene::ConnectorRouteJob> connectorRoutingJob_;
  struct ConnectorPreviewRouting;
  std::shared_ptr<ConnectorPreviewRouting> connectorPreviewRouting_;
  bool transientOverlayDirty_ = false;
  // A completed creation/selection gesture keeps its last transient frame
  // visible until the replacement canonical frame is accepted. This avoids
  // exposing the old canonical surface for one compositor refresh.
  bool transientOverlayHandoffPending_ = false;
  bool platformPresentationDeferred_ = false;
  bool transparentCanvas_ = false;
  bool canonicalPresentationRetryable_ = false;
  bool previewPresentationRetryable_ = false;
  bool closed_ = false;
  std::uint64_t resizeEvents_ = 0;
  std::uint64_t surfaceLostEvents_ = 0;
  std::uint64_t rebindEvents_ = 0;
  std::optional<ink::CanonicalHandoffIdentity> lastCanonicalIdentity_;
  std::unordered_map<std::uint64_t, ink::CanonicalHandoffIdentity>
      pendingCanonicalIdentities_;
  interaction::SelectionSession selection_;
  // A pending finger has not yet won the single-pointer gesture.
  struct PendingPointTouch {
    input::PointerSample down;
    RegionSelectionContext context;
    std::uint64_t generation;
  };
  std::optional<PendingPointTouch> pendingPointTouch_;
  interaction::RegionSelectionSession regionSelection_;
  std::optional<RegionSelectionResult> pendingRegionSelection_;
  runtime::CanvasSelectionMode selectionAcquisitionMode_=runtime::CanvasSelectionMode::kPoint;
  runtime::SelectionQueryStatus regionQueryStatus_=runtime::SelectionQueryStatus::kIdle;
  std::vector<foundation::ObjectId> regionCandidates_;
  std::vector<std::uint32_t> regionUnsupportedKinds_;
  std::unordered_set<input::PointerKey,input::PointerKeyHash> acquisitionClickPointers_;
  std::uint64_t regionBinding_=1;
  struct RegionQueryResult final {
    runtime::SelectionQueryStatus status=runtime::SelectionQueryStatus::kFailed;
    bool publishable=true;
    bool pending=false;
    std::vector<foundation::ObjectId> roots;
    std::vector<std::uint32_t> unsupportedKinds;
  };
  [[nodiscard]] RegionSelectionContext regionContext() const noexcept;
  [[nodiscard]] foundation::Result<HitTestResult> selectionPointHits(foundation::WorldPoint) const;
  [[nodiscard]] bool selectPointRoot(foundation::ObjectId) noexcept;
  [[nodiscard]] bool selectionPointer(const input::PointerKey&, input::PointerPhase, float x, float y,
                                      std::optional<foundation::ObjectId> downRoot, bool touch=false) noexcept;
  [[nodiscard]] RegionQueryResult querySelectionRegion(std::span<const RegionPoint>) const;
  [[nodiscard]] bool regionSelectionPointer(const input::PointerSample&) noexcept;
  [[nodiscard]] foundation::ObjectId resolveSelectionRoot(foundation::ObjectId) const;
  [[nodiscard]] bool publishSelectionAcquisition(std::span<const foundation::ObjectId>,
      SelectionCombineMode, std::uint64_t expectedRevision);
  [[nodiscard]] bool acquisitionPointer(const input::PointerSample&) noexcept;
  [[nodiscard]] bool resolvedAcquisitionPointer(const input::PointerSample&) noexcept;
  [[nodiscard]] bool renderAcquisitionOverlay() noexcept;
  [[nodiscard]] std::optional<foundation::WorldRect> multiSelectionBounds() const noexcept;
  void previewMultiDescendant(RuntimeSceneRecord& record) const noexcept;
  void appendGroupScopeOutline(render::EditingOverlay&) noexcept;
  [[nodiscard]] bool singleSelectionAffordances() const noexcept {
    return selectedObjectCount()==1U && !regionSelectionActive() && !panTool_ &&
        (!selectionMode_||selectionAcquisitionMode_==runtime::CanvasSelectionMode::kPoint);
  }
  bool selectionMode_ = false;
  // Explicit local permission is bound by the owning composition; unknown is denied.
  std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash> readOnlyObjects_;
  bool multiSelectionPermissionAllowed_ = false;
  std::uint64_t multiSelectionPermissionRevision_ = 1;
  std::uint64_t editingPermissionRevision_ = 0;
  std::optional<foundation::ObjectId> pendingMultiClick_;
  std::vector<std::pair<foundation::ObjectId, semantic::Transform2D>> editingMultiInitial_;
  semantic::Transform2D editingMultiDelta_{};
  interaction::TransientSceneOverride transformOverrides_;
  interaction::TransformHandleDrag transformDrag_{*this, transformOverrides_};
  input::PointerKey editingPointer_{};
  render::HandleKind editingHandle_ = render::HandleKind::kNone;
  foundation::WorldRect editingLocalBounds_{};
  semantic::Transform2D editingInitial_{};
  foundation::WorldPoint editingDownWorld_{};
  semantic::SemanticGeneration editingGeneration_{};
  std::uint64_t editingCameraGeneration_=0,editingMetricsGeneration_=0,editingSurfaceGeneration_=0,editingSelectionRevision_=0;
  foundation::WorldPoint editingDropWorld_{};
  bool editingChanged_ = false;
  interaction::SnapResolver snapResolver_{};
  std::uint64_t snapCandidateCount_ = 0;
  std::vector<render::SnapGuideGeometry> snapGuides_;
  std::uint64_t selectionOverlayUpdates_ = 0;
  QualificationObservation qualificationObservation_{};
  struct CreationHover final {
    render::CreationHoverPreview preview;
    RegionSelectionContext context;
    runtime::AppearanceValues defaults;
    std::uint64_t generation=0;
    std::uint64_t pendingRevision=0;
    CreationPreset preset=CreationPreset::kRectangle;
    semantic::ConnectorRouting routing=semantic::ConnectorRouting::kStraight;
    bool toolMode=false;
    semantic::ObjectId source{};
    std::uint32_t port=0;
    float x=0,y=0;
  };
  std::optional<CreationHover> creationHover_;
  std::unordered_map<input::PointerKey,render::ScreenPoint,input::PointerKeyHash> creationClickOrigins_;
  std::unordered_map<input::PointerKey,semantic::ObjectRecord,input::PointerKeyHash> creationSiblingPrototypes_;
  semantic::ObjectRecord makeCreationPrototype(CreationPreset,bool linked=false);
  [[nodiscard]] std::vector<render::SnapGuideGeometry> alignCreationPlacement(semantic::ObjectRecord&) const;
  semantic::ObjectRecord makeConnectorSibling(semantic::ObjectId,std::uint32_t,foundation::WorldPoint,semantic::ObjectRecord={});
  std::optional<scene::ConnectorGeometry> layoutConnectorSibling(
      const semantic::ObjectRecord&, semantic::ObjectRecord& sibling, std::uint32_t targetPort,
      foundation::WorldPoint sourcePoint) const;
  std::optional<foundation::WorldPoint> fixedAttachmentPosition(const semantic::AttachedEndpoint&) const;
  static foundation::WorldPoint defaultAttachmentEnd(foundation::WorldPoint source, std::uint32_t targetPort) noexcept;
  std::uint32_t siblingAttachmentPort(semantic::ObjectId source, std::uint32_t sourcePort) const noexcept;
  std::array<render::ScreenPoint, 4> attachmentPortCenters(const RuntimeSceneRecord&) const noexcept;
  bool updateCreationHover(float,float);
  bool validCreationHover(bool allowContact=false) const;
  bool clearCreationHover() noexcept;
  void installCreationHover(render::EditingOverlay&);
  std::unordered_map<input::PointerKey, CreationSession, input::PointerKeyHash> creations_;
  std::unordered_map<input::PointerKey,semantic::AttachedEndpoint,input::PointerKeyHash> quickConnectorStarts_;
  struct CreationFence final {
    semantic::SemanticGeneration semantic{};
    std::uint64_t camera = 0;
  };
  std::unordered_map<input::PointerKey, CreationFence, input::PointerKeyHash> creationFences_;
  input::PointerKey latestCreationPointer_{};
  CreationPreset creationPreset_ = CreationPreset::kRectangle;
  runtime::CanvasAppearance futureAppearance_{};
  runtime::AppearanceValues futureStyle_=[] {runtime::AppearanceValues v;v.fillKind=runtime::AppearanceFill::kSolid;return v;}();
  bool futureStyleConfigured_=false;
  bool futureCornerRadiusConfigured_=false;
  struct AppearanceSession { runtime::AppearanceToken token; std::vector<semantic::ObjectRecord> before,after;std::vector<std::uint64_t> seeds; bool routingChanged=false; };
  std::optional<AppearanceSession> appearanceSession_;
  std::uint64_t appearanceSerial_=0, appearancePreviewRevision_=0;
  std::uint64_t allocateSketchSeed();
  runtime::AppearanceValues appearanceDefaults() const;
  double creationCornerRadius(bool orthogonal) const noexcept;
  void materializeAppearance(semantic::ObjectRecord&,bool fill);
  void materializeCreationAppearance(semantic::ObjectRecord&,bool fill);
  void materializeStructuralAppearance(semantic::ObjectRecord&);
  runtime::AppearanceValues appearanceValuesFor(const semantic::ObjectRecord&) const;
  runtime::AppearanceSnapshot appearanceSnapshot(const runtime::MultiSelectionProjection&,bool) const;
  runtime::AppearanceResult appearanceCommand(const runtime::AppearanceRequest&,const runtime::MultiSelectionProjection&);
  bool appearanceSessionCurrent() const;
  void clearAppearancePreview();
  std::uint64_t creationSerial_ = 0;
  bool creationMode_ = false;
  std::thread::id ownerThread_{};
  mutable bool publicationCallbackActive_ = false;
};

}  // namespace canvas::interaction
