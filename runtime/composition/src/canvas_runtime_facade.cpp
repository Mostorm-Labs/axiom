#include "canvas/semantic/internal/managed_fonts.hpp"
#include "canvas/runtime/canvas_runtime_facade.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/multi_selection_port.hpp"
#include "canvas/interaction/text_edit_session.hpp"
#include "canvas/semantic/property_value.hpp"
#include "multi_selection_queue.hpp"
#include <algorithm>

namespace canvas::runtime {

ImageExportResult CanvasRuntimeFacade::exportImage(const ImageExportOptions& options) noexcept {
  return runtime_.exportImage(options);
}

std::optional<foundation::DocumentBackground> CanvasRuntimeFacade::readBackground() const noexcept {
  if (std::this_thread::get_id() != ownerThread_ || runtime_.closed()) return std::nullopt;
  return runtime_.documentBackground();
}

bool CanvasRuntimeFacade::setMultiSelectionPermission(MultiSelectionPermissionMode mode) noexcept {
  return composition_ && composition_->multiSelectionPort().setPermissionMode(mode);
}
MultiSelectionProjection CanvasRuntimeFacade::readMultiSelection() const noexcept {
  return composition_ ? composition_->multiSelectionPort().read() : MultiSelectionProjection{};
}
std::optional<std::vector<MultiSelectionRootPropertyValue>> CanvasRuntimeFacade::readMultiSelectionPropertyValues(
    std::uint32_t field, const MultiSelectionStamp& stamp,
    const std::vector<foundation::ObjectId>& eligible) const noexcept {
  return composition_ ? composition_->multiSelectionPort().readPropertyValues(field, stamp, eligible) : std::nullopt;
}
MultiSelectionSubmitReceipt CanvasRuntimeFacade::submitMultiSelectionProperty(
    std::uint32_t field, const semantic::PropertyValue& value, const MultiSelectionStamp& stamp,
    const std::vector<foundation::ObjectId>& eligible, std::uint64_t client, std::uint64_t request) noexcept {
  return composition_ ? composition_->multiSelectionPort().submitProperty(field, value, stamp, eligible, client, request)
                      : MultiSelectionSubmitReceipt{};
}
MultiSelectionSubmitReceipt CanvasRuntimeFacade::submitMultiSelectionStrokeWidth(
    double width, const MultiSelectionStamp& stamp, const std::vector<foundation::ObjectId>& eligible,
    std::uint64_t client, std::uint64_t request) noexcept {
  return composition_ ? composition_->multiSelectionPort().submitStrokeWidth(width, stamp, eligible, client, request)
                      : MultiSelectionSubmitReceipt{};
}
std::optional<MultiSelectionOutcome> CanvasRuntimeFacade::multiSelectionReceipt(
    std::uint64_t client, std::uint64_t request) const noexcept {
  return composition_ ? composition_->multiSelectionPort().receipt(client, request) : std::nullopt;
}

struct CanvasRuntimeFacade::Binding final : public CanvasControlPort {
 public:
  explicit Binding(interaction::CanvasEditingRuntime& runtime) noexcept : runtime_(runtime) {}

  bool isTargetCurrent(const CanvasTargetKey& target) const noexcept override {
    return !runtime_.closed() && target == target_;
  }

