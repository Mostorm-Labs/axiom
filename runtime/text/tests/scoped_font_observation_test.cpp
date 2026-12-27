#include "canvas/text/internal/scoped_font_observation.hpp"

#include <cstdlib>
#include <iostream>

using namespace canvas;
using namespace canvas::text;
namespace {
void check(bool value, const char* message) {
  if (!value) { std::cerr << message << '\n'; std::exit(1); }
}
struct Provider final : runtime::ResourceProvider {
  runtime::MemoryResourceProvider memory;
  mutable int calls = 0;
  bool invalidate = false;
  runtime::EncodedResource resolve(foundation::ObjectId id) const override {
    auto value = memory.resolve(id);
    if (invalidate && ++calls > 2) ++value.generation;
    return value;
  }
};
}
int main() {
  const semantic::ResourceId one{foundation::ObjectId::fromUint64(1)}, two{foundation::ObjectId::fromUint64(2)};
  constexpr auto sha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
  Provider provider;
  provider.memory.publish(one.value, {'a', 'b', 'c'});
  provider.memory.publish(two.value, {'a', 'b', 'c'});
  semantic::ResourceManifestEntry a;
  a.resource_id = one; a.resource_kind = semantic::ResourceKind::kFont; a.resource_revision = 1;
  a.content_hash = std::string("sha256:") + sha; a.byte_length = 3; a.decode_version = 1; a.layout_version = 2;
  a.metadata = {8, 2, 16, 0, 24, 1, 34, 16};
  a.metadata.insert(a.metadata.end(), two.value.bytes.begin(), two.value.bytes.end());
  auto b = a; b.resource_id = two; b.layout_version = 1; b.metadata = {8, 1, 16, 1, 24, 1};
  semantic::ResourceManifest manifest; manifest.entries = {a, b};
  TextLayoutSnapshot snapshot;
  const auto bytesA = provider.memory.resolve(one.value), bytesB = provider.memory.resolve(two.value);
  snapshot.fonts = {{one, bytesA.generation, sha, 0, 400, false, bytesA.bytes},
                    {two, bytesB.generation, sha, 1, 400, false, bytesB.bytes}};
  ShapedRun run; run.font = 1; run.glyphs = {2, 3}; snapshot.runs = {run};
  const auto verify = [&] { return internal::validateScopedFontObservations(manifest, provider, snapshot); };
  auto accepted = verify();
  check(accepted && accepted->size() == 2 && (*accepted)[1].glyphCount == 2, "valid fallback rejected");
  snapshot.runs[0].font = 2; check(!verify(), "bad font index accepted"); snapshot.runs[0].font = 1;
  snapshot.runs[0].glyphs.clear(); check(!verify(), "empty glyphs accepted"); snapshot.runs[0].glyphs = {2, 3};
  snapshot.usesSubstitutedFont = true; check(!verify(), "substitution accepted"); snapshot.usesSubstitutedFont = false;
  snapshot.overflow = true; check(!verify(), "overflow accepted"); snapshot.overflow = false;
  snapshot.diagnostics.push_back("missing"); check(!verify(), "diagnostic accepted"); snapshot.diagnostics.clear();
  manifest.entries.push_back(a); check(!verify(), "duplicate manifest entry accepted"); manifest.entries.pop_back();
  manifest.entries[1].metadata[3] = 0; check(!verify(), "wrong collection accepted"); manifest.entries[1].metadata[3] = 1;
  manifest.entries[0].metadata.back() ^= 1; check(!verify(), "wrong fallback accepted"); manifest.entries[0].metadata.back() ^= 1;
  snapshot.fonts[0].sha256[0] = '0'; check(!verify(), "wrong digest accepted"); snapshot.fonts[0].sha256[0] = 'b';
  snapshot.fonts[0].sha256[0] = '0'; manifest.entries[0].content_hash[7] = '0';
  check(!verify(), "matching forged hashes accepted");
  snapshot.fonts[0].sha256[0] = 'b'; manifest.entries[0].content_hash[7] = 'b';
  snapshot.fonts[0].bytes = std::make_shared<const std::vector<std::uint8_t>>(*bytesA.bytes);
  check(!verify(), "different byte identity accepted"); snapshot.fonts[0].bytes = bytesA.bytes;
  check(internal::recheckScopedFontObservations(provider, *accepted), "fresh evidence rejected");
  provider.memory.markMissing(one.value);
  check(!internal::recheckScopedFontObservations(provider, *accepted) && !verify(), "missing resource accepted");
  provider.memory.publishShared(one.value, bytesA.bytes);
  snapshot.fonts[0].generation = provider.memory.resolve(one.value).generation;
  provider.invalidate = true; provider.calls = 0; check(!verify(), "changed generation accepted");
}
