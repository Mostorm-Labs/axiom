#include "w19_owned_text_measurement.hpp"
#include "../../interaction/src/document_variable_object_values.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "design_state_resources.hpp"

namespace canvas::runtime::internal {
W19OwnedTextStatus measureW19OwnedText(RuntimeCompositionCore& owner,
    const semantic::SemanticReadView& view, semantic::DocumentId document,
    semantic::SemanticGeneration generation, semantic::ObjectId objectId, float width) noexcept {
    if (!view.isCurrent() || view.documentId() != document || view.generation() != generation ||
        !view.resourceEpoch() || !view.manifestRevision() || !view.manifest())
        return W19OwnedTextStatus::kInvalidDocument;
    const auto result = owner.withSemanticTextResources(view, [&](auto& service, const auto& provider) {
        using Status = W19OwnedTextStatus;
        if (!view.isCurrent() || view.documentId() != document || view.generation() != generation ||
            view.designStateStatus() != semantic::DesignStateReadStatus::kPresent) return Status::kInvalidDocument;
        const auto* state = view.designState(); const auto* object = view.find(objectId); const auto* manifest = view.manifest();
        if (!state || !object || !manifest) return Status::kInvalidDocument;
        const auto objects = view.allObjects();
        const auto graph = semantic::validateComponentDocumentGraph(*state, objects);
        if (graph.issue != semantic::ComponentDocumentIssue::kCrossDomainNeedsValidation) return Status::kInvalidGraph;
        if (!semantic::internal::validateDesignFontReferences(*state, objects, *manifest)) return Status::kFontNotReady;
        const auto projected = interaction::document_variables::calculateUnboundTextStylesForMeasurement(*state, *object, service, provider, width, *manifest);
        if (!projected.object) {
            if (projected.error == interaction::document_variables::ObjectValueError::font_not_ready) return Status::kFontNotReady;
            return Status::kInvalidText;
        }
        if (!view.isCurrent()) return Status::kUnavailable;
        // Do not return projected content: component graph preflight explicitly
        // still requires independent cross-domain validation.
        return Status::kGraphUnverified;
    });
    return result.value_or(W19OwnedTextStatus::kUnavailable);
}
} // namespace canvas::runtime::internal
