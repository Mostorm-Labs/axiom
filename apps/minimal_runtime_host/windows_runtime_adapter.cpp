#include "canvas/platform/windows_runtime_adapter.hpp"

#include "canvas/input/platform_input_contract.hpp"
#include "canvas/ink/compact_geometry.hpp"
#include "canvas/runtime/runtime_composition.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "windows_d3d12_surface_provider.hpp"
#include "host_font_resources.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>
#include <utility>

namespace canvas::platform {
class WindowsRuntimeAdapter::Impl final {
 public:
  struct DelegatedStroke {
    input::PointerKey key;
    foundation::InkBrushConfig brush;
    float pixelsPerViewX;
    float pixelsPerViewY;
    float radiusScale;
    std::optional<UINT> newest;
    std::array<std::optional<UINT>, 4> previewed{};
    std::uint64_t beforeUp = 0;
    std::optional<std::uint64_t> committedGeneration;
  };

  Impl(runtime::RuntimeComposition& owner, HWND window) : core(runtime::RuntimePlatformAccess::core(owner)), hwnd(window) {}
  void clearDelegatedStroke() noexcept {
    if (delegatedStroke && delegatedStroke->newest &&
        !canonical->retireDelegatedInkPoints(*delegatedStroke->newest))
      (void)canonical->beginDelegatedInk();
    delegatedStroke.reset();
    delegatedAtPrepare.reset();
  }

