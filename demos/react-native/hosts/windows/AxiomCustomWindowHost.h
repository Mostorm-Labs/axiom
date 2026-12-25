#pragma once

#include "AxiomChromeAppearance.h"
#include "AxiomDemoIconSource.h"
#include "AxiomPenOverlay.h"
#include "AxiomPromptOutline.h"
#include "AxiomSelectionPopup.h"
#include <NativeModules.h>
#include <array>

namespace MostormAxiom {

// Chrome painting does not require a separate WinUI island for selections.
REACT_MODULE(AxiomDemoWindowHost, L"AxiomDemoWindowHost")
struct AxiomDemoWindowHost {
  REACT_CONSTANT(version)
  int version = 1;
  REACT_CONSTANT(selectionPortal)
  bool selectionPortal = false;
};

struct AxiomWindowHost {
  static void registerComponents(const winrt::Microsoft::ReactNative::IReactPackageBuilder& builder) noexcept {
    RegisterAxiomSelectionPopup(builder);
    builder.as<winrt::Microsoft::ReactNative::IReactPackageBuilderFabric>()
        .AddUriImageProvider(winrt::make<AxiomDemoIconSource>());
  }

  float update(HWND canvas, int width, int height, float dpr, std::span<const WindowRegion> regions) noexcept {
    std::array<chrome::Panel, 32> panels{};
    if (regions.size() > panels.size()) {
      reset();
      return 0;
    }
    const auto rgb = [](float value) { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 16777215.0f)); };
    for (std::size_t i = 0; i < regions.size(); ++i) {
      const auto& r = regions[i];
      panels[i] = {r.x, r.y, r.width, r.height, r.radius, rgb(r.hostValue1), rgb(r.hostValue2)};
    }
    if (width != lastWidth || height != lastHeight || dpr != lastScale || panels != lastPanels || regions.size() != lastCount) {
      lastWidth = width;
      lastHeight = height;
      lastScale = dpr;
      lastPanels = panels;
      lastCount = regions.size();
      panelInset = appearance.update(canvas, width, height, dpr, {panels.data(), regions.size()})
          ? chrome::cutoutInset : 0.0f;
    }
    return panelInset;
  }

  HRGN updatePens(HWND canvas, int width, int height, float dpr, std::string_view source) noexcept {
    const auto region = pens.update(canvas, width, height, dpr, source);
    liveCursor.reposition(true);
    return region;
  }

  void updateCursor(HWND canvas, int width, int height, float dpr, std::span<const float> state) noexcept {
    if (state.size() != 3 || !std::isfinite(state[0]) || !std::isfinite(state[1]) ||
        state[0] < 0 || state[1] < 0 || state[0] >= width / dpr || state[1] >= height / dpr) {
      liveCursor.hide();
      cursorCanvas = nullptr;
      return;
    }
    const bool initial = cursorCanvas != canvas || cursorDpr != dpr || width != cursorWidth || height != cursorHeight;
    if (!initial && cursorTarget.x == state[0] && cursorTarget.y == state[1] && cursorPhase == state[2]) return;
    cursorCanvas = canvas;
    cursorWidth = width;
    cursorHeight = height;
    cursorDpr = dpr;
    cursorStart = initial || state[2] == 1 ? D2D1_POINT_2F{state[0],state[1]} : cursorPosition;
    cursorTarget = {state[0],state[1]};
    cursorPhase = state[2];
    cursorTime = GetTickCount64();
    paintCursor();
  }

  void paintCursor() noexcept {
    if (!cursorCanvas) return;
    const auto elapsed = static_cast<float>(GetTickCount64() - cursorTime);
    const float blend = std::min(1.0f, elapsed / 85.0f);
    const float eased = blend * blend * (3 - 2 * blend);
    const float opacity = cursorPhase == 2 ? std::max(0.0f, 1 - elapsed / 360.0f) : 1;
    cursorPosition = {cursorStart.x + (cursorTarget.x - cursorStart.x) * eased,
                      cursorStart.y + (cursorTarget.y - cursorStart.y) * eased};
    const auto dpr = cursorDpr;
    const auto width = cursorWidth, height = cursorHeight;
    const auto x = std::lround(cursorPosition.x * dpr), y = std::lround(cursorPosition.y * dpr);
    const auto pad = std::lround(11 * dpr), extent = std::lround(23 * dpr);
    const RECT bounds{std::max(0L, x - pad), std::max(0L, y - pad),
        std::min(static_cast<LONG>(width), x + extent), std::min(static_cast<LONG>(height), y + extent)};
    const auto w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    if (w <= 0 || h <= 0 || w > 160 || h > 160) { liveCursor.hide(); return; }
    std::array<std::uint32_t, 160 * 160> pixels{};
    for (LONG row = 0; row < h; ++row) {
      for (LONG col = 0; col < w; ++col) {
        const float dx = (bounds.left + col + 0.5f - x) / dpr;
        const float dy = (bounds.top + row + 0.5f - y) / dpr;
        auto& pixel = pixels[row * w + col];
        const float ring = std::abs(std::hypot(dx,dy) - 8.0f);
        if (cursorPhase == 1 && ring < 2) chrome::blendPixel(pixel, 0x6C79E8, 0.95f * (1 - ring / 2));
        const float arrow = std::min({dx, (dy - dx * 0.67f) * 0.83f, (16 - dy - dx * 0.27f) * 0.96f});
        const float stroke = std::clamp(arrow * dpr + 0.5f, 0.0f, 1.0f);
        const float fill = std::clamp((arrow - 1.3f) * dpr + 0.5f, 0.0f, stroke);
        if (stroke > 0) chrome::blendPixel(pixel, 0x554CD8, fill * opacity, 0xFFFFFF, (stroke - fill) * opacity);
      }
    }
    liveCursor.show(cursorCanvas, bounds, {pixels.data(), static_cast<std::size_t>(w * h)});
    cursorAnimating = blend < 1 || (cursorPhase == 2 && opacity > 0);
  }

  void updatePrompt(HWND canvas, int width, int height, float dpr, std::span<const float> state) noexcept {
    promptOutline.update(canvas, width, height, dpr, state);
  }
  void frame() noexcept { promptOutline.frame(); if (cursorAnimating) paintCursor(); }
  void reposition() noexcept { appearance.reposition(); pens.reposition(); liveCursor.reposition(); promptOutline.reposition(); }
  void reset() noexcept {
    appearance.reset();
    pens.reset();
    liveCursor.reset();
    cursorCanvas = nullptr;
    cursorAnimating = false;
    promptOutline.reset();
    lastWidth = lastHeight = 0;
    panelInset = 0;
  }

 private:
  AxiomChromeAppearance appearance;
  AxiomPenOverlay pens;
  AxiomChromeOverlay liveCursor;
  AxiomPromptOutline promptOutline;
  HWND cursorCanvas = nullptr;
  int cursorWidth = 0, cursorHeight = 0;
  float cursorDpr = 1, cursorPhase = 0;
  ULONGLONG cursorTime = 0;
  D2D1_POINT_2F cursorStart{}, cursorTarget{}, cursorPosition{};
  bool cursorAnimating = false;
  std::array<chrome::Panel, 32> lastPanels{};
  std::size_t lastCount = 0;
  int lastWidth = 0, lastHeight = 0;
  float lastScale = 0, panelInset = 0;
};
}  // namespace MostormAxiom
