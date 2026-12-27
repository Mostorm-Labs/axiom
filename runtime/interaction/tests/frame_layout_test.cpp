#include "canvas/interaction/internal/frame_layout.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace canvas::interaction::internal;
namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}
LayoutDimension fixed(double n) { return {LayoutSizing::kFixed, n}; }
LayoutDimension fill() { return {LayoutSizing::kFill, 0}; }
LayoutNode leaf(std::size_t key) { LayoutNode n; n.measurementKey = key; return n; }
LayoutMeasure measure = [](std::size_t key, std::optional<double> width) -> std::optional<LayoutSize> {
  // Explicit fixture for a text owner: content is key*10 wide and 10 high per line.
  const double natural = static_cast<double>(key) * 10;
  if (width && *width > 0 && *width < natural)
    return LayoutSize{*width, std::ceil(natural / *width) * 10};
  return LayoutSize{natural, 10};
};
void emptyFrameSizing() {
  LayoutNode frame; frame.container = true;
  frame.axis = LayoutAxis::kVertical; frame.padding = {3, 5, 7, 11}; frame.gap = 99;
  unsigned calls = 0;
  const LayoutMeasure unused = [&](std::size_t, std::optional<double>) -> std::optional<LayoutSize> {
    ++calls; return {};
  };
  auto result = solveFrameLayout(frame, unused);
  require(result.root && result.root->width == 10 && result.root->height == 16 &&
          result.root->children.empty() && calls == 0, "empty hug is padding without measurement");
  frame.axis = LayoutAxis::kHorizontal; frame.width = fixed(0); frame.height = fixed(30);
  result = solveFrameLayout(frame, unused);
  require(result.root && result.root->width == 0 && result.root->height == 30 && calls == 0,
          "empty fixed Frame permits zero and does not clamp padding");
  frame.width = {}; frame.height = fixed(0);
  result = solveFrameLayout(frame, unused);
  require(result.root && result.root->width == 10 && result.root->height == 0 && calls == 0,
          "empty Frame resolves each axis independently");
  frame.padding.left = 600000; frame.padding.right = 600000;
  result = solveFrameLayout(frame, unused);
  require(!result.root && result.error == LayoutError::kInvalidInput && calls == 0,
          "empty Frame rejects excessive derived padding sum");
}
void nestedAndReflow() {
  LayoutNode column; column.container = true; column.axis = LayoutAxis::kVertical;
  column.width = fill(); column.padding = {2, 3, 2, 3}; column.gap = 4;
  auto text = leaf(8); text.width = fill();
  auto icon = leaf(2); column.children = {text, icon};
  LayoutNode root; root.container = true; root.axis = LayoutAxis::kVertical;
  root.width = fixed(54); root.padding = {5, 5, 5, 5}; root.children = {column};
  auto result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kNone && result.root.has_value(), "nested solve");
  const auto& r = *result.root; const auto& c = r.children[0];
  require(r.width == 54 && r.height == 50 && c.x == 5 && c.y == 5 && c.width == 44 && c.height == 40, "nested hug geometry");
  require(c.children[0].x == 2 && c.children[0].y == 3 && c.children[0].width == 40 && c.children[0].height == 20, "wrapped text geometry");
  require(c.children[1].x == 2 && c.children[1].y == 27, "nested gap");
  root.width = fixed(34);
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->height == 70 && result.root->children[0].children[0].height == 40, "container resize reflows text");
  root.children[0].children[0].measurementKey = 2;
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->height == 40 && result.root->children[0].children[1].y == 17, "text change reflows ancestors and sibling");
  root.children[0].gap = 11;
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->height == 47 && result.root->children[0].children[1].y == 24,
          "spacing change reflows nested ancestors and sibling");
}
void alignmentAndFill() {
  LayoutNode root; root.container = true; root.width = fixed(100); root.height = fixed(40);
  root.padding = {5, 5, 5, 5}; root.gap = 10; root.crossAlign = LayoutAlign::kEnd;
  auto a = leaf(1); auto b = leaf(2); b.width = fill(); auto c = leaf(1); c.width = fill();
  root.children = {a, b, c};
  auto result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].x == 5 && result.root->children[0].y == 25, "cross end alignment");
  require(result.root->children[1].x == 25 && result.root->children[1].width == 30 &&
          result.root->children[2].x == 65 && result.root->children[2].width == 30, "equal fill shares and gaps");
  root.children = {a}; root.mainAlign = LayoutAlign::kCenter; root.crossAlign = LayoutAlign::kCenter;
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].x == 45 && result.root->children[0].y == 15, "center alignment");
  root.mainAlign = LayoutAlign::kEnd;
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].x == 85, "main end alignment");
  root.width = fixed(5);
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].x == -5, "overflow remains aligned, not clamped");
}
void parentOverride() {
  LayoutNode root; root.container = true; root.width = fixed(100); root.height = fixed(50);
  LayoutNode nested; nested.container = true; nested.width = fixed(12); nested.height = fixed(20);
  nested.parentWidth = fill(); nested.children = {leaf(1)}; nested.children[0].width = fill();
  root.children = {nested};
  auto result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].width == 100 &&
          result.root->children[0].children[0].width == 100, "parent fill overrides nested fixed size for this solve");
  require(root.children[0].width.value == 12, "override leaves authored size untouched");
  root.children[0].parentWidth = fixed(30);
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].width == 30 &&
          result.root->children[0].children[0].width == 30, "parent fixed override");
  root.children[0].parentWidth.reset(); root.children[0].children[0].width = fixed(1);
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].width == 12, "absent override uses own size");
  root.parentWidth = fill();
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kInvalidInput && !result.root, "root cannot have a parent constraint");
}
void invalidInputs() {
  LayoutNode root; root.container = true; root.children = {leaf(1)}; root.children[0].width = fill();
  auto r = solveFrameLayout(root, measure);
  require(r.error == LayoutError::kUnresolvedFill && !r.root, "hug/fill cycle rejected");
  root.width = fixed(20); root.height = {}; root.children[0].height = fill();
  r = solveFrameLayout(root, measure);
  require(r.error == LayoutError::kUnresolvedFill && !r.root, "cross-axis hug/fill cycle rejected");
  root.gap = std::numeric_limits<double>::quiet_NaN();
  r = solveFrameLayout(root, measure);
  require(r.error == LayoutError::kInvalidInput && !r.root, "nonfinite rejected");
  auto n = leaf(1); r = solveFrameLayout(n, {});
  require(r.error == LayoutError::kMeasurementFailed && !r.root, "missing measurement rejected");
  r = solveFrameLayout(n, [](std::size_t, std::optional<double>) -> std::optional<LayoutSize> { return LayoutSize{-1, 1}; });
  require(r.error == LayoutError::kMeasurementFailed && !r.root, "invalid measurement rejected");
  n.width = fill(); r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kUnresolvedFill && !r.root, "root fill rejected");
  n = leaf(1);
  for (int i = 0; i < 32; ++i) { LayoutNode parent; parent.container = true; parent.children.push_back(std::move(n)); n = std::move(parent); }
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kNone && r.root, "32 edges accepted");
  { LayoutNode parent; parent.container = true; parent.children.push_back(std::move(n)); n = std::move(parent); }
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kLimitExceeded && !r.root, "depth budget enforced");
  n = {}; n.container = true; n.children.resize(4095);
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kNone && r.root, "4096 nodes accepted");
  n = {}; n.container = true; n.children.resize(4096);
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kLimitExceeded && !r.root, "node budget enforced before allocation");
  n = {}; n.container = true; n.width = fixed(10); n.children = {leaf(1), leaf(1)};
  n.gap = std::numeric_limits<double>::max(); n.children.push_back(leaf(1));
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kInvalidInput && !r.root, "overflow rejected");
  n = leaf(1); n.width = fixed(1000001);
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kInvalidInput && !r.root, "oversized fixed input rejected");
  n = {}; n.container = true; n.padding.left = 600000; n.padding.right = 600000;
  r = solveFrameLayout(n, measure);
  require(r.error == LayoutError::kInvalidInput && !r.root, "oversized computed extent rejected");
}
void fixedTextMustBeValidated() {
  LayoutNode root; root.container = true; root.width = fixed(100); root.height = fixed(50);
  auto text = leaf(1); text.width = fixed(0); text.height = fixed(10); text.requiresMeasurement = true;
  root.children = {text};
  const auto measured = [](std::size_t, std::optional<double> width) -> std::optional<LayoutSize> {
    if (!width || *width <= 0) return {};
    return LayoutSize{*width, 10};
  };
  const auto result = solveFrameLayout(root, measured);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "fixed zero width text requires measurement");
  root.children[0].requiresMeasurement = false;
  const auto nonText = solveFrameLayout(root, measured);
  require(nonText.root && nonText.root->children[0].width == 0, "fixed zero width non-text remains valid");
}
}  // namespace
int main() { emptyFrameSizing(); nestedAndReflow(); alignmentAndFill(); parentOverride(); invalidInputs(); fixedTextMustBeValidated(); }
