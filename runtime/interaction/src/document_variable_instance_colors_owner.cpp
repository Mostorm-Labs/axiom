#include "document_variable_instance_colors_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "document_variable_object_values.hpp"
#include "../../semantic/src/component_expansion_after_audit.hpp"
#include <algorithm>
#include <utility>

namespace canvas::interaction::document_variables {
namespace {
bool validInstanceTarget(semantic::ObjectId instance, const semantic::SourcePath& path,
                         semantic::ObjectId materialized) {
    if (instance.isZero() || materialized.isZero() || path.empty() || path.size() > 33) return false;
    return std::ranges::none_of(path, [](const auto& step) {
        return step.definition_id.isZero() || step.source_object_id.isZero();
    });
}
} // namespace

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
    if (!validInstanceTarget(instance, path, materialized))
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

InstanceColorReadResult readDirectInstanceFillColor(const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::ObjectId instance, semantic::ObjectId source) noexcept try {
    using Issue = InstanceColorReadIssue;
    if (!view.isOwnerBound()) return {};
    if (!view.isCurrent()) return {Issue::stale, InstanceColorError::none, {}};
    if (!owner.ownsSemanticReadView(view)) return {Issue::foreign_owner, InstanceColorError::none, {}};
    const auto mapping = owner.withAuditedDesignDocument(view,
        [&](const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord> objects,
            const semantic::ResourceManifest&) -> std::optional<semantic::InstanceMapping> {
            const auto it = std::ranges::find(objects, instance, &semantic::ObjectRecord::id);
            if (it == objects.end() || it->kind != semantic::ObjectKind::kComponentInstance) return {};
            const auto* value = std::get_if<semantic::ComponentInstanceContentV1>(&it->content);
            if (!value) return {};
            const semantic::SourcePath path{{value->definition_id, source}};
            const auto found = std::ranges::find(value->mappings, path, &semantic::InstanceMapping::source);
            if (found == value->mappings.end()) return {};
            return *found;
        });
    if (!mapping || !*mapping) return {Issue::rejected, InstanceColorError::invalid_input, {}};
    return readInstanceFillColor(owner, view, owner.documentId(), view.generation(), instance,
                                 (*mapping)->source, (*mapping)->materialized_id);
} catch (...) { return {}; }

std::optional<ThemeProjection> readThemeProjection(const CanvasEditingRuntime& owner,
    const semantic::SemanticReadView& view, semantic::DocumentId document,
    semantic::SemanticGeneration generation, const ThemeTargets& targets) noexcept {
    using namespace semantic;
    if (!owner.ownsSemanticReadView(view) || document.isZero() || view.documentId() != document ||
        view.generation() != generation || targets.frame.isZero() || targets.shape.isZero() ||
        targets.text.isZero() || !validInstanceTarget(targets.instance, targets.path, targets.materialized)) return {};
    const auto epoch = view.resourceEpoch(), revision = view.manifestRevision();
    if (!epoch || !revision) return {};
    auto result = owner.withAuditedDesignDocument(view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> live, const ResourceManifest&) -> std::optional<ThemeProjection> {
        const auto frame = std::ranges::find(live, targets.frame, &ObjectRecord::id);
        const auto shape = std::ranges::find(live, targets.shape, &ObjectRecord::id);
        const auto text = std::ranges::find(live, targets.text, &ObjectRecord::id);
        if (frame == live.end() || shape == live.end() || text == live.end() ||
            shape->kind != ObjectKind::kShape || !std::holds_alternative<ShapeContent>(shape->content)) return {};

        const auto spacing = calculateFrameValues(state, *frame);
        if (!spacing.values) return {};
        const auto painted = calculateObjectColors(state, *shape);
        if (!painted.object) return {};
        const FillStyleValue* fill = nullptr;
        for (const auto& property : painted.object->properties.entries) {
            if (property.field_id != 0x100U) continue;
            if (fill) return {};
            fill = std::get_if<FillStyleValue>(&property.value);
            if (!fill) return {};
        }
        if (!fill) return {};
        TextStyleProjectionBudget budget;
        auto projected = resolveTextStyleProjection(state, *text, budget);
        if (!projected.content) return {};
        const auto expanded = semantic::internal::expandComponentAfterAudit(state, live, targets.instance);
        auto instance = calculateInstanceFillColor(state, live, expanded, targets.instance,
                                                   targets.path, targets.materialized);
        if (!instance.value) return {};
        return ThemeProjection{document, generation, *epoch, *revision, state.active_mode_id,
            *spacing.values, *fill, std::move(*projected.content), std::move(*instance.value)};
    });
    if (!result || !owner.ownsSemanticReadView(view) || view.documentId() != document ||
        view.generation() != generation || view.resourceEpoch() != epoch || view.manifestRevision() != revision)
        return {};
    return std::move(*result);
}
} // namespace canvas::interaction::document_variables