  runtime::RuntimeCompositionCore& core;
  HWND hwnd;
  const std::thread::id thread = std::this_thread::get_id();
  minimal_runtime_host::WindowsD3D12SurfaceProvider* canonical = nullptr;
  minimal_runtime_host::WindowsD3D12SurfaceProvider* preview = nullptr;
  std::optional<DelegatedStroke> delegatedStroke;
  std::optional<std::pair<input::PointerKey, UINT>> delegatedAtPrepare;
  runtime::RuntimeFrameOpportunity frame{};
  std::uint64_t lastPresentedFrame = 0;
  std::uint64_t canonicalConfirmed = 0;
  std::uint64_t previewConfirmed = 0;
  bool bound = false;
  bool prepared = false;
  bool hostFontsLoaded = false;
};

WindowsRuntimeAdapter::WindowsRuntimeAdapter(runtime::RuntimeComposition& owner, void* hwnd)
    : impl_(std::make_unique<Impl>(owner, static_cast<HWND>(hwnd))) {}
WindowsRuntimeAdapter::~WindowsRuntimeAdapter() { (void)shutdown(); }
bool WindowsRuntimeAdapter::bind(std::uint32_t width, std::uint32_t height, float scale,
                                 bool transparentCanvas, bool delegatedInk, bool canonicalTopmost,
                                 bool previewInWindow) noexcept {
  if (std::this_thread::get_id() != impl_->thread || impl_->bound || !impl_->hwnd || !IsWindow(impl_->hwnd) || !width || !height ||
      !std::isfinite(scale) || scale <= 0) return false;
  try {
    auto canonical = std::make_unique<minimal_runtime_host::WindowsD3D12SurfaceProvider>(
        impl_->hwnd, true, transparentCanvas && delegatedInk, canonicalTopmost);
    auto* canonicalRaw = canonical.get();
    if (canonical->resize(width, height).code != render::BackendSubmissionCode::kAccepted ||
        !impl_->core.registerSurfaceProvider("windows-d3d12-canonical", std::move(canonical))) return false;
    auto preview = std::make_unique<minimal_runtime_host::WindowsD3D12SurfaceProvider>(impl_->hwnd, false);
    if (previewInWindow) preview->composePreviewAbove(*canonicalRaw);
    auto* previewRaw = preview.get();
    preview->setOverlayOffset(0, 0);
    if (preview->resize(width, height).code != render::BackendSubmissionCode::kAccepted ||
        !impl_->core.registerPreviewSurfaceProvider("windows-d3d12-preview", std::move(preview))) return false;
    if (!impl_->core.bindSurface({width / scale, height / scale, width, height, scale, scale}, transparentCanvas)) return false;
    if (!impl_->core.setPlatformPresentationDeferred(true)) return false;
    impl_->canonical = canonicalRaw;
    impl_->preview = previewRaw;
    impl_->bound = true;
    return true;
  } catch (const std::bad_alloc&) { return false; }
}
bool WindowsRuntimeAdapter::delegatedInkAvailable() const noexcept {
  return std::this_thread::get_id() == impl_->thread && impl_->bound &&
         impl_->canonical->delegatedInkAvailable();
}
void WindowsRuntimeAdapter::updateDelegatedInk(const input::PointerKey& key,
                                               const input::PlatformPointerBatch& batch) noexcept {
  if (!delegatedInkAvailable() || batch.samples.empty()) return;
  auto& active = impl_->delegatedStroke;
  const auto& first = batch.samples.front();
  const bool touch = first.capabilities.tool == input::PointerTool::kFinger;
  const bool startsTouch = touch && (!active || active->key != key) &&
                           batch.samples.back().phase == input::PointerPhase::kMove;
  if (first.phase == input::PointerPhase::kDown || startsTouch) {
    if ((active && !active->committedGeneration) || (touch && !impl_->core.platformPointerIsInk(key)) ||
        first.capabilities.tool == input::PointerTool::kEraser || first.capabilities.barrelButton) return;
    try {
      const auto& facade = impl_->core.controlFacade();
      const auto targets = facade.mountedCanvasTargets();
      if (targets.size() != 1) return;
      const auto controls = facade.readCanvasControlSnapshot(targets.front());
      const auto surface = impl_->core.surfaceSnapshot();
      if (!controls.targetAvailable || !controls.writable || controls.tool != runtime::CanvasToolKind::kInk ||
          !controls.brushConfig || controls.brushConfig->family == foundation::InkFamily::kLaser ||
          !surface.available || surface.logicalWidth <= 0 || surface.logicalHeight <= 0) return;
      impl_->clearDelegatedStroke();
      if (!impl_->canonical->beginDelegatedInk()) return;
      const auto pixelsX = surface.width / surface.logicalWidth;
      const auto pixelsY = surface.height / surface.logicalHeight;
      active = Impl::DelegatedStroke{key, *controls.brushConfig, pixelsX, pixelsY,
                                     pixelsX * controls.cameraScale};
    } catch (...) {
      return;
    }
  }
  if (!active || active->key != key || active->committedGeneration) return;
  if (batch.samples.back().phase == input::PointerPhase::kUp)
    active->beforeUp = impl_->core.readback().semanticGeneration;

  // The compositor can keep up to 128 points in its rolling trail.
  std::array<DCompositionInkTrailPoint, 128> points{};
  const auto count = (std::min)(points.size(), batch.samples.size());
  const auto begin = batch.samples.size() - count;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& sample = batch.samples[begin + i];
    const auto pressure = sample.capabilities.pressure && std::isfinite(sample.pressure)
        ? std::clamp(sample.pressure, 0.0F, 1.0F) : 0.5F;
    const auto radius = ink::compactRadius(active->brush, static_cast<std::uint16_t>(std::lround(pressure * 65535)));
    // Keep the comparison trail visible around the full Axiom brush preview.
    const auto visibleRadius = (std::max)(12.0F * active->pixelsPerViewX,
        static_cast<float>(radius) * active->radiusScale + 6.0F * active->pixelsPerViewX);
    points[i] = {sample.x * active->pixelsPerViewX, sample.y * active->pixelsPerViewY,
                 visibleRadius};
  }
  if (const auto generation = impl_->canonical->addDelegatedInkPoints({points.data(), count}))
    active->newest = generation;
  else
    impl_->clearDelegatedStroke();
}
void WindowsRuntimeAdapter::finishDelegatedInk(const input::PointerKey& key, bool cancelled) noexcept {
  if (std::this_thread::get_id() != impl_->thread) return;
  auto& active = impl_->delegatedStroke;
  if (!active || active->key != key) return;
  const auto generation = impl_->core.readback().semanticGeneration;
  if (cancelled || generation <= active->beforeUp)
    impl_->clearDelegatedStroke();
  else
    active->committedGeneration = generation;
}
bool WindowsRuntimeAdapter::resize(std::uint32_t width, std::uint32_t height, float scale) noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound || !width || !height || !std::isfinite(scale) || scale <= 0) return false;
  impl_->clearDelegatedStroke();
  impl_->prepared = false;
  return impl_->core.resizeSurface({width / scale, height / scale, width, height, scale, scale});
}
bool WindowsRuntimeAdapter::loseSurface() noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound) return false;
  impl_->clearDelegatedStroke();
  impl_->prepared = false;
  return impl_->core.loseSurface();
}
bool WindowsRuntimeAdapter::recoverSurface(std::uint32_t width, std::uint32_t height, float scale) noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound || !width || !height ||
      !std::isfinite(scale) || scale <= 0) return false;
  impl_->clearDelegatedStroke();
  impl_->prepared = false;
  return impl_->core.rebindSurface({width / scale, height / scale, width, height, scale, scale});
}
bool WindowsRuntimeAdapter::loadHostFonts(const wchar_t* cjkPath, const wchar_t* catalogRoot) noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound || impl_->hostFontsLoaded ||
      !cjkPath || !catalogRoot || impl_->core.semanticObjectCount() != 0) return false;
  try {
    impl_->hostFontsLoaded = minimal_runtime_host::bindHostTextFonts(impl_->core,
        std::filesystem::path(cjkPath), std::filesystem::path(catalogRoot));
    return impl_->hostFontsLoaded;
  } catch (...) { return false; }
}
bool WindowsRuntimeAdapter::prepareFrame(bool force) noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound || impl_->prepared) return false;
  impl_->frame = {};
  impl_->delegatedAtPrepare.reset();
  if (const auto& active = impl_->delegatedStroke; active && active->newest && !active->committedGeneration)
    impl_->delegatedAtPrepare.emplace(active->key, *active->newest);
  impl_->prepared = impl_->core.serviceFrameOpportunity(force, impl_->frame);
  return impl_->prepared;
}
WindowsFrameStatus WindowsRuntimeAdapter::frameStatus() const noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->prepared) return {};
  return {impl_->frame.needsPaint, impl_->frame.canonicalRequested, impl_->frame.previewRendered,
          impl_->frame.canonicalWork ? impl_->frame.canonicalWork->workId : 0U,
          impl_->frame.previewWork ? impl_->frame.previewWork->workId : 0U,
          static_cast<std::uint64_t>(impl_->frame.pendingCanonicalHandoff), true};
}
runtime::PlatformDiagnosticsSnapshot WindowsRuntimeAdapter::readPlatformDiagnostics() const noexcept {
  runtime::PlatformDiagnosticsSnapshot out{};
  if (std::this_thread::get_id() != impl_->thread) return out;
  const auto surface = impl_->core.surfaceSnapshot();
  out.canonicalSurfaceGeneration = surface.surfaceGeneration;
  out.previewSurfaceGeneration = impl_->core.previewSurfaceGeneration();
  out.width = surface.width;
  out.height = surface.height;
  out.devicePixelRatio = surface.devicePixelRatio;
  out.presentCount = impl_->core.canonicalPresentCount();
  out.surfaceAvailable = surface.available;
  out.canonicalSurfaceMode = surface.available &&
      impl_->core.canonicalBackend() == render::RenderTargetBackend::kD3D12
      ? runtime::SurfaceMode::kGpuDefault : runtime::SurfaceMode::kCpuReference;
  return out;
}
bool WindowsRuntimeAdapter::present() noexcept {
  if (std::this_thread::get_id() != impl_->thread || !impl_->bound || !impl_->prepared) return false;
  impl_->prepared = false;
  if (const auto& work = impl_->frame.canonicalWork; work && work->frame.frameId.value() != impl_->lastPresentedFrame) {
    const auto count = impl_->canonical->presentCount();
    if (count <= impl_->canonicalConfirmed) return false;
    if (!impl_->core.receivePlatformPresented({*work, render::PresentOutcome::kPresented,
                                                render::PresentEvidenceKind::kPlatformQualified, std::nullopt})) return false;
    impl_->canonicalConfirmed = count;
    impl_->lastPresentedFrame = work->frame.frameId.value();
    if (const auto& active = impl_->delegatedStroke; active && active->committedGeneration &&
        work->frame.sceneGeneration >= *active->committedGeneration)
      impl_->clearDelegatedStroke();
  }
  // Qualified exact canonical replacement may supersede the captured preview.
  // Retire that capture without inventing a preview receipt for replaced pixels.
  if (impl_->frame.previewWork && impl_->core.previewWorkState(*impl_->frame.previewWork) ==
      runtime::RuntimePreviewWorkState::kSuperseded) {
    (void)impl_->core.finishFrameOpportunity({impl_->frame.previewWork, true});
    return true;
  }
  const auto previewCount = impl_->preview->presentCount();
  if (impl_->frame.previewWork && previewCount <= impl_->previewConfirmed) return false;
  const bool accepted = impl_->core.finishFrameOpportunity({impl_->frame.previewWork, true});
  if (accepted && impl_->frame.previewWork) {
    impl_->previewConfirmed = previewCount;
    auto& active = impl_->delegatedStroke;
    if (active && impl_->delegatedAtPrepare && active->key == impl_->delegatedAtPrepare->first &&
        !active->committedGeneration) {
      const auto generation = impl_->delegatedAtPrepare->second;
      auto& history = active->previewed;
      if (history.front() != generation) {
        // Keep several recent previews under the tip. Retire older points
        // only after Axiom has shown newer geometry for the same stroke.
        if (history.back() && !impl_->canonical->retireDelegatedInkPoints(*history.back()))
          impl_->clearDelegatedStroke();
        else {
          std::move_backward(history.begin(), history.end() - 1, history.end());
          history.front() = generation;
        }
      }
    }
  }
  return accepted;
}
void WindowsRuntimeAdapter::reposition() noexcept { if (std::this_thread::get_id() == impl_->thread && impl_->preview) impl_->preview->reposition(); }
bool WindowsRuntimeAdapter::shutdown() noexcept {
  if (std::this_thread::get_id() != impl_->thread) return false;
  if (!impl_->bound) return true;
  impl_->clearDelegatedStroke();
  impl_->prepared = false;
  impl_->preview = nullptr;
  impl_->canonical = nullptr;
  impl_->bound = false;
  return impl_->core.state() != runtime::RuntimeCompositionState::kReady || impl_->core.loseSurface();
}
}  // namespace canvas::platform
