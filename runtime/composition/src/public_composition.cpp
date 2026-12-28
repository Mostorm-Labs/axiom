#include "canvas/runtime/runtime_composition.hpp"
#include "../../interaction/src/first_component_intent.hpp"

#include "canvas/runtime/canvas_runtime_facade.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/interaction/internal/session_frame_publication.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "canvas/text/internal/font_import.hpp"
#include <thread>

namespace canvas::runtime {

class RuntimeComposition::Impl final {
 public:
  class Sink final : public interaction::LocalOperationSink {
   public:
    RuntimeComposition::LocalOperationCallback callback = nullptr;
    RuntimeComposition::LocalOperationPrepare prepare = nullptr;
    RuntimePlatformAccess::PreparedEncodedPublication prepareEncoded = nullptr;
    RuntimeComposition::LocalOperationAbort abort = nullptr;
    RuntimeComposition::LocalOperationStatus readStatus = nullptr;
    void* context = nullptr;
    mutable bool active = false;
    bool preparePublication(std::span<const semantic::Operation> operations) noexcept override {
        if (active)
            return false;
        active = true;
        const bool result = !prepare || prepare(context, operations);
        active = false;
        return result;
    }
    bool prepareEncodedPublication(const semantic::Operation& operation,std::span<const std::uint8_t> bytes)noexcept override{
      if(!prepareEncoded)return preparePublication({&operation,1});if(active)return false;active=true;const auto ready=prepareEncoded(context,operation,bytes);active=false;return ready;
    }
    void abortPreparedPublication() noexcept override {
        if (abort) {
            active = true;
            abort(context);
            active = false;
        }
    }
    void applied(const semantic::Operation& operation,
                 const semantic::CanonicalCommitRecord& record) noexcept override {
      if (!callback || active) return;
      active = true; callback(context, operation, record); active = false;
    }
    interaction::AxisOperationStatus
    status(const semantic::OperationId& id,
           const semantic::CanonicalCommitStamp& stamp) const noexcept override {
        if (!readStatus || active)
            return {};
        active = true;
        const auto value = readStatus(context, id, stamp);
        active = false;
        if (value.localDurable > 3 || value.cloudSynced > 3)
            return {};
        return {static_cast<interaction::AxisProgress>(value.localDurable),
                static_cast<interaction::AxisProgress>(value.cloudSynced)};
    }
  };
  explicit Impl(std::uint64_t id) : core(render::ViewId{id}), viewId(id) {}
  ~Impl() { (void)core.setLocalOperationSink(nullptr); }
  RuntimeCompositionCore core;
  const std::uint64_t viewId;
  Sink sink;
  const std::thread::id ownerThread = std::this_thread::get_id();
  bool initialResourcesBound = false;
  bool interactionStarted = false;
  bool facadeBorrowed = false;
};
RuntimeCompositionCore& RuntimePlatformAccess::core(RuntimeComposition& owner) noexcept {
  return owner.impl_->core;
}
interaction::internal::TemplateResult RuntimePlatformAccess::runTemplate(
    RuntimeComposition& owner, const interaction::internal::TemplateRequest& request) {
  if (std::this_thread::get_id() != owner.impl_->ownerThread || owner.impl_->sink.active) return {};
  auto& core = owner.impl_->core;
  if (core.state_ != RuntimeCompositionState::kReady || !core.runtime_) return {};
  return interaction::internal::FirstComponentSubmitter::runTemplate(*core.runtime_, request);
}
ShapeCommandReceipt RuntimePlatformAccess::createShape(RuntimeComposition& owner, const ShapeCreateRequest& request) {
  return static_cast<CanvasRuntimeFacade&>(owner.impl_->core.controlFacade()).createShape(request);
}
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
NearHubShapeBatchReceipt RuntimePlatformAccess::createNearHubShapeBatch(
    RuntimeComposition& owner, std::span<const ShapeCreateRequest> requests) {
  return static_cast<CanvasRuntimeFacade&>(owner.impl_->core.controlFacade()).createNearHubShapeBatch(requests);
}
#endif
FontImportResult RuntimePlatformAccess::importFont(
    RuntimeComposition& owner, std::vector<std::uint8_t> bytes,
    std::optional<foundation::ObjectId> fallback) {
  if (std::this_thread::get_id() != owner.impl_->ownerThread ||
      owner.impl_->core.state() != RuntimeCompositionState::kReady) return {FontImportError::kBusy};
  return static_cast<CanvasRuntimeFacade&>(owner.impl_->core.controlFacade())
      .importFont(std::move(bytes), fallback);
}
void RuntimePlatformAccess::configureManagedFonts(RuntimeComposition& owner) {
  owner.impl_->core.configureManagedFonts();
}
std::vector<ManagedFontInfo> RuntimePlatformAccess::listManagedFonts(RuntimeComposition& owner) {
  return owner.impl_->core.listManagedFonts();
}
ManagedFontPlan RuntimePlatformAccess::planManagedFonts(
    RuntimeComposition& owner, std::optional<std::string_view> key) {
  return owner.impl_->core.planManagedFonts(key);
}
ManagedFontBinding RuntimePlatformAccess::bindManagedFont(
    RuntimeComposition& owner, foundation::ObjectId id, std::vector<std::uint8_t> bytes) {
  return owner.impl_->core.bindManagedFont(id, std::move(bytes));
}
bool RuntimePlatformAccess::configureMultiInk(RuntimeComposition& owner) noexcept {
  return owner.impl_->core.configureMultiContactPolicy(interaction::MultiContactPolicy::kMultiInk);
}
bool RuntimePlatformAccess::submitCompletedInk(RuntimeComposition& owner,
                                               const input::PlatformPointerBatch& batch) noexcept {
  if (std::this_thread::get_id() != owner.impl_->ownerThread || batch.samples.size() < 2 ||
      batch.sourceLost || batch.terminalCancel) return false;
  const auto& first = batch.samples.front();
  if (owner.impl_->core.platformKey(first.source, first.pointer)) return false;
  for (std::size_t i = 0; i < batch.samples.size(); ++i) {
    const auto& sample = batch.samples[i];
    const auto phase = i == 0 ? input::PointerPhase::kDown :
        i + 1 == batch.samples.size() ? input::PointerPhase::kUp : input::PointerPhase::kMove;
    if (sample.source != first.source || sample.pointer != first.pointer || sample.phase != phase ||
        sample.provenance == input::SampleProvenance::kPredicted ||
        (sample.capabilities.tool != input::PointerTool::kUnknown &&
         sample.capabilities.tool != input::PointerTool::kPen)) return false;
  }
  const bool accepted = owner.impl_->core.submit(batch, /*platformPresentedInk=*/true);
  if (accepted) owner.impl_->interactionStarted = true;
  return accepted;
}
bool RuntimePlatformAccess::firstFrameRequestActive(const RuntimeComposition& owner) noexcept {
  return std::this_thread::get_id() == owner.impl_->ownerThread && owner.impl_->core.firstFrameRequestActive();
}
bool RuntimePlatformAccess::setSessionFramePublication(RuntimeComposition& owner,
    interaction::internal::SessionFramePublication* publication) noexcept {
  if (std::this_thread::get_id() != owner.impl_->ownerThread || owner.impl_->sink.active ||
      (publication && publication->owner_ != &owner)) return false;
  return owner.impl_->core.setSessionFramePublication(publication);
}
bool RuntimePlatformAccess::setPreparedEncodedPublication(RuntimeComposition& owner,PreparedEncodedPublication callback)noexcept{if(std::this_thread::get_id()!=owner.impl_->ownerThread||owner.impl_->sink.active||owner.impl_->core.firstFrameRequestActive()||!owner.impl_->core.setSessionFramePublication(nullptr))return false;owner.impl_->sink.prepareEncoded=callback;return true;}
void RuntimePlatformAccess::suspendCpuPendingExecutor(RuntimeComposition& o)noexcept{o.impl_->core.suspendCpuPendingExecutor();}
void RuntimePlatformAccess::failCpuPendingExecutor(RuntimeComposition& o)noexcept{o.impl_->core.failCpuPendingExecutor();}
bool RuntimePlatformAccess::bindCpuPendingExecutor(RuntimeComposition& o,std::uint64_t e)noexcept{return o.impl_->core.bindCpuPendingExecutor(e);}
std::vector<std::uint8_t> RuntimePlatformAccess::takeCpuPendingRequest(RuntimeComposition& o)noexcept{return o.impl_->core.takeCpuPendingRequest();}
bool RuntimePlatformAccess::queueCpuPendingCompletion(RuntimeComposition& o,std::array<std::uint64_t,8> j,
    std::span<const std::uint8_t> b,bool ok,std::uint32_t continuationUs)noexcept{
  return o.impl_->core.queueCpuPendingCompletion(j,b,ok,continuationUs);
}
std::array<std::uint64_t,4> RuntimePlatformAccess::cpuWorkerBasis(RuntimeComposition& o)noexcept{return o.impl_->core.cpuWorkerBasis();}
interaction::PendingLocalValue RuntimePlatformAccess::pendingLocalValue(RuntimeComposition& o){return o.impl_->core.pendingLocalValue();}
interaction::CpuPendingEraseFacts RuntimePlatformAccess::cpuPendingFacts(RuntimeComposition& o)noexcept{return o.impl_->core.cpuPendingFacts();}
interaction::CpuPendingEraseStatus RuntimePlatformAccess::cpuPendingStatus(RuntimeComposition& o)noexcept{return o.impl_->core.cpuPendingStatus();}
std::optional<interaction::CpuPendingEraseTerminal> RuntimePlatformAccess::cpuPendingTerminal(RuntimeComposition& o,std::uint64_t serial)noexcept{return o.impl_->core.cpuPendingTerminal(serial);}
std::uint64_t RuntimePlatformAccess::reserveCpuWorkerGrant(RuntimeComposition& o,std::uint64_t e,std::size_t b)noexcept{return o.impl_->core.reserveCpuWorkerGrant(e,b);}
bool RuntimePlatformAccess::releaseCpuWorkerGrant(RuntimeComposition& o,std::uint64_t e,std::uint64_t t)noexcept{return o.impl_->core.releaseCpuWorkerGrant(e,t);}
std::size_t RuntimePlatformAccess::cpuWorkerGrantBytes(RuntimeComposition& o)noexcept{return o.impl_->core.cpuWorkerGrantBytes();}

RuntimeComposition::RuntimeComposition(std::uint64_t viewId) : impl_(std::make_unique<Impl>(viewId)) {}
bool RuntimePlatformAccess::configureDiagnosticCache(
    RuntimeComposition& owner, DiagnosticCacheProfile profile) noexcept {
  constexpr std::size_t mib = 1024U * 1024U;
  constexpr auto unbounded = render::kUnboundedCacheBytes;
  constexpr std::array limits{
      std::array<std::size_t, 3>{32 * mib, 96 * mib, 8 * mib},
      std::array<std::size_t, 3>{128 * mib, 256 * mib, 32 * mib},
      std::array<std::size_t, 3>{256 * mib, 512 * mib, 64 * mib},
      std::array<std::size_t, 3>{384 * mib, 768 * mib, 96 * mib},
      std::array<std::size_t, 3>{512 * mib, 1024 * mib, 128 * mib},
      std::array<std::size_t, 3>{768 * mib, 1536 * mib, 192 * mib},
      std::array<std::size_t, 3>{1024 * mib, 2048 * mib, 256 * mib},
      std::array<std::size_t, 3>{unbounded, unbounded, unbounded},
  };
  const auto index = static_cast<std::size_t>(profile);
  if (index >= limits.size()) return false;
  auto options = owner.impl_->core.renderCacheOptions();
  const auto [optional, shared, entry] = limits[index];
  options.maxBytes = optional;
  options.sharedMaxBytes = shared;
  options.maxEntryBytes = entry;
  return owner.impl_->core.configureDiagnosticCache(options);
}
DiagnosticCacheLimits RuntimePlatformAccess::readDiagnosticCacheLimits(
    const RuntimeComposition& owner) noexcept {
  const auto read = [](std::size_t bytes) -> std::optional<std::size_t> {
    if (bytes == render::kUnboundedCacheBytes) return std::nullopt;
    return bytes;
  };
  const auto& options = owner.impl_->core.renderCacheOptions();
  return {read(options.maxBytes), read(options.sharedMaxBytes), read(options.maxEntryBytes)};
}
std::pair<std::size_t, std::size_t> RuntimePlatformAccess::readDiagnosticCacheUsage(
    const RuntimeComposition& owner) noexcept {
  return owner.impl_->core.renderCacheUsage();
}
foundation::BoardColorMode RuntimePlatformAccess::readBoardColorMode(const RuntimeComposition& owner) noexcept {
  return owner.impl_->core.boardColorMode();
}
bool RuntimePlatformAccess::setBoardColorMode(RuntimeComposition& owner, foundation::BoardColorMode mode) noexcept {
  return owner.impl_->core.setBoardColorMode(mode);
}
std::uint32_t RuntimePlatformAccess::readInkPreviewHoldMs(const RuntimeComposition& owner) noexcept {
  return owner.impl_->core.inkPreviewHoldMs();
}
bool RuntimePlatformAccess::setInkPreviewHoldMs(RuntimeComposition& owner, std::uint32_t ms) noexcept {
  return owner.impl_->core.setInkPreviewHoldMs(ms);
}
std::optional<RgbaColor> RuntimePlatformAccess::readInkPreviewColor(
    const RuntimeComposition& owner) noexcept {
  return owner.impl_->core.inkPreviewColor();
}
bool RuntimePlatformAccess::setInkPreviewColor(
    RuntimeComposition& owner, std::optional<RgbaColor> color) noexcept {
  return owner.impl_->core.setInkPreviewColor(color);
}
RuntimeComposition::~RuntimeComposition() = default;
bool RuntimeComposition::open() noexcept { return impl_->core.open(); }
bool RuntimeComposition::openDocument(foundation::ObjectId id) noexcept {
  return impl_->core.openDocument(semantic::DocumentId{id});
}
std::optional<foundation::ObjectId> RuntimeComposition::documentId() const noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread ||
      impl_->core.readback().state == RuntimeCompositionState::kCreated ||
      impl_->core.readback().state == RuntimeCompositionState::kClosed) return std::nullopt;
  return impl_->core.documentId().value();
}
bool RuntimeComposition::setLocalOperationCallback(LocalOperationCallback callback, void* context) noexcept {
    return setLocalOperationCallbacks(callback, context, nullptr, nullptr, nullptr);
}
std::optional<semantic::CanonicalCommitStamp> RuntimeComposition::canonicalCommitFence() const noexcept {
  if (std::this_thread::get_id()!=impl_->ownerThread ||
      impl_->core.readback().state!=RuntimeCompositionState::kReady) return std::nullopt;
  return impl_->core.canonicalCommitFence();
}
bool RuntimeComposition::setLocalOperationCallbacks(LocalOperationCallback callback,
                                                    void* context,
                                                    LocalOperationPrepare prepare,
                                                    LocalOperationAbort abort,
                                                    LocalOperationStatus status) noexcept {
    if (std::this_thread::get_id() != impl_->ownerThread || impl_->sink.active ||
        impl_->core.readback().state != RuntimeCompositionState::kReady)
        return false;
    if (!impl_->core.setLocalOperationSink(callback ? &impl_->sink : nullptr))
        return false;
    if (!impl_->core.setSessionFramePublication(nullptr)) return false;
    impl_->sink.callback = callback;
    impl_->sink.context = callback ? context : nullptr;
    impl_->sink.prepare = callback ? prepare : nullptr;
    impl_->sink.abort = callback ? abort : nullptr;
    impl_->sink.readStatus = callback ? status : nullptr;
    return true;
}
semantic::ApplyResult RuntimeComposition::applyRemoteOperation(const semantic::Operation& operation) noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread || impl_->sink.active) return {};
  return impl_->core.applyExternalOperation(operation, semantic::ApplySource::kRemoteSync);
}
semantic::ApplyResult RuntimeComposition::applyReplayOperation(const semantic::Operation& operation) noexcept {
  if (std::this_thread::get_id()!=impl_->ownerThread || impl_->sink.active) return {};
  return impl_->core.applyExternalOperation(operation,semantic::ApplySource::kRestoreReplay);
}
DocumentSnapshotResult RuntimeComposition::captureDocumentSnapshot(const DocumentSnapshotRequest& request) noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread) {
    DocumentSnapshotResult result{}; result.status = DocumentSnapshotStatus::kWrongThread; return result;
  }
  if (impl_->sink.active) { DocumentSnapshotResult result{}; result.status = DocumentSnapshotStatus::kBusy; return result; }
  return impl_->core.captureDocumentSnapshot(request);
}
DocumentRestoreStatus RuntimeComposition::openDocumentFromSnapshot(const DocumentRestoreRequest& request) noexcept {
  bool prepared = false;
  return RuntimePlatformAccess::restoreSessionDocument(*this, request, nullptr, prepared);
}

