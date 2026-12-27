#pragma once

#include "canvas/semantic/resource_manifest.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace canvas::text::internal {
// Compare against the exact canonical font metadata formed from the observed
// collection index and, for v2, an actually observed fallback. This does not
// validate resource bytes, graph ownership or the observation's provenance.
[[nodiscard]] inline bool matchesFrameFontMetadata(
    const semantic::ResourceManifestEntry& entry, int collectionIndex,
    std::span<const semantic::ResourceId> observedFonts) {
  if (collectionIndex < 0 || (entry.layout_version != 1 && entry.layout_version != 2)) return false;
  std::vector<std::uint8_t> expected{8, static_cast<std::uint8_t>(entry.layout_version), 16};
  auto index = static_cast<std::uint32_t>(collectionIndex);
  do {
    auto byte = static_cast<std::uint8_t>(index & 127U); index >>= 7U;
    expected.push_back(static_cast<std::uint8_t>(byte | (index ? 128U : 0U)));
  } while (index);
  expected.push_back(24); expected.push_back(1);
  if (entry.layout_version == 1) return entry.metadata == expected;
  expected.push_back(34); expected.push_back(16);
  const auto prefixSize = expected.size();
  for (const auto& fallback : observedFonts) {
    if (fallback.value.isZero() || fallback == entry.resource_id) continue;
    expected.resize(prefixSize);
    expected.insert(expected.end(), fallback.value.bytes.begin(), fallback.value.bytes.end());
    if (entry.metadata == expected) return true;
  }
  return false;
}
} // namespace canvas::text::internal
