#pragma once

// Test data only. These values do not define a wire format or a Runtime API.
// Adapt them to the accepted variable/instance/layout contracts when available;
// exercising these fixtures alone is not a product verification.
#include "canvas/semantic/object_content.hpp"

#include <array>
#include <string_view>

namespace canvas::semantic::test::document_variables {

inline constexpr std::string_view light = "light";
inline constexpr std::string_view dark = "dark";
inline constexpr std::string_view color = "color";
inline constexpr std::string_view spacing = "spacing";
inline constexpr std::string_view text = "text";

inline constexpr ColorValue light_color{0.1F, 0.2F, 0.3F, 1.0F};
inline constexpr ColorValue dark_color{0.8F, 0.7F, 0.6F, 1.0F};
inline constexpr ColorValue local_color{0.3F, 0.4F, 0.5F, 1.0F};
inline constexpr double light_spacing = 8.0;
inline constexpr double dark_spacing = 16.0;
inline constexpr double local_spacing = 12.0;

inline TextStyle lightText() {
    TextStyle value;
    value.font_resource_id = ResourceId{ObjectId::fromUint64(1)};
    value.font_size = 14.0;
    value.weight = 400;
    value.color = light_color;
    return value;
}
inline TextStyle darkText() {
    TextStyle value;
    value.font_resource_id = ResourceId{ObjectId::fromUint64(1)};
    value.font_size = 18.0;
    value.weight = 700;
    value.color = dark_color;
    return value;
}
inline TextStyle localText() {
    TextStyle value;
    value.font_resource_id = ResourceId{ObjectId::fromUint64(1)};
    value.font_size = 16.0;
    value.weight = 500;
    value.color = local_color;
    return value;
}

// Each row is a complete expected resolved result. The three overridden
// properties retain their explicit local values when the mode changes.
struct ExpectedValues {
    std::string_view mode;
    ColorValue bound_color;
    double bound_spacing;
    TextStyle bound_text;
    ColorValue overridden_color;
    double overridden_spacing;
    TextStyle overridden_text;
};
inline std::array<ExpectedValues, 2> expectedModes() {
    return {{{light, light_color, light_spacing, lightText(), local_color, local_spacing, localText()},
             {dark, dark_color, dark_spacing, darkText(), local_color, local_spacing, localText()}}};
}

// Composition inputs needed by the eventual adapters: document and generation,
// target object/property (or text range), selected mode, authored binding and
// any instance/local override. The output must expose the effective typed value
// and preserve enough identity to identify the binding and override on readback.
// Frame layout consumes the effective spacing at the same document generation;
// text layout consumes the effective TextStyle. Neither consumer owns variables.
// Override precedence, mode inheritance, invalidation and dependency granularity
// remain for the shared contract; this fixture assigns no wire fields or IDs.

// Scenario names are adapters' test obligations, not a mock implementation.
// Each must assert both authored references and resolved values where applicable.
inline constexpr std::array scenario_names{
    "bind each type and resolve light",
    "switch to dark and retain all local overrides",
    "switch back to light and retain all local overrides",
    "reject missing variable reference without mutation",
    "reject mismatched variable type without mutation",
    "reject invalid typed values without mutation",
    "reject unknown mode without mutation",
    "undo and redo a mode switch including overrides and references",
    "undo and redo an override including its reference",
    "snapshot and reopen preserving references, mode and resolved values",
    "reopen an old document with no variables",
    "component instance override survives mode switch",
    "frame layout consumes resolved spacing after mode switch",
    "preview cancellation commits no variable or binding change",
    "stale or unauthorized batch commits no variable or binding change",
};

} // namespace canvas::semantic::test::document_variables
