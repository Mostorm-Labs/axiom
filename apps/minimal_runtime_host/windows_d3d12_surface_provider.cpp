#include "windows_d3d12_surface_provider.hpp"


#if defined(_WIN32) && defined(CANVAS_RENDER_HAS_SKIA)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <commctrl.h>
#include <wrl/client.h>
#include "include/core/SkColorSpace.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSurface.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#include "include/gpu/ganesh/d3d/GrD3DTypes.h"
#include <array>
#include <cstdio>
#include <limits>

using Microsoft::WRL::ComPtr;

namespace canvas::minimal_runtime_host {
namespace {
constexpr wchar_t kOverlayClass[] = L"AxiomD3D12PreviewOverlay";
LRESULT CALLBACK overlayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(window, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    return TRUE;
  }
  if (message == WM_NCHITTEST) return HTTRANSPARENT;
  if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE ||
      message == WM_POINTERUP || message == WM_POINTERCAPTURECHANGED) {
    const auto owner = reinterpret_cast<HWND>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (owner != nullptr && IsWindow(owner)) {
      // WM_POINTER carries a pointer id, not a client-coordinate payload.
      // The owner resolves screen position from GetPointerInfo. Windows owns
      // capture per pointer; Win32 SetCapture is mouse-global and would merge
      // otherwise independent touch contacts.
      SendMessageW(owner, message, wParam, lParam);
      return 0;
    }
  }
  if (message == WM_TOUCH) {
    const auto owner = reinterpret_cast<HWND>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (owner != nullptr && IsWindow(owner)) {
      SendMessageW(owner, message, wParam, lParam);
      return 0;
    }
  }
  if (message == WM_LBUTTONDOWN || message == WM_MOUSEMOVE ||
      message == WM_LBUTTONUP) {
    const auto owner = reinterpret_cast<HWND>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (owner != nullptr && IsWindow(owner)) {
      POINT point{static_cast<short>(LOWORD(lParam)),
                  static_cast<short>(HIWORD(lParam))};
      MapWindowPoints(window, owner, &point, 1U);
      const auto ownerPosition = MAKELPARAM(point.x, point.y);
      SendMessageW(owner, message, wParam, ownerPosition);
      return 0;
    }
  }
  return DefWindowProcW(window, message, wParam, lParam);
}
bool registerOverlayClass(HINSTANCE instance) noexcept {
  WNDCLASSW klass{};
  klass.hInstance = instance;
  klass.lpfnWndProc = overlayProc;
  klass.lpszClassName = kOverlayClass;
  return RegisterClassW(&klass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}
// Completion tickets retain this context, independently of HWND/provider
// lifetime. Polling never draws, presents, waits, or calls the Runtime.
class D3D12Completion final : public canvas::render::GpuCompletionService {
 public:
  D3D12Completion(sk_sp<GrDirectContext> context, ComPtr<ID3D12Device> device)
      : context_(std::move(context)), device_(std::move(device)) {}
  ~D3D12Completion() override {
    state_->abandoned.store(true, std::memory_order_release);
    if (context_) context_->releaseResourcesAndAbandonContext();
  }
  void service() noexcept override {
    if (!context_ || state_->abandoned.load(std::memory_order_acquire)) return;
    if (device_ && FAILED(device_->GetDeviceRemovedReason())) {
      state_->physicalLost.store(true, std::memory_order_release);
      state_->abandoned.store(true, std::memory_order_release);
      context_->abandonContext();
      return;
    }
    if (context_->abandoned()) {
      state_->abandoned.store(true, std::memory_order_release);
      return;
    }
    context_->checkAsyncWorkCompletion();
  }
  void retire() noexcept {
    // The provider still owns all DXGI resources here. Finish already-complete
    // callbacks, then abandon the old context before releasing those resources.
    if (!state_->abandoned.load(std::memory_order_acquire)) service();
    state_->abandoned.store(true, std::memory_order_release);
    if (context_) context_->releaseResourcesAndAbandonContext();
  }
  std::shared_ptr<const canvas::render::GpuCompletionState> state() const noexcept override {
    return state_;
  }
 private:
  sk_sp<GrDirectContext> context_;
  ComPtr<ID3D12Device> device_;
  std::shared_ptr<canvas::render::GpuCompletionState> state_ =
      std::make_shared<canvas::render::GpuCompletionState>();
};
}  // namespace

