#pragma once

#include "document_variable_instance_colors.hpp"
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

} // namespace document_variables
} // namespace canvas::interaction
