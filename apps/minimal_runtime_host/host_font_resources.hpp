#pragma once
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/text/text_layout.hpp"
#include "axiom/host_text_font.hpp"

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iterator>
namespace canvas::minimal_runtime_host {
inline bool bindHostTextFont(runtime::RuntimeCompositionCore& composition,
                             const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    if (bytes.empty())
        return false;
    semantic::ResourceManifest manifest;
    semantic::ResourceManifestEntry font;
    // New bytes get a new identity; prior Roboto resources are not substituted.
    font.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)};
    font.resource_kind = semantic::ResourceKind::kFont;
    font.resource_revision = 1;
    font.content_hash = "sha256:" + std::string(kHostTextFontSha256);
    font.byte_length = bytes.size();
    font.decode_version = 1;
    font.layout_version = 1;
    font.metadata = {8, 1, 16, 0, 24, 1};
    manifest.entries = {font};
    return composition.bindManifest(manifest, 1) &&
           composition.publishResource(font.resource_id.value, std::move(bytes)) &&
           composition.ownerPump();
}
// Application assembly only: immutable identities come from the checked-in
// catalog; admission, font registration and refresh remain owned by Runtime.
inline bool bindHostTextFonts(runtime::RuntimeCompositionCore& composition,
                              const std::filesystem::path& cjkPath,
                              const std::filesystem::path& catalogRoot) {
    struct Pending { foundation::ObjectId id; std::vector<std::uint8_t> bytes; };
    std::vector<Pending> pending;
    semantic::ResourceManifest manifest;
    const auto add = [&](const HostImportedFont& font, const std::filesystem::path& path) {
        const auto id = foundation::ObjectId::fromUint64(font.id);
        semantic::ResourceManifestEntry entry;
        entry.resource_id = semantic::ResourceId{id};
        entry.resource_kind = semantic::ResourceKind::kFont;
        entry.resource_revision = 1;
        entry.content_hash = "sha256:" + std::string(font.sha256);
        entry.byte_length = font.bytes;
        entry.decode_version = entry.layout_version = 1;
        entry.metadata = {8, 1, 16, 0, 24, 1};
        if (font.fallback) {
            const auto fallback = foundation::ObjectId::fromUint64(font.fallback);
            entry.layout_version = 2;
            entry.metadata = {8, 2, 16, 0, 24, 1, 34, 16};
            entry.metadata.insert(entry.metadata.end(), fallback.bytes.begin(), fallback.bytes.end());
        }
        manifest.entries.push_back(std::move(entry));
        if (font.optional) {
            std::error_code error;
            const bool exists = std::filesystem::exists(path, error);
            if (error) return false;
            if (!exists) return true;
        }
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        if (bytes.size() != font.bytes) return false;
        pending.push_back({id, std::move(bytes)});
        return true;
    };
    constexpr HostImportedFont noto{0xFC0202, {}, kHostTextFontSha256, kHostTextFontBytes, 0, true};
    if (!add(noto, cjkPath)) return false;
    const bool notoReady = !pending.empty();
    for (const auto& font : kHostImportedFonts)
        if (!add(font, catalogRoot / font.file)) return false;
    if (!semantic::normalizeResourceManifest(manifest) ||
        !composition.bindManifest(manifest, 1)) return false;
    for (auto& item : pending)
        if (!composition.publishResource(item.id, std::move(item.bytes))) return false;
    if (!composition.ownerPump()) return false;
    if (notoReady) return true;
    const auto handwriting = std::find_if(kHostImportedFonts.begin(), kHostImportedFonts.end(),
        [&](const auto& font) { return font.fallback == noto.id; });
    return handwriting != kHostImportedFonts.end() &&
           composition.controlFacade().setTextCreationDefaults({foundation::ObjectId::fromUint64(handwriting->id)}) ==
               runtime::TextStatus::kObserved;
}
} // namespace canvas::minimal_runtime_host