struct WindowsD3D12SurfaceProvider::Impl final {
  ComPtr<IDXGIAdapter1> adapter;
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<IDXGISwapChain3> swapChain;
  ComPtr<IDCompositionDevice> composition;
  ComPtr<IDCompositionTarget> target;
  ComPtr<IDCompositionVisual> visual;
  ComPtr<IDCompositionVisual> previewParent;
  ComPtr<IDCompositionVisual> delegatedInkVisual;
  ComPtr<IDCompositionDelegatedInkTrail> delegatedInk;
  bool delegatedInkProbed = false;
  sk_sp<GrDirectContext> context;
  std::shared_ptr<D3D12Completion> completion;
  std::array<ComPtr<ID3D12Resource>, 3> buffers;
  std::array<sk_sp<SkSurface>, 3> surfaces;
  ComPtr<ID3D12Fence> fence;
  HANDLE fenceEvent = nullptr;
  std::uint64_t fenceValue = 0;
  std::array<std::uint64_t, 3> bufferFenceValues{};
  std::uint32_t currentBufferIndex = 0;

  void detachPreview() noexcept {
    if (previewParent && visual) {
      (void)previewParent->RemoveVisual(visual.Get());
      (void)composition->Commit();
    }
    previewParent.Reset();
  }

  void detachDelegatedInk() noexcept {
    if (visual && delegatedInkVisual) (void)visual->RemoveVisual(delegatedInkVisual.Get());
    delegatedInkVisual.Reset();
    delegatedInk.Reset();
    delegatedInkProbed = false;
  }
};

WindowsD3D12SurfaceProvider::WindowsD3D12SurfaceProvider(
    HWND owner, bool attachToOwner, bool delegatedInk, bool topmostTarget, SIZE presentationSize) noexcept
    : impl_(std::make_unique<Impl>()), owner_(owner), presentationSize_(presentationSize),
      delegatedInkRequested_(attachToOwner && delegatedInk), attachToOwner_(attachToOwner),
      topmostTarget_(topmostTarget) {}
