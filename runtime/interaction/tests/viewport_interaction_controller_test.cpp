#include "canvas/interaction/viewport_interaction_controller.hpp"

#include <cassert>
#include <cmath>

using namespace canvas::interaction;

namespace {
void fixedAnchorRoundTrip() {
  ViewportInteractionController controller;
  for (int i = 1; i <= 32; ++i)
    assert(controller.zoomAt(static_cast<float>(std::exp(i * .02)), 960, 540));
  for (int i = 31; i >= 0; --i)
    assert(controller.zoomAt(static_cast<float>(std::exp(i * .02)), 960, 540));
  assert(controller.state().translationX == 0 && controller.state().translationY == 0);
  assert(controller.zoomAt(2, 960, 540));
  assert(controller.applyNavigation({ViewportNavigationKind::kWheelPan, 10, -6}));
  assert(controller.zoomAt(1, 960, 540));
  assert(controller.state().translationX == -5 && controller.state().translationY == 3);
  assert(controller.setCamera(2, 24, -20));
  assert(controller.zoomAt(1, 960, 540));
  assert(controller.state().translationX == 492 && controller.state().translationY == 260);
  assert(controller.zoomAt(2, 80, 60));
  assert(controller.state().translationX == 904 && controller.state().translationY == 460);
  controller.reset();
  assert(controller.zoomAt(2, 80, 60));
  assert(controller.state().translationX == -80 && controller.state().translationY == -60);
}

void zoomStopsAtLimits() {
  ViewportInteractionController controller;
  assert(controller.setCamera(1.0F, 20.0F, -10.0F));
  const auto anchored = controller.viewToContent(100.0F, 50.0F);
  const auto wheel = [&](float delta) {
    return controller.applyNavigation({ViewportNavigationKind::kCtrlWheelZoom, 0, delta, 100, 50});
  };
  assert(wheel(-1000));
  assert(controller.state().scale == 3.0F);
  const auto atLimit = controller.cameraGeneration();
  assert(wheel(-1000));
  assert(controller.cameraGeneration() == atLimit);
  assert(controller.viewToContent(100, 50) == anchored);
  assert(wheel(10) && controller.state().scale < 3.0F);
  assert(controller.applyNavigation({ViewportNavigationKind::kBrowserGesture, 0, 0, 100, 50, .001F}));
  assert(controller.state().scale == .1F);
  const auto after = controller.viewToContent(100, 50);
  assert(std::abs(after.first-anchored.first) < .001F && std::abs(after.second-anchored.second) < .001F);
  assert(controller.setCamera(100.0F, 20, 40) && controller.state().scale == 3.0F);
  assert(controller.setCamera(.001F, 20, 40) && controller.state().scale == .1F);
}

void pinchTracksCentroidAndReversesAtLimit(float initial, float firstDistance,
                                           float excessDistance, float reverseDistance, float limit) {
  ViewportInteractionController controller;
  assert(controller.setCamera(initial, 20, -30));
  const auto pinch = [&](float center, float distance) {
    return controller.updateGesture({1, 1, center-distance/2, 50, 0, false, {1,1,1}},
                                    {1, 1, center+distance/2, 50, 0, false, {1,2,1}});
  };
  const auto anchored = controller.viewToContent(100, 50);
  assert(pinch(100, 100));
  assert(pinch(120, firstDistance) && controller.state().scale == limit);
  assert(pinch(140, excessDistance) && controller.state().scale == limit);
  const auto afterPan = controller.viewToContent(140, 50);
  assert(std::abs(afterPan.first-anchored.first) < .001F && std::abs(afterPan.second-anchored.second) < .001F);
  assert(pinch(140, reverseDistance));
  assert(std::abs(controller.state().scale-limit*reverseDistance/excessDistance) < .00001F);
  controller.endGesture();
  assert(controller.committed().scale == controller.state().scale);
}
}  // namespace

