#pragma once

#include "canvas/runtime/resource_provider.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include "canvas/text/text_layout.hpp"

#include <optional>
#include <vector>

namespace canvas::text::internal {
struct ScopedFontObservation final {
  semantic::ResourceId id{};
  std::uint64_t generation = 0;
  std::string sha256;
  int collectionIndex = 0;
  std::size_t glyphCount = 0;
  std::shared_ptr<const std::vector<std::uint8_t>> bytes;
};

// The caller must invoke this synchronously with the manifest and provider
// supplied by its owner, and a snapshot just produced by that owner's service.
// This validates observations only; provenance, graph admission and view
// freshness remain the caller's responsibility. No borrowed values escape.
[[nodiscard]] std::optional<std::vector<ScopedFontObservation>> validateScopedFontObservations(
    const semantic::ResourceManifest&, const runtime::ResourceProvider&, const TextLayoutSnapshot&);
// Only recheck a list returned by validation, before publishing a result in the
// same owner scope; this function does not validate a caller-constructed list.
[[nodiscard]] bool recheckScopedFontObservations(
    const runtime::ResourceProvider&, const std::vector<ScopedFontObservation>&);
} // namespace canvas::text::internal
