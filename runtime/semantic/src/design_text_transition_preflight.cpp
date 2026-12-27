#include "design_text_transition_preflight.hpp"
#include "design_text_range_transform.hpp"
#include "design_text_range_impact.hpp"
#include "design_value_validation.hpp"
#include "canvas/semantic/operation_specific_validation.hpp"

#include <algorithm>
#include <map>
#include <new>
#include <set>

namespace canvas::semantic::internal {

DesignTextTransitionIssue preflightOrdinaryDesignTextTransition(
    DocumentId document, const EditRichTextOp& edit, const ObjectStore& before,
    const ObjectRecord& expectedBefore, const ObjectRecord& expectedAfter, const DesignStateV1& expectedAfterState) try {
    DesignTextTransitionV1 transition;
    transition.owner.object_id = edit.object_id;
    transition.owner.container.kind = expectedBefore.kind == ObjectKind::kRichText
        ? TextContainerKind::kTextObject : TextContainerKind::kShapeLabel;
    transition.delta = edit.delta;
    return preflightOrdinaryDesignTextTransition(document, transition, before, expectedBefore, expectedAfter,
                                                expectedAfterState);
} catch (const std::bad_alloc&) { return DesignTextTransitionIssue::kResource; }

DesignTextTransitionIssue preflightOrdinaryDesignTextTransition(
    DocumentId document, const DesignTextTransitionV1& transition, const ObjectStore& before,
    const ObjectRecord& expectedBefore, const ObjectRecord& expectedAfter, const DesignStateV1& expectedAfterState) try {
    using I = DesignTextTransitionIssue;
    const EditRichTextOp edit{transition.owner.object_id, transition.delta};
    if (document.isZero() || edit.object_id.isZero() || edit.delta.steps.empty() ||
        edit.object_id != expectedBefore.id || edit.object_id != expectedAfter.id) return I::kInvalid;
    if (edit.delta.steps.size() > 4096) return I::kLimit;
    if (transition.owner.definition_id || !validDesignTextTransition(transition)) return I::kUnsupported;
    // Version 1 has no document-bound text-state preimage guard.
    if (edit.delta.delta_version < 2 || edit.delta.delta_version > 3) return I::kGuard;
    if (std::any_of(edit.delta.steps.begin(), edit.delta.steps.end(), [](const auto& step) {
            return std::holds_alternative<RestoreRichTextStateStep>(step);
        })) return I::kUnsupported;
    const auto* original = before.find(edit.object_id);
    if (!original || *original != expectedBefore) return I::kGuard;
    const RichTextContent* content = nullptr;
    if (original->kind == ObjectKind::kRichText) content = std::get_if<RichTextContent>(&original->content);
    else if (original->kind == ObjectKind::kShape) {
        const auto* shape = std::get_if<ShapeContent>(&original->content);
        if (shape && shape->label) content = &*shape->label;
    }
    if (!content) return I::kUnsupported;
    const auto& state = before.designState();
    if (!state) return I::kGuard;
    if (state->bindings.size() > 65535 || state->local_overrides.size() > 65535 ||
        state->bindings.size() > 65536 - state->local_overrides.size() || state->ranges.size() > 65535)
        return I::kLimit;
    if (!validDesignStateSyntax(*state)) return I::kGuard;
    // Only operations that cannot create, retire or relocate identities are
    // supported with a ledger. Its completeness and provenance still require
    // the separately guarded graph and identity inventory checks.
    if (!state->document_identities.empty() || !state->scoped_identities.empty()) {
        if (state->document_identities != expectedAfterState.document_identities ||
            state->scoped_identities != expectedAfterState.scoped_identities || !transition.repairs.empty() ||
            std::any_of(edit.delta.steps.begin(), edit.delta.steps.end(), [](const auto& step) {
                return !std::holds_alternative<InsertTextStep>(step) && !std::holds_alternative<DeleteTextStep>(step);
            })) return I::kUnsupported;
    }
    // Source definitions and occurrence paths need the shared graph resolver.
    if (!state->definitions.empty()) return I::kUnsupported;
    std::map<ObjectId, DesignTarget> owners;
    const auto addTarget = [&](const DesignTarget& target) {
        if (target.instance_source) return false;
        if (target.kind != DesignTargetKind::kTextStyle) return !target.text_range_id;
        if (!target.text_range_id || target.text_range_id->isZero() || !target.text_container ||
            target.object_id.isZero() || target.property_field_id) return false;
        auto owner = target;
        owner.text_range_id.reset();
        const auto [found, inserted] = owners.emplace(*target.text_range_id, owner);
        return inserted || found->second == owner;
    };
    for (const auto& binding : state->bindings) if (!addTarget(binding.target)) return I::kRanges;
    for (const auto& overrideValue : state->local_overrides) if (!addTarget(overrideValue.target)) return I::kRanges;
    std::vector<TextRange> ranges;
    std::set<ObjectId> seen;
    const TextContainerKind expectedKind = original->kind == ObjectKind::kRichText
        ? TextContainerKind::kTextObject : TextContainerKind::kShapeLabel;
    if (transition.owner.container.kind != expectedKind || transition.owner.container.row_id ||
        transition.owner.container.column_id) return I::kUnsupported;
    for (const auto& range : state->ranges) {
        if (!seen.insert(range.range_id).second) return I::kRanges;
        const auto owner = owners.find(range.range_id);
        if (owner == owners.end()) return I::kRanges;
        const auto& target = owner->second;
        if (target.object_id == edit.object_id) {
            const auto& container = *target.text_container;
            if (container.kind != expectedKind || container.row_id || container.column_id) return I::kRanges;
            ranges.push_back(range);
        }
    }
    if (seen.size() != owners.size() || ranges.empty()) return I::kRanges;
    ReplaceObjectsStatePlanInputs plan;
    if (!validateEditRichTextStateForDocument(edit, before, &plan, document).ok()) return I::kGuard;
    if (plan.replacements.size() != 1 || plan.replacements.front() != expectedAfter) return I::kPostimage;
    DesignStateV1 computed = *state;
    RichTextContent finalText;
    std::vector<TextRange> transformed;
    std::set<ObjectId> cleared;
    if (transition.repairs.empty()) {
        // Retain the linear bulk path for ordinary edits. In particular, do
        // not replace it with per-range scans that exhaust work early.
        const auto result = prepareDesignTextRangeTransform(*content, edit.delta, ranges);
        if (!result.output) return result.error == RangeTransformError::limit ? I::kLimit : I::kRanges;
        finalText = result.output->text;
        transformed = result.output->ranges;
    } else {
        RichTextContent current = *content;
        auto currentRanges = ranges;
        TextImpactBudget budget;
        const auto chargeValidation = [](const RichTextContent& text, std::size_t rangeCount, TextImpactBudget& cost) {
            constexpr std::size_t maxBytes = 64U * 1024U * 1024U, maxWork = 2000000U;
            std::size_t bytes = 0, runs = 0, levels = 0;
            for (const auto& paragraph : text.document.paragraphs) {
                if (paragraph.runs.size() > maxWork - runs) return false;
                runs += paragraph.runs.size();
                for (const auto& run : paragraph.runs) {
                    if (run.text.size() > maxBytes - bytes) return false;
                    bytes += run.text.size();
                }
            }
            for (std::size_t n = rangeCount; n > 1; n = (n + 1) / 2) ++levels;
            if (levels && rangeCount > maxWork / levels / 2) return false;
            const auto sorting = rangeCount * levels * 2; // ID order plus overlap order
            if (text.document.paragraphs.size() > maxWork - runs ||
                rangeCount > maxWork - runs - text.document.paragraphs.size()) return false;
            const auto simple = runs + text.document.paragraphs.size() + rangeCount;
            if (sorting > maxWork - simple || cost.byte_work > maxBytes - bytes ||
                cost.structural_work > maxWork - simple - sorting) return false;
            cost.byte_work += bytes; cost.structural_work += simple + sorting;
            return true;
        };
        std::size_t repairIndex = 0;
        for (std::size_t index = 0; index < edit.delta.steps.size(); ++index) {
            auto single = edit.delta;
            single.steps = {edit.delta.steps[index]};
            auto impact = analyzeDesignTextRangeImpact(current, single, currentRanges, budget, true);
            if (!impact.output) {
                if (impact.error == TextImpactError::limit) return I::kLimit;
                if (impact.error == TextImpactError::resource_failure) return I::kResource;
                return I::kRanges;
            }
            auto& result = *impact.output;
            // Account for ordered affected-ID indexing and repair lookup as
            // well as the analyzer's text scans, before building the map.
            std::size_t levels = 0;
            for (std::size_t n = result.affected_preimages.size(); n > 1; n = (n + 1) / 2) ++levels;
            const auto factor = levels + 2;
            if (result.affected_preimages.size() > (2000000U - result.budget.structural_work) / factor)
                return I::kLimit;
            result.budget.structural_work += result.affected_preimages.size() * factor;
            std::map<ObjectId, TextRange> affected;
            for (const auto& range : result.affected_preimages) affected.emplace(range.range_id, range);
            auto nextRanges = std::move(result.unaffected_afterimages);
            while (repairIndex < transition.repairs.size() && transition.repairs[repairIndex].step_index == index) {
                const auto& repair = transition.repairs[repairIndex++];
                const auto found = affected.find(repair.range_id);
                if (found == affected.end() || found->second != repair.before) return I::kRanges;
                if (repair.action == DesignTextRepairAction::kRepairAffected) {
                    if (!repair.after) return I::kRanges;
                    nextRanges.push_back(*repair.after);
                } else if (repair.action == DesignTextRepairAction::kClearAffected) {
                    cleared.insert(repair.range_id);
                } else return I::kRanges;
                affected.erase(found);
            }
            if (!affected.empty()) return I::kRanges;
            if (!chargeValidation(result.text, nextRanges.size(), result.budget)) return I::kLimit;
            std::sort(nextRanges.begin(), nextRanges.end(), [](const auto& a, const auto& b) {
                return a.range_id < b.range_id;
            });
            const auto validation = validateDesignTextRanges(result.text, nextRanges, true);
            if (validation != RangeTransformError::none)
                return validation == RangeTransformError::limit ? I::kLimit : I::kRanges;
            current = std::move(result.text);
            currentRanges = std::move(nextRanges);
            budget = result.budget;
        }
        if (repairIndex != transition.repairs.size()) return I::kRanges;
        finalText = std::move(current);
        transformed = std::move(currentRanges);
        const auto referencesClearedRange = [&](const DesignTarget& target) {
            return target.text_range_id && cleared.contains(*target.text_range_id);
        };
        std::erase_if(computed.bindings, [&](const auto& binding) { return referencesClearedRange(binding.target); });
        std::erase_if(computed.local_overrides, [&](const auto& value) { return referencesClearedRange(value.target); });
        std::erase_if(computed.ranges, [&](const auto& range) { return cleared.contains(range.range_id); });
    }
    std::map<ObjectId, TextRange> updated;
    for (const auto& range : transformed) updated.emplace(range.range_id, range);
    for (auto& range : computed.ranges) {
        const auto found = updated.find(range.range_id);
        if (found != updated.end()) range = found->second;
    }
    if (computed != expectedAfterState) return I::kRanges;
    const RichTextContent* plannedText = nullptr;
    if (expectedAfter.kind == ObjectKind::kRichText) plannedText = std::get_if<RichTextContent>(&expectedAfter.content);
    else if (const auto* shape = std::get_if<ShapeContent>(&expectedAfter.content); shape && shape->label)
        plannedText = &*shape->label;
    if (!plannedText || *plannedText != finalText) return I::kText;
    return I::kNeedsFinalValidation;
} catch (const std::bad_alloc&) { return DesignTextTransitionIssue::kResource; }

} // namespace canvas::semantic::internal
