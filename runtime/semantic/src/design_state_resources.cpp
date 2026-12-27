#include "design_state_resources.hpp"

#include "canvas/semantic/internal/managed_fonts.hpp"

namespace canvas::semantic::internal {

bool validateDesignFontReferences(const DesignStateV1& state, std::span<const ObjectRecord> live,
                                  const ResourceManifest& manifest) {
    if (!validateResourceManifest(manifest)) return false;
    const auto valueFont = [&](const DesignValue& value) {
        const auto* style = std::get_if<TextStyle>(&value);
        return !style || (style->font_resource_id && resolveFontResource(manifest, *style->font_resource_id));
    };
    const auto objectFonts = [&](const ObjectRecord& object) {
        bool valid = true;
        visitFontReferences(object, [&](const auto& id) {
            valid = valid && id && resolveFontResource(manifest, *id);
        });
        if (const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content))
            for (const auto& override : instance->overrides)
                if (const auto* value = std::get_if<DesignValue>(&override.value)) valid = valid && valueFont(*value);
        return valid;
    };
    for (const auto& variable : state.variables) if (!valueFont(variable.default_value)) return false;
    for (const auto& mode : state.modes)
        for (const auto& value : mode.values) if (!valueFont(value.value)) return false;
    for (const auto& override : state.local_overrides) if (!valueFont(override.value)) return false;
    for (const auto& definition : state.definitions)
        for (const auto& object : definition.source_objects) if (!objectFonts(object)) return false;
    for (const auto& object : live) if (!objectFonts(object)) return false;
    return true;
}

} // namespace canvas::semantic::internal
