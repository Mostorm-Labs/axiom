#pragma once

#include "canvas/control/canvas_control_service.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/runtime_facade.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <atomic>
#include <vector>
#include <deque>
#include <mutex>
#include <variant>
#include <unordered_map>

namespace canvas::runtime {

class RuntimeCompositionCore;
struct FontImportResult;
struct NearHubShapeBatchReceipt;
struct MultiSelectionControlWork;

// Shared product-control owner used by Minimal, Playground, Windows and Web.
// It owns one CanvasControlService queue and binds it to an existing
// CanvasEditingRuntime; it never creates a second document or history owner.
class CanvasRuntimeFacade : public RuntimeFacade {
 public:
  [[nodiscard]] bool transientInkActive() const noexcept override { return runtime_.laserActive(); }
#if defined(AXIOM_RUNTIME_QUALIFICATION)
  CanvasRuntimeFacade(interaction::CanvasEditingRuntime& runtime,
                      CanvasTargetKey target,std::uint64_t runtimeInstance = 1,
                      RuntimeCompositionCore* composition = nullptr) noexcept;
#else
 private:
  friend class RuntimeCompositionCore;
  CanvasRuntimeFacade(interaction::CanvasEditingRuntime& runtime,
                      CanvasTargetKey target,std::uint64_t runtimeInstance = 1,
                      RuntimeCompositionCore* composition = nullptr) noexcept;
 public:
#endif
  ~CanvasRuntimeFacade() override;
  [[nodiscard]] ProgrammaticStrokeResult submitProgrammaticStroke(const ProgrammaticStrokeRequest&) override;
  [[nodiscard]] ProgrammaticRoundStrokeSnapshot readProgrammaticRoundStroke(foundation::ObjectId) const override;
  [[nodiscard]] ProgrammaticStrokeResult insertProgrammaticRoundStroke(const ProgrammaticRoundStrokeInsert&) override;
  [[nodiscard]] ProgrammaticEraseResult applyProgrammaticErase(const ProgrammaticEraseRequest&) override;
  [[nodiscard]] ProgrammaticShapeResult createProgrammaticShape(const ProgrammaticShapeRequest&) override;
  [[nodiscard]] ProgrammaticShapeResult insertProgrammaticShapesAtomic(const std::vector<ProgrammaticShapeRequest>&, std::uint64_t) override;
  [[nodiscard]] ProgrammaticShapeResult insertProgrammaticShapesGrouped(const std::vector<ProgrammaticShapeRequest>&, std::uint64_t, foundation::ObjectId, foundation::ObjectId) override;
  [[nodiscard]] ProgrammaticShapeSnapshot readProgrammaticShape(foundation::ObjectId) const override;
  [[nodiscard]] ProgrammaticStrokeResult createProgrammaticText(const ProgrammaticTextRequest&) override;
  [[nodiscard]] ProgrammaticTextResult updateProgrammaticText(const ProgrammaticTextUpdate&) override;
  [[nodiscard]] ProgrammaticTextResult updateProgrammaticStickyText(const ProgrammaticTextUpdate&) override;
  [[nodiscard]] std::optional<std::string> readProgrammaticText(foundation::ObjectId) const override;
  [[nodiscard]] ProgrammaticPlainTextSnapshot readProgrammaticPlainText(foundation::ObjectId) const override;
  [[nodiscard]] ProgrammaticTextResult transformProgrammaticObjects(const ProgrammaticTransformRequest&) override;
  [[nodiscard]] ProgrammaticInkError beginProgrammaticIntentGroup(foundation::ObjectId, std::uint64_t) noexcept override;
  [[nodiscard]] std::optional<ProgrammaticIntentGroup> readProgrammaticIntentGroup(foundation::ObjectId) const override;
  [[nodiscard]] ProgrammaticInkError finishProgrammaticIntentGroup(foundation::ObjectId) noexcept override;
  [[nodiscard]] ProgrammaticTextResult deleteProgrammaticObjects(const ProgrammaticDeleteRequest&) override;
  [[nodiscard]] ProgrammaticObjectQueryResult queryProgrammaticObjects(const ProgrammaticObjectQuery&) const override;
  [[nodiscard]] ProgrammaticSceneIndex readProgrammaticSceneIndex() const override;
  [[nodiscard]] ProgrammaticHierarchy readProgrammaticHierarchy() const override;
  [[nodiscard]] ProgrammaticStrokeResult groupProgrammaticObjects(const ProgrammaticGroupRequest&) override;
  [[nodiscard]] ProgrammaticTextResult replaceProgrammaticImage(const ImageReplaceRequest&, std::uint64_t) override;
  [[nodiscard]] ProgrammaticTextResult updateProgrammaticCell(const ProgrammaticCellUpdate&) override;
  [[nodiscard]] ProgrammaticTextResult orderProgrammaticObjects(const ProgrammaticOrderRequest&) override;
  [[nodiscard]] ProgrammaticTextResult styleProgrammaticObjects(const ProgrammaticAppearanceRequest&) override;
  [[nodiscard]] FontImportResult importFont(
      std::vector<std::uint8_t>, std::optional<foundation::ObjectId> fallback);
  [[nodiscard]] ClipboardResult clipboardCommand(const ClipboardRequest&) override;
  [[nodiscard]] ImageExportResult exportImage(const ImageExportOptions&) noexcept override;
  [[nodiscard]] std::optional<foundation::DocumentBackground> readBackground() const noexcept override;
  [[nodiscard]] TextReceipt submitTextIntent(const TextIntent&) override;
  [[nodiscard]] TextReceipt submitTextInput(const TextInputEvent&) override;
  [[nodiscard]] TextEditorSnapshot readTextEditor() const override;
  [[nodiscard]] TextCreationDefaults readTextCreationDefaults() const override;
  [[nodiscard]] TextStatus setTextCreationDefaults(const TextCreationDefaults&) override;
  [[nodiscard]] FontCatalogSnapshot readFontCatalog() const override;
  [[nodiscard]] std::optional<FontCatalogEntry> readFontResourceStatus(foundation::ObjectId) const override;
  [[nodiscard]] TextGeometrySnapshot readTextGeometry(const std::optional<TextGeometryToken>& expected = std::nullopt) const override;
  [[nodiscard]] std::optional<TextReceipt> textInputReceipt(const TextSessionToken&,std::uint64_t) const override;
  [[nodiscard]] std::optional<TextReceipt> textIntentReceipt(std::uint64_t,std::uint64_t) const override;
  [[nodiscard]] bool acknowledgeTextInput(const TextSessionToken&,std::uint64_t) override;
  [[nodiscard]] ImageCommandReceipt importImage(const ImageImportRequest&) override;
  [[nodiscard]] ImageCommandReceipt replaceImage(const ImageReplaceRequest&) override;
  [[nodiscard]] ImageCommandReceipt resizeImage(const ImageResizeRequest&) override;
  [[nodiscard]] ImageCommandReceipt beginImageCrop(const ImageCropBeginRequest&) override;
  [[nodiscard]] ImageCommandReceipt updateImageCrop(const ImageCropUpdateRequest&) override;
  [[nodiscard]] ImageCommandReceipt commitImageCrop(std::uint64_t) override;
  [[nodiscard]] ImageCommandReceipt cancelImageCrop(std::uint64_t) override;
  [[nodiscard]] ImageCropSnapshot readImageCrop() const override;
  [[nodiscard]] SelectedImageSnapshot readSelectedImage() const override;
  [[nodiscard]] ConnectorCommandReceipt createConnector(const ConnectorCreateRequest&) override;
  [[nodiscard]] ConnectorToolDefaults readConnectorDefaults(bool connectionTool = false) const override;
  [[nodiscard]] ConnectorCommandReceipt setConnectorEndpoint(const ConnectorEndpointRequest&) override;
  [[nodiscard]] ConnectorCommandReceipt setConnectorDecoration(const ConnectorDecorationRequest&) override;
  [[nodiscard]] ConnectorCommandReceipt setConnectorRouting(const ConnectorRoutingRequest&) override;
  [[nodiscard]] semantic::ConnectorRouting readConnectorRoutingPreset() const override;
  [[nodiscard]] StickyCommandReceipt createSticky(const StickyCreateRequest&) override;
  [[nodiscard]] ShapeCommandReceipt createShape(const ShapeCreateRequest&);
 private:
  friend class RuntimePlatformAccess;
  [[nodiscard]] NearHubShapeBatchReceipt createNearHubShapeBatch(std::span<const ShapeCreateRequest>);
 public:
  [[nodiscard]] ConnectorSnapshot readSelectedConnector() const override;
  [[nodiscard]] ConnectorSnapshot readConnectorState(semantic::ObjectId) const override;
  [[nodiscard]] ProgrammaticConnectorSnapshot readProgrammaticConnector(semantic::ObjectId) const override;
  [[nodiscard]] VectorPathResult createVectorPath(const VectorPathCreateRequest&) override;
  [[nodiscard]] VectorPathSnapshot readVectorPath(foundation::ObjectId = {}) const override;
  [[nodiscard]] AppearanceSnapshot readAppearance(bool = false) const override;
  [[nodiscard]] AppearanceResult appearanceCommand(const AppearanceRequest&) override;
  [[nodiscard]] TableResult tableCommand(const TableRequest&) override;
  [[nodiscard]] TableSnapshot readTable(foundation::ObjectId = {}) const override;
  [[nodiscard]] StickySnapshot readSelectedSticky() const override;
  [[nodiscard]] SectionSnapshot readSection(foundation::ObjectId = {}) const override;
  [[nodiscard]] BoardOverview readBoardOverview() const override;
    [[nodiscard]] SelectionSummary readSelectionSummary() const override;
  [[nodiscard]] bool setMultiSelectionPermission(MultiSelectionPermissionMode) noexcept override;
  [[nodiscard]] MultiSelectionProjection readMultiSelection() const noexcept override;
  [[nodiscard]] std::optional<std::vector<MultiSelectionRootPropertyValue>> readMultiSelectionPropertyValues(
      std::uint32_t, const MultiSelectionStamp&, const std::vector<foundation::ObjectId>&) const noexcept override;
  [[nodiscard]] MultiSelectionSubmitReceipt submitMultiSelectionProperty(
      std::uint32_t, const semantic::PropertyValue&, const MultiSelectionStamp&,
      const std::vector<foundation::ObjectId>&, std::uint64_t, std::uint64_t) noexcept override;
  [[nodiscard]] MultiSelectionSubmitReceipt submitMultiSelectionStrokeWidth(
      double, const MultiSelectionStamp&, const std::vector<foundation::ObjectId>&,
      std::uint64_t, std::uint64_t) noexcept override;
  [[nodiscard]] std::optional<MultiSelectionOutcome> multiSelectionReceipt(
      std::uint64_t, std::uint64_t) const noexcept override;
  CanvasRuntimeFacade(const CanvasRuntimeFacade&) = delete;
  CanvasRuntimeFacade& operator=(const CanvasRuntimeFacade&) = delete;

