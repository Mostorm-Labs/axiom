#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

// Transient solver inputs and outputs only. They are not a document schema or SDK API.
namespace canvas::interaction::internal {

enum class LayoutAxis { kHorizontal, kVertical };
enum class LayoutSizing { kFixed, kHug, kFill };
enum class LayoutAlign { kStart, kCenter, kEnd };
struct LayoutDimension final {
  LayoutSizing sizing = LayoutSizing::kHug;
  double value = 0;  // Used only for fixed sizing.
};
struct LayoutSize final { double width = 0; double height = 0; };
struct LayoutInsets final { double left = 0; double top = 0; double right = 0; double bottom = 0; };
struct LayoutNode final {
  LayoutDimension width, height;
  // Optional constraints authored by the immediate parent. These override the
  // node's own sizing only for this solve; the node itself is unchanged.
  std::optional<LayoutDimension> parentWidth, parentHeight;
  // A leaf requests intrinsic measurement with an optional resolved width, so
  // the text owner can wrap and return the resulting height. The index is an
  // opaque caller-owned key, not an object identity.
  std::size_t measurementKey = 0;
  // Text and other resource-backed leaves must validate their measurement even
  // when both dimensions are fixed. Containers do not use this flag.
  bool requiresMeasurement = false;
  bool container = false;
  LayoutAxis axis = LayoutAxis::kHorizontal;
  LayoutAlign mainAlign = LayoutAlign::kStart;
  LayoutAlign crossAlign = LayoutAlign::kStart;
  LayoutInsets padding;
  double gap = 0;
  std::vector<LayoutNode> children;
};
struct LayoutBox final {
  double x = 0, y = 0, width = 0, height = 0;
  std::vector<LayoutBox> children;  // Coordinates relative to the parent.
};
enum class LayoutError { kNone, kInvalidInput, kUnresolvedFill, kMeasurementFailed, kLimitExceeded };
struct LayoutResult final {
  LayoutError error = LayoutError::kNone;
  std::optional<LayoutBox> root;
};
using LayoutMeasure = std::function<std::optional<LayoutSize>(std::size_t, std::optional<double>)>;

// Pure calculation. Failure returns no partial tree. Inputs must already be
// resolved by the owners of references, variables, and text resources.
[[nodiscard]] LayoutResult solveFrameLayout(const LayoutNode&, const LayoutMeasure&);

}  // namespace canvas::interaction::internal