  CanvasControlApplyResult apply(const CanvasControlRequest& request) override {
    if (std::this_thread::get_id() != ownerThread_ || runtime_.closed())
      return {CanvasControlError::kPermissionDenied, "owner or lifecycle admission failed"};
    if (runtime_.closed()) return {CanvasControlError::kPermissionDenied, "runtime closed"};
    if (!isTargetCurrent(request.target)) return {CanvasControlError::kStaleTarget, "stale target"};
    auto& runtime = runtime_;
    const auto& p = request.payload;
    // A sealed erase owns its path and diameter. A brush choice for
    // the next contact cannot mutate it. Keep active contacts, history
    // barriers and every other pending command under the existing guard.
    const auto brushAfterErase = [&] {
      if (p.kind != CanvasControlPayloadKind::kSelectPreset &&
          p.kind != CanvasControlPayloadKind::kInkBrushConfig) return false;
      const auto pending = runtime.pendingLocalValue();
      return !pending.intents.empty() &&
          std::all_of(pending.intents.begin(), pending.intents.end(), [](const auto& intent) {
            return intent.kind == "erase" && intent.phase != "active";
          });
    };
    if(runtime_.cpuPendingBusy() && !brushAfterErase() && p.kind!=CanvasControlPayloadKind::kPanConstraint &&
       p.kind!=CanvasControlPayloadKind::kCanvasBounds && p.kind!=CanvasControlPayloadKind::kPanBy &&
       p.kind!=CanvasControlPayloadKind::kZoomAt && p.kind!=CanvasControlPayloadKind::kSetZoom &&
       p.kind!=CanvasControlPayloadKind::kEraserOptions && p.kind!=CanvasControlPayloadKind::kSelectTool &&
       p.kind!=CanvasControlPayloadKind::kSelectCreationPreset && p.kind!=CanvasControlPayloadKind::kSelectedTransform && p.kind!=CanvasControlPayloadKind::kUndo && p.kind!=CanvasControlPayloadKind::kRedo)
      return {CanvasControlError::kBusy,"pending canonical erase"};
    const bool singleObjectEdit=p.kind==CanvasControlPayloadKind::kSelectedAppearance||p.kind==CanvasControlPayloadKind::kSelectedSize||
        p.kind==CanvasControlPayloadKind::kSelectedTransform||p.kind==CanvasControlPayloadKind::kSelectedOrder||
        p.kind==CanvasControlPayloadKind::kSelectedLock||p.kind==CanvasControlPayloadKind::kSelectedVisible||p.kind==CanvasControlPayloadKind::kUnlockSelected;
    if (singleObjectEdit&&runtime.selectedObjectCount()>1)
      return {CanvasControlError::kUnsupported,"multi-object editing is not supported by this command"};
    const auto pendingBefore=runtime.lastPendingLocalSerial();
    bool applied = false;

    switch (p.kind) {
      case CanvasControlPayloadKind::kDocumentBackground:
        applied = runtime.setDocumentBackground(p.background); break;
      case CanvasControlPayloadKind::kInkBrushConfig:
        applied=runtime.configureInkBrush(p.brushConfig);break;
      case CanvasControlPayloadKind::kSection:
      {
        const auto result=runtime.executeSectionIntent(p.section);
        const auto error=result.failure==SectionFailure::kNone?CanvasControlError::kNone:
            result.failure==SectionFailure::kBusy?CanvasControlError::kBusy:
            result.failure==SectionFailure::kStale?CanvasControlError::kStaleTarget:
            result.failure==SectionFailure::kUnsupported?CanvasControlError::kUnsupported:
            CanvasControlError::kInvalidValue;
        return {error,"",result};
      }
      case CanvasControlPayloadKind::kSelectionAcquisitionMode:
        applied=runtime.setSelectionAcquisitionMode(p.selectionAcquisitionMode);break;
      case CanvasControlPayloadKind::kSelectTool:
        if (p.tool == CanvasToolKind::kSelect) applied = runtime.setSelectionAcquisitionMode(p.selectionAcquisitionMode);
        else if (p.tool == CanvasToolKind::kPan) applied = runtime.setPanTool(true);
        else if (p.tool == CanvasToolKind::kEraser)
          applied = runtime.setSelectionMode(false) && runtime.setPanTool(false) &&
                    runtime.selectTool((p.eraser.mode.kind == OptionPatchKind::kSet
                        ? p.eraser.mode.value : runtime.eraserMode()) == 1U
                        ? canvas::interaction::CanvasEditingRuntime::ToolMode::kObjectEraser
                        : canvas::interaction::CanvasEditingRuntime::ToolMode::kPartialEraser);
        else
          applied = runtime.setSelectionMode(false) && runtime.setPanTool(false) &&
                    runtime.selectTool(canvas::interaction::CanvasEditingRuntime::ToolMode::kBrush);
        break;
      case CanvasControlPayloadKind::kSelectPreset:
        applied = runtime.setSelectionMode(false) && runtime.setPanTool(false) &&
                  runtime.selectTool(canvas::interaction::CanvasEditingRuntime::ToolMode::kBrush) &&
                  runtime.selectBrushProfile(p.preset.profileId, p.preset.revision);
        break;
      case CanvasControlPayloadKind::kPanConstraint:
        runtime.setPanConstraint(p.horizontal, p.vertical);
        applied = true;
        break;
      case CanvasControlPayloadKind::kCanvasBounds:
        applied = runtime.setCanvasBounds(p.worldRect[0], p.worldRect[1], p.worldRect[2], p.worldRect[3]);
        break;
      case CanvasControlPayloadKind::kPanBy:
        applied = runtime.applyViewportNavigation({canvas::interaction::ViewportNavigationKind::kWheelPan,
                                                    p.x, p.y, 0.0F, 0.0F, 1.0F});
        break;
      case CanvasControlPayloadKind::kZoomAt:
      case CanvasControlPayloadKind::kSetZoom:
        applied = p.scale > 0.0F && runtime.setViewportZoomAt(
            p.scale, !p.hasAnchor && p.x == 0.0F ? runtime.surface().logicalWidth * 0.5F : p.x,
            !p.hasAnchor && p.y == 0.0F ? runtime.surface().logicalHeight * 0.5F : p.y);
        break;
      case CanvasControlPayloadKind::kFit:
        applied = p.fitTarget == CanvasFitTarget::kSelection ? runtime.fitViewportToSelection()
            : p.fitTarget == CanvasFitTarget::kObject ? runtime.fitViewportToObject(p.objectId)
            : p.fitTarget == CanvasFitTarget::kWorldRect
                ? runtime.fitViewportToContent(canvas::foundation::WorldRect{
                    p.worldRect[0], p.worldRect[1], p.worldRect[2], p.worldRect[3]})
                : runtime.fitViewportToContent();
        break;
      case CanvasControlPayloadKind::kUndo: applied = runtime.undo(); break;
      case CanvasControlPayloadKind::kRedo: applied = runtime.redo(); break;
      case CanvasControlPayloadKind::kClearCanvas: applied = runtime.clearCanvas(); break;
      case CanvasControlPayloadKind::kClearInk: applied = runtime.clearInk(); break;
      case CanvasControlPayloadKind::kSelectCreationPreset:
        applied = runtime.setPanTool(false) &&
                  runtime.selectCreationPreset(static_cast<canvas::interaction::CreationPreset>(p.creationPreset));
        break;
      case CanvasControlPayloadKind::kFutureAppearance: applied = runtime.setFutureAppearance(p.appearance); break;
      case CanvasControlPayloadKind::kSelectedAppearance: applied = runtime.setSelectedAppearance(p.appearance); break;
      case CanvasControlPayloadKind::kSelectedSize: applied = runtime.setSelectedObjectSize(p.width, p.height); break;
      case CanvasControlPayloadKind::kSelectedTransform:
        applied = runtime.setSelectedTransform({p.transform[0], p.transform[1], p.transform[2],
                                                   p.transform[3], p.transform[4], p.transform[5]});
        break;
      case CanvasControlPayloadKind::kSelectedOrder: applied = runtime.setSelectedOrder(p.flag); break;
      case CanvasControlPayloadKind::kSelectedLock: applied = runtime.patchSelectedProperty(2U, semantic::PropertyValue{p.flag}); break;
      case CanvasControlPayloadKind::kSelectedVisible: applied = runtime.patchSelectedProperty(1U, semantic::PropertyValue{p.flag}); break;
      case CanvasControlPayloadKind::kDeleteSelected:
        if(const auto section=runtime.removeSelectedSections())
          return {section->failure==SectionFailure::kNone?CanvasControlError::kNone:CanvasControlError::kUnsupported,
                  section->failure==SectionFailure::kUnsupportedMixedRemoval?"UnsupportedMixedRemoval":"",*section};
        applied = runtime.deleteSelectedObjects(); break;
      case CanvasControlPayloadKind::kUnlockSelected: applied = runtime.unlockSelectedObjects(); break;
      case CanvasControlPayloadKind::kInkOptions: {
        const auto defaults = runtime.brushCatalogDefaults(runtime.selectedBrushProfile(), runtime.selectedBrushRevision());
        if (!defaults) break;
        const auto color = runtime.inkColor();
        const auto size = p.ink.size.kind == OptionPatchKind::kSet ? p.ink.size.value
            : p.ink.size.kind == OptionPatchKind::kClearOverride ? defaults->size : runtime.inkSize();
        const auto opacity = p.ink.opacity.kind == OptionPatchKind::kSet ? p.ink.opacity.value
            : p.ink.opacity.kind == OptionPatchKind::kClearOverride ? defaults->opacity : runtime.inkOpacity();
        const auto nextColor = p.ink.color.kind == OptionPatchKind::kSet
            ? p.ink.color.value
            : p.ink.color.kind == OptionPatchKind::kClearOverride
                ? RgbaColor{defaults->red, defaults->green, defaults->blue, defaults->alpha}
                : RgbaColor{color[0], color[1], color[2], color[3]};
        applied = runtime.setInkOptions(size, nextColor.r, nextColor.g, nextColor.b,
                                        nextColor.a, opacity);
        if (applied) runtime.setInkOverrideState(
            p.ink.size.kind == OptionPatchKind::kSet ? true : p.ink.size.kind == OptionPatchKind::kClearOverride ? false : runtime.inkSizeOverridden(),
            p.ink.color.kind == OptionPatchKind::kSet ? true : p.ink.color.kind == OptionPatchKind::kClearOverride ? false : runtime.inkColorOverridden(),
            p.ink.opacity.kind == OptionPatchKind::kSet ? true : p.ink.opacity.kind == OptionPatchKind::kClearOverride ? false : runtime.inkOpacityOverridden());
        break;
      }
      case CanvasControlPayloadKind::kEraserOptions:
        applied = runtime.setEraserOptions(
            p.eraser.mode.kind == OptionPatchKind::kSet ? p.eraser.mode.value : runtime.eraserMode(),
            p.eraser.diameterLogicalPx.kind == OptionPatchKind::kSet
                ? p.eraser.diameterLogicalPx.value : runtime.eraserDiameterLogicalPx());
        break;
    }
    if (applied) {
    if(p.kind==CanvasControlPayloadKind::kSelectTool || p.kind==CanvasControlPayloadKind::kSelectPreset || p.kind==CanvasControlPayloadKind::kSelectCreationPreset)runtime.setTextTool(p.kind==CanvasControlPayloadKind::kSelectTool && p.tool==CanvasToolKind::kText);
      ++revision_;
      if(runtime.lastPendingLocalSerial()!=pendingBefore){const CanvasControlReceiptKey key{request.clientId,request.requestId};for(auto& slot:pendingControls_)if(!slot.second){slot={key,runtime.lastPendingLocalSerial()};break;}CanvasControlApplyResult result;result.pendingSerial=runtime.lastPendingLocalSerial();return result;}
      return {}; }
    return CanvasControlApplyResult{CanvasControlError::kBusy, "runtime rejected request"};
  }

