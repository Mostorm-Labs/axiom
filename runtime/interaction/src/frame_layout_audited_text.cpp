#include "frame_layout_audited_text.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"

#include <utility>

namespace canvas::interaction::internal {
namespace {
void collectBoxes(const LayoutBox& box, const std::vector<semantic::ObjectId>& ids,
                  std::size_t& index, std::vector<FrameObjectBox>& out) {
  out.push_back({ids[index++], box.x, box.y, box.width, box.height});
  for (const auto& child : box.children) collectBoxes(child, ids, index, out);
}
}
AuditedFrameCalculation calculateAuditedFrameCandidate(runtime::RuntimeCompositionCore& composition,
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
    auto candidate = mapFrameReadRecords(state, records, root);
    if (!candidate.root) return rejected(candidate.error);
    LayoutMeasure measure = [&](std::size_t key, std::optional<double> width) -> std::optional<LayoutSize> {
      if (key >= candidate.textRecords.size()) return {};
      const auto value = text.measure(candidate.textRecords[key].id, width);
      if (!value) return {};
      return LayoutSize{value->width, value->height};
    };
    const auto solved = solveFrameLayout(*candidate.root, measure);
    if (!solved.root) return rejected(FrameDocumentError::kLayoutFailed, solved.error);
    std::vector<FrameObjectBox> boxes;
    boxes.reserve(candidate.preorder.size());
    std::size_t index = 0;
    collectBoxes(*solved.root, candidate.preorder, index, boxes);
    // This is retained for diagnostics and test assertions only. The audited
    // resource scope does not itself approve the design graph for rendering.
    return AuditedFrameCalculation{FrameCandidateStatus::kNeedsFinalValidation,
        FrameDocumentError::kNone, LayoutError::kNone, std::move(boxes)};
  });
  if (!result || !matches()) return rejected(FrameDocumentError::kUnavailableView);
  return *result;
}
} // namespace canvas::interaction::internal
