#include "design_state_plan.hpp"
#include "canvas/semantic/validator.hpp"
#include "design_state_history.hpp"
#include "design_identity_preflight.hpp"

#include <new>
#include <utility>

namespace canvas::semantic::internal {

bool boundedFirstEmptyFrameInput(const Operation& operation) noexcept {
    const auto* edit = std::get_if<EditDesignStateOpV1>(&operation.payload);
    if (!edit || operation.id.isZero() || operation.document_id.isZero() || edit->before || !edit->after ||
        edit->objects.size() != 1 || !edit->text_transitions.empty() || edit->inverse_of_operation_id) return false;
    const auto& item = edit->objects.front();
    if (item.before || !item.after || item.object_id.isZero() || item.after->id != item.object_id) return false;
    const auto& object = *item.after;
    const auto* frame = std::get_if<FrameContentV1>(&object.content);
    const auto& key = object.placement.order_key.bytes();
    if (object.kind != ObjectKind::kFrame || object.kind_version != 1 || object.placement.parent_id ||
        key.size() != 1 || key.front() != 1 || !object.properties.entries.empty() ||
        !object.erase_masks.empty() || !frame || !frame->children.empty()) return false;
    const auto& state = *edit->after;
    if (state.version != 1 || !state.definitions.empty() || !state.variables.empty() || !state.modes.empty() ||
        state.active_mode_id || !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
        !state.scoped_identities.empty() || state.document_identities.size() != 1) return false;
    const auto& identity = state.document_identities.front();
    return identity.key.scope == IdentityScope::kDocument && identity.key.id == item.object_id &&
        !identity.key.owner && !identity.key.text_container && identity.role == IdentityRole::kObject &&
        identity.origin.kind == IdentityOriginKind::kCreated && identity.origin.creation_operation == operation.id &&
        identity.origin.initial_role == IdentityRole::kObject && !identity.origin.adoption_basis &&
        !identity.origin.initial_owner && !identity.origin.initial_path && !identity.origin.copy_source &&
        !identity.current_owner && !identity.current_path && !identity.retired_by;
}

OrdinaryFrameBlockReason rejectUnreadyOrdinaryFrameCreation(const Operation& envelope,
    const EditDesignStateOpV1& edit, const StatefulValidationContext& context) try {
    using B = OrdinaryFrameBlockReason;
    if (edit.before != context.objects.designState()) return B::kPreimageMismatch;
    if (edit.before || !edit.after || edit.objects.size() != 1 ||
        !edit.text_transitions.empty() || edit.inverse_of_operation_id)
        return B::kUnsupportedDesignShape;
    const auto& transition = edit.objects.front();
    if (transition.before || !transition.after || transition.object_id != transition.after->id ||
        transition.after->kind != ObjectKind::kFrame)
        return B::kUnsupportedDesignShape;
    const auto* frame = std::get_if<FrameContentV1>(&transition.after->content);
    if (!frame || !frame->children.empty()) return B::kUnsupportedDesignShape;
    if (context.objects.find(transition.object_id)) return B::kObjectAlreadyExists;
    // Adopting identities from an existing ordinary document needs an
    // owner-verified provenance basis; an operation claim is not that basis.
    if (context.objects.size() != 0) return B::kIdentityProvenanceUnavailable;
    const auto& state = *edit.after;
    if (state.version != 1 || !state.definitions.empty() || !state.variables.empty() || !state.modes.empty() ||
        state.active_mode_id || !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
        !state.scoped_identities.empty()) return B::kUnsupportedDesignShape;
    if (state.document_identities.size() != 1)
        return B::kIdentityProvenanceUnavailable;
    const auto& identity = state.document_identities.front();
    if (identity.key.scope != IdentityScope::kDocument || identity.key.id != transition.object_id ||
        identity.role != IdentityRole::kObject || identity.retired_by ||
        preflightIdentityTransition(envelope.document_id, envelope.id, {}, state.document_identities,
                                    context.applied_operations).issue != IdentityPreflightIssue::kNeedsFinalValidation)
        return B::kIdentityProvenanceUnavailable;
    // Empty manifest is the only resource case this narrow guard can inspect
    // without claiming readiness or doing an unbounded resource graph scan.
    if (!context.manifest || context.manifest->schema_version != 1 || !context.manifest->entries.empty() ||
        !context.manifest->retired_entries.empty()) return B::kResourceEvidenceUnavailable;
    return B::kCommitPrerequisitesUnavailable;
} catch (const std::bad_alloc&) {
    return OrdinaryFrameBlockReason::kInspectionUnavailable;
}

StatefulResult prepareDesignStateTransitions(
    const EditDesignStateOpV1& operation, const ObjectStore& before, PreparedApplyPlan& plan) {
    // The staged carrier must not ignore the newly encoded text/provenance
    // witnesses. Admission remains closed until their full validation is wired.
    if (!operation.text_transitions.empty() || operation.inverse_of_operation_id ||
        operation.before != before.designState() || operation.objects.size() > 65535 ||
        (operation.before == operation.after && operation.objects.empty()) ||
        !plan.creates.empty() || !plan.replacements.empty() || !plan.deletes.empty() ||
        plan.design_state || plan.background || plan.manifest)
        return {StatefulIssue::kInvalidApplicability};

    PreparedApplyPlan candidate = plan;
    if (operation.before != operation.after) candidate.design_state.emplace(operation.after);
    const ObjectId* previous = nullptr;
    for (const auto& transition : operation.objects) {
        if (transition.object_id.isZero() || (previous && !(*previous < transition.object_id)) ||
            (!transition.before && !transition.after) ||
            (transition.before && transition.before->id != transition.object_id) ||
            (transition.after && transition.after->id != transition.object_id) ||
            (transition.before && transition.after && *transition.before == *transition.after))
            return {StatefulIssue::kInvalidApplicability};
        previous = &transition.object_id;
        const ObjectRecord* actual = before.find(transition.object_id);
        if (transition.before) {
            if (!actual || *actual != *transition.before) return {StatefulIssue::kInvalidApplicability};
            if (transition.after) candidate.replacements.push_back(*transition.after);
            else candidate.deletes.push_back(transition.object_id);
        } else {
            if (actual) return {StatefulIssue::kObjectAlreadyExists};
            candidate.creates.push_back(*transition.after);
        }
    }
    plan = std::move(candidate);
    return {};
}

OrdinaryDesignTextCandidate prepareOrdinaryDesignTextCandidate(const Operation& operation, const ObjectStore& before) try {
    using I = DesignTextTransitionIssue;
    const auto* payload = std::get_if<EditDesignStateOpV1>(&operation.payload);
    if (!payload || operation.id.isZero() || operation.document_id.isZero() ||
        !validateEnvelope(operation, OperationFieldPresence{true, true}).ok() ||
        !validatePayloadStructure(operation).ok() || payload->inverse_of_operation_id ||
        !payload->before || !payload->after || payload->before != before.designState() ||
        payload->text_transitions.size() != 1 || payload->objects.size() != 1) return {I::kInvalid};
    const auto& item = payload->objects.front();
    const auto& transition = payload->text_transitions.front();
    if (!item.before || !item.after || item.object_id != transition.owner.object_id ||
        transition.owner.definition_id) return {I::kUnsupported};
    const auto issue = preflightOrdinaryDesignTextTransition(
        operation.document_id, transition, before, *item.before, *item.after, *payload->after);
    if (issue != I::kNeedsFinalValidation) return {issue};
    PreparedApplyPlan candidate;
    candidate.operation = operation;
    if (item.before != item.after) candidate.replacements.push_back(*item.after);
    if (payload->before != payload->after) candidate.design_state.emplace(payload->after);
    return {I::kNeedsFinalValidation, std::move(candidate)};
} catch (const std::bad_alloc&) { return {DesignTextTransitionIssue::kResource}; }

OrdinaryDesignTextCandidate prepareOrdinaryDesignTextInverseCandidate(
    const Operation& operation, const ObjectStore& before, const AppliedOperationView& accepted) try {
    using I = DesignTextTransitionIssue;
    const auto* payload = std::get_if<EditDesignStateOpV1>(&operation.payload);
    if (!payload || !payload->inverse_of_operation_id || !payload->text_transitions.empty() ||
        !validateEnvelope(operation, OperationFieldPresence{true, true}).ok() ||
        !validatePayloadStructure(operation).ok() || !payload->before || !payload->after ||
        payload->before != before.designState() || payload->objects.size() != 1) return {I::kInvalid};
    const auto originalId = *payload->inverse_of_operation_id;
    const auto entry = accepted.find(originalId);
    if (!entry) return {I::kHistory};
    const auto* forward = std::get_if<EditDesignStateOpV1>(&entry->canonical_operation.payload);
    if (!forward) return {I::kHistory};
    std::optional<AppliedOperationEntry> prior;
    if (forward->text_transitions.empty() && forward->inverse_of_operation_id)
        prior = accepted.find(*forward->inverse_of_operation_id);
    struct CapturedHistory final : AppliedOperationView {
        const AppliedOperationEntry* first = nullptr;
        const AppliedOperationEntry* second = nullptr;
        std::optional<AppliedOperationEntry> find(const OperationId& id) const override {
            if (first && first->canonical_operation.id == id) return *first;
            if (second && second->canonical_operation.id == id) return *second;
            return std::nullopt;
        }
    } captured;
    captured.first = &*entry;
    captured.second = prior ? &*prior : nullptr;
    if (validateDesignInverseWitness(operation, originalId, captured) != DesignInverseIssue::kNone) return {I::kHistory};
    // An accepted inverse can be redone only while its own accepted forward
    // evidence is also retained; a snapshot alone does not supply that proof.
    if (forward->text_transitions.empty() && forward->inverse_of_operation_id) {
        if (validateDesignInverseWitness(entry->canonical_operation, *forward->inverse_of_operation_id, captured) !=
            DesignInverseIssue::kNone) return {I::kHistory};
        if (!prior) return {I::kHistory};
        forward = std::get_if<EditDesignStateOpV1>(&prior->canonical_operation.payload);
        if (!forward || forward->text_transitions.size() != 1 ||
            forward->text_transitions.front().owner.definition_id ||
            forward->text_transitions.front().owner.object_id != payload->objects.front().object_id)
            return {I::kUnsupported};
    } else if (forward->text_transitions.size() != 1 || forward->text_transitions.front().owner.definition_id ||
               forward->text_transitions.front().owner.object_id != payload->objects.front().object_id) {
        return {I::kUnsupported};
    }
    const auto& item = payload->objects.front();
    const auto* actual = before.find(item.object_id);
    if (!item.before || !item.after || !actual || *actual != *item.before) return {I::kGuard};
    PreparedApplyPlan candidate;
    candidate.operation = operation;
    if (item.before != item.after) candidate.replacements.push_back(*item.after);
    if (payload->before != payload->after) candidate.design_state.emplace(payload->after);
    return {I::kNeedsFinalValidation, std::move(candidate)};
} catch (const std::bad_alloc&) { return {DesignTextTransitionIssue::kResource}; }

} // namespace canvas::semantic::internal
