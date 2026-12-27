#pragma once

#include "document_variable_instance_colors.hpp"
#include "document_variable_frame_values.hpp"
#include "canvas/semantic/semantic_read_view.hpp"

namespace canvas::interaction {
class CanvasEditingRuntime;
namespace document_variables {

// Private synchronous read; it neither authorizes a mutation nor exposes an
// SDK capability. Values are returned only after the owner rechecks the view.
enum class InstanceColorReadIssue { ready, unavailable, stale, foreign_owner, invalid_basis, rejected };
struct InstanceColorReadValue final {
    semantic::DocumentId document;
    semantic::SemanticGeneration generation;
    std::uint64_t resource_epoch, manifest_revision;
    InstanceColorValue color;
};
struct InstanceColorReadResult final {
    InstanceColorReadIssue issue = InstanceColorReadIssue::unavailable;
    InstanceColorError reason = InstanceColorError::none;
    std::optional<InstanceColorReadValue> value;
};
[[nodiscard]] InstanceColorReadResult readInstanceFillColor(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&,
    semantic::DocumentId, semantic::SemanticGeneration, semantic::ObjectId instance,
    const semantic::SourcePath&, semantic::ObjectId materialized) noexcept;

// Resolve a direct source through the owner's live mapping. The caller
// cannot supply a definition or materialized identity from another instance.
[[nodiscard]] InstanceColorReadResult readDirectInstanceFillColor(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&,
    semantic::ObjectId instance, semantic::ObjectId source) noexcept;

// Diagnostic projection of one target per domain. These owned values do not
// authorize layout, publication or a write. The instance path is borrowed only
// for the synchronous call. Any failed projection discards the entire result.
struct ThemeTargets final {
    semantic::ObjectId frame, shape, text, instance, materialized;
    semantic::SourcePath path;
};
struct ThemeProjection final {
    semantic::DocumentId document;
    semantic::SemanticGeneration generation;
    std::uint64_t resource_epoch, manifest_revision;
    std::optional<semantic::ObjectId> active_mode;
    FrameValues spacing;
    semantic::FillStyleValue fill;
    semantic::RichTextContent text;
    InstanceColorValue instance;
};
[[nodiscard]] std::optional<ThemeProjection> readThemeProjection(
    const CanvasEditingRuntime&, const semantic::SemanticReadView&, semantic::DocumentId,
    semantic::SemanticGeneration, const ThemeTargets&) noexcept;

} // namespace document_variables
} // namespace canvas::interaction
