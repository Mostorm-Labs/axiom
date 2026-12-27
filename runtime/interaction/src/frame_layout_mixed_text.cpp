#include "frame_layout_mixed_text.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"

#include <cmath>
#include <algorithm>
#include <map>
#include <vector>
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
AuditedFrameCalculation calculateMixedFrameCandidate(runtime::RuntimeCompositionCore& composition,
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
  const auto result = composition.withAuditedDesignText(view, [&](const semantic::DesignStateV1&,
      std::span<const semantic::ObjectRecord> records, runtime::AuditedDesignTextMeasurer& text) {
    // The shared owner performs classification exactly once using its own
    // non-resettable, prepaid budget and tracks successful themed coverage.
    const auto resolved = text.resolveFrameTextSubtree(root);
    if (!resolved) return rejected(FrameDocumentError::kDynamicStatePresent);
    auto candidate = stageFrameReadRecords(records, root);
    if (!candidate.root) return rejected(candidate.error);
    std::map<semantic::ObjectId, FrameValues> values;
    for (const auto& entry : resolved->frames) {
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
    const auto& required = resolved->textObjects;
    if (required.size() > 4096 || !std::is_sorted(required.begin(), required.end()) ||
        std::adjacent_find(required.begin(), required.end()) != required.end())
      return rejected(FrameDocumentError::kInvalidConstraint);
    std::vector<std::uint8_t> covered(required.size(), 0);
    const auto indexFor = [&](semantic::ObjectId id) -> std::optional<std::size_t> {
      const auto it = std::lower_bound(required.begin(), required.end(), id);
      if (it == required.end() || *it != id) return {};
      return static_cast<std::size_t>(it - required.begin());
    };
    LayoutMeasure measure = [&](std::size_t key, std::optional<double> width) -> std::optional<LayoutSize> {
      if (key >= candidate.textRecords.size()) return {};
      // Projection and coverage are performed by the same audited scope.
      const auto size = text.measureThemed(candidate.textRecords[key].id, width);
      if (!size) return {};
      if (const auto i = indexFor(candidate.textRecords[key].id)) covered[*i] = 1;
      return LayoutSize{size->width, size->height};
    };
    const auto solved = solveFrameLayout(*candidate.root, measure);
    if (!solved.root) return rejected(FrameDocumentError::kLayoutFailed, solved.error);
    // The classifier includes bound text outside the requested Frame and
    // text that a future solver might not probe (including fixed dimensions).
    // Cover each in this same scope; finish independently checks coverage.
    for (const auto& record : records) {
      const auto i = indexFor(record.id);
      if (!i || covered[*i]) continue;
      const auto* content = std::get_if<semantic::RichTextContent>(&record.content);
      if (record.kind != semantic::ObjectKind::kRichText || !content)
        return rejected(FrameDocumentError::kInvalidConstraint);
      std::optional<double> width;
      if (content->layout) width = content->layout->wrap_width;
      if (!text.measureThemed(record.id, width)) return rejected(FrameDocumentError::kUnverifiedResources);
      covered[*i] = 1;
    }
    if (std::find(covered.begin(), covered.end(), 0) != covered.end())
      return rejected(FrameDocumentError::kInvalidConstraint);
    std::vector<FrameObjectBox> boxes; boxes.reserve(candidate.preorder.size());
    index = 0; collectBoxes(*solved.root, candidate.preorder, index, boxes);
    return AuditedFrameCalculation{FrameCandidateStatus::kNeedsFinalValidation,
        FrameDocumentError::kNone, LayoutError::kNone, std::move(boxes)};
  });
  if (!result || !matches()) return rejected(FrameDocumentError::kUnavailableView);
  return *result;
}
} // namespace canvas::interaction::internal
