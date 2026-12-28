#include "canvas/interaction/viewport_interaction_controller.hpp"

#include <cmath>
#include <limits>

namespace canvas::interaction {

float ViewportInteractionController::Axis::project(float candidate, float scale) const noexcept {
  const float translation = locked.value_or(candidate);
  if (!extent || !viewport) return translation;
  const double start = -double(origin) * scale;
  const double gap = viewport - double(extent) * scale;
  return static_cast<float>(gap >= 0 ? start + gap / 2
                                    : std::clamp(double(translation), start + gap, start));
}

void ViewportInteractionController::setPanConstraint(bool horizontal, bool vertical) noexcept {
  if (horizontal == !x_.locked && vertical == !y_.locked) return;
  endGesture();
  zoomOrigin_.reset();
  auto configure = [](Axis& axis, bool enabled, float current) {
    if (enabled) axis.locked.reset();
    else if (!axis.locked) axis.locked = current;
  };
  configure(x_, horizontal, state_.translationX);
  configure(y_, vertical, state_.translationY);
}

bool ViewportInteractionController::setCanvasBounds(float x, float y, float width, float height) noexcept {
  // Zero is the internal marker for an omitted extent. Leave room for maximum zoom.
  constexpr double limit = std::numeric_limits<float>::max() / (2 * kMaxViewportZoom);
  if (!(width >= 0 && height >= 0 && std::abs(double(x)) + width <= limit &&
        std::abs(double(y)) + height <= limit)) return false;
  endGesture();
  x_.origin = x;
  y_.origin = y;
  x_.extent = width;
  y_.extent = height;
  return setCamera(state_.scale, state_.translationX, state_.translationY);
}

void ViewportInteractionController::resize(float width, float height) noexcept {
  if (width == x_.viewport && height == y_.viewport) return;
  x_.viewport = width;
  y_.viewport = height;
  if (x_.extent || y_.extent) {
    endGesture();
    (void)setCamera(state_.scale, state_.translationX, state_.translationY);
  }
}

bool ViewportInteractionController::updateGesture(
    const input::PointerSample& first, const input::PointerSample& second) noexcept {
  if (!gesture_.update(first, second, committed_)) return false;
  zoomOrigin_.reset();
  auto next = gesture_.state();
  next.translationX = x_.project(next.translationX, next.scale);
  next.translationY = y_.project(next.translationY, next.scale);
  if (next.scale != state_.scale || next.translationX != state_.translationX ||
      next.translationY != state_.translationY) ++cameraGeneration_;
  state_ = next;
  // Rebase at an edge so a reversal moves immediately, without paying back overshoot.
  if ((!x_.locked && next.translationX != gesture_.state().translationX) ||
      (!y_.locked && next.translationY != gesture_.state().translationY)) {
    endGesture();
    gesture_.update(first, second, committed_);
  }
  return true;
}

void ViewportInteractionController::endGesture() noexcept {
  committed_ = state_;
  gesture_.reset();
}

bool ViewportInteractionController::applyNavigation(
    const ViewportNavigationSample& sample) noexcept {
  switch (sample.kind) {
    case ViewportNavigationKind::kWheelPan:
      return setCamera(state_.scale, state_.translationX - sample.deltaX,
                       state_.translationY - sample.deltaY);
    case ViewportNavigationKind::kCtrlWheelZoom:
      if (!std::isfinite(sample.deltaY)) return false;
      return zoomAt(clampViewportZoom(state_.scale * std::exp(-double(sample.deltaY) * 0.01)),
                    sample.anchorX, sample.anchorY);
    case ViewportNavigationKind::kBrowserGesture:
      if (!std::isfinite(sample.scaleDelta) || sample.scaleDelta <= 0) return false;
      return zoomAt(clampViewportZoom(double(state_.scale) * sample.scaleDelta),
                    sample.anchorX, sample.anchorY);
  }
  return false;
}

bool ViewportInteractionController::zoomAt(float zoom, float anchorX, float anchorY) noexcept {
  if (!std::isfinite(zoom) || zoom <= 0 || !std::isfinite(anchorX) || !std::isfinite(anchorY)) return false;
  const float next = clampViewportZoom(zoom);
  if (next == state_.scale) return true;
  // Repeated wheel updates share the same pivot. Reusing its original
  // mapping avoids accumulating float translation error on a round trip.
  const auto origin = zoomOrigin_ && zoomOrigin_->anchorX == anchorX && zoomOrigin_->anchorY == anchorY
                          ? *zoomOrigin_ : ZoomOrigin{anchorX, anchorY, state_};
  const double ratio = double(next) / origin.camera.scale;
  const auto translated = [ratio](float anchor, float start) {
    return ratio == 1.0 ? start : static_cast<float>(anchor - ratio * (double(anchor) - start));
  };
  if (!setCamera(next, translated(anchorX, origin.camera.translationX),
                 translated(anchorY, origin.camera.translationY))) return false;
  zoomOrigin_ = origin;
  return true;
}

bool ViewportInteractionController::setCamera(float zoom, float translationX,
                                               float translationY) noexcept {
  if (!std::isfinite(zoom) || !std::isfinite(translationX) ||
      !std::isfinite(translationY) || zoom <= 0.0F) {
    return false;
  }
  zoom = clampViewportZoom(zoom);
  translationX = x_.project(translationX, zoom);
  translationY = y_.project(translationY, zoom);
  zoomOrigin_.reset();
  if (state_.scale == zoom && state_.translationX == translationX &&
      state_.translationY == translationY) {
    return true;
  }
  gesture_.reset();
  state_.scale = zoom;
  state_.translationX = translationX;
  state_.translationY = translationY;
  committed_ = state_;
  ++cameraGeneration_;
  return true;
}

std::pair<float, float> ViewportInteractionController::viewToContent(
    float x, float y) const noexcept {
  if (state_.scale <= 0.0F || !std::isfinite(state_.scale)) return {x, y};
  return {(x - state_.translationX) / state_.scale,
          (y - state_.translationY) / state_.scale};
}

void ViewportInteractionController::reset() noexcept {
  zoomOrigin_.reset();
  gesture_.reset();
  x_ = {};
  y_ = {};
  state_ = {};
  committed_ = {};
  state_.scale = 1.0F;
  committed_.scale = 1.0F;
  cameraGeneration_ = 1;
}

}  // namespace canvas::interaction
