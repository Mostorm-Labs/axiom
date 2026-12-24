#pragma once

#include "AxiomChromeOverlay.h"
#include <vector>

namespace MostormAxiom {

class AxiomPromptOutline {
 public:
  void update(HWND canvas, int width, int height, float scale, std::span<const float> state) noexcept {
    if (state.size() != 6 || std::any_of(state.begin(), state.end(), [](float n) { return !std::isfinite(n) || std::abs(n) > 16384; })) {
      reset();
      return;
    }
    panel_ = {state[0] * scale, state[1] * scale, state[2] * scale, state[3] * scale, state[4] * scale, 0, 0};
    scale_ = scale;
    level_ = std::clamp(state[5], 0.0f, 2.0f);
    bounds_ = {std::max(0L, std::lround(panel_.x - scale)), std::max(0L, std::lround(panel_.y - scale)),
        std::min(static_cast<LONG>(width), std::lround(panel_.x + panel_.width + scale)),
        std::min(static_cast<LONG>(height), std::lround(panel_.y + panel_.height + scale))};
    const auto pixels = (bounds_.right - bounds_.left) * (bounds_.bottom - bounds_.top);
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top || pixels > 1024 * 1024) { reset(); return; }
    try { pixels_.resize(static_cast<std::size_t>(pixels)); }
    catch (...) { reset(); return; }
    canvas_ = canvas;
    lastFrame_ = 0;
    frame();
  }

  void frame() noexcept {
    if (!canvas_) return;
    const auto now = GetTickCount64();
    if (now - lastFrame_ < 80) return;
    const auto owner = GetAncestor(canvas_, GA_ROOT);
    if (IsIconic(owner) || !IsWindowVisible(owner)) { window_.hide(); lastFrame_ = 0; return; }
    BOOL enabled = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    const bool animate = enabled && GetForegroundWindow() == owner;
    if (lastFrame_ && !animate && !animated_) return;
    lastFrame_ = now;
    animated_ = animate;

    const auto width = bounds_.right - bounds_.left;
    std::fill(pixels_.begin(), pixels_.end(), 0);
    const float radius = chrome::radiusOf(panel_);
    const float phase = animate ? static_cast<float>(now % 6800) / 6800 : 0.25f;
    for (LONG y = bounds_.top; y < bounds_.bottom; ++y) {
      for (LONG x = bounds_.left; x < bounds_.right; ++x) {
        const auto distance = chrome::roundedDistance(panel_, radius, x + 0.5f, y + 0.5f);
        const auto coverage = std::clamp(0.5f + 0.55f * scale_ - std::abs(distance + 0.1f * scale_), 0.0f, 1.0f);
        if (coverage == 0) continue;
        const float along = (x - panel_.x) / panel_.width;
        const float perimeter = y - panel_.y < panel_.height / 2 ? along / 2 : 1 - along / 2;
        const float wave = 0.5f + 0.5f * std::cos((perimeter - phase) * 6.2831853f);
        const float strength = (0.1f + 0.07f * level_) + (0.20f + 0.10f * level_) * wave * wave;
        chrome::blendPixel(pixels_[(y - bounds_.top) * width + x - bounds_.left], 0x8E82D5, coverage * strength * wave,
            0x648AD5, coverage * strength * (1 - wave));
      }
    }
    window_.show(canvas_, bounds_, pixels_);
  }

  void reposition() noexcept { window_.reposition(); }
  void reset() noexcept { canvas_ = nullptr; window_.hide(); }

 private:
  AxiomChromeOverlay window_;
  HWND canvas_ = nullptr;
  RECT bounds_{};
  chrome::Panel panel_{};
  float scale_ = 1, level_ = 0;
  ULONGLONG lastFrame_ = 0;
  bool animated_ = false;
  std::vector<std::uint32_t> pixels_;
};

}  // namespace MostormAxiom
