#include "document_variable_instance_colors_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "../../semantic/src/component_expansion_after_audit.hpp"

namespace canvas::interaction::document_variables {
InstanceColorReadResult readInstanceFillColor(const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::DocumentId document,
    semantic::SemanticGeneration generation, semantic::ObjectId instance,
    const semantic::SourcePath& path, semantic::ObjectId materialized) noexcept {
    using Issue = InstanceColorReadIssue;
    if (!view.isOwnerBound()) return {};
    if (!view.isCurrent()) return {Issue::stale, InstanceColorError::none, {}};
    if (!owner.ownsSemanticReadView(view)) return {Issue::foreign_owner, InstanceColorError::none, {}};
    if (document.isZero() || view.documentId() != document || view.generation() != generation)
        return {Issue::invalid_basis, InstanceColorError::none, {}};
    if (instance.isZero() || materialized.isZero() || path.empty() || path.size() > 33)
        return {Issue::rejected, InstanceColorError::invalid_input, {}};
    for (const auto& step : path)
        if (step.definition_id.isZero() || step.source_object_id.isZero())
            return {Issue::rejected, InstanceColorError::invalid_input, {}};
    const auto epoch = view.resourceEpoch();
    const auto revision = view.manifestRevision();
    if (!epoch || !revision) return {};
    const auto result = owner.withAuditedDesignDocument(view,
        [&](const semantic::DesignStateV1& state, std::span<const semantic::ObjectRecord> objects,
            const semantic::ResourceManifest&) {
            const auto expanded = semantic::internal::expandComponentAfterAudit(state, objects, instance);
            return calculateInstanceFillColor(state, objects, expanded, instance, path, materialized);
        });
    // The callback result is not visible until the shared scope and this
    // complete basis have both passed their final owner/freshness checks.
    if (!view.isCurrent() || !owner.ownsSemanticReadView(view) || view.documentId() != document ||
        view.generation() != generation || view.resourceEpoch() != epoch || view.manifestRevision() != revision)
        return {Issue::stale, InstanceColorError::none, {}};
    if (!result) return {};
    if (result->error != InstanceColorError::none || !result->value)
        return {Issue::rejected, result->error, {}};
    return {Issue::ready, InstanceColorError::none,
            InstanceColorReadValue{document, generation, *epoch, *revision, *result->value}};
}
} // namespace canvas::interaction::document_variables
