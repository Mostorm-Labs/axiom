#pragma once
#include "document_variable_text_style_projection.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include "canvas/text/text_layout.hpp"
#include <optional>
namespace canvas::interaction::document_variables {
// Private calculations on caller-owned input, not same-generation proof.
// The caller must validate the complete document graph, including range
// overlap and instance overrides, before using any projected value.
struct ObjectColorResult final {
    ObjectValueError error = ObjectValueError::none;
    std::optional<semantic::ObjectRecord> object;
};
[[nodiscard]] ObjectColorResult calculateObjectColors(const semantic::DesignStateV1&,
                                                       const semantic::ObjectRecord&);
// Verifies the complete ordinary-object text target and anchor and resolves its
// candidate style internally. Until an actual font service/read scope is wired,
// a valid target returns font_not_ready and never exposes a projected value.
[[nodiscard]] ObjectValueError preflightTextStyle(const semantic::DesignStateV1&,
    const semantic::ObjectRecord&, const semantic::DesignTarget&);
// Derived calculation only; at most 256 targets, 64 MiB total source-byte
// work and two million paragraph/run visits. Inputs must later be tied to one
// owner-bound read and resource epoch.
// This output is not authority for a W17 layout.
[[nodiscard]] ObjectColorResult calculateUnboundTextStylesForMeasurement(const semantic::DesignStateV1&,
    const semantic::ObjectRecord&, text::RichTextLayoutService&, const runtime::ResourceProvider&, float width,
    const semantic::ResourceManifest& manifest);
} // namespace canvas::interaction::document_variables
