#pragma once

#include "canvas/interaction/internal/frame_layout.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/text/text_layout.hpp"

#include <vector>

namespace canvas::interaction { class CanvasEditingRuntime; }
namespace canvas::interaction::internal {
enum class FrameDocumentError { kNone, kUnavailableView, kForeignOwner, kStaleBasis, kDynamicStatePresent, kUnverifiedResources, kInvalidHierarchy, kUnsupportedObject, kInvalidConstraint, kLayoutFailed };
struct FrameReadBasis final {
  semantic::DocumentId document;
  semantic::SemanticGeneration generation;
  std::uint64_t resourceEpoch = 0, manifestRevision = 0;
};
struct FrameObjectBox final {
  semantic::ObjectId id{};
  double x = 0, y = 0, width = 0, height = 0; // Parent-local coordinates.
};
struct FrameDocumentLayout final {
  FrameDocumentError error = FrameDocumentError::kNone;
  LayoutError layoutError = LayoutError::kNone;
  std::vector<FrameObjectBox> boxes; // Preorder; empty on any failure.
  semantic::SemanticGeneration generation{};
  FrameReadBasis basis{};
};
// Owner and view must outlive this synchronous call. Never retain the borrow
// across a mutation, close or destruction. The copied output has no durable
// owner identity, so it is not a transferable or cacheable authorization and
// must not be published for another owner. Resources and dynamic state are not
// admitted without future owner-bound proof.
[[nodiscard]] FrameDocumentLayout layoutFrameDocument(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&, semantic::ObjectId root,
    text::RichTextLayoutService&, const FrameReadBasis&);
[[nodiscard]] FrameDocumentLayout layoutFrameFromOwner(
    const CanvasEditingRuntime&, semantic::ObjectId root,
    text::RichTextLayoutService&, const FrameReadBasis&);
} // namespace canvas::interaction::internal
