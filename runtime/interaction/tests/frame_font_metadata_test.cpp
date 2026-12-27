#include "canvas/interaction/internal/frame_font_metadata.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
}
int main() {
  semantic::ResourceManifestEntry font; font.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(1)};
  font.layout_version = 1; font.metadata = {8, 1, 16, 0, 24, 1};
  require(matchesFrameFontMetadata(font, 0, {}), "single face accepted");
  font.metadata = {8, 1, 16, 128, 1, 24, 1};
  require(matchesFrameFontMetadata(font, 128, {}) && !matchesFrameFontMetadata(font, 0, {}), "canonical collection index bound to observation");
  font.metadata = {8, 1, 16, 128, 0, 24, 1};
  require(!matchesFrameFontMetadata(font, 0, {}), "noncanonical varint rejected");
  require(!matchesFrameFontMetadata(font, -1, {}), "negative index rejected");
  const semantic::ResourceId fallback{foundation::ObjectId::fromUint64(2)};
  font.layout_version = 2; font.metadata = {8, 2, 16, 0, 24, 1, 34, 16};
  font.metadata.insert(font.metadata.end(), fallback.value.bytes.begin(), fallback.value.bytes.end());
  std::vector<semantic::ResourceId> observed{fallback};
  require(matchesFrameFontMetadata(font, 0, observed), "observed v1 fallback reference accepted");
  require(!matchesFrameFontMetadata(font, 0, {}), "missing fallback rejected");
  observed = {font.resource_id}; require(!matchesFrameFontMetadata(font, 0, observed), "self fallback rejected");
  observed = {fallback}; font.metadata.push_back(0); require(!matchesFrameFontMetadata(font, 0, observed), "unknown trailing fields rejected");
  font.layout_version = std::numeric_limits<std::uint32_t>::max(); require(!matchesFrameFontMetadata(font, 0, observed), "unknown version rejected");
}
