#include "canvas/runtime/internal/audited_design_text.hpp"
#include "canvas/runtime/resource_binding.hpp"
#include "canvas/text/internal/scoped_font_observation.hpp"
#include "canvas/text/text_layout.hpp"
#include "../../interaction/src/document_variable_text_style_projection.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
#include <utility>
#include <vector>

namespace canvas::runtime {
class AuditedDesignTextMeasurer::Impl final {
 public:
  Impl(const semantic::SemanticReadView& v, std::span<const semantic::ObjectRecord> r,
       const semantic::ResourceManifest& m, const ResourceProvider& p, text::RichTextLayoutService& s)
      : view(v), records(r), manifest(m), provider(p), service(s) {}
  bool current() const { return view.isCurrent() && view.manifest() == &manifest; }
  bool chargeWork(std::size_t amount) { return budget.consume(0, 0, amount); }
  bool chargeBytes(std::size_t amount) { return budget.consume(0, amount, 0); }
  bool chargeProduct(std::size_t a, std::size_t b) {
    if (a && b > budget.work / a) return false;
    return chargeWork(a * b);
  }
  const semantic::ResourceManifestEntry* entry(semantic::ResourceId id) const {
    const auto it = std::lower_bound(manifest.entries.begin(), manifest.entries.end(), id.value,
        [](const auto& value, const auto& key) { return value.resource_id.value < key; });
    return it != manifest.entries.end() && it->resource_id == id ? &*it : nullptr;
  }
  bool resource(semantic::ResourceId id) {
    const auto* value = entry(id);
    if (!value || value->resource_kind != semantic::ResourceKind::kFont) return false;
    const auto data = provider.resolve(id.value);
    if (!data.bytes || data.bytes->empty() || !data.generation ||
        !chargeBytes(data.bytes->size()) || !chargeBytes(data.bytes->size()) ||
        !chargeBytes(data.bytes->size()) ||
        !validateResourceBytes(*value, data)) return false;
    return true;
  }
  static constexpr std::size_t maxWork = 2000000U;
  const semantic::SemanticReadView& view;
  std::span<const semantic::ObjectRecord> records;
  const semantic::ResourceManifest& manifest;
  const ResourceProvider& provider;
  text::RichTextLayoutService& service;
  interaction::document_variables::TextStyleProjectionBudget budget;
  std::vector<text::internal::ScopedFontObservation> observations;
  std::vector<semantic::ObjectId> requiredText;
  std::vector<std::uint8_t> coveredText;
  std::size_t calls = 0;
  bool failed = false, classified = false;
};

AuditedDesignTextMeasurer::AuditedDesignTextMeasurer(const semantic::SemanticReadView& view,
    std::span<const semantic::ObjectRecord> live, const semantic::ResourceManifest& manifest,
    const ResourceProvider& provider, text::RichTextLayoutService& service)
    : impl_(std::make_unique<Impl>(view, live, manifest, provider, service)) {}
AuditedDesignTextMeasurer::~AuditedDesignTextMeasurer() = default;

std::optional<interaction::document_variables::FrameTextSubtreeValues>
AuditedDesignTextMeasurer::resolveFrameTextSubtree(semantic::ObjectId root) try {
  auto& p = *impl_;
  const auto reject = [&]() -> std::optional<interaction::document_variables::FrameTextSubtreeValues> {
    p.failed = true; return std::nullopt;
  };
  if (p.failed || p.classified || p.calls != 0 || !p.current() || root.isZero()) return reject();
  const auto* state = p.view.designState();
  if (!state) return reject();
  auto result = interaction::document_variables::calculateFrameTextSubtreeValues(*state, p.records, root, p.budget);
  if (result.error != interaction::document_variables::FrameSubtreeError::none || !result.values || !p.current())
    return reject();
  const auto count = result.values->textObjects.size();
  if (count > p.budget.bytes / (sizeof(semantic::ObjectId) + sizeof(std::uint8_t)) ||
      !p.chargeBytes(count * (sizeof(semantic::ObjectId) + sizeof(std::uint8_t))) ||
      !p.chargeWork(count)) return reject();
  p.requiredText = result.values->textObjects;
  p.coveredText.assign(count, 0);
  p.classified = true;
  return std::move(*result.values);
} catch (...) { impl_->failed = true; return std::nullopt; }

std::optional<AuditedTextSize> AuditedDesignTextMeasurer::measure(
    semantic::ObjectId id, std::optional<double> width) {
  return measureImpl(id, width, false);
}

std::optional<AuditedTextSize> AuditedDesignTextMeasurer::measureThemed(
    semantic::ObjectId id, std::optional<double> width) {
  return measureImpl(id, width, true);
}

std::optional<AuditedTextSize> AuditedDesignTextMeasurer::measureImpl(
    semantic::ObjectId id, std::optional<double> width, bool themed) try {
  auto& p = *impl_;
  const auto reject = [&]() -> std::optional<AuditedTextSize> { p.failed = true; return std::nullopt; };
  if (p.failed || !p.current() || id.isZero() || p.calls == 4096 ||
      (width && (!std::isfinite(*width) || *width <= 0 || *width > 1000000)) ||
      !p.chargeWork(p.records.size())) return reject();
  ++p.calls;
  const auto found = std::find_if(p.records.begin(), p.records.end(), [&](const auto& r) { return r.id == id; });
  if (found == p.records.end() || found->kind != semantic::ObjectKind::kRichText) return reject();
  const auto* content = std::get_if<semantic::RichTextContent>(&found->content);
  if (!content) return reject();
  std::optional<semantic::RichTextContent> projected;
  if (themed) {
    const auto* state = p.view.designState();
    if (!state) return reject();
    auto result = interaction::document_variables::resolveTextStyleProjection(*state, *found, p.budget);
    if (result.error != interaction::document_variables::ObjectValueError::none || !result.content || !p.current())
      return reject();
    projected = std::move(result.content);
    content = &*projected;
  }
  if (!p.chargeWork(content->document.paragraphs.size())) return reject();
  std::size_t runs = 0;
  for (const auto& paragraph : content->document.paragraphs) {
    if ((!width && paragraph.style.alignment != semantic::ParagraphAlignment::kLeft) ||
        paragraph.runs.size() > Impl::maxWork - runs) return reject();
    runs += paragraph.runs.size();
  }
  // Frame measurement makes another owned RichText copy before shaping.
  // The themed projection already prepaid its own output; charge this copy
  // separately against the very same per-scope byte-work budget.
  if (themed) {
    const auto paragraphs = content->document.paragraphs.size();
    if ((paragraphs && sizeof(semantic::Paragraph) > p.budget.bytes / paragraphs) ||
        !p.chargeBytes(paragraphs * sizeof(semantic::Paragraph)) ||
        (runs && sizeof(semantic::TextRun) > p.budget.bytes / runs) ||
        !p.chargeBytes(runs * sizeof(semantic::TextRun))) return reject();
    for (const auto& paragraph : content->document.paragraphs)
      for (const auto& run : paragraph.runs)
        if (!p.chargeBytes(run.text.size())) return reject();
  }
  // Each run can observe both a primary and a fallback font. Account for the
  // validator's full manifest scans before hashing or invoking the shaper.
  if (!p.chargeWork(runs) || !p.chargeProduct(runs, 6U * p.manifest.entries.size() + 2U)) return reject();
  for (const auto& paragraph : content->document.paragraphs) {
    for (const auto& run : paragraph.runs) {
      if (!p.chargeBytes(run.text.size()) || !run.style.font_resource_id ||
          !p.resource(*run.style.font_resource_id)) return reject();
      const auto* font = p.entry(*run.style.font_resource_id);
      if (const auto fallback = semantic::fontFallbackResource(font->metadata); fallback && !p.resource(*fallback)) return reject();
    }
  }
  constexpr float naturalProbe = 4096.0F;
  const float constraint = width ? static_cast<float>(*width) : naturalProbe;
  if (!std::isfinite(constraint) || constraint <= 0) return reject();
  const auto snapshot = p.service.resolveFrameMeasurement(id, *content, constraint);
  if (!p.current() || !snapshot || snapshot->overflow) return reject();
  if (!width) {
    std::set<foundation::ObjectId> paragraphs;
    for (const auto& line : snapshot->lines)
      if (line.bounds.right >= naturalProbe || !paragraphs.insert(line.paragraphId).second) return reject();
  }
  auto fonts = text::internal::validateScopedFontObservations(p.manifest, p.provider, *snapshot);
  if (!fonts || !p.current()) return reject();
  const auto& bounds = snapshot->localBounds;
  AuditedTextSize result{static_cast<double>(bounds.right) - std::min(0.0, static_cast<double>(bounds.left)),
                         static_cast<double>(bounds.bottom) - std::min(0.0, static_cast<double>(bounds.top))};
  if (!std::isfinite(result.width) || !std::isfinite(result.height) || result.width < 0 || result.height < 0 ||
      result.width > 1000000 || result.height > 1000000) return reject();
  if (themed && p.classified) {
    // The result is sorted and unique. Charge before looking it up and only
    // mark coverage after the entire measurement and font checks succeeded.
    if (!p.chargeWork(17)) return reject();
    const auto required = std::lower_bound(p.requiredText.begin(), p.requiredText.end(), id);
    if (required != p.requiredText.end() && *required == id)
      p.coveredText[static_cast<std::size_t>(required - p.requiredText.begin())] = 1;
  }
  p.observations.insert(p.observations.end(), std::make_move_iterator(fonts->begin()), std::make_move_iterator(fonts->end()));
  return result;
} catch (...) { impl_->failed = true; return std::nullopt; }

bool AuditedDesignTextMeasurer::finish() const {
  return !impl_->failed && impl_->current() &&
      std::all_of(impl_->coveredText.begin(), impl_->coveredText.end(), [](auto covered) { return covered != 0; }) &&
      (impl_->observations.empty() ||
      text::internal::recheckScopedFontObservations(impl_->provider, impl_->observations));
}
} // namespace canvas::runtime
