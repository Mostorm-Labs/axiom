#include "frame_layout_candidate.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"

namespace canvas::interaction::internal {
FrameReadCandidate prepareAuditedFrameReadCandidate(const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::ObjectId root, const FrameReadBasis& basis) {
  const auto rejected = [](FrameDocumentError error) { return FrameReadCandidate{FrameCandidateStatus::kRejected, error, {}, {}, {}}; };
  const auto matches = [&] {
    return view.isOwnerBound() && view.isCurrent() && owner.ownsSemanticReadView(view) &&
        !basis.document.isZero() && view.documentId() == basis.document && view.generation() == basis.generation &&
        view.resourceEpoch() == basis.resourceEpoch && view.manifestRevision() == basis.manifestRevision;
  };
  if (!matches()) return rejected(FrameDocumentError::kUnavailableView);
  if (view.designStateStatus() != semantic::DesignStateReadStatus::kPresent)
    return rejected(FrameDocumentError::kDynamicStatePresent);
  const auto result = owner.withAuditedDesignDocument(view, [&](const semantic::DesignStateV1& state,
      std::span<const semantic::ObjectRecord> records, const semantic::ResourceManifest&) {
    return mapFrameReadRecords(state, records, root);
  });
  if (!result || !matches()) return rejected(FrameDocumentError::kUnavailableView);
  auto candidate = *result;
  // The shared bounded same-graph audit explicitly still needs final cross-domain
  // validation. This is not a layout result or an admission decision.
  if (candidate.status == FrameCandidateStatus::kNeedsAudit)
    candidate.status = FrameCandidateStatus::kNeedsFinalValidation;
  return candidate;
}
} // namespace canvas::interaction::internal