DocumentRestoreStatus RuntimePlatformAccess::restoreSessionDocument(RuntimeComposition& owner,
    const DocumentRestoreRequest& request, EmbeddedFace lookup, bool& fontsPrepared) noexcept {
  fontsPrepared = false;
  if (std::this_thread::get_id() != owner.impl_->ownerThread) return DocumentRestoreStatus::kWrongThread;
  if (owner.impl_->sink.active || owner.impl_->facadeBorrowed || owner.impl_->core.readback().state != RuntimeCompositionState::kCreated)
    return DocumentRestoreStatus::kNotReady;
  if (request.expectedDocumentId.isZero() || request.resourceBinding == 0) return DocumentRestoreStatus::kInvalidSnapshot;
  try {
    constexpr auto capability = semantic::SnapshotCapability::kCurrent;
    auto decoded = semantic::SnapshotCodec::decode(request.bytes, capability);
    if (!decoded.ok() || (decoded.snapshot->schema_version != 3 && decoded.snapshot->schema_version != 4) || !decoded.snapshot->manifest_present ||
        decoded.snapshot->document_id.value() != request.expectedDocumentId ||
        decoded.snapshot->document_revision != request.documentRevision ||
        decoded.snapshot->recovery_frontier != request.recoveryFrontier ||
        decoded.snapshot->checkpoint_digest != request.checkpointDigest) return DocumentRestoreStatus::kInvalidSnapshot;
    semantic::SnapshotBootstrapper::CheckpointBinding binding{decoded.snapshot->document_id,
        request.documentRevision, request.recoveryFrontier, request.checkpointDigest};
    auto candidate = std::make_unique<RuntimeComposition::Impl>(owner.impl_->viewId);
    if (!candidate->core.openDocument(decoded.snapshot->document_id)) return DocumentRestoreStatus::kFailed;
    // Resolve the installed implicit faces in the disposable candidate. No
    // caller-supplied bytes or global font cache stand in for Session custody.
    const auto& snapshot = *decoded.snapshot;
    const bool managed = snapshot.design_state && !snapshot.design_state->ranges.empty() &&
        !snapshot.design_state->definitions.empty();
    if (managed) {
      auto& core = candidate->core;
      if (!lookup || !core.bindManifest(snapshot.manifest, request.resourceBinding))
        return DocumentRestoreStatus::kInvalidSnapshot;
      for (const auto& face : semantic::internal::managedFonts()) {
        if (!face.asset.empty() || face.entry.layout_version != 1) continue;
        const auto& entry = face.entry;
        const auto id = entry.resource_id.value;
        if (core.resources_.find(id) != &entry) return DocumentRestoreStatus::kInvalidSnapshot;
        const auto bytes = lookup(entry.content_hash);
        if (bytes.size() != entry.byte_length) return DocumentRestoreStatus::kInvalidSnapshot;
        auto data = std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(), bytes.end());
        if (!validateResourceBytes(entry, {0, data}) || !text::internal::inspectImportFont(*data))
          return DocumentRestoreStatus::kInvalidSnapshot;
        core.provider_->publishShared(id, std::move(data));
        if (face.defaultFace) core.runtime_->setManagedTextDefault(entry.resource_id);
      }
    }
    const auto outcome = candidate->core.restoreSnapshotBeforeSurface(*decoded.snapshot, binding, request.resourceBinding);
    if (outcome != DocumentRestoreStatus::kRestored) return outcome;
    candidate->initialResourcesBound = true;
    owner.impl_ = std::move(candidate);
    fontsPrepared = managed;
    return DocumentRestoreStatus::kRestored;
  } catch (...) { return DocumentRestoreStatus::kFailed; }
}
bool RuntimeComposition::bindSurface(std::uint32_t w, std::uint32_t h) noexcept {
  return impl_->core.bindSurface(w, h);
}
bool RuntimeComposition::registerSource(input::InputSourceId source) noexcept {
  return impl_->core.registerSource(source);
}
bool RuntimeComposition::unregisterSource(input::InputSourceId source, std::uint64_t sequence,
                                           std::uint64_t timestampNs) noexcept {
  return impl_->core.unregisterSource(source, sequence, timestampNs);
}
std::optional<input::PointerKey> RuntimeComposition::beginContact(
    const input::PlatformPointerBatch& batch) noexcept {
  return RuntimePlatformAccess::beginContact(*this, batch, false);
}
std::optional<input::PointerKey> RuntimePlatformAccess::beginContact(RuntimeComposition& owner,
    const input::PlatformPointerBatch& batch, bool platformPresentedInk) noexcept {
  if (batch.samples.size() != 1 || batch.sourceLost || batch.terminalCancel ||
      batch.samples.front().phase != input::PointerPhase::kDown) return std::nullopt;
  const auto& sample = batch.samples.front();
  if (owner.impl_->core.platformKey(sample.source, sample.pointer)) return std::nullopt;
  if (!owner.impl_->core.submit(batch, platformPresentedInk)) {
    // Ingress may have admitted Down before the tool rejected it. Retire the
    // exact generation so a failed begin cannot strand a live contact.
    if (const auto key = owner.impl_->core.platformKey(sample.source, sample.pointer))
      (void)owner.impl_->core.cancelPlatformPointer(*key, sample.sequence, sample.timestampNs);
    return std::nullopt;
  }
  const auto key = owner.impl_->core.platformKey(sample.source, sample.pointer);
  if (key) owner.impl_->interactionStarted = true;
  return key;
}
bool RuntimeComposition::submitContact(const input::PointerKey& key,
    const input::PlatformPointerBatch& batch) noexcept {
  return RuntimePlatformAccess::submitContact(*this, key, batch, false);
}
bool RuntimePlatformAccess::submitContact(RuntimeComposition& owner, const input::PointerKey& key,
    const input::PlatformPointerBatch& batch, bool platformPresentedInk) noexcept {
  if (!key.valid() || batch.samples.empty() || batch.sourceLost || batch.terminalCancel ||
      owner.impl_->core.platformKey(key.source, key.pointer) != key) return false;
  for (std::size_t i = 0; i < batch.samples.size(); ++i) {
    const auto& sample = batch.samples[i];
    if (sample.source != key.source || sample.pointer != key.pointer ||
        sample.phase == input::PointerPhase::kDown ||
        ((sample.phase == input::PointerPhase::kUp || sample.phase == input::PointerPhase::kCancel) &&
         i + 1 != batch.samples.size())) return false;
  }
  return owner.impl_->core.submit(batch, platformPresentedInk);
}
bool RuntimeComposition::cancelContact(const input::PointerKey& key, std::uint64_t sequence,
                                       std::uint64_t timestampNs) noexcept {
  return impl_->core.cancelPlatformPointer(key, sequence, timestampNs);
}
bool RuntimeComposition::ownerPump() noexcept { return impl_->core.ownerPump(); }
bool RuntimeComposition::bindInitialResourceManifest(const semantic::ResourceManifest& manifest,
                                                      std::uint64_t binding) noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread || impl_->initialResourcesBound || impl_->interactionStarted ||
      impl_->core.readback().state != RuntimeCompositionState::kReady ||
      impl_->core.canonicalCommitFence().ordinal.value() != 0 ||
      impl_->core.controlFacade().readTextEditor().phase != TextPhase::kClosed ||
      impl_->core.semanticObjectCount() != 0 || impl_->core.resources().manifest.manifest_revision != 0 ||
      !impl_->core.resources().manifest.entries.empty() || !impl_->core.resources().manifest.retired_entries.empty()) return false;
  if (!impl_->core.bindManifest(manifest, binding)) return false;
  impl_->initialResourcesBound = true;
  return true;
}
std::optional<ResourceBindingToken> RuntimeComposition::resourceToken(foundation::ObjectId id) const noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread ||
      impl_->core.readback().state != RuntimeCompositionState::kReady) return std::nullopt;
  return impl_->core.currentResourceToken(id);
}
bool RuntimeComposition::publishResourceBytes(const ResourceBindingToken& token,
                                               std::vector<std::uint8_t> bytes) noexcept {
  return impl_->core.publishResource(token, std::move(bytes));
}
std::optional<ResourcePortReceipt> RuntimeComposition::resourceReceipt(foundation::ObjectId id) const noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread ||
      impl_->core.readback().state != RuntimeCompositionState::kReady) return std::nullopt;
  return impl_->core.resourceReceipt(id);
}
std::optional<RuntimeSurfaceMetrics> RuntimeComposition::surfaceMetrics() const noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread) return std::nullopt;
  const auto s = impl_->core.surfaceSnapshot();
  return RuntimeSurfaceMetrics{s.viewId.value(), s.surfaceGeneration, s.metricsGeneration,
      s.logicalWidth, s.logicalHeight, s.width, s.height, s.devicePixelRatio,
      s.displayScale, s.available};
}
std::optional<ResourceBindingSnapshot> RuntimeComposition::resourceSnapshot() const noexcept {
    if (std::this_thread::get_id() != impl_->ownerThread ||
        impl_->core.readback().state != RuntimeCompositionState::kReady)
        return std::nullopt;
    try {
        return impl_->core.resources();
    } catch (...) {
        return std::nullopt;
    }
}
std::optional<std::vector<std::uint8_t>>
RuntimeComposition::readResourceBytes(const ResourceBindingToken& token) const noexcept {
    if (std::this_thread::get_id() != impl_->ownerThread ||
        impl_->core.readback().state != RuntimeCompositionState::kReady)
        return std::nullopt;
    return impl_->core.readResourceBytes(token);
}
std::optional<RuntimeHostObservation> RuntimeComposition::hostObservation() const noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread) return std::nullopt;
  const auto receipt = impl_->core.readback();
  const auto frame = impl_->core.lastSubmittedCanonicalFrame();
  return RuntimeHostObservation{static_cast<std::uint32_t>(receipt.state),
      static_cast<std::uint64_t>(impl_->core.semanticObjectCount()),
      frame ? frame->frameId.value() : 0U,
      static_cast<std::uint64_t>(receipt.lastOwnerControlCount), impl_->core.previewActive()};
}
bool RuntimeComposition::hoverSelectionAtViewPoint(float x, float y) noexcept {
  return impl_->core.hoverSelectionAtViewPoint(x, y);
}
bool RuntimeComposition::close() noexcept {
  if (std::this_thread::get_id() != impl_->ownerThread || impl_->sink.active) return false;
  const bool closed = impl_->core.close();
  if (closed) { (void)impl_->core.setLocalOperationSink(nullptr); impl_->sink.callback = nullptr; }
  return closed;
}
RuntimeFacade& RuntimeComposition::controlFacade() noexcept { impl_->facadeBorrowed = true; return impl_->core.controlFacade(); }
const RuntimeFacade& RuntimeComposition::controlFacade() const noexcept { impl_->facadeBorrowed = true; return impl_->core.controlFacade(); }

}  // namespace canvas::runtime