WindowsD3D12SurfaceProvider::~WindowsD3D12SurfaceProvider() {
  destroyGpuSurface();
  destroyOverlay();
  if (impl_ && impl_->fenceEvent != nullptr) {
    CloseHandle(impl_->fenceEvent);
    impl_->fenceEvent = nullptr;
  }
}
bool WindowsD3D12SurfaceProvider::delegatedInkAvailable() const noexcept {
  return impl_->delegatedInk.Get() != nullptr;
}
bool WindowsD3D12SurfaceProvider::beginDelegatedInk() noexcept {
  constexpr D2D1_COLOR_F blue{0.0F, 0.6F, 1.0F, 0.75F};
  return impl_->delegatedInk && SUCCEEDED(impl_->delegatedInk->StartNewTrail(blue));
}
std::optional<UINT> WindowsD3D12SurfaceProvider::addDelegatedInkPoints(
    std::span<const DCompositionInkTrailPoint> points) noexcept {
  UINT generation = 0;
  if (impl_->delegatedInk && !points.empty() &&
      SUCCEEDED(impl_->delegatedInk->AddTrailPoints(points.data(), static_cast<UINT>(points.size()), &generation)))
    return generation;
  return std::nullopt;
}
bool WindowsD3D12SurfaceProvider::retireDelegatedInkPoints(UINT generation) noexcept {
  return impl_->delegatedInk && SUCCEEDED(impl_->delegatedInk->RemoveTrailPoints(generation));
}
canvas::render::RenderTargetInfo WindowsD3D12SurfaceProvider::describe() const noexcept {
  return {"gpu-d3d12", canvas::render::RenderTargetKind::kGpuWindow,
          canvas::render::RenderTargetBackend::kD3D12,
          canvas::render::RenderTargetFormat::kBgra8888,
          {static_cast<float>(width_), static_cast<float>(height_), width_, height_, 1.0F, 1.0F},
          {true, false, false, false, true, true}};
}
canvas::render::SkiaSurfaceAcquireResult WindowsD3D12SurfaceProvider::acquire() noexcept {
  if (lost_ || !impl_ || !impl_->swapChain || !impl_->context) {
    return canvas::render::SkiaSurfaceAcquireResult::rejected(
        canvas::render::SkiaSurfaceAcquireCode::kLost, "Windows D3D12 surface unavailable");
  }
  const auto index = impl_->swapChain->GetCurrentBackBufferIndex();
  if (index >= impl_->surfaces.size() || !impl_->surfaces[index]) {
    return canvas::render::SkiaSurfaceAcquireResult::rejected(
        canvas::render::SkiaSurfaceAcquireCode::kUnavailable, "D3D12 back buffer unavailable");
  }
  // Flip-model composition can hand back a buffer that is still being
  // consumed by DWM.  Never wait on the UI/message thread for that buffer:
  // after a snap-guide or connector commit this path can be reached from the
  // render timer, and a fence wait here makes the whole canvas appear frozen.
  // The owner retries the dirty canonical frame on the next render tick.
  const auto ready = impl_->bufferFenceValues[index];
  if (ready != 0U && impl_->fence && impl_->fenceEvent &&
      impl_->fence->GetCompletedValue() < ready) {
    if (!attachToOwner_) {
      return canvas::render::SkiaSurfaceAcquireResult::rejected(
          canvas::render::SkiaSurfaceAcquireCode::kUnavailable,
          "D3D12 backbuffer busy");
    }
    // The owner surface must eventually acquire this buffer to advance the
    // flip-model swapchain. Wait only a single short render slice; the caller
    // is the render tick (never the pointer callback), and a timeout remains
    // retryable instead of freezing the window for seconds.
    if (SUCCEEDED(impl_->fence->SetEventOnCompletion(ready, impl_->fenceEvent))) {
      (void)WaitForSingleObject(impl_->fenceEvent, 8);
    }
    if (impl_->fence->GetCompletedValue() < ready) {
      return canvas::render::SkiaSurfaceAcquireResult::rejected(
          canvas::render::SkiaSurfaceAcquireCode::kUnavailable,
          "D3D12 backbuffer busy");
    }
  }
  impl_->currentBufferIndex = index;
  return canvas::render::SkiaSurfaceAcquireResult::acquired(
      {impl_->surfaces[index].get(), generation()});
}
void WindowsD3D12SurfaceProvider::release() noexcept {}
std::shared_ptr<canvas::render::GpuCompletionService>
WindowsD3D12SurfaceProvider::gpuCompletionService() const noexcept {
  return impl_ ? impl_->completion : nullptr;
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::lose() noexcept {
  lost_ = true;
  setOverlayVisible(false);
  return canvas::render::BackendSubmissionResult::accepted();
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::present() noexcept {
  if (lost_ || !impl_ || !impl_->swapChain || !impl_->context) {
    return canvas::render::BackendSubmissionResult::rejected("D3D12 surface unavailable");
  }
  const auto index = impl_->swapChain->GetCurrentBackBufferIndex();
  if (index >= impl_->surfaces.size() || !impl_->surfaces[index]) {
    return canvas::render::BackendSubmissionResult::rejected("D3D12 back buffer unavailable");
  }
  impl_->context->flush(impl_->surfaces[index].get(),
                        SkSurfaces::BackendSurfaceAccess::kPresent,
                        GrFlushInfo{});
  impl_->context->submit(GrSyncCpu::kNo);
  // Preview is transient and must not block input processing on a display
  // refresh interval. Canonical presentation has its own qualified handoff;
  // this surface only publishes the latest preview frame.
  const auto presentHr = impl_->swapChain->Present(0, 0);
  if (presentHr == DXGI_ERROR_WAS_STILL_DRAWING || presentHr == DXGI_STATUS_OCCLUDED) {
    return canvas::render::BackendSubmissionResult::retry(
        "D3D12 present temporarily unavailable");
  }
  if (FAILED(presentHr)) {
    std::fprintf(stderr, "[d3d12] present failed owner=%d gen=%llu index=%u hr=0x%08lx\\n",
                 attachToOwner_ ? 1 : 0,
                 static_cast<unsigned long long>(generation()), index,
                 static_cast<unsigned long>(presentHr));
    lost_ = true;
    return canvas::render::BackendSubmissionResult::rejected("D3D12 present failed");
  }
  const auto fence = ++impl_->fenceValue;
  if (impl_->queue && impl_->fence && SUCCEEDED(impl_->queue->Signal(impl_->fence.Get(), fence))) {
    impl_->bufferFenceValues[index] = fence;
  }
  presents_.fetch_add(1U, std::memory_order_release);
  return canvas::render::BackendSubmissionResult::accepted();
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::resize(
    std::uint32_t width, std::uint32_t height) noexcept {
  if (width == 0U || height == 0U || width > 16384U || height > 16384U) {
    return canvas::render::BackendSubmissionResult::rejected("invalid D3D12 surface size");
  }
  if (width_ == width && height_ == height && impl_->swapChain && !lost_) {
    repositionOverlay();
    return canvas::render::BackendSubmissionResult::accepted();
  }
  std::fprintf(stderr, "[d3d12] resize owner=%d old=%ux%u new=%ux%u gen=%llu\\n",
               attachToOwner_ ? 1 : 0, width_, height_, width, height,
               static_cast<unsigned long long>(generation()));
  if (!attachToOwner_) {
    visible_.store(false, std::memory_order_release);
    if (overlay_) ShowWindow(overlay_, SW_HIDE);
  }
  width_ = width;
  height_ = height;
  // Ganesh wraps each DXGI backbuffer in a GrD3DTextureResource.  ResizeBuffers
  // invalidates those resources in place, while Skia may still release the
  // wrappers on a later present.  A resize therefore has to be a full provider
  // lifecycle transition: fence the queue, detach the visual, release every
  // wrapped surface/context, then create a new swap chain and wrappers.
  destroyGpuSurface();
  if (!attachToOwner_) destroyOverlay();
  if (!createGpuSurface()) {
    std::fprintf(stderr, "[d3d12] resize failed owner=%d new=%ux%u\\n",
                 attachToOwner_ ? 1 : 0, width, height);
    return canvas::render::BackendSubmissionResult::rejected("D3D12 surface creation failed");
  }
  const auto nextGeneration = generation_.fetch_add(1U, std::memory_order_acq_rel) + 1U;
  if (nextGeneration == 0U) generation_.store(1U, std::memory_order_release);
  lost_ = false;
  repositionOverlay();
  std::fprintf(stderr, "[d3d12] resize ready owner=%d gen=%llu\\n", attachToOwner_ ? 1 : 0,
               static_cast<unsigned long long>(generation()));
  return canvas::render::BackendSubmissionResult::accepted();
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::readbackRgba(
    std::span<std::uint8_t>) noexcept {
  return canvas::render::BackendSubmissionResult::rejected("GPU provider has no readback");
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::advanceGeneration() noexcept {
  if (generation() == std::numeric_limits<std::uint64_t>::max()) {
    return canvas::render::BackendSubmissionResult::rejected("D3D12 generation exhausted");
  }
  generation_.fetch_add(1U, std::memory_order_acq_rel);
  lost_ = false;
  return canvas::render::BackendSubmissionResult::accepted();
}
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::activateBinding() noexcept {
  if (!ensureOverlay()) return canvas::render::BackendSubmissionResult::rejected("D3D12 visual activation failed");
  return canvas::render::BackendSubmissionResult::accepted();
}
void WindowsD3D12SurfaceProvider::deactivateBinding() noexcept {
  setOverlayVisible(false);
  impl_->detachDelegatedInk();
  impl_->detachPreview();
  if (impl_->visual) (void)impl_->visual->SetContent(nullptr);
  if (impl_->target) (void)impl_->target->SetRoot(nullptr);
  if (impl_->composition) (void)impl_->composition->Commit();
  impl_->visual.Reset();
  impl_->target.Reset();
  impl_->composition.Reset();
}
void WindowsD3D12SurfaceProvider::setOverlayVisible(bool visible) noexcept {
  const bool wasVisible = visible_.exchange(visible, std::memory_order_acq_rel);
  if (impl_->previewParent) {
    if (wasVisible != visible) {
      if (visible) (void)impl_->visual->SetClip(static_cast<IDCompositionClip*>(nullptr));
      else (void)impl_->visual->SetClip(D2D_RECT_F{});
      (void)impl_->composition->Commit();
    }
    return;
  }
  if (attachToOwner_) {
    // The canonical provider is attached directly to the owner HWND.  It is
    // always part of the document presentation; only the transient Arc
    // provider is allowed to hide/show its popup surface.
    return;
  }
  if (!overlay_) return;
  if (visible) repositionOverlay();
  if (impl_ && impl_->visual && impl_->composition) {
    // Keep the visual content stable across pointer-up/pointer-down cycles.
    // Detaching and reattaching a D3D12 swap chain while the compositor is
    // presenting can fault in D3D12Core on some Windows 10 drivers. Visibility
    // is controlled by the popup HWND below; the next present updates content.
    if (visible && impl_->swapChain) (void)impl_->visual->SetContent(impl_->swapChain.Get());
  }
  // Keep visibility changes on the stable HWND path. DirectComposition
  // visual-property animation is not required for lifecycle hiding and can
  // invalidate the visual on older Windows composition implementations.
  if (!visible) ShowWindow(overlay_, SW_HIDE);
  // ShowWindow changes the HWND visibility, while the pixels are owned by a
  // DirectComposition visual. Commit the visibility transition immediately so
  // the last Arc frame cannot remain in the compositor until the next input
  // or present tick.
  // Avoid a second composition commit on the pointer-up path. The HWND
  // visibility change is sufficient and is less prone to racing Present(0,0).
}
void WindowsD3D12SurfaceProvider::suspendForResize() noexcept {
  if (!attachToOwner_ || !impl_ || !impl_->visual || !impl_->composition) return;
  (void)impl_->visual->SetContent(nullptr);
  (void)impl_->composition->Commit();
}
void WindowsD3D12SurfaceProvider::reposition() noexcept { repositionOverlay(); }
bool WindowsD3D12SurfaceProvider::createGpuSurface() noexcept {
  ComPtr<IDXGIFactory6> factory;
  const auto factoryHr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
  if (FAILED(factoryHr)) {
    std::fprintf(stderr, "[d3d12] CreateDXGIFactory2 failed hr=0x%08lx\\n",
                 static_cast<unsigned long>(factoryHr));
    return false;
  }
  for (UINT i = 0;; ++i) {
    ComPtr<IDXGIAdapter1> candidate;
    if (factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                             IID_PPV_ARGS(&candidate)) == DXGI_ERROR_NOT_FOUND) break;
    DXGI_ADAPTER_DESC1 desc{};
    candidate->GetDesc1(&desc);
    if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;
    if (SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_11_0,
                                    IID_PPV_ARGS(&impl_->device)))) {
      impl_->adapter = candidate;
      break;
    }
  }
  if (!impl_->adapter || !impl_->device) {
    std::fprintf(stderr, "[d3d12] no hardware adapter\\n");
    return false;
  }
  D3D12_COMMAND_QUEUE_DESC queueDesc{};
  queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  if (FAILED(impl_->device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&impl_->queue)))) return false;
  if (FAILED(impl_->device->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                        IID_PPV_ARGS(&impl_->fence)))) return false;
  if (impl_->fenceEvent == nullptr) {
    impl_->fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (impl_->fenceEvent == nullptr) return false;
  }
  impl_->bufferFenceValues.fill(0U);
  GrD3DBackendContext backend;
  backend.fAdapter.retain(impl_->adapter.Get());
  backend.fDevice.retain(impl_->device.Get());
  backend.fQueue.retain(impl_->queue.Get());
  impl_->context = GrDirectContexts::MakeD3D(backend);
  if (!impl_->context) return false;
  try { impl_->completion = std::make_shared<D3D12Completion>(impl_->context, impl_->device); }
  catch (const std::bad_alloc&) { return false; }
  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = width_; desc.Height = height_; desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.BufferCount = static_cast<UINT>(impl_->buffers.size());
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  // CreateSwapChainForComposition is a DirectComposition swap-chain API.  Its
  // contract requires the sequential flip model; FLIP_DISCARD is supported by
  // Skia's HWND viewer path, but is not a valid/stable choice for a composition
  // visual on the Windows drivers used by the playground.  In particular,
  // maximize/restore can expose an uninitialised (black) frame when the
  // composition visual is rebound to a discard swap chain.  Keep the
  // composition path on the documented sequential model and rely on the
  // per-backbuffer fence below to prevent reuse while DWM is consuming it.
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.SampleDesc.Count = 1;
  desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
  ComPtr<IDXGISwapChain1> swap;
  const auto swapHr = factory->CreateSwapChainForComposition(impl_->queue.Get(), &desc,
                                                              nullptr, &swap);
  if (FAILED(swapHr)) {
    std::fprintf(stderr, "[d3d12] CreateSwapChainForComposition failed hr=0x%08lx\\n",
                 static_cast<unsigned long>(swapHr));
    return false;
  }
  const auto swap3Hr = swap.As(&impl_->swapChain);
  if (FAILED(swap3Hr)) {
    std::fprintf(stderr, "[d3d12] swapchain QI failed hr=0x%08lx\\n",
                 static_cast<unsigned long>(swap3Hr));
    return false;
  }
  for (UINT i = 0; i < impl_->buffers.size(); ++i) {
    const auto bufferHr = impl_->swapChain->GetBuffer(i, IID_PPV_ARGS(&impl_->buffers[i]));
    if (FAILED(bufferHr)) {
      std::fprintf(stderr, "[d3d12] GetBuffer index=%u failed hr=0x%08lx\\n", i,
                   static_cast<unsigned long>(bufferHr));
      return false;
    }
    GrD3DTextureResourceInfo resourceInfo(
        impl_->buffers[i].Get(), nullptr, D3D12_RESOURCE_STATE_PRESENT,
        DXGI_FORMAT_B8G8R8A8_UNORM, 1U, 1U,
        DXGI_STANDARD_MULTISAMPLE_QUALITY_PATTERN);
    const auto target = GrBackendRenderTargets::MakeD3D(
        static_cast<int>(width_), static_cast<int>(height_), resourceInfo);
    impl_->surfaces[i] = SkSurfaces::WrapBackendRenderTarget(
        impl_->context.get(), target, kTopLeft_GrSurfaceOrigin,
        kBGRA_8888_SkColorType, SkColorSpace::MakeSRGB(), nullptr);
    if (!impl_->surfaces[i]) {
      std::fprintf(stderr, "[d3d12] WrapBackendRenderTarget index=%u failed\\n", i);
      return false;
    }
  }
  return true;
}
SIZE WindowsD3D12SurfaceProvider::presentationSize() const noexcept {
  if (presentationSize_.cx > 0 && presentationSize_.cy > 0) return presentationSize_;
  return {static_cast<LONG>(width_), static_cast<LONG>(height_)};
}

