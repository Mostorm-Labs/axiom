#include "canvas/interaction/internal/frame_layout_text.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace canvas::interaction::internal {
void configureFrameTextLeaf(LayoutNode& node, const semantic::ObjectRecord& record, std::size_t key) {
  node.measurementKey = key;
  node.requiresMeasurement = record.kind == semantic::ObjectKind::kRichText;
}

LayoutMeasure makeFrameTextMeasurer(text::RichTextLayoutService& service,
                                    std::vector<const semantic::ObjectRecord*> records,
                                    LayoutMeasure nonText) {
  return [&service, records = std::move(records), nonText = std::move(nonText)]
      (std::size_t key, std::optional<double> width) -> std::optional<LayoutSize> {
    if (key >= records.size() || !records[key]) return {};
    const auto& record = *records[key];
    if (record.kind != semantic::ObjectKind::kRichText)
      return nonText ? nonText(key, width) : std::nullopt;
    const auto* content = std::get_if<semantic::RichTextContent>(&record.content);
    if (!content || (width && (!std::isfinite(*width) || *width <= 0 || *width > 1000000))) return {};
    if (!width && std::any_of(content->document.paragraphs.begin(), content->document.paragraphs.end(),
        [](const auto& paragraph) { return paragraph.style.alignment != semantic::ParagraphAlignment::kLeft; })) return {};
    // Existing paragraph service has no unbounded measurement. Probe at its
    // established natural width and fail if the paragraph actually wraps.
    constexpr float naturalProbe = 4096.0F;
    const float constraint = width ? static_cast<float>(*width) : naturalProbe;
    if (!std::isfinite(constraint) || constraint <= 0) return {};
    const auto snapshot = service.resolveFrameMeasurement(record.id, *content, constraint);
    if (!snapshot || !snapshot->diagnostics.empty() || snapshot->usesSubstitutedFont || snapshot->overflow) return {};
    if (!width) {
      std::set<foundation::ObjectId> paragraphs;
      for (const auto& line : snapshot->lines) {
        if (line.bounds.right >= naturalProbe || !paragraphs.insert(line.paragraphId).second) return {};
      }
    }
    const auto& b = snapshot->localBounds;
    const double measuredWidth = static_cast<double>(b.right) - std::min(0.0, static_cast<double>(b.left));
    const double measuredHeight = static_cast<double>(b.bottom) - std::min(0.0, static_cast<double>(b.top));
    if (!std::isfinite(measuredWidth) || !std::isfinite(measuredHeight) ||
        measuredWidth < 0 || measuredHeight < 0) return {};
    return LayoutSize{measuredWidth, measuredHeight};
  };
}
}  // namespace canvas::interaction::internal
