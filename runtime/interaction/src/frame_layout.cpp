#include "canvas/interaction/internal/frame_layout.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace canvas::interaction::internal {
namespace {
// Depth counts edges from the root; the node budget includes root and leaves.
constexpr std::size_t kMaxDepth = 32;
constexpr std::size_t kMaxNodes = 4096;
constexpr double kMaxMagnitude = 1000000;

bool valid(double v) { return std::isfinite(v) && v >= 0 && v <= kMaxMagnitude; }
bool validCoordinate(double v) { return std::isfinite(v) && std::abs(v) <= kMaxMagnitude; }
bool validDimension(const LayoutDimension& d) {
  switch (d.sizing) {
    case LayoutSizing::kFixed: return valid(d.value);
    case LayoutSizing::kHug:
    case LayoutSizing::kFill: return true;
  }
  return false;
}
const LayoutDimension& widthForParent(const LayoutNode& n) { return n.parentWidth ? *n.parentWidth : n.width; }
const LayoutDimension& heightForParent(const LayoutNode& n) { return n.parentHeight ? *n.parentHeight : n.height; }
bool validAlign(LayoutAlign a) {
  return a == LayoutAlign::kStart || a == LayoutAlign::kCenter || a == LayoutAlign::kEnd;
}
double offset(LayoutAlign a, double remainder) {
  if (a == LayoutAlign::kCenter) return remainder / 2;
  if (a == LayoutAlign::kEnd) return remainder;
  return 0;
}
std::optional<double> resolve(const LayoutDimension& d, std::optional<double> allocated) {
  if (d.sizing == LayoutSizing::kFixed) return d.value;
  if (d.sizing == LayoutSizing::kFill) return allocated;
  return std::nullopt;
}

struct Solver {
  const LayoutMeasure& measure;
  LayoutError error = LayoutError::kNone;
  std::size_t count = 0;

