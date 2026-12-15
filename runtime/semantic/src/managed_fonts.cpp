#include "canvas/semantic/internal/managed_fonts.hpp"
#include "sha256_internal.hpp"

#include <algorithm>
#include <array>

namespace canvas::semantic::internal {
namespace {

std::uint8_t hexDigit(char digit) {
    return static_cast<std::uint8_t>(digit <= '9' ? digit - '0' : digit - 'a' + 10);
}

template<std::size_t N>
std::array<std::uint8_t, N> decodeHex(std::string_view hex) {
    std::array<std::uint8_t, N> result{};
    for (std::size_t i = 0; i < N; ++i)
        result[i] = static_cast<std::uint8_t>((hexDigit(hex[i * 2]) << 4U) | hexDigit(hex[i * 2 + 1]));
    return result;
}

foundation::ObjectId hexId(std::string_view hex) {
    return {decodeHex<16>(hex)};
}

std::vector<std::uint8_t> fontMetadata(std::optional<ResourceId> fallback) {
    std::vector<std::uint8_t> metadata{8, 1, 16, 0, 24, 1};
    if (fallback) {
        metadata[1] = 2;
        metadata.insert(metadata.end(), {34, 16});
        metadata.insert(metadata.end(), fallback->value.bytes.begin(), fallback->value.bytes.end());
    }
    return metadata;
}

ManagedFont makeFont(std::string_view key, std::string_view label, std::string_view asset,
                    std::string_view hash, std::uint64_t size, foundation::ObjectId id,
                    foundation::ObjectId fallback, bool defaultFace) {
    const auto dependency = fallback.isZero() ? std::nullopt : std::optional{ResourceId{fallback}};
    return {key, label, asset, {ResourceId{id}, ResourceKind::kFont, 1,
            "sha256:" + std::string(hash), size, 1, dependency ? 2U : 1U, fontMetadata(dependency)}, defaultFace};
}

} // namespace

std::span<const ManagedFont> managedFonts() {
    static const ManagedFont catalog[]{
#include "managed_font_catalog.inc"
    };
    return catalog;
}

const ResourceManifestEntry* resolveFontResource(const ResourceManifest& manifest, ResourceId id) {
    const auto entry = std::lower_bound(manifest.entries.begin(), manifest.entries.end(), id,
        [](const auto& value, ResourceId target) { return value.resource_id.value < target.value; });
    if (entry != manifest.entries.end() && entry->resource_id == id)
        return entry->resource_kind == ResourceKind::kFont ? &*entry : nullptr;
    const auto fonts = managedFonts();
    const auto font = std::find_if(fonts.begin(), fonts.end(),
        [&](const auto& value) { return value.entry.resource_id == id; });
    if (font == fonts.end()) return nullptr;
    const auto retired = std::lower_bound(manifest.retired_entries.begin(), manifest.retired_entries.end(), id,
        [](const auto& value, ResourceId target) { return value.resource_id.value < target.value; });
    return retired != manifest.retired_entries.end() && retired->resource_id == id ? nullptr : &font->entry;
}

foundation::ObjectId importedFontId(std::span<const std::uint8_t, 32> digest,
                                   std::optional<ResourceId> fallback) {
    constexpr std::string_view domain = "axiom.font.v1";
    std::vector<std::uint8_t> identity(domain.begin(), domain.end());
    identity.insert(identity.end(), digest.begin(), digest.end());
    if (fallback) identity.insert(identity.end(), fallback->value.bytes.begin(), fallback->value.bytes.end());
    const auto hashed = sha256(identity);
    foundation::ObjectId id{};
    std::copy_n(hashed.begin(), id.bytes.size(), id.bytes.begin());
    if (id.isZero()) id.bytes.back() = 1;
    return id;
}

const ManagedFont* managedFontFor(const ResourceManifestEntry& entry) {
    if (entry.resource_kind != ResourceKind::kFont || entry.decode_version != 1)
        return nullptr;
    const auto fonts = managedFonts();
    const auto sameBytes = [&](const ManagedFont& font) {
        return entry.content_hash == font.entry.content_hash && entry.byte_length == font.entry.byte_length;
    };
    const auto explicitId = std::find_if(fonts.begin(), fonts.end(),
        [&](const auto& font) { return entry.resource_id == font.entry.resource_id; });
    if (explicitId != fonts.end())
        return sameBytes(*explicitId) && entry.layout_version == explicitId->entry.layout_version &&
            entry.metadata == explicitId->entry.metadata ? &*explicitId : nullptr;

    // A 2.x import may have used the official bytes with its own fallback ID.
    // Require the exact identity formula and metadata used by text.importFont.
    const auto face = std::find_if(fonts.begin(), fonts.end(), sameBytes);
    if (face == fonts.end()) return nullptr;
    const auto fallback = fontFallbackResource(entry.metadata);
    if (entry.layout_version != (fallback ? 2U : 1U) || entry.metadata != fontMetadata(fallback))
        return nullptr;
    const auto hash = decodeHex<32>(std::string_view(face->entry.content_hash).substr(7));
    return entry.resource_id.value == importedFontId(hash, fallback) ? &*face : nullptr;
}

} // namespace canvas::semantic::internal
