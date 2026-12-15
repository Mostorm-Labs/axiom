#pragma once

#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/resource_manifest.hpp"

#include <span>
#include <string_view>

namespace canvas::semantic::internal {

// Installed SDK faces and the implicit font identities used by released 1.x
// logs. A manifest entry (or retirement) takes precedence over this registry.
struct ManagedFont final {
    std::string_view key;
    std::string_view label;
    std::string_view asset;  // Relative to fonts/. Empty for embedded bytes.
    ResourceManifestEntry entry;
    bool defaultFace;
};

[[nodiscard]] std::span<const ManagedFont> managedFonts();
[[nodiscard]] const ResourceManifestEntry* resolveFontResource(
    const ResourceManifest&, ResourceId);
[[nodiscard]] const ManagedFont* managedFontFor(const ResourceManifestEntry&);
[[nodiscard]] foundation::ObjectId importedFontId(
    std::span<const std::uint8_t, 32> digest, std::optional<ResourceId> fallback);

// All canonical text locations on which font availability depends.
template<class Visit>
void visitFontReferences(const ObjectRecord& object, Visit&& visit) {
    const auto text = [&](const RichTextContent& content) {
        for (const auto& paragraph : content.document.paragraphs)
            for (const auto& run : paragraph.runs)
                visit(run.style.font_resource_id);
    };
    if (const auto* rich = std::get_if<RichTextContent>(&object.content)) {
        if (object.kind_version >= 2) text(*rich);
    } else if (const auto* shape = std::get_if<ShapeContent>(&object.content)) {
        if (shape->label) text(*shape->label);
    } else if (const auto* table = std::get_if<TableContent>(&object.content)) {
        for (const auto& cell : table->cells) text(cell.text);
    }
}

} // namespace canvas::semantic::internal
