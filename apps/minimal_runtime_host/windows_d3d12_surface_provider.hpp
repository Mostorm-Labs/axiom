#pragma once

#include "canvas/render/skia_surface_provider.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dcomp.h>
#endif

#include <cstdint>
#include <atomic>
#include <memory>
#include <optional>

namespace canvas::minimal_runtime_host {

class WindowsD3D12SurfaceProvider final
    : public canvas::render::SkiaSurfaceProvider {
 public:
#if defined(_WIN32)
  explicit WindowsD3D12SurfaceProvider(HWND owner,
                                       bool attachToOwner = false,
                                       bool delegatedInk = false,
                                       bool topmostTarget = true,
                                       SIZE presentationSize = {}) noexcept;
  // Both providers are owned by the same bound Windows surface.
  void composePreviewAbove(WindowsD3D12SurfaceProvider& base) noexcept { previewBase_ = &base; }
  [[nodiscard]] bool delegatedInkAvailable() const noexcept;
  [[nodiscard]] bool beginDelegatedInk() noexcept;
  [[nodiscard]] std::optional<UINT> addDelegatedInkPoints(std::span<const DCompositionInkTrailPoint>) noexcept;
  [[nodiscard]] bool retireDelegatedInkPoints(UINT generation) noexcept;
#else
  explicit WindowsD3D12SurfaceProvider(void*) noexcept {}
#endif
  ~WindowsD3D12SurfaceProvider() override;
  [[nodiscard]] canvas::render::RenderTargetInfo describe() const noexcept override;
  [[nodiscard]] canvas::render::SkiaSurfaceAcquireResult acquire() noexcept override;
  void release() noexcept override;
  [[nodiscard]] std::shared_ptr<canvas::render::GpuCompletionService> gpuCompletionService() const noexcept override;
  [[nodiscard]] canvas::render::BackendSubmissionResult lose() noexcept override;
  [[nodiscard]] canvas::render::BackendSubmissionResult present() noexcept override;
  [[nodiscard]] canvas::render::BackendSubmissionResult resize(std::uint32_t, std::uint32_t) noexcept override;
  [[nodiscard]] canvas::render::BackendSubmissionResult readbackRgba(std::span<std::uint8_t>) noexcept override;
  [[nodiscard]] std::uint64_t generation() const noexcept override {
    return generation_.load(std::memory_order_acquire);
  }
  [[nodiscard]] canvas::render::BackendSubmissionResult advanceGeneration() noexcept override;
  [[nodiscard]] canvas::render::BackendSubmissionResult activateBinding() noexcept override;
  void deactivateBinding() noexcept override;
  [[nodiscard]] std::uint64_t readbackCount() const noexcept override { return 0; }
  [[nodiscard]] std::uint64_t cpuCopyCount() const noexcept override { return 0; }
  [[nodiscard]] std::uint64_t presentCount() const noexcept override {
    return presents_.load(std::memory_order_acquire);
  }
  void setOverlayVisible(bool) noexcept override;
  // Temporarily remove the owner-attached composition content before a
  // resize. The owner HWND's background remains visible while the new D3D12
  // backbuffers are being created.
  void suspendForResize() noexcept;
  void reposition() noexcept;
  void setOverlayOffset(int x, int y) noexcept { overlayOffsetX_ = x; overlayOffsetY_ = y; }
  [[nodiscard]] bool overlayVisible() const noexcept override {
    return visible_.load(std::memory_order_acquire);
  }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
#if defined(_WIN32)
  HWND owner_ = nullptr;
  HWND overlay_ = nullptr;
  WindowsD3D12SurfaceProvider* previewBase_ = nullptr;
  SIZE presentationSize_{};
  bool delegatedInkRequested_ = false;
#endif
  bool attachToOwner_ = false;
  bool topmostTarget_ = true;
  std::uint32_t width_ = 0;
  std::uint32_t height_ = 0;
  std::atomic<std::uint64_t> generation_{0};
  std::atomic<std::uint64_t> presents_{0};
  int overlayOffsetX_ = 0;
  int overlayOffsetY_ = 0;
  std::atomic_bool visible_{false};
  bool lost_ = false;

#if defined(_WIN32)
  [[nodiscard]] SIZE presentationSize() const noexcept;
  [[nodiscard]] bool applyPresentationScale() noexcept;
  [[nodiscard]] bool ensureOverlay() noexcept;
  [[nodiscard]] bool createGpuSurface() noexcept;
  void destroyGpuSurface() noexcept;
  void destroyOverlay() noexcept;
  void repositionOverlay() noexcept;
  void mirrorOwnerWindowRegion() noexcept;
  static LRESULT CALLBACK previewOwnerProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
#endif
};

using WindowsSkiaPreviewSurfaceProvider = WindowsD3D12SurfaceProvider;

}  // namespace canvas::minimal_runtime_host
