#pragma once
#include "document_variable_frame_subtree.hpp"
#include "canvas/semantic/semantic_read_view.hpp"

namespace canvas::interaction {
class CanvasEditingRuntime;
namespace document_variables {
enum class FrameSubtreeReadIssue { ready, unavailable, stale, foreign_owner, invalid_basis, rejected };
struct FrameSubtreeReadValue final {
    semantic::DocumentId document;
    semantic::SemanticGeneration generation;
    std::uint64_t resource_epoch, manifest_revision;
    std::vector<FrameSubtreeEntry> entries;
};
struct FrameSubtreeReadResult final {
    FrameSubtreeReadIssue issue = FrameSubtreeReadIssue::unavailable;
    FrameSubtreeError reason = FrameSubtreeError::none;
    FrameValueError detail = FrameValueError::none;
    std::optional<FrameSubtreeReadValue> value;
};
// Diagnostic single-owner read; ready still needs final graph validation and
// is not a transferable W17 layout input or an authorization.
// W17 must instead call calculateFrameSubtreeValues on the state and records
// of its existing audited text callback and consume the result before return.
[[nodiscard]] FrameSubtreeReadResult readFrameSubtreeValues(const CanvasEditingRuntime&,
    const semantic::SemanticReadView&, semantic::DocumentId, semantic::SemanticGeneration,
    semantic::ObjectId root) noexcept;
}
}