  CanvasControlSnapshot snapshot(const CanvasTargetKey& target) const override {
    CanvasControlSnapshot out{};
    out.target = target;
    out.controlRevision = revision_;
    const auto& runtime = runtime_;
    out.targetAvailable = runtime.surface().available;
    out.writable = out.targetAvailable && !runtime.closed();
    out.viewportWidth = runtime.surface().logicalWidth;
    out.viewportHeight = runtime.surface().logicalHeight;
    out.cameraScale = runtime.viewportGesture().scale;
    out.cameraTranslationX = runtime.viewportGesture().translationX;
    out.cameraTranslationY = runtime.viewportGesture().translationY;
    out.canUndo = runtime.canUndo(); out.canRedo = runtime.canRedo();
    out.semanticGeneration = runtime.semanticGeneration().value();
    out.selectedObjectCount = runtime.pendingSelectionCreated()?0:static_cast<std::uint32_t>(runtime.selectedObjectCount());
    out.selectionSummary=runtime.selectionSummary();
    out.selectionAcquisitionMode=runtime.selectionAcquisitionMode();
    out.selectionRevision=runtime.selection_.revision();
    out.regionSelectionActive=runtime.regionSelectionActive();
    out.regionCandidateCount=static_cast<std::uint32_t>(runtime.regionCandidates_.size());
    out.selectionQueryStatus=runtime.regionQueryStatus_;out.regionUnsupportedKinds=runtime.regionUnsupportedKinds_;
    if (out.selectedObjectCount != 0U) out.selectedObject = runtime.selectedPrimaryObject();
    out.creationPreset = static_cast<CanvasCreationPreset>(runtime.creationPreset());
    out.creationActive = runtime.creationActive();
    out.creationPreviewValid = runtime.creationPreview().valid;
    out.creationSnapped = runtime.creationPreview().snapped;
    out.creationMode = runtime.creationMode();
    out.futureAppearance = runtime.futureAppearance();
    const auto outcome = runtime.operationOutcome();
    if (outcome.applied) {
      out.lastAppliedOperation = outcome.applied->operation_id.value();
      out.appliedCommitEpoch = outcome.applied->commit_stamp.runtime_epoch.value();
      out.appliedCommitOrdinal = outcome.applied->commit_stamp.ordinal.value();
    }
    out.presentedSemanticGeneration = outcome.presentedGeneration.value();
    out.axisLocalDurable = static_cast<std::uint8_t>(outcome.axis.localDurable);
    out.axisCloudSynced = static_cast<std::uint8_t>(outcome.axis.cloudSynced);
    out.preset = {runtime.selectedBrushProfile(), runtime.selectedBrushRevision()};
    out.brushConfig=runtime.inkBrushConfig();
    out.size = runtime.inkSize(); out.opacity = runtime.inkOpacity();
    const auto color = runtime.inkColor(); out.color = {color[0], color[1], color[2], color[3]};
    out.eraserMode = runtime.eraserMode(); out.eraserDiameterLogicalPx = runtime.eraserDiameterLogicalPx();
    out.inkStrokeCount = runtime.inkStrokeCount();
    out.tool = runtime.textTool() ? CanvasToolKind::kText : runtime.selectionMode() ? CanvasToolKind::kSelect
        : runtime.panTool() ? CanvasToolKind::kPan
        : runtime.toolMode() == canvas::interaction::CanvasEditingRuntime::ToolMode::kObjectEraser ||
          runtime.toolMode() == canvas::interaction::CanvasEditingRuntime::ToolMode::kPartialEraser
            ? CanvasToolKind::kEraser : CanvasToolKind::kInk;
    out.selectedLocked = runtime.selectedObjectLocked();
    if (const auto record = runtime.selectedObjectRecord()) {
      out.selectedKind = static_cast<std::uint32_t>(record->kind);
      out.selectedVersion = record->kind_version;
      const auto& transform = record->transform;
      out.selectedTransform = {transform.a, transform.b, transform.c, transform.d,
                               transform.tx, transform.ty};
      out.selectedVisible = true;
      out.selectedAppearance.fillEnabled = false;
      out.selectedAppearance.strokeEnabled = false;
      out.selectedAppearance.opacity = 1.0F;
      if(record->kind==semantic::ObjectKind::kSticky){out.selectedAppearance.fillEnabled=true;out.selectedAppearance.fill={1,1,.5F,1};}
      for (const auto& entry : record->properties.entries) {
        if (entry.field_id == 1U) {
          if (const auto* value = std::get_if<bool>(&entry.value)) out.selectedVisible = *value;
        } else if (entry.field_id == 3U) {
          if (const auto* value = std::get_if<float>(&entry.value)) out.selectedAppearance.opacity = *value;
        } else if (entry.field_id == 0x100U) {
          if (const auto* style = std::get_if<semantic::FillStyleValue>(&entry.value)) {
            if (const auto* none = std::get_if<semantic::NoFill>(style)) {
              out.selectedAppearance.fillEnabled = false;
              if (none->retained_color) {
                const auto c = *none->retained_color;
                out.selectedAppearance.fill = {c.r, c.g, c.b, c.a};
              }
            }
            if(const auto* fill=std::get_if<semantic::PatternFillV1>(style)){out.selectedAppearance.fillEnabled=true;out.selectedAppearance.fill={fill->color.r,fill->color.g,fill->color.b,fill->color.a};}
            if (const auto* fill = std::get_if<semantic::SolidFill>(style)) {
              out.selectedAppearance.fillEnabled = true;
              out.selectedAppearance.fill = {fill->color.r, fill->color.g, fill->color.b, fill->color.a};
            }
          }
        } else if (entry.field_id == 0x101U) {
          if (const auto* style = std::get_if<semantic::StrokeStyleValue>(&entry.value)) {
            if (const auto* stroke = std::get_if<semantic::SolidStroke>(style)) {
              out.selectedAppearance.strokeEnabled = true;
              out.selectedAppearance.stroke = {stroke->color.r, stroke->color.g,
                                               stroke->color.b, stroke->color.a};
              out.selectedAppearance.strokeWidth = static_cast<float>(stroke->width);
            } else if (const auto* none = std::get_if<semantic::NoStroke>(style); none && none->retained) {
              const auto c = none->retained->color;
              out.selectedAppearance.stroke = {c.r, c.g, c.b, c.a};
              out.selectedAppearance.strokeWidth = static_cast<float>(none->retained->width);
            }
          }
        }
      }
      if (const auto* shape = std::get_if<semantic::ShapeContent>(&record->content)) {
        out.selectedSizeSupported = true; out.selectedWidth = shape->width; out.selectedHeight = shape->height;
        out.selectedShapeKind = shape->shape_kind;
      }
    }
    return out;
  }

