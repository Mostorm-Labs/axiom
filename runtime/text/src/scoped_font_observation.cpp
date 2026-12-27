#include "canvas/text/internal/scoped_font_observation.hpp"
#include "canvas/text/internal/frame_font_metadata.hpp"
#include "sha256.h"

#include <algorithm>
#include <limits>

namespace canvas::text::internal {
namespace {
std::string digest(const std::vector<std::uint8_t>& bytes) {
  Sha256 hash; hash.Update(bytes);
  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(64);
  for (const auto byte : hash.Finish()) {
    result.push_back(digits[byte >> 4]); result.push_back(digits[byte & 15]);
  }
  return result;
}
}

std::optional<std::vector<ScopedFontObservation>> validateScopedFontObservations(
    const semantic::ResourceManifest& manifest, const runtime::ResourceProvider& provider,
    const TextLayoutSnapshot& snapshot) {
  if (!snapshot.diagnostics.empty() || snapshot.usesSubstitutedFont || snapshot.overflow ||
      snapshot.runs.empty() || snapshot.fonts.empty() || !snapshot.tableCells.empty()) return {};
  std::vector<std::size_t> counts(snapshot.fonts.size());
  for (const auto& run : snapshot.runs) {
    if (run.font >= counts.size() || run.glyphs.size() > std::numeric_limits<std::size_t>::max() - counts[run.font]) return {};
    counts[run.font] += run.glyphs.size();
  }
  if (std::none_of(counts.begin(), counts.end(), [](auto n) { return n != 0; })) return {};
  std::vector<semantic::ResourceId> v1;
  for (const auto& font : snapshot.fonts) {
    const auto matches = [&](const auto& entry) { return entry.resource_id == font.resourceId; };
    if (std::count_if(manifest.entries.begin(), manifest.entries.end(), matches) != 1) return {};
    const auto entry = std::find_if(manifest.entries.begin(), manifest.entries.end(), matches);
    if (entry->resource_kind == semantic::ResourceKind::kFont && entry->layout_version == 1) v1.push_back(font.resourceId);
  }
  std::vector<ScopedFontObservation> result;
  result.reserve(snapshot.fonts.size());
  for (std::size_t i = 0; i < snapshot.fonts.size(); ++i) {
    const auto& font = snapshot.fonts[i];
    const auto entry = std::find_if(manifest.entries.begin(), manifest.entries.end(),
                                    [&](const auto& e) { return e.resource_id == font.resourceId; });
    const auto observed = provider.resolve(font.resourceId.value);
    if (font.resourceId.value.isZero() || entry->resource_kind != semantic::ResourceKind::kFont ||
        entry->resource_revision == 0 || entry->decode_version != 1 ||
        !matchesFrameFontMetadata(*entry, font.collectionIndex, v1) ||
        !font.bytes || !observed.bytes || observed.bytes->empty() || observed.generation == 0 ||
        font.generation != observed.generation || font.bytes != observed.bytes ||
        entry->byte_length != observed.bytes->size() || digest(*observed.bytes) != font.sha256 ||
        entry->content_hash != "sha256:" + font.sha256) return {};
    result.push_back({font.resourceId, font.generation, font.sha256, font.collectionIndex, counts[i], font.bytes});
  }
  if (!recheckScopedFontObservations(provider, result)) return {};
  return result;
}
bool recheckScopedFontObservations(const runtime::ResourceProvider& provider,
                                   const std::vector<ScopedFontObservation>& fonts) {
  if (fonts.empty()) return false;
  for (const auto& font : fonts) {
    const auto observed = provider.resolve(font.id.value);
    if (!font.bytes || !font.generation || observed.generation != font.generation || observed.bytes != font.bytes) return false;
  }
  return true;
}
} // namespace canvas::text::internal