  [[nodiscard]] ProductControlReceipt submitCanvasControl(
      const CanvasControlRequest& request) noexcept override;
  [[nodiscard]] ProductControlReceipt submitProductControl(
      const ProductControlRequest& request) noexcept override;
  [[nodiscard]] RuntimeStateSnapshot readRuntimeState() const noexcept override;
  [[nodiscard]] CanvasControlSnapshot readCanvasControlSnapshot(
      const CanvasTargetKey& target) const noexcept override;
  [[nodiscard]] std::vector<CanvasTargetKey> mountedCanvasTargets() const override;
  [[nodiscard]] std::vector<BrushPresetRef> brushPresets() const override;
  [[nodiscard]] std::optional<CanvasControlReceipt> canvasControlReceipt(
      CanvasControlReceiptKey key) const noexcept override;
  [[nodiscard]] std::uint64_t controlSequence() const noexcept override {
    return controlSequence_.load(std::memory_order_acquire);
  }

#if defined(AXIOM_RUNTIME_QUALIFICATION)
 public:
  // White-box qualification only. RuntimeCompositionCore is the only production
  // owner that invokes these execution seams; ordinary consumers receive the
  // RuntimeFacade base interface from RuntimeCompositionCore::controlFacade().
#else
 private:
  // Internal RuntimeCompositionCore execution seam; ordinary consumers cannot
  // reach the concrete binding or editor.
#endif
  friend class RuntimeCompositionCore;
  friend class MultiSelectionPort;
  void discardImageCrop() noexcept;
  [[nodiscard]] CanvasControlApplyResult applyControl(
      const CanvasControlRequest& request);
  [[nodiscard]] CanvasControlSnapshot snapshotControl(
      const CanvasTargetKey& target) const;
  [[nodiscard]] CanvasControlPort& controlPort() noexcept;
  [[nodiscard]] std::size_t process(std::uint64_t ownerSequence) noexcept;
  void setTarget(CanvasTargetKey target) noexcept;
  [[nodiscard]] const CanvasTargetKey& target() const noexcept;
  [[nodiscard]] bool isTargetCurrent(const CanvasTargetKey& target) const noexcept;
  [[nodiscard]] bool ownerThread() const noexcept;
  [[nodiscard]] interaction::CanvasEditingRuntime& editingRuntime() noexcept {
    return runtime_;
  }
  [[nodiscard]] const interaction::CanvasEditingRuntime& editingRuntime() const noexcept {
    return runtime_;
  }
 private:
  struct Binding;
  [[nodiscard]] ImageCommandReceipt registerImageBytes(
      const std::vector<std::uint8_t>& bytes, const std::string& mimeType, bool commit = true);
  void imageCropPointer(const input::PointerSample&);
  [[nodiscard]] std::size_t processIngress(std::uint64_t);
  [[nodiscard]] CanvasControlReceipt submitMultiSelection(
      std::shared_ptr<MultiSelectionControlWork>) noexcept;
  void finishTextReceipts();
  using Work = std::variant<CanvasControlRequest,TextIntent,TextInputEvent,
                            std::shared_ptr<MultiSelectionControlWork>>;
  mutable std::mutex ingressMutex_;
  std::deque<Work> ingress_;
  std::deque<CanvasControlRequest> deferredControls_;
  std::deque<std::pair<TextIntent,TextReceipt>> textIntents_;
  std::deque<std::pair<TextInputEvent,TextReceipt>> textInputs_;
  std::unordered_map<std::uint64_t,std::uint64_t> textClientHighWater_;
  struct ImageCropSession final {
    std::uint64_t token = 0;
    semantic::ObjectId objectId{};
    semantic::ImageContent original{};
    semantic::ImageContent current{};
    input::PointerKey pointer{};
    double downX = 0, downY = 0;
    render::HandleKind handle = render::HandleKind::kNone;
    semantic::ImageContent dragStart{};
    double contentScale = 1;
  };
  std::optional<ImageCropSession> imageCrop_;
  std::uint64_t nextImageCropToken_ = 1;
  std::atomic_size_t pendingWork_{0};
  void refreshTarget() const noexcept;

  interaction::CanvasEditingRuntime& runtime_;
  RuntimeCompositionCore* composition_ = nullptr;
  mutable std::unique_ptr<Binding> binding_;
  mutable std::unique_ptr<CanvasControlService> service_;
  const std::thread::id ownerThread_ = std::this_thread::get_id();
  mutable std::atomic_bool processing_{false};
  std::uint64_t revision_ = 1;
  std::atomic_uint64_t controlSequence_{0};
};

}  // namespace canvas::runtime