  void completePendingControls(CanvasControlService& service){
    for(auto& slot:pendingControls_)if(slot.second)if(const auto terminal=runtime_.cpuPendingTerminal(slot.second)){
      service.completeDeferred(slot.first,slot.second,terminal->status=="Committed"||terminal->status=="NoOp",revision_);slot={};}
  }
  void setTarget(CanvasTargetKey target) noexcept { target_ = target; }
  const CanvasTargetKey& target() const noexcept { return target_; }

 private:
  std::array<std::pair<CanvasControlReceiptKey,std::uint64_t>,8> pendingControls_{};
  interaction::CanvasEditingRuntime& runtime_;
  CanvasTargetKey target_{1U, 1U, 1U, 1U};
  std::uint64_t revision_ = 1;
  std::thread::id ownerThread_ = std::this_thread::get_id();
};



CanvasRuntimeFacade::CanvasRuntimeFacade(interaction::CanvasEditingRuntime& runtime,
                                         CanvasTargetKey target,std::uint64_t runtimeInstance,
                                         RuntimeCompositionCore* composition) noexcept
    : runtime_(runtime), composition_(composition), binding_(std::make_unique<Binding>(runtime)),
      service_(std::make_unique<CanvasControlService>(*binding_)) {
  binding_->setTarget(target);
  if(runtime_.interaction_ && runtime_.interaction_->textSession())runtime_.interaction_->textSession()->configure(runtimeInstance,target.viewId);
}
CanvasRuntimeFacade::~CanvasRuntimeFacade() = default;
FontCatalogSnapshot CanvasRuntimeFacade::readFontCatalog() const {
  FontCatalogSnapshot out{};
  const auto* manifest = runtime_.textManifest();
  if (manifest == nullptr) return out;
  out.manifestRevision = manifest->manifest_revision;
  if (composition_ != nullptr) out.bindingGeneration = composition_->resources().lifetimeGeneration;
  const auto append = [&](const semantic::ResourceManifestEntry& entry) {
    FontCatalogEntry item{};
    item.id = entry.resource_id.value;
    item.family = runtime_.textFontName(item.id);
    item.revision = entry.resource_revision;
    item.contentHash = entry.content_hash;
    if (const auto fallback = semantic::fontFallbackResource(entry.metadata)) item.fallback = fallback->value;
    if (composition_ != nullptr) {
      const auto receipt = composition_->resourceReceipt(item.id);
      if (receipt.has_value()) {
        item.byteLength = receipt->byteLength;
        switch (receipt->state) {
          case ResourceBindingState::kBytesValidated: item.status = FontResourceStatus::kBytesValidated; break;
          case ResourceBindingState::kDecodeReady: item.status = FontResourceStatus::kDecodeReady; break;
          case ResourceBindingState::kLayoutReady: item.status = FontResourceStatus::kLayoutReady; break;
          case ResourceBindingState::kFailed: item.status = FontResourceStatus::kFailed; break;
          case ResourceBindingState::kEvicted: item.status = FontResourceStatus::kEvicted; break;
          case ResourceBindingState::kRetryable: item.status = FontResourceStatus::kRetryable; break;
          case ResourceBindingState::kProviderReplaced: item.status = FontResourceStatus::kProviderReplaced; break;
          case ResourceBindingState::kMissing: item.status = FontResourceStatus::kMissing; break;
        }
      }
    }
    if (item.family.empty()) item.diagnostic = "font family unavailable";
    if (item.status == FontResourceStatus::kMissing && !item.family.empty() &&
        semantic::internal::managedFontFor(entry)) {
      item.status = FontResourceStatus::kBytesValidated;
      item.byteLength = entry.byte_length;
    }
    out.entries.push_back(std::move(item));
  };
  for (const auto& entry : manifest->entries)
    if (entry.resource_kind == semantic::ResourceKind::kFont) append(entry);
  for (const auto& font : semantic::internal::managedFonts()) {
    if (semantic::internal::resolveFontResource(*manifest, font.entry.resource_id) == &font.entry &&
        !runtime_.textFontName(font.entry.resource_id.value).empty()) append(font.entry);
  }
  return out;
}
std::optional<FontCatalogEntry> CanvasRuntimeFacade::readFontResourceStatus(
    foundation::ObjectId id) const {
  const auto catalog = readFontCatalog();
  const auto it = std::find_if(catalog.entries.begin(), catalog.entries.end(),
                               [&](const auto& entry) { return entry.id == id; });
  return it == catalog.entries.end() ? std::nullopt : std::optional<FontCatalogEntry>(*it);
}
bool CanvasRuntimeFacade::ownerThread() const noexcept {
  return std::this_thread::get_id() == ownerThread_;
}
void CanvasRuntimeFacade::refreshTarget() const noexcept {
  if (binding_) binding_->setTarget(binding_->target());
}
void CanvasRuntimeFacade::setTarget(CanvasTargetKey target) noexcept {
  std::scoped_lock lock(ingressMutex_);
  if (binding_ == nullptr) return;
  const auto previous = binding_->target();
  if (previous != target) {runtime_.clearAppearancePreview();runtime_.cancelRegionSelection();if (service_ != nullptr) service_->destroyTarget(previous);}
  binding_->setTarget(target);
}
const CanvasTargetKey& CanvasRuntimeFacade::target() const noexcept { return binding_->target(); }
bool CanvasRuntimeFacade::isTargetCurrent(const CanvasTargetKey& target) const noexcept {
  return binding_->isTargetCurrent(target);
}
CanvasControlReceipt CanvasRuntimeFacade::submitMultiSelection(
    std::shared_ptr<MultiSelectionControlWork> work) noexcept {
  CanvasControlReceipt rejected{};
  if (!work) return rejected;
  rejected.key = work->key;
  rejected.state = CanvasControlReceiptState::kRejected;
  rejected.error = CanvasControlError::kBusy;
  if (!ownerThread() || runtime_.closed()) return rejected;
  try {
    std::scoped_lock lock(ingressMutex_);
    if (work->target != target()) {
      rejected.state = CanvasControlReceiptState::kStaleTarget;
      rejected.error = CanvasControlError::kStaleTarget;
      return rejected;
    }
    if (pendingWork_.load() >= 256U) {
      rejected.state = CanvasControlReceiptState::kQueueFull;
      rejected.error = CanvasControlError::kQueueFull;
      return rejected;
    }
    ingress_.push_back(work);
    const auto receipt = service_->enqueueMultiSelection(work);
    if (receipt.state != CanvasControlReceiptState::kQueued) ingress_.pop_back();
    else ++pendingWork_;
    return receipt;
  } catch (const std::bad_alloc&) {
    rejected.state = CanvasControlReceiptState::kQueueFull;
    rejected.error = CanvasControlError::kQueueFull;
    return rejected;
  }
}
ProductControlReceipt CanvasRuntimeFacade::submitCanvasControl(const CanvasControlRequest& request) noexcept {
  try {
  if(request.payload.kind==CanvasControlPayloadKind::kSection &&
     (request.target.runtimeEpoch==0||request.clientId==0||request.requestId==0||request.payload.section.objects.size()>65535||request.payload.section.content.title.size()>1048576))
    return {request.requestId,ProductControlState::kRejected,request.target.runtimeEpoch,std::nullopt};
  std::scoped_lock ingressLock(ingressMutex_);
  if (request.target != target()) {
    CanvasControlReceipt stale{{request.clientId, request.requestId},
                               CanvasControlReceiptState::kStaleTarget,
                               CanvasControlError::kStaleTarget, 0U, "stale target"};
    return {request.requestId, ProductControlState::kRejected,
            request.target.runtimeEpoch, stale};
  }
  const bool retained=service_->receipt({request.clientId,request.requestId}).has_value();
  const auto receipt = service_->enqueue(request);
  if(receipt.state==CanvasControlReceiptState::kQueued&&!retained){
    if(pendingWork_.load()>=256){service_->rejectPending({request.clientId,request.requestId},CanvasControlError::kQueueFull);return {request.requestId,ProductControlState::kRejected,request.target.runtimeEpoch,std::nullopt};}
    ingress_.push_back(request);++pendingWork_;
  }
  ProductControlReceipt out{request.requestId,
      receipt.state == CanvasControlReceiptState::kQueued ? ProductControlState::kQueued
        : receipt.state == CanvasControlReceiptState::kApplied ? ProductControlState::kApplied
        : ProductControlState::kRejected, request.target.runtimeEpoch, receipt};
  return out;
  } catch(const std::bad_alloc&) {
    try {service_->rejectPending({request.clientId,request.requestId},CanvasControlError::kQueueFull);}catch(const std::bad_alloc&){}
    return {request.requestId,ProductControlState::kRejected,request.target.runtimeEpoch,std::nullopt};
  }
}
CanvasControlApplyResult CanvasRuntimeFacade::applyControl(
    const CanvasControlRequest& request) {
  if (!ownerThread() || runtime_.closed())
    return {CanvasControlError::kPermissionDenied, "owner or lifecycle admission failed"};
  if (imageCrop_ && request.payload.kind!=CanvasControlPayloadKind::kSection) discardImageCrop();
  return binding_->apply(request);
}
CanvasControlSnapshot CanvasRuntimeFacade::snapshotControl(
    const CanvasTargetKey& target) const {
  return service_->snapshot(target);
}
CanvasControlPort& CanvasRuntimeFacade::controlPort() noexcept {
  return *binding_;
}
ProductControlReceipt CanvasRuntimeFacade::submitProductControl(const ProductControlRequest& request) noexcept {
  if (request.runtimeGeneration != 0U && request.runtimeGeneration != target().runtimeEpoch) {
    return {request.requestId, ProductControlState::kRejected,
            request.runtimeGeneration, std::nullopt};
  }
  if (request.canvasControl) return submitCanvasControl(*request.canvasControl);
  CanvasControlRequest canvas{};
  canvas.clientId = request.clientId;
  canvas.requestId = request.requestId;
  canvas.deadlineSequence = request.deadlineSequence;
  canvas.target = target();
  switch (request.action) {
    case ProductControlAction::kSetTool:
      canvas.payload.kind = CanvasControlPayloadKind::kSelectTool;
      if (request.toolId == 4106U) canvas.payload.tool=CanvasToolKind::kText;
      else if (request.toolId == 4102U) canvas.payload.tool = CanvasToolKind::kSelect;
      else if (request.toolId == 4103U) canvas.payload.tool = CanvasToolKind::kPan;
      else if (request.toolId == 4104U) { canvas.payload.tool = CanvasToolKind::kEraser; canvas.payload.eraser.mode = OptionPatch<std::uint32_t>::set(2U); }
      else if (request.toolId == 4105U) { canvas.payload.tool = CanvasToolKind::kEraser; canvas.payload.eraser.mode = OptionPatch<std::uint32_t>::set(1U); }
      else if (request.toolId == 4101U || request.toolId == 0U) canvas.payload.tool = CanvasToolKind::kInk;
      else if (request.toolId == 1U) { canvas.payload.tool = CanvasToolKind::kEraser; canvas.payload.eraser.mode = OptionPatch<std::uint32_t>::set(1U); }
      else if (request.toolId == 2U) { canvas.payload.tool = CanvasToolKind::kEraser; canvas.payload.eraser.mode = OptionPatch<std::uint32_t>::set(2U); }
      else return {request.requestId, ProductControlState::kUnsupported, request.runtimeGeneration, std::nullopt};
      break;
    case ProductControlAction::kSetBrush:
      canvas.payload.kind = CanvasControlPayloadKind::kSelectPreset;
      canvas.payload.preset = request.brushId == 1U ? BrushPresetRef{"vector-solid-v1", request.brushRevision}
          : request.brushId == 2U ? BrushPresetRef{"marker-flat-v1", request.brushRevision}
          : request.brushId == 3U ? BrushPresetRef{"chalk-grain-v1", request.brushRevision}
          : BrushPresetRef{"membrane-v1", request.brushRevision};
      break;
    case ProductControlAction::kSetEraser:
      canvas.payload.kind = CanvasControlPayloadKind::kSelectTool;
      canvas.payload.tool = CanvasToolKind::kEraser;
      if (request.eraserId != 1U && request.eraserId != 2U)
        return {request.requestId, ProductControlState::kUnsupported, request.runtimeGeneration, std::nullopt};
      canvas.payload.eraser.mode = OptionPatch<std::uint32_t>::set(request.eraserId);
      break;
    case ProductControlAction::kSetSelectionMode:
      canvas.payload.kind = CanvasControlPayloadKind::kSelectTool;
      canvas.payload.tool = request.selectionMode ? CanvasToolKind::kSelect : CanvasToolKind::kInk;
      break;
    case ProductControlAction::kUndo: canvas.payload.kind = CanvasControlPayloadKind::kUndo; break;
    case ProductControlAction::kRedo: canvas.payload.kind = CanvasControlPayloadKind::kRedo; break;
    case ProductControlAction::kSetCamera:
      if (request.cameraAction == static_cast<std::uint32_t>(CameraControlAction::kPan)) {
        canvas.payload.kind = CanvasControlPayloadKind::kPanBy;
        canvas.payload.x = request.deltaX; canvas.payload.y = request.deltaY;
      } else if (request.cameraAction == static_cast<std::uint32_t>(CameraControlAction::kZoomAt)) {
        canvas.payload.kind = CanvasControlPayloadKind::kZoomAt;
        canvas.payload.hasAnchor = true;
        canvas.payload.x = request.anchorX; canvas.payload.y = request.anchorY;
        canvas.payload.scale = request.scaleDelta;
      } else {
        canvas.payload.kind = CanvasControlPayloadKind::kFit;
        canvas.payload.fitTarget = request.cameraFitTarget == CameraFitTarget::kSelection
            ? CanvasFitTarget::kSelection : request.cameraFitTarget == CameraFitTarget::kObject
                ? CanvasFitTarget::kObject : CanvasFitTarget::kContent;
        canvas.payload.objectId = foundation::ObjectId::fromUint64(request.cameraObjectId);
      }
      break;
    default: return {request.requestId, ProductControlState::kUnsupported, request.runtimeGeneration, std::nullopt};
  }
  return submitCanvasControl(canvas);
}
RuntimeStateSnapshot CanvasRuntimeFacade::readRuntimeState() const noexcept {
  RuntimeStateSnapshot out{};
  out.identity = {target().runtimeEpoch, runtime_.semanticGeneration().value(),
                  static_cast<std::uint64_t>(runtime_.submittedOperationCount()), target().viewEpoch,
                  runtime_.surface().generation};
  out.tool = {runtime_.textTool() ? 4U : runtime_.selectionMode() ? 2U : runtime_.panTool() ? 3U :
                (runtime_.toolMode() == interaction::CanvasEditingRuntime::ToolMode::kObjectEraser ||
                 runtime_.toolMode() == interaction::CanvasEditingRuntime::ToolMode::kPartialEraser) ? 0U : 1U,
              runtime_.selectedBrushProfile() == "vector-solid-v1" ? 1U :
                runtime_.selectedBrushProfile() == "marker-flat-v1" ? 2U :
                runtime_.selectedBrushProfile() == "chalk-grain-v1" ? 3U : 4U,
              runtime_.selectedBrushRevision(),
              runtime_.toolMode() == interaction::CanvasEditingRuntime::ToolMode::kObjectEraser ? 1U
              : runtime_.toolMode() == interaction::CanvasEditingRuntime::ToolMode::kPartialEraser ? 2U : 0U};
  out.camera = {runtime_.viewportGesture().scale, runtime_.viewportGesture().translationX,
                runtime_.viewportGesture().translationY};
  out.history = {runtime_.canUndo(), runtime_.canRedo()};
  out.selection = {runtime_.selectionMode(), static_cast<std::uint32_t>(runtime_.selectedObjectCount()),
                   runtime_.selectedPrimaryObjectValue(), runtime_.snapCandidateCount()};
  auto snapshot = readCanvasControlSnapshot(target());
  out.control.creationPreset = static_cast<std::uint8_t>(snapshot.creationPreset);
  out.control.creationMode = snapshot.creationMode;
  out.control.semanticGeneration = snapshot.semanticGeneration;
  out.control.selectedKind = snapshot.selectedKind; out.control.selectedVersion = snapshot.selectedVersion;
  out.control.selectedShapeKind = snapshot.selectedShapeKind; out.control.selectedLocked = snapshot.selectedLocked;
  out.control.selectedVisible = snapshot.selectedVisible; out.control.selectedSizeSupported = snapshot.selectedSizeSupported;
  out.control.selectedWidth = snapshot.selectedWidth; out.control.selectedHeight = snapshot.selectedHeight;
  for (int i=0;i<6;++i) out.control.selectedTransform[i] = snapshot.selectedTransform[i];
  out.control.appliedCommitEpoch = snapshot.appliedCommitEpoch;
  out.control.appliedCommitOrdinal = snapshot.appliedCommitOrdinal;
  out.control.presentedSemanticGeneration = snapshot.presentedSemanticGeneration;
  out.control.axisLocalDurable = snapshot.axisLocalDurable;
  out.control.axisCloudSynced = snapshot.axisCloudSynced;
  out.control.selectionAcquisitionMode=snapshot.selectionAcquisitionMode;
  out.control.selectionQueryStatus=snapshot.selectionQueryStatus;
  out.control.regionUnsupportedKindCount=static_cast<std::uint8_t>(std::min(snapshot.regionUnsupportedKinds.size(),out.control.regionUnsupportedKinds.size()));
  std::copy_n(snapshot.regionUnsupportedKinds.begin(),out.control.regionUnsupportedKindCount,out.control.regionUnsupportedKinds.begin());
  out.control.selectionRevision=snapshot.selectionRevision;
  return out;
}
CanvasControlSnapshot CanvasRuntimeFacade::readCanvasControlSnapshot(const CanvasTargetKey& target) const noexcept {
  return service_->snapshot(target);
}
std::vector<CanvasTargetKey> CanvasRuntimeFacade::mountedCanvasTargets() const {
  std::scoped_lock lock(ingressMutex_);
  return target().runtimeEpoch==0||(ownerThread()&&runtime_.closed())?std::vector<CanvasTargetKey>{}:std::vector<CanvasTargetKey>{target()};
}
std::vector<BrushPresetRef> CanvasRuntimeFacade::brushPresets() const {
  return {{"round-regular",1U},{"round-regular",2U},{"round-regular",3U},{"round-regular",4U},{"round-regular",5U},{"round-handdrawn",1U},{"round-handdrawn",2U},{"round-handdrawn",3U},{"round-handdrawn",4U},{"round-handdrawn",5U},{"round-handdrawn",6U},{"round-handdrawn",7U},{"fountain-pen-v1",1U},{"fountain-pen-v1",2U},{"fountain-pen-v1",3U},{"fountain-pen-v1",4U},{"fountain-pen-v1",5U},{"fountain-pen-v1",6U},{"fountain-pen-v1",7U},{"fountain-pen-v1",8U},{"fountain-pen-v1",9U},{"fountain-pen-v1",10U},{"pencil-compact-v1",1U},{"pencil-compact-v1",2U},{"pencil-compact-v1",3U},{"pencil-compact-v1",4U},{"laser-transient",1U},{"laser-transient",2U},{"laser-transient",3U},{"marker-compact-v1",1U},{"marker-compact-v1",2U},{"marker-compact-v1",3U},{"marker-compact-v1",4U},{"highlighter-compact-v1",1U},{"chalk-compact-v1",1U},{"chalk-compact-v1",2U},{"chalk-compact-v1",3U},{"chalk-compact-v1",4U},{"chalk-compact-v1",5U},{"chalk-compact-v1",6U},{"crayon-wax-v1",1U},{"crayon-wax-v1",2U},{"crayon-wax-v1",3U},{"crayon-wax-v1",4U},{"crayon-wax-v1",5U},{"crayon-wax-v1",6U},{"crayon-wax-v1",7U},{"crayon-wax-v1",8U},{"watercolor-lite-v1",1U},{"watercolor-lite-v1",2U},{"watercolor-lite-v1",3U},{"watercolor-lite-v1",4U},{"vector-solid-v1",1U},{"marker-flat-v1",1U},{"chalk-grain-v1",4U},{"membrane-v1",1U}};
}
std::optional<CanvasControlReceipt> CanvasRuntimeFacade::canvasControlReceipt(CanvasControlReceiptKey key) const noexcept {
  auto receipt=service_->receipt(key);
  if(receipt&&receipt->section&&ownerThread()&&runtime_.historySceneReady()&&
     receipt->section->canonical==SectionCanonicalOutcome::kCommitted&&
     runtime_.semanticGeneration().value()>=receipt->section->semanticGeneration)
      receipt->section->projection=SectionProjectionOutcome::kReady;
  return receipt;
}
std::size_t CanvasRuntimeFacade::process(std::uint64_t ownerSequence) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || processing_.exchange(true)) return 0;
  binding_->completePendingControls(*service_);
  controlSequence_.store(ownerSequence, std::memory_order_release);
  const auto result = processIngress(ownerSequence);
  binding_->completePendingControls(*service_);
  processing_ = false;
  return result;
}

}  // namespace canvas::runtime
