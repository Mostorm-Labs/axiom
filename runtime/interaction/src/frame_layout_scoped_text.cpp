#include "canvas/interaction/internal/frame_layout_scoped_text.hpp"
#include "canvas/text/internal/scoped_font_observation.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/semantic/rich_text_state.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace canvas::interaction::internal {
std::optional<ScopedFrameTextMeasurement> measureScopedFrameText(
    runtime::RuntimeCompositionCore& composition, const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::ObjectId id, double width,
    const FrameReadBasis& basis) noexcept {
  if (!std::isfinite(width) || width <= 0 || width > 1000000) return {};
  const float measuredWidth = static_cast<float>(width);
  if (!std::isfinite(measuredWidth) || measuredWidth <= 0) return {};
  try {
    const auto* manifest = view.manifest();
    const auto valid = [&] {
      return view.isOwnerBound() && view.isCurrent() && owner.ownsSemanticReadView(view) &&
          !basis.document.isZero() && view.documentId() == basis.document && view.generation() == basis.generation &&
          view.resourceEpoch() == basis.resourceEpoch && view.manifestRevision() == basis.manifestRevision &&
          manifest && view.manifest() == manifest && manifest->manifest_revision == basis.manifestRevision &&
          view.designStateStatus() == semantic::DesignStateReadStatus::kAbsent;
    };
    if (!valid() || id.isZero()) return {};
    const auto* borrowed = view.find(id);
    if (!valid() || !borrowed || borrowed->id != id || borrowed->kind != semantic::ObjectKind::kRichText ||
        borrowed->placement.parent_id || !borrowed->placement.order_key.isValid() ||
        !std::holds_alternative<semantic::RichTextContent>(borrowed->content)) return {};
    const auto record = *borrowed;
    if (!valid() || !semantic::validRichTextLayoutState(record.kind_version, std::get<semantic::RichTextContent>(record.content))) return {};
    auto scoped = composition.withSemanticTextResources(view, [&](text::RichTextLayoutService& service,
                                                                  const runtime::ResourceProvider& provider)
        -> std::optional<ScopedFrameTextMeasurement> {
      if (!valid()) return {};
      const auto snapshot = service.resolveFrameMeasurement(id, std::get<semantic::RichTextContent>(record.content), measuredWidth);
      if (!valid() || !snapshot || !snapshot->diagnostics.empty() || snapshot->usesSubstitutedFont || snapshot->overflow ||
          snapshot->runs.empty() || snapshot->fonts.empty()) return {};
      ScopedFrameTextMeasurement result; result.basis = basis; result.layoutDigest = snapshot->digest;
      const auto& b = snapshot->localBounds;
      result.width = static_cast<double>(b.right) - std::min(0.0, static_cast<double>(b.left));
      result.height = static_cast<double>(b.bottom) - std::min(0.0, static_cast<double>(b.top));
      if (!std::isfinite(result.width) || !std::isfinite(result.height) || result.width < 0 || result.height < 0 ||
          result.width > 1000000 || result.height > 1000000) return {};
      const auto fonts = text::internal::validateScopedFontObservations(*manifest, provider, *snapshot);
      if (!fonts || !valid()) return {};
      for (const auto& font : *fonts)
        result.fonts.push_back({font.id, font.generation, font.sha256, font.collectionIndex, font.glyphCount});
      return result;
    });
    if (!scoped || !*scoped || !valid()) return {};
    return std::move(**scoped);
  } catch (...) { return {}; }
}
} // namespace canvas::interaction::internal
