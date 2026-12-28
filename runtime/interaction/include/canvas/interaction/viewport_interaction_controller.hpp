#pragma once

#include "canvas/interaction/viewport_gesture.hpp"

#include <optional>
#include <utility>

namespace canvas::interaction {

enum class ViewportNavigationKind : std::uint8_t {
  kWheelPan,
  kCtrlWheelZoom,
  kBrowserGesture,
};

struct ViewportNavigationSample final {
  ViewportNavigationKind kind = ViewportNavigationKind::kWheelPan;
  float deltaX = 0.0F;
  float deltaY = 0.0F;
  float anchorX = 0.0F;
  float anchorY = 0.0F;
  float scaleDelta = 1.0F;
};

class ViewportInteractionController final {
 public:
  [[nodiscard]] bool updateGesture(const input::PointerSample& first,
                                   const input::PointerSample& second) noexcept;
  void setPanConstraint(bool horizontal, bool vertical) noexcept;
  bool setCanvasBounds(float x, float y, float width, float height) noexcept;
  void resize(float width, float height) noexcept;
  void endGesture() noexcept;
  [[nodiscard]] bool applyNavigation(const ViewportNavigationSample& sample) noexcept;
  [[nodiscard]] bool zoomAt(float zoom, float anchorX, float anchorY) noexcept;
  [[nodiscard]] bool setCamera(float zoom, float translationX,
                               float translationY) noexcept;
  [[nodiscard]] std::uint64_t cameraGeneration() const noexcept {
    return cameraGeneration_;
  }
  [[nodiscard]] const ViewportGesture& state() const noexcept { return state_; }
  [[nodiscard]] const ViewportGesture& committed() const noexcept { return committed_; }
  [[nodiscard]] std::pair<float, float> viewToContent(float x, float y) const noexcept;
  void reset() noexcept;

 private:
  struct Axis {
    std::optional<float> locked;
    float origin = 0, extent = 0, viewport = 0;
    float project(float candidate, float scale) const noexcept;
  };
  Axis x_, y_;
  struct ZoomOrigin {
    float anchorX, anchorY;
    ViewportGesture camera;
  };
  std::optional<ZoomOrigin> zoomOrigin_;
  TwoFingerViewportGesture gesture_;
  ViewportGesture state_{};
  ViewportGesture committed_{};
  std::uint64_t cameraGeneration_ = 1;
};

}  // namespace canvas::interaction
