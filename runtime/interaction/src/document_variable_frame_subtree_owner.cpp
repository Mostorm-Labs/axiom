#include "document_variable_frame_subtree_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include <utility>

namespace canvas::interaction::document_variables {
FrameSubtreeReadResult readFrameSubtreeValues(const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::DocumentId document,
    semantic::SemanticGeneration generation, semantic::ObjectId root) noexcept {
    using I = FrameSubtreeReadIssue;
    if (!view.isOwnerBound()) return {};
    if (!view.isCurrent()) return {I::stale, {}, {}, {}};
    if (!owner.ownsSemanticReadView(view)) return {I::foreign_owner, {}, {}, {}};
    if (document.isZero() || view.documentId() != document || view.generation() != generation)
        return {I::invalid_basis, {}, {}, {}};
    if (root.isZero()) return {I::rejected, FrameSubtreeError::invalid_graph, {}, {}};
    const auto epoch = view.resourceEpoch(), revision = view.manifestRevision();
    if (!epoch || !revision) return {};
    auto candidate = owner.withAuditedDesignDocument(view, [&](const semantic::DesignStateV1& state,
        std::span<const semantic::ObjectRecord> records, const semantic::ResourceManifest&) {
        return calculateFrameSubtreeValues(state, records, root);
    });
    if (!view.isCurrent() || !owner.ownsSemanticReadView(view) || view.documentId() != document ||
        view.generation() != generation || view.resourceEpoch() != epoch || view.manifestRevision() != revision)
        return {I::stale, {}, {}, {}};
    if (!candidate) return {};
    if (candidate->error != FrameSubtreeError::none || !candidate->entries)
        return {I::rejected, candidate->error, candidate->reason, {}};
    return {I::ready, FrameSubtreeError::none, FrameValueError::none,
            FrameSubtreeReadValue{document, generation, *epoch, *revision, std::move(*candidate->entries)}};
}
} // namespace canvas::interaction::document_variables
