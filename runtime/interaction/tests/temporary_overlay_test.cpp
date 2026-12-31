#include "canvas/interaction/internal/temporary_overlay.hpp"

#include <cassert>
#include <limits>

using namespace canvas::interaction;
using canvas::foundation::ObjectId;

int main() {
  TemporaryOverlays overlays;
  const auto a = *overlays.createLayer();
  const auto b = *overlays.createLayer();
  OverlayValue value{"same", 0x123456, "label", OverlayHighlight{{ObjectId::fromUint64(1)}}};
  assert(overlays.set(a, value) == OverlayResult::accepted);
  assert(overlays.set(b, value) == OverlayResult::accepted);
  std::get<OverlayHighlight>(value.content).ids.clear();
  assert(overlays.set(a, value) == OverlayResult::invalid);
  assert(std::get<OverlayHighlight>(overlays.layers().at(a).marks.at("same").content).ids.size() == 1);
  value.content = OverlayRange{{-4, 0, -4, 9}};
  value.label.reset();
  assert(overlays.set(a, value) == OverlayResult::accepted);
  assert(std::holds_alternative<OverlayRange>(overlays.layers().at(a).marks.at("same").content));
  assert(!overlays.layers().at(a).marks.at("same").label);
  value.content = OverlayCursor{{std::numeric_limits<double>::infinity(), 0}};
  assert(overlays.set(a, value) == OverlayResult::invalid);
  assert(std::holds_alternative<OverlayRange>(overlays.layers().at(a).marks.at("same").content));
  assert(overlays.setVisible(a, false) == OverlayResult::accepted);
  value.content = OverlayCursor{{1, 2}};
  assert(overlays.set(a, value) == OverlayResult::accepted);
  assert(!overlays.layers().at(a).visible);
  assert(overlays.clear(a) == OverlayResult::accepted);
  assert(overlays.layers().at(b).marks.size() == 1);
  overlays.dispose(a);
  overlays.dispose(a);
  assert(overlays.set(a, value) == OverlayResult::inactive);
  overlays.invalidateDocument();
  assert(overlays.remove(b, "same") == OverlayResult::inactive);
  const auto c = *overlays.createLayer();
  assert(c != b);
  value.content = OverlayHighlight{std::vector<ObjectId>(TemporaryOverlays::kMaxObjects, ObjectId::fromUint64(1))};
  assert(overlays.set(c, value) == OverlayResult::accepted);
  std::get<OverlayHighlight>(value.content).ids.push_back(ObjectId::fromUint64(2));
  assert(overlays.set(c, value) == OverlayResult::invalid);
  assert(std::get<OverlayHighlight>(overlays.layers().at(c).marks.at("same").content).ids.size() == TemporaryOverlays::kMaxObjects);
  value.content = OverlayRange{{0, 0, 1, 1}};
  for (std::size_t i = 1; i < TemporaryOverlays::kMaxMarks; ++i) {
    value.id = std::to_string(i);
    assert(overlays.set(c, value) == OverlayResult::accepted);
  }
  value.id = "overflow";
  assert(overlays.set(c, value) == OverlayResult::invalid);
  value.id = "same";
  assert(overlays.set(c, value) == OverlayResult::accepted);
  for (std::size_t i = 1; i < TemporaryOverlays::kMaxLayers; ++i)
    assert(overlays.createLayer());
  assert(!overlays.createLayer());
}