bool WindowsD3D12SurfaceProvider::applyPresentationScale() noexcept {
  if (presentationSize_.cx <= 0 || presentationSize_.cy <= 0) return true;
  D2D_MATRIX_3X2_F transform{};
  transform._11 = static_cast<float>(presentationSize_.cx) / static_cast<float>(width_);
  transform._22 = static_cast<float>(presentationSize_.cy) / static_cast<float>(height_);
  return SUCCEEDED(impl_->visual->SetTransform(transform)) &&
         SUCCEEDED(impl_->visual->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR));
}

bool WindowsD3D12SurfaceProvider::ensureOverlay() noexcept {
  if (attachToOwner_) {
    if (!owner_ || !impl_->swapChain) return false;
    if (!impl_->composition && delegatedInkRequested_) {
      ComPtr<IDCompositionDevice> candidate;
      ComPtr<IDCompositionInkTrailDevice> inkDevice;
      if (SUCCEEDED(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&candidate))) &&
          SUCCEEDED(candidate.As(&inkDevice)))
        impl_->composition = std::move(candidate);
    }
    if (!impl_->composition &&
        FAILED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&impl_->composition)))) {
      return false;
    }
    if (!impl_->target) {
      if (FAILED(impl_->composition->CreateTargetForHwnd(owner_, topmostTarget_ ? TRUE : FALSE,
                                                          &impl_->target)) ||
          FAILED(impl_->composition->CreateVisual(&impl_->visual)) ||
          FAILED(impl_->visual->SetContent(impl_->swapChain.Get())) ||
          FAILED(impl_->target->SetRoot(impl_->visual.Get()))) {
        return false;
      }
    } else {
      (void)impl_->visual->SetContent(impl_->swapChain.Get());
    }
    // Minimal Host has no toolbar band. Keep the owner-attached canonical
    // visual in the same client-space origin as the preview popup.
    (void)impl_->visual->SetOffsetX(static_cast<float>(overlayOffsetX_));
    (void)impl_->visual->SetOffsetY(static_cast<float>(overlayOffsetY_));
    if (!applyPresentationScale() || FAILED(impl_->composition->Commit())) return false;
    if (delegatedInkRequested_ && !impl_->delegatedInkProbed) {
      impl_->delegatedInkProbed = true;
      // A swap-chain trail needs its own visual in the composition tree.
      ComPtr<IDCompositionInkTrailDevice> device;
      ComPtr<IDCompositionDelegatedInkTrail> trail;
      ComPtr<IDCompositionVisual> inkVisual;
      if (SUCCEEDED(impl_->composition.As(&device)) &&
          SUCCEEDED(device->CreateDelegatedInkTrailForSwapChain(impl_->swapChain.Get(), &trail)) &&
          trail &&
          SUCCEEDED(impl_->composition->CreateVisual(&inkVisual)) &&
          SUCCEEDED(inkVisual->SetContent(trail.Get())) &&
          SUCCEEDED(impl_->visual->AddVisual(inkVisual.Get(), TRUE, nullptr))) {
        if (SUCCEEDED(impl_->composition->Commit())) {
          impl_->delegatedInkVisual = std::move(inkVisual);
          impl_->delegatedInk = std::move(trail);
        } else {
          (void)impl_->visual->RemoveVisual(inkVisual.Get());
        }
      }
    }
    return true;
  }
  if (previewBase_) {
    auto& base = *previewBase_->impl_;
    if (!impl_->swapChain || (!base.visual && !previewBase_->ensureOverlay())) return false;
    if (impl_->previewParent != base.visual) {
      impl_->detachPreview();
      impl_->visual.Reset();
      impl_->composition = base.composition;
      if (FAILED(impl_->composition->CreateVisual(&impl_->visual)) ||
          FAILED(base.visual->AddVisual(impl_->visual.Get(), TRUE, nullptr))) return false;
      impl_->previewParent = base.visual;
    }
    // Keep the Axiom preview above the document and below the Windows Ink
    // topmost target, in the same HWND instead of the separate preview popup.
    const auto clip = overlayVisible() ? impl_->visual->SetClip(static_cast<IDCompositionClip*>(nullptr))
                                       : impl_->visual->SetClip(D2D_RECT_F{});
    return SUCCEEDED(clip) && SUCCEEDED(impl_->visual->SetContent(impl_->swapChain.Get())) &&
           SUCCEEDED(impl_->composition->Commit());
  }
  if (overlay_ && impl_->composition) {
    return impl_->visual && impl_->swapChain &&
           SUCCEEDED(impl_->visual->SetContent(impl_->swapChain.Get())) &&
           applyPresentationScale() && SUCCEEDED(impl_->composition->Commit());
  }
  if (!owner_) return false;
  const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner_, GWLP_HINSTANCE));
  if (!registerOverlayClass(instance)) return false;
  // This HWND is a display-only DirectComposition target. Layered alpha
  // transparency is required here because HTTRANSPARENT/WS_EX_TRANSPARENT
  // alone do not keep a visible popup out of Windows touch hit testing when a
  // second contact lands. The owner HWND remains the actual input target.
  const auto extent = presentationSize();
  overlay_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                             WS_EX_LAYERED | WS_EX_TRANSPARENT,
                             kOverlayClass, L"Axiom D3D12 Arc Preview", WS_POPUP,
                             0, 0, extent.cx, extent.cy, owner_, nullptr, instance, owner_);
  if (!overlay_) return false;
  // HTTRANSPARENT does not exclude a popup from Windows touch hit testing.
  // Initialize layered alpha while keeping the window enabled so a click landing
  // during maximize/restore is not interpreted as an interaction with a
  // disabled window (which produces the Windows "ding" and drops the mouse
  // down). HTTRANSPARENT/MA_NOACTIVATE and the explicit forwarding handlers
  // keep the owner HWND as the real input target without disabling this HWND.
  // Do not register it as a touch or pointer target: concurrent contacts
  // must continue to arrive at the owner HWND.
  if (!SetLayeredWindowAttributes(overlay_, 0, 255, LWA_ALPHA)) return false;
  if (FAILED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&impl_->composition)))) return false;
  if (FAILED(impl_->composition->CreateTargetForHwnd(overlay_, TRUE, &impl_->target)) ||
      FAILED(impl_->composition->CreateVisual(&impl_->visual)) ||
      FAILED(impl_->visual->SetContent(impl_->swapChain.Get())) ||
      FAILED(impl_->target->SetRoot(impl_->visual.Get())) || !applyPresentationScale() ||
      FAILED(impl_->composition->Commit())) return false;
  // The popup is created during activation, after resize's placement pass.
  // Its client origin must match the owner-attached canonical visual before
  // its first preview can become visible.
  repositionOverlay();
  if (!SetWindowSubclass(owner_, previewOwnerProc, reinterpret_cast<UINT_PTR>(this), 0)) {
    destroyOverlay();
    return false;
  }
  mirrorOwnerWindowRegion();
  return true;
}
void WindowsD3D12SurfaceProvider::destroyGpuSurface() noexcept {
  if (!impl_) return;
  impl_->detachDelegatedInk();
  // Skia submits work to the same direct queue used by the composition
  // swap-chain. Wait for that queue before releasing wrapped backbuffers.
  if (impl_->context && impl_->queue && impl_->fence && impl_->fenceEvent) {
    impl_->context->flushAndSubmit();
    const auto target = ++impl_->fenceValue;
    if (SUCCEEDED(impl_->queue->Signal(impl_->fence.Get(), target)) &&
        impl_->fence->GetCompletedValue() < target &&
        SUCCEEDED(impl_->fence->SetEventOnCompletion(target, impl_->fenceEvent))) {
      (void)WaitForSingleObject(impl_->fenceEvent, 5000);
    }
  }
  if (impl_->visual && impl_->composition) {
    (void)impl_->visual->SetContent(nullptr);
    (void)impl_->composition->Commit();
    (void)impl_->composition->WaitForCommitCompletion();
  }
  if (impl_->visual) impl_->visual->SetContent(nullptr);
  // Drop Ganesh's cache while the wrapped DXGI resources are still valid.
  // Calling this after swapChain.Reset() leaves GrD3DTextureResource release
  // callbacks holding stale ID3D12Resource pointers during maximize/restore.
  if (impl_->context) impl_->context->freeGpuResources();
  for (auto& surface : impl_->surfaces) surface.reset();
  // The SkSurface wrappers are now gone, so no Skia object may retain a
  // backbuffer when the DXGI resources are released.
  if (impl_->context) {
    if (impl_->completion) impl_->completion->retire();
    else impl_->context->releaseResourcesAndAbandonContext();
    impl_->context.reset();
  }
  for (auto& buffer : impl_->buffers) buffer.Reset();
  impl_->swapChain.Reset();
  impl_->queue.Reset(); impl_->device.Reset(); impl_->adapter.Reset();
  impl_->fence.Reset();
  impl_->completion.reset();
}
void WindowsD3D12SurfaceProvider::repositionOverlay() noexcept {
  if (attachToOwner_) {
    if (impl_ && impl_->composition && impl_->visual) {
      (void)impl_->visual->SetOffsetX(static_cast<float>(overlayOffsetX_));
      (void)impl_->visual->SetOffsetY(static_cast<float>(overlayOffsetY_));
      (void)impl_->composition->Commit();
    }
    return;
  }
  if (!owner_ || !overlay_) return;
  RECT client{};
  if (!GetClientRect(owner_, &client)) return;
  POINT origin{client.left + overlayOffsetX_, client.top + overlayOffsetY_};
  ClientToScreen(owner_, &origin);
  // Moving the owner must not detach, hide, or recommit the DComp visual.
  // Keeping the existing swap-chain content latched avoids exposing the
  // driver's undefined/black backbuffer during a normal window drag.
  const UINT visibility = visible_.load(std::memory_order_acquire) ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
  // RNW's display-only chrome shell must composite over this transient ink.
  const auto chrome = static_cast<HWND>(GetPropW(owner_, L"Axiom.RnwChromeAppearance"));
  const auto extent = presentationSize();
  SetWindowPos(overlay_, chrome ? chrome : HWND_TOP, origin.x, origin.y,
               extent.cx, extent.cy,
               SWP_NOACTIVATE | visibility);
}
void WindowsD3D12SurfaceProvider::destroyOverlay() noexcept {
  if (overlay_) {
    RemoveWindowSubclass(owner_, previewOwnerProc, reinterpret_cast<UINT_PTR>(this));
    DestroyWindow(overlay_);
  }
  overlay_ = nullptr;
  if (impl_) {
    impl_->detachPreview();
    impl_->visual.Reset();
    impl_->target.Reset();
    impl_->composition.Reset();
  }
}