int main() {
  fixedAnchorRoundTrip();
  zoomStopsAtLimits();
  pinchTracksCentroidAndReversesAtLimit(2, 250, 400, 380, 3);
  pinchTracksCentroidAndReversesAtLimit(.2F, 25, 10, 11, .1F);
  ViewportInteractionController controller;
  const canvas::input::PointerKey a{1, 1, 1};
  const canvas::input::PointerKey b{1, 2, 1};
  // Waiting for a nonzero pinch baseline must preserve a committed camera.
  assert(controller.setCamera(2.0F, 10.0F, -5.0F));
  const auto initialCamera = controller.cameraGeneration();
  assert(controller.updateGesture({1, 1, 5.0F, 5.0F, 0.0F, false, a},
                                  {1, 1, 5.0F, 5.0F, 0.0F, false, b}));
  assert(controller.cameraGeneration() == initialCamera);
  assert(controller.state().scale == 2.0F);
  assert(controller.state().translationX == 10.0F);
  assert(controller.state().translationY == -5.0F);
  assert(controller.updateGesture({2, 2, 0.0F, 0.0F, 0.0F, false, a},
                                  {2, 2, 20.0F, 0.0F, 0.0F, false, b}));
  assert(controller.cameraGeneration() == initialCamera);
  assert(controller.state().scale == 2.0F);
  assert(controller.state().translationX == 10.0F);
  assert(controller.state().translationY == -5.0F);
  controller.endGesture();
  controller.reset();
  assert(controller.updateGesture({1, 1, 0.0F, 0.0F, 0.0F, false, a},
                                  {1, 1, 20.0F, 0.0F, 0.0F, false, b}));
  assert(controller.state().scale == 1.0F);
  const auto baseline = controller.cameraGeneration();
  assert(controller.updateGesture({2, 2, 0.0F, 0.0F, 0.0F, false, a},
                                  {2, 2, 40.0F, 0.0F, 0.0F, false, b}));
  assert(controller.state().scale == 2.0F);
  assert(controller.cameraGeneration() == baseline + 1);
  assert(controller.updateGesture({3, 3, 0.0F, 0.0F, 0.0F, false, a},
                                  {3, 3, 40.0F, 0.0F, 0.0F, false, b}));
  assert(controller.cameraGeneration() == baseline + 1);
  controller.endGesture();
  assert(controller.committed().scale == 2.0F);
  assert(controller.applyNavigation({ViewportNavigationKind::kWheelPan, 5.0F, -3.0F, 0.0F, 0.0F}));
  assert(controller.state().translationX == -5.0F);
  assert(controller.state().translationY == 3.0F);
  assert(controller.applyNavigation({ViewportNavigationKind::kCtrlWheelZoom, 10.0F, -100.0F, 10.0F, 10.0F}));
  assert(controller.state().scale > 2.0F);
  const auto before = controller.viewToContent(10.0F, 10.0F);
  assert(controller.applyNavigation({ViewportNavigationKind::kBrowserGesture, 10.0F, 10.0F, 0.0F, 0.5F}));
  const auto after = controller.viewToContent(10.0F, 10.0F);
  assert(std::abs(before.first - after.first) < 1e-4F);
  controller.reset();
  assert(controller.state().scale == 1.0F);
  for (bool horizontal : {false, true}) {
    for (bool vertical : {false, true}) {
      controller.reset();
      assert(controller.setCamera(1, 11, 13));
      controller.setPanConstraint(horizontal, vertical);
      const auto generation = controller.cameraGeneration();
      assert(controller.applyNavigation({ViewportNavigationKind::kWheelPan, 5, 7}));
      assert(controller.state().translationX == (horizontal ? 6 : 11));
      assert(controller.state().translationY == (vertical ? 6 : 13));
      assert(controller.cameraGeneration() == generation + (horizontal || vertical));
      assert(controller.zoomAt(2, 80, 50));
      assert(controller.state().translationX == (horizontal ? -68 : 11));
      assert(controller.state().translationY == (vertical ? -38 : 13));
      assert(controller.setCamera(1, 0, 0));
      assert(controller.updateGesture({1,1,0,0,0,false,a}, {1,1,10,0,0,false,b}));
      assert(controller.updateGesture({2,2,30,40,0,false,a}, {2,2,50,40,0,false,b}));
      assert(controller.state().scale == 2);
      assert(controller.state().translationX == (horizontal ? 30 : 11));
      assert(controller.state().translationY == (vertical ? 40 : 13));
      controller.setPanConstraint(true, true);
      assert(controller.applyNavigation({ViewportNavigationKind::kWheelPan, 1, 2}));
      assert(controller.state().translationX == (horizontal ? 29 : 10));
      assert(controller.state().translationY == (vertical ? 38 : 11));
    }
  }
  controller.reset();
  controller.resize(100, 80);
  assert(controller.setCanvasBounds(0, 0, 200, 0));
  assert(controller.updateGesture({1,1,0,0,0,false,a}, {1,1,10,0,0,false,b}));
  assert(controller.updateGesture({2,2,40,5,0,false,a}, {2,2,50,5,0,false,b}));
  assert(controller.state().translationX == 0 && controller.state().translationY == 5);
  assert(controller.updateGesture({3,3,39,6,0,false,a}, {3,3,49,6,0,false,b}));
  assert(controller.state().translationX == -1 && controller.state().translationY == 6);
  controller.endGesture();
  assert(controller.setCanvasBounds(10, -5, 200, 150));
  assert(controller.setCamera(1, 500, 500));
  assert(controller.state().translationX == -10 && controller.state().translationY == 5);
  assert(controller.setCamera(1, -500, -500));
  assert(controller.state().translationX == -110 && controller.state().translationY == -65);
  assert(!controller.setCanvasBounds(0, 0, -1, 10));
  controller.setPanConstraint(false, true);
  for (int i = 0; i < 20; ++i) {
    assert(controller.zoomAt(.5F, 5, 20));
    assert(controller.state().translationX == -5 && controller.state().translationY == 5);
    assert(controller.zoomAt(1, 5, 20));
    assert(controller.state().translationX == -110);
  }
  controller.resize(400, 300);
  assert(controller.state().translationX == 90 && controller.state().translationY == 80);
  assert(controller.setCanvasBounds(0, 0, 100, 0));
  assert(controller.setCamera(1, 900, 900));
  assert(controller.state().translationX == 150 && controller.state().translationY == 900);
  controller.setPanConstraint(true, true);
  assert(controller.setCanvasBounds(0, 0, 0, 100));
  assert(controller.setCamera(1, 900, 900));
  assert(controller.state().translationX == 900 && controller.state().translationY == 100);
  assert(controller.setCanvasBounds(0, 0, 0, 0));
  assert(controller.setCamera(1, -900, -900));
  assert(controller.state().translationX == -900 && controller.state().translationY == -900);
  return 0;
}
