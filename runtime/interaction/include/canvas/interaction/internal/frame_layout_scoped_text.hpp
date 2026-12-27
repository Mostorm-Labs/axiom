#pragma once

#include "canvas/interaction/internal/frame_layout_document.hpp"

#include <optional>
#include <string>
#include <vector>

namespace canvas::runtime { class RuntimeCompositionCore; }
namespace canvas::interaction::internal {
struct FrameFontEvidence final {
  semantic::ResourceId id{};
  std::uint64_t generation = 0;
  std::string sha256;
  int collectionIndex = 0;
  std::size_t glyphCount = 0;
};
struct ScopedFrameTextMeasurement final {
  double width = 0, height = 0;
  std::string layoutDigest;
  FrameReadBasis basis;
  std::vector<FrameFontEvidence> fonts;
};
// Synchronous private measurement of a root-level ordinary RichText record only.
// It does not authorize layout, resolve variables or admit component instances.
// The owner and view must remain alive on their owner thread for this call.
[[nodiscard]] std::optional<ScopedFrameTextMeasurement> measureScopedFrameText(
    runtime::RuntimeCompositionCore&, const CanvasEditingRuntime&,
    const semantic::SemanticReadView&, semantic::ObjectId, double width, const FrameReadBasis&) noexcept;
} // namespace canvas::interaction::internal