void WindowsD3D12SurfaceProvider::mirrorOwnerWindowRegion() noexcept {
  // A popup does not inherit its owner's window region. Keep preview ink and
  // its input forwarding out of the same cutouts as the canonical window.
  HRGN clip = CreateRectRgn(0, 0, 0, 0);
  if (!clip) return;
  if (GetWindowRgn(owner_, clip) == ERROR) {
    if (GetWindowRgn(overlay_, clip) != ERROR) SetWindowRgn(overlay_, nullptr, TRUE);
    DeleteObject(clip);
    return;
  }
  RECT ownerBounds{};
  POINT previewOrigin{overlayOffsetX_, overlayOffsetY_};
  if (!GetWindowRect(owner_, &ownerBounds) || !ClientToScreen(owner_, &previewOrigin) ||
      OffsetRgn(clip, ownerBounds.left - previewOrigin.x, ownerBounds.top - previewOrigin.y) == ERROR ||
      !SetWindowRgn(overlay_, clip, TRUE)) {
    DeleteObject(clip);
  }
}

LRESULT CALLBACK WindowsD3D12SurfaceProvider::previewOwnerProc(
    HWND owner, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR) noexcept {
  if (message == WM_WINDOWPOSCHANGED &&
      (reinterpret_cast<const WINDOWPOS*>(lParam)->flags & SWP_FRAMECHANGED)) {
    reinterpret_cast<WindowsD3D12SurfaceProvider*>(id)->mirrorOwnerWindowRegion();
  } else if (message == WM_NCDESTROY) {
    RemoveWindowSubclass(owner, previewOwnerProc, id);
  }
  return DefSubclassProc(owner, message, wParam, lParam);
}
}  // namespace canvas::minimal_runtime_host
#else
namespace canvas::minimal_runtime_host {
struct WindowsD3D12SurfaceProvider::Impl {};
WindowsD3D12SurfaceProvider::~WindowsD3D12SurfaceProvider() = default;
canvas::render::RenderTargetInfo WindowsD3D12SurfaceProvider::describe() const noexcept { return {}; }
canvas::render::SkiaSurfaceAcquireResult WindowsD3D12SurfaceProvider::acquire() noexcept { return {}; }
void WindowsD3D12SurfaceProvider::release() noexcept {}
std::shared_ptr<canvas::render::GpuCompletionService>
WindowsD3D12SurfaceProvider::gpuCompletionService() const noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::lose() noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::present() noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::resize(std::uint32_t, std::uint32_t) noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::readbackRgba(std::span<std::uint8_t>) noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::advanceGeneration() noexcept { return {}; }
canvas::render::BackendSubmissionResult WindowsD3D12SurfaceProvider::activateBinding() noexcept { return {}; }
void WindowsD3D12SurfaceProvider::deactivateBinding() noexcept {}
void WindowsD3D12SurfaceProvider::setOverlayVisible(bool visible) noexcept {
  visible_.store(visible, std::memory_order_release);
}
}  // namespace canvas::minimal_runtime_host
#endif

