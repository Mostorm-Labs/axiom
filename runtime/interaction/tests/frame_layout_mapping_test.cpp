// Isolated comparison against the pinned shared C++ value model. This adapter
// is a test oracle only; it is not a document reader, validator, or SDK API.
#include "canvas/semantic/design_state.hpp"
#include "canvas/interaction/internal/frame_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace s = canvas::semantic;
namespace l = canvas::interaction::internal;
namespace {
void require(bool ok, const char* what) { if (!ok) { std::cerr << what << '\n'; std::exit(1); } }
using Child = std::pair<s::ObjectId, l::LayoutNode>;
std::optional<l::LayoutDimension> dimension(const s::DesignDimension& d, bool frame) {
  switch (d.sizing) {
    case s::DesignSizing::kFixed:
      if (!d.fixed_value || !std::isfinite(*d.fixed_value) || *d.fixed_value < 0 || *d.fixed_value > 1000000) return {};
      return l::LayoutDimension{l::LayoutSizing::kFixed, *d.fixed_value};
    case s::DesignSizing::kHug:
      if (!d.fixed_value) return l::LayoutDimension{l::LayoutSizing::kHug, 0};
      return {};
    case s::DesignSizing::kFill:
      if (!frame && !d.fixed_value) return l::LayoutDimension{l::LayoutSizing::kFill, 0};
      return {};
    default: return {};
  }
}
std::optional<l::LayoutAlign> alignment(s::DesignAlign a) {
  switch (a) {
    case s::DesignAlign::kStart: return l::LayoutAlign::kStart;
    case s::DesignAlign::kCenter: return l::LayoutAlign::kCenter;
    case s::DesignAlign::kEnd: return l::LayoutAlign::kEnd;
    default: return {};
  }
}
std::optional<l::LayoutNode> adapt(const s::FrameContentV1& f, std::vector<Child> children) {
  auto w = dimension(f.width, true), h = dimension(f.height, true);
  auto main = alignment(f.main_align), cross = alignment(f.cross_align);
  if (f.version != 1 || !w || !h || !main || !cross ||
      (f.axis != s::DesignAxis::kHorizontal && f.axis != s::DesignAxis::kVertical)) return {};
  for (std::size_t i = 0; i < children.size(); ++i) {
    if (children[i].first.isZero()) return {};
    for (std::size_t j = 0; j < i; ++j) if (children[j].first == children[i].first) return {};
  }
  for (std::size_t i = 0; i < f.children.size(); ++i) {
    const auto& c = f.children[i];
    if (c.object_id.isZero() || (!c.width && !c.height)) return {};
    for (std::size_t j = 0; j < i; ++j) if (f.children[j].object_id == c.object_id) return {};
    auto child = std::find_if(children.begin(), children.end(), [&](const auto& e) { return e.first == c.object_id; });
    if (child == children.end()) return {};
    if (c.width) { auto value = dimension(*c.width, false); if (!value) return {}; child->second.parentWidth = *value; }
    if (c.height) { auto value = dimension(*c.height, false); if (!value) return {}; child->second.parentHeight = *value; }
  }
  l::LayoutNode n; n.container = true; n.width = *w; n.height = *h;
  n.axis = f.axis == s::DesignAxis::kHorizontal ? l::LayoutAxis::kHorizontal : l::LayoutAxis::kVertical;
  n.mainAlign = *main; n.crossAlign = *cross;
  n.padding = {f.padding_left, f.padding_top, f.padding_right, f.padding_bottom}; n.gap = f.gap;
  for (auto& c : children) n.children.push_back(std::move(c.second));
  return n;
}
s::DesignDimension fixed(double v) { return {s::DesignSizing::kFixed, v}; }
s::DesignDimension hug() { return {s::DesignSizing::kHug, {}}; }
s::DesignDimension fill() { return {s::DesignSizing::kFill, {}}; }
s::FrameContentV1 frame() {
  s::FrameContentV1 f; f.axis = s::DesignAxis::kHorizontal; f.width = fixed(100); f.height = fixed(50);
  f.main_align = s::DesignAlign::kStart; f.cross_align = s::DesignAlign::kStart; return f;
}
void dimensionsAndPresence() {
  const auto id = s::ObjectId::fromUint64(1);
  l::LayoutNode child; child.width = {l::LayoutSizing::kFixed, 23}; child.height = {l::LayoutSizing::kFixed, 12};
  auto f = frame(); f.padding_left = 3; f.padding_top = 4; f.padding_right = 5; f.padding_bottom = 6;
  f.children = {{id, fixed(0), {}}};
  auto n = adapt(f, {{id, child}});
  require(n && n->children[0].parentWidth && n->children[0].parentWidth->value == 0 && !n->children[0].parentHeight, "explicit zero differs from absent axis");
  auto r = l::solveFrameLayout(*n, {});
  require(r.root && r.root->children[0].x == 3 && r.root->children[0].y == 4 &&
          r.root->children[0].width == 0 && r.root->children[0].height == 12, "padding and per-axis fallback");
  f.children[0].width = hug();
  n = adapt(f, {{id, child}});
  r = l::solveFrameLayout(*n, [](std::size_t, std::optional<double>) -> std::optional<l::LayoutSize> { return l::LayoutSize{9, 8}; });
  require(r.root && r.root->children[0].width == 9 && r.root->children[0].height == 12, "explicit hug differs from authored fixed");
  f.children.clear(); n = adapt(f, {{id, child}}); r = l::solveFrameLayout(*n, {});
  require(r.root && r.root->children[0].width == 23, "missing constraint uses authored dimension");
}
void nestedOverride() {
  const auto id = s::ObjectId::fromUint64(1);
  auto inner = frame(); inner.width = fixed(12); inner.height = fixed(10);
  auto child = adapt(inner, {}); require(child.has_value(), "nested frame mapping");
  auto outer = frame(); outer.padding_left = 5; outer.padding_right = 5; outer.children = {{id, fill(), {}}};
  auto root = adapt(outer, {{id, *child}}); auto r = l::solveFrameLayout(*root, {});
  require(r.root && r.root->children[0].width == 90 && inner.width.fixed_value == 12, "parent fill derived only");
  outer.children[0].width = fixed(33); root = adapt(outer, {{id, *child}}); r = l::solveFrameLayout(*root, {});
  require(r.root && r.root->children[0].width == 33, "parent fixed derived only");
}
void orderAndReflow() {
  auto f = frame(); f.axis = s::DesignAxis::kVertical; f.width = fixed(40); f.height = hug();
  f.padding_left = 5; f.padding_top = 2; f.padding_right = 5; f.padding_bottom = 3; f.gap = 4;
  const auto a = s::ObjectId::fromUint64(1), b = s::ObjectId::fromUint64(2);
  l::LayoutNode text; text.measurementKey = 1; l::LayoutNode icon; icon.width = {l::LayoutSizing::kFixed, 10}; icon.height = {l::LayoutSizing::kFixed, 5};
  f.children = {{a, fill(), {}}};
  const auto measure = [](std::size_t, std::optional<double> width) -> std::optional<l::LayoutSize> {
    if (!width || *width <= 0) return {};
    return l::LayoutSize{*width, std::ceil(60 / *width) * 10};
  };
  auto n = adapt(f, {{a, text}, {b, icon}}); auto r = l::solveFrameLayout(*n, measure);
  require(r.root && r.root->height == 34 && r.root->children[0].height == 20 && r.root->children[1].y == 26, "vertical padding and text reflow");
  f.width = fixed(30); n = adapt(f, {{a, text}, {b, icon}}); r = l::solveFrameLayout(*n, measure);
  require(r.root && r.root->height == 44 && r.root->children[1].y == 36, "narrower parent reflows sibling");
  n = adapt(f, {{b, icon}, {a, text}}); r = l::solveFrameLayout(*n, measure);
  require(r.root && r.root->children[0].width == 10 && r.root->children[1].y == 11, "caller placement order, not constraint order");
  f.width = hug(); n = adapt(f, {{a, text}, {b, icon}}); r = l::solveFrameLayout(*n, measure);
  require(r.error == l::LayoutError::kUnresolvedFill && !r.root, "same-axis hug and fill fails");
}
void invalidsAndText() {
  const auto id = s::ObjectId::fromUint64(1); l::LayoutNode child;
  auto f = frame(); f.children = {{id, fixed(0), {}}};
  auto n = adapt(f, {{id, child}}); require(n.has_value(), "zero text mapping");
  auto measureText = [](std::size_t, std::optional<double> width) -> std::optional<l::LayoutSize> {
    if (width && *width <= 0) return {};
    return l::LayoutSize{20, 10};
  };
  auto r = l::solveFrameLayout(*n, measureText);
  require(r.error == l::LayoutError::kMeasurementFailed && !r.root, "zero-width text requiring measurement fails");
  // Unmarked leaves are deliberately untyped: zero-width non-text is legal.
  f.children[0].height = fixed(10); n = adapt(f, {{id, child}}); r = l::solveFrameLayout(*n, measureText);
  require(r.root && r.root->children[0].width == 0, "non-text fixed zero remains legal");
  n->children[0].requiresMeasurement = true; r = l::solveFrameLayout(*n, measureText);
  require(r.error == l::LayoutError::kMeasurementFailed && !r.root, "text fixed zero rejected after type-aware marking");
  f.children[0].width = {s::DesignSizing::kFixed, {}}; require(!adapt(f, {{id, child}}), "missing fixed value rejected");
  f.children[0].width = {s::DesignSizing::kHug, 0}; require(!adapt(f, {{id, child}}), "hug with value rejected");
  f.children[0].width = fixed(1000001); require(!adapt(f, {{id, child}}), "oversized dimension rejected");
  f.children[0].width = fixed(std::numeric_limits<double>::quiet_NaN()); require(!adapt(f, {{id, child}}), "nonfinite dimension rejected");
  f.children = {{id, {}, {}}}; require(!adapt(f, {{id, child}}), "empty constraint rejected");
  f.children = {{id, fill(), {}}, {id, fill(), {}}}; require(!adapt(f, {{id, child}}), "duplicate constraint rejected");
  f.children = {{s::ObjectId::fromUint64(2), fill(), {}}}; require(!adapt(f, {{id, child}}), "foreign child rejected");
  f.children.clear(); f.width = fill(); require(!adapt(f, {{id, child}}), "frame own fill rejected");
  f.width = fixed(20); f.version = 2; require(!adapt(f, {{id, child}}), "unsupported version rejected");
  f.version = 1; f.axis = s::DesignAxis::kInvalid; require(!adapt(f, {{id, child}}), "invalid axis rejected");
  f.axis = s::DesignAxis::kHorizontal; f.main_align = s::DesignAlign::kInvalid; require(!adapt(f, {{id, child}}), "invalid alignment rejected");
  f.main_align = s::DesignAlign::kStart;
  f.width = fixed(20); f.padding_left = -1; n = adapt(f, {{id, child}}); r = l::solveFrameLayout(*n, measureText);
  require(r.error == l::LayoutError::kInvalidInput && !r.root, "invalid padding rejected by solver");
}
}
int main() { dimensionsAndPresence(); nestedOverride(); orderAndReflow(); invalidsAndText(); }