  std::optional<LayoutBox> run(const LayoutNode& n, std::optional<double> allocatedWidth,
                               std::optional<double> allocatedHeight, std::size_t depth) {
    if (depth > kMaxDepth || ++count > kMaxNodes) { error = LayoutError::kLimitExceeded; return {}; }
    if (!validDimension(n.width) || !validDimension(n.height) ||
        (n.parentWidth && !validDimension(*n.parentWidth)) ||
        (n.parentHeight && !validDimension(*n.parentHeight)) ||
        (depth == 0 && (n.parentWidth || n.parentHeight)) ||
        !valid(n.padding.left) || !valid(n.padding.right) || !valid(n.padding.top) ||
        !valid(n.padding.bottom) || !valid(n.gap) || !validAlign(n.mainAlign) ||
        !validAlign(n.crossAlign) || (n.axis != LayoutAxis::kHorizontal && n.axis != LayoutAxis::kVertical) ||
        (!n.container && !n.children.empty()) || (n.container && n.requiresMeasurement)) { error = LayoutError::kInvalidInput; return {}; }
    const auto& widthSpec = depth ? widthForParent(n) : n.width;
    const auto& heightSpec = depth ? heightForParent(n) : n.height;
    auto width = resolve(widthSpec, allocatedWidth);
    auto height = resolve(heightSpec, allocatedHeight);
    if ((widthSpec.sizing == LayoutSizing::kFill && !width) ||
        (heightSpec.sizing == LayoutSizing::kFill && !height)) { error = LayoutError::kUnresolvedFill; return {}; }
    if (!n.container) {
      if (!width || !height || n.requiresMeasurement) {
        auto size = measure ? measure(n.measurementKey, width) : std::nullopt;
        if (!size || !valid(size->width) || !valid(size->height)) { error = LayoutError::kMeasurementFailed; return {}; }
        if (!width) width = size->width;
        if (!height) height = size->height;
      }
      return LayoutBox{0, 0, *width, *height, {}};
    }
    if (n.children.size() > kMaxNodes - count) { error = LayoutError::kLimitExceeded; return {}; }
    const bool horizontal = n.axis == LayoutAxis::kHorizontal;
    const double mainPadding = horizontal ? n.padding.left + n.padding.right : n.padding.top + n.padding.bottom;
    const double crossPadding = horizontal ? n.padding.top + n.padding.bottom : n.padding.left + n.padding.right;
    const auto mainSize = horizontal ? width : height;
    const auto crossSize = horizontal ? height : width;
    const std::optional<double> innerMain = mainSize ? std::optional<double>(std::max(0.0, *mainSize - mainPadding)) : std::nullopt;
    const std::optional<double> innerCross = crossSize ? std::optional<double>(std::max(0.0, *crossSize - crossPadding)) : std::nullopt;
    const double gaps = n.children.empty() ? 0 : n.gap * static_cast<double>(n.children.size() - 1);
    if (!valid(mainPadding) || !valid(crossPadding) || !valid(gaps)) { error = LayoutError::kInvalidInput; return {}; }
    std::vector<LayoutBox> boxes(n.children.size());
    double usedMain = gaps, usedCross = 0;
    std::size_t fills = 0;
    for (std::size_t i = 0; i < n.children.size(); ++i) {
      const auto& child = n.children[i];
      const auto& mainDimension = horizontal ? widthForParent(child) : heightForParent(child);
      if (mainDimension.sizing == LayoutSizing::kFill) { ++fills; continue; }
      auto box = run(child, horizontal ? std::nullopt : innerCross,
                     horizontal ? innerCross : std::nullopt, depth + 1);
      if (!box) return {};
      usedMain += horizontal ? box->width : box->height;
      usedCross = std::max(usedCross, horizontal ? box->height : box->width);
      boxes[i] = std::move(*box);
    }
    if (fills && !innerMain) { error = LayoutError::kUnresolvedFill; return {}; }
    if (!valid(usedMain)) { error = LayoutError::kInvalidInput; return {}; }
    const double share = fills ? std::max(0.0, *innerMain - usedMain) / static_cast<double>(fills) : 0;
    for (std::size_t i = 0; i < n.children.size(); ++i) {
      const auto& child = n.children[i];
      if ((horizontal ? widthForParent(child) : heightForParent(child)).sizing != LayoutSizing::kFill) continue;
      auto box = run(child, horizontal ? std::optional<double>(share) : innerCross,
                     horizontal ? innerCross : std::optional<double>(share), depth + 1);
      if (!box) return {};
      usedMain += horizontal ? box->width : box->height;
      usedCross = std::max(usedCross, horizontal ? box->height : box->width);
      boxes[i] = std::move(*box);
    }
    const double resultMain = mainSize.value_or(usedMain + mainPadding);
    const double resultCross = crossSize.value_or(usedCross + crossPadding);
    if (!valid(resultMain) || !valid(resultCross) || !valid(usedMain)) { error = LayoutError::kInvalidInput; return {}; }
    const double actualInnerMain = std::max(0.0, resultMain - mainPadding);
    const double actualInnerCross = std::max(0.0, resultCross - crossPadding);
    double cursor = (horizontal ? n.padding.left : n.padding.top) + offset(n.mainAlign, actualInnerMain - usedMain);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
      auto& box = boxes[i];
      const double cross = (horizontal ? n.padding.top : n.padding.left) +
          offset(n.crossAlign, actualInnerCross - (horizontal ? box.height : box.width));
      box.x = horizontal ? cursor : cross;
      box.y = horizontal ? cross : cursor;
      if (!validCoordinate(box.x) || !validCoordinate(box.y)) { error = LayoutError::kInvalidInput; return {}; }
      if (i + 1 < boxes.size()) {
        cursor += (horizontal ? box.width : box.height) + n.gap;
        if (!validCoordinate(cursor)) { error = LayoutError::kInvalidInput; return {}; }
      }
    }
    return LayoutBox{0, 0, horizontal ? resultMain : resultCross,
                     horizontal ? resultCross : resultMain, std::move(boxes)};
  }
};
}  // namespace

LayoutResult solveFrameLayout(const LayoutNode& root, const LayoutMeasure& measure) {
  Solver solver{measure};
  auto box = solver.run(root, {}, {}, 0);
  return {solver.error, std::move(box)};
}
}  // namespace canvas::interaction::internal
