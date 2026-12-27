#include "frame_layout_themed_text.hpp"
#include "document_variable_frame_subtree.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"

#include <cmath>
#include <map>
#include <utility>

namespace canvas::interaction::internal {
namespace {
using document_variables::FrameValues;
bool valid(double value) { return std::isfinite(value) && value >= 0 && value <= 1000000; }
void collectBoxes(const LayoutBox& box, const std::vector<semantic::ObjectId>& ids,
                  std::size_t& index, std::vector<FrameObjectBox>& out) {
  out.push_back({ids[index++], box.x, box.y, box.width, box.height});
  for (const auto& child : box.children) collectBoxes(child, ids, index, out);
}
}
AuditedFrameCalculation calculateThemedFrameCandidate(runtime::RuntimeCompositionCore& composition,
    const CanvasEditingRuntime& owner, const semantic::SemanticReadView& view,
    semantic::ObjectId root, const FrameReadBasis& basis) {
  const auto rejected = [](FrameDocumentError error, LayoutError layoutError = LayoutError::kNone) {
    return AuditedFrameCalculation{FrameCandidateStatus::kRejected, error, layoutError, {}};
  };
  const auto matches = [&] {
    return view.isOwnerBound() && view.isCurrent() && owner.ownsSemanticReadView(view) &&
        !basis.document.isZero() && view.documentId() == basis.document && view.generation() == basis.generation &&
        view.resourceEpoch() == basis.resourceEpoch && view.manifestRevision() == basis.manifestRevision;
  };
  if (!matches()) return rejected(FrameDocumentError::kUnavailableView);
  if (view.designStateStatus() != semantic::DesignStateReadStatus::kPresent)
    return rejected(FrameDocumentError::kDynamicStatePresent);
  const auto result = composition.withAuditedDesignText(view, [&](const semantic::DesignStateV1& state,
      std::span<const semantic::ObjectRecord> records, runtime::AuditedDesignTextMeasurer& text) {
    // W19 resolves the only supported dynamic fields. Unsupported variable
    // kinds remain rejected even if no target currently consumes them.
    for (const auto& variable : state.variables)
      if (variable.type != semantic::VariableType::kSpacing || !std::holds_alternative<double>(variable.default_value))
        return rejected(FrameDocumentError::kDynamicStatePresent);
    for (const auto& mode : state.modes)
      for (const auto& value : mode.values)
        if (!std::holds_alternative<double>(value.value)) return rejected(FrameDocumentError::kDynamicStatePresent);
    const auto resolved = document_variables::calculateFrameSubtreeValues(state, records, root);
    if (resolved.error != document_variables::FrameSubtreeError::none || !resolved.entries)
      return rejected(FrameDocumentError::kDynamicStatePresent);
    auto candidate = stageFrameReadRecords(records, root);
    if (!candidate.root) return rejected(candidate.error);
    std::map<semantic::ObjectId, FrameValues> values;
    for (const auto& entry : *resolved.entries) {
      const auto& v = entry.values;
      if (!valid(v.gap) || !valid(v.left) || !valid(v.top) || !valid(v.right) || !valid(v.bottom) ||
          !values.emplace(entry.id, v).second) return rejected(FrameDocumentError::kInvalidConstraint);
    }
    std::size_t index = 0, applied = 0;
    const auto apply = [&](auto&& self, LayoutNode& node) -> bool {
      if (index >= candidate.preorder.size()) return false;
      const auto id = candidate.preorder[index++];
      const auto it = values.find(id);
      if (node.container) {
        if (it == values.end()) return false;
        node.gap = it->second.gap;
        node.padding = {it->second.left, it->second.top, it->second.right, it->second.bottom};
        ++applied;
      } else if (it != values.end()) return false;
      for (auto& child : node.children) if (!self(self, child)) return false;
      return true;
    };
    if (!apply(apply, *candidate.root) || index != candidate.preorder.size() || applied != values.size())
      return rejected(FrameDocumentError::kInvalidConstraint);
    LayoutMeasure measure = [&](std::size_t key, std::optional<double> width) -> std::optional<LayoutSize> {
      if (key >= candidate.textRecords.size()) return {};
      // Even in the current spacing-only gate, resolve text through the
      // owner-scoped projection; this is not permission to admit bindings.
      const auto size = text.measureThemed(candidate.textRecords[key].id, width);
      if (!size) return {};
      return LayoutSize{size->width, size->height};
    };
    const auto solved = solveFrameLayout(*candidate.root, measure);
    if (!solved.root) return rejected(FrameDocumentError::kLayoutFailed, solved.error);
    std::vector<FrameObjectBox> boxes; boxes.reserve(candidate.preorder.size());
    index = 0; collectBoxes(*solved.root, candidate.preorder, index, boxes);
    return AuditedFrameCalculation{FrameCandidateStatus::kNeedsFinalValidation,
        FrameDocumentError::kNone, LayoutError::kNone, std::move(boxes)};
  });
  if (!result || !matches()) return rejected(FrameDocumentError::kUnavailableView);
  return *result;
}
} // namespace canvas::interaction::internal
