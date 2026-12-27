// Actual Runtime and production link, with design state injected only for this
// test. The component state and theme changes are not admitted Operations.
#include "../src/document_variable_instance_colors_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include "detach_fixture.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <utility>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
public:
    static bool seed(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& state,
                     const std::vector<semantic::ObjectRecord>& objects) {
        for (const auto& object : objects)
            if (!semantic::internal::ObjectStoreMutator::insertFresh(owner.semanticObjects_, object)) return false;
        std::optional<semantic::DesignStateV1> copy{state};
        semantic::internal::ObjectStoreMutator::swapDesignState(owner.semanticObjects_, copy);
        return true;
    }
    static bool replace(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& state,
                        const std::vector<semantic::ObjectRecord>& objects) {
        // Injection has no generation transition; invalidate all existing views.
        owner.invalidateResourceReadViews();
        for (const auto& object : objects)
            if (!semantic::internal::ObjectStoreMutator::replaceExisting(owner.semanticObjects_, object)) return false;
        std::optional<semantic::DesignStateV1> copy{state};
        semantic::internal::ObjectStoreMutator::swapDesignState(owner.semanticObjects_, copy);
        return true;
    }
};
} // namespace canvas::ink_playground

namespace {
using namespace canvas::semantic;
using namespace canvas::semantic::test;
using namespace canvas::interaction::document_variables;
using Runtime = canvas::interaction::CanvasEditingRuntime;
using Access = canvas::ink_playground::InkPlaygroundHistoryTestAccess;
void require(bool value, std::string_view message) {
    if (!value) { std::cerr << "FAILED: " << message << '\n'; std::exit(1); }
}
DesignTarget target(ObjectId object, std::optional<SourcePath> path = {}) {
    DesignTarget result; result.object_id = object; result.instance_source = std::move(path);
    result.kind = DesignTargetKind::kFillColor; return result;
}
InstanceOverride overrideColor(unsigned id, ObjectId root, const SourcePath& path, ColorValue value) {
    InstanceOverride result; result.override_id = detachId(id); result.target = target(root, path);
    result.action = InstanceOverrideAction::kSetValue; result.value = DesignValue{value}; return result;
}
void sortIdentities(DesignStateV1& state) {
    std::sort(state.document_identities.begin(), state.document_identities.end(),
        [](const auto& a, const auto& b) { return internal::identityKeyOrder(a.key) < internal::identityKeyOrder(b.key); });
}
InstanceColorReadResult read(const Runtime& owner, const SemanticReadView& view, ObjectId instance,
                             const SourcePath& path, ObjectId mapped) {
    return readInstanceFillColor(owner, view, owner.documentId(), owner.semanticGeneration(), instance, path, mapped);
}
void colorIs(const InstanceColorReadResult& result, ColorValue color, Source source, std::string_view message) {
    require(result.issue == InstanceColorReadIssue::ready && result.value.has_value(), message);
    const auto* fill = std::get_if<SolidFill>(&result.value->color.fill);
    require(fill && fill->color == color && result.value->color.source == source, message);
}
void noValue(const InstanceColorReadResult& result, std::string_view message) {
    require(result.issue != InstanceColorReadIssue::ready && !result.value, message);
}
} // namespace

int main() {
    const ColorValue red{1,0,0,1}, blue{0,0,1,1}, green{0,1,0,1};
    auto f = ordinaryDetachFixture();
    const SourcePath child{{f.definition, f.sourceChild}};
    f.before.definitions[0].source_objects[1].properties.entries = {{0x100U, FillStyleValue{SolidFill{red}}}};
    f.before.variables = {{detachId(200), VariableType::kColor, red}};
    f.before.modes = {{detachId(201), {{detachId(200), blue}}}, {detachId(202), {{detachId(200), green}}}};
    f.before.active_mode_id = detachId(201);
    f.before.bindings = {{detachId(203), target(f.sourceChild), detachId(200)}};
    auto& first = std::get<ComponentInstanceContentV1>(f.beforeLive[0].content);
    first.overrides = {overrideColor(204, f.instance, child, blue)};
    using internal::IdentityRole;
    const std::pair<unsigned, IdentityRole> identities[] = {{200U, IdentityRole::kVariable}, {201U, IdentityRole::kMode},
        {202U, IdentityRole::kMode}, {203U, IdentityRole::kBinding}, {204U, IdentityRole::kInstanceOverride}};
    for (const auto& pair : identities)
        f.before.document_identities.push_back(detachIdentity(detachId(pair.first), pair.second));
    sortIdentities(f.before);

    Runtime owner, foreign;
    require(owner.bindSurface(256,256) && foreign.bindSurface(256,256), "bind real Runtime owners");
    const auto beforeOperation = owner.captureSemanticReadView();
    require(beforeOperation && beforeOperation->isCurrent(), "capture pre-operation view");
    auto background = owner.documentBackground(); background.color = {0.9F,0.8F,0.7F,1.0F};
    const Operation ownerOperation{OperationId{detachId(230)}, owner.documentId(), 1, 1, SetDocumentBackgroundOp{background}};
    const Operation foreignOperation{OperationId{detachId(230)}, foreign.documentId(), 1, 1, SetDocumentBackgroundOp{background}};
    require(owner.applyExternalOperation(ownerOperation, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied &&
            foreign.applyExternalOperation(foreignOperation, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied,
            "real ordinary background operations");
    require(!beforeOperation->isCurrent() && owner.semanticGeneration().value() == beforeOperation->generation().value() + 1,
            "real operation advanced generation and expired old view");
    require(Access::seed(owner, f.before, f.beforeLive), "inject component graph after ordinary operation");
    const auto view = owner.captureSemanticReadView();
    const auto foreignView = foreign.captureSemanticReadView();
    require(view && foreignView && view->documentId() == foreignView->documentId() &&
            view->generation() == foreignView->generation(), "equal document and generation across distinct owners");
    noValue(read(owner, *beforeOperation, f.instance, child, f.materialChild), "generation-stale view rejected");
    auto foreignResult = read(owner, *foreignView, f.instance, child, f.materialChild);
    require(foreignResult.issue == InstanceColorReadIssue::foreign_owner && !foreignResult.value, "foreign view rejected");
    const auto absent = read(foreign, *foreignView, f.instance, child, f.materialChild);
    require(absent.issue == InstanceColorReadIssue::unavailable && !absent.value, "absent design state rejected");
    colorIs(readDirectInstanceFillColor(owner, *view, f.instance, f.sourceChild), blue,
            Source::override_value, "current direct mapping");
    colorIs(readDirectInstanceFillColor(owner, *view, f.sibling, f.sourceChild), blue,
            Source::mode, "sibling direct mapping");
    noValue(readDirectInstanceFillColor(owner, *view, f.instance, f.materialChild), "materialized is not source");
    noValue(readDirectInstanceFillColor(owner, *foreignView, f.instance, f.sourceChild), "foreign mapping owner");
    noValue(readDirectInstanceFillColor(owner, *beforeOperation, f.instance, f.sourceChild), "stale mapping owner");
    auto result = read(owner, *view, f.instance, child, f.materialChild);
    colorIs(result, blue, Source::override_value, "explicit equal override on actual owner");
    require(result.value->document == owner.documentId() && result.value->generation == owner.semanticGeneration() &&
            result.value->resource_epoch == *view->resourceEpoch() &&
            result.value->manifest_revision == *view->manifestRevision(), "owned result carries current basis");
    colorIs(read(owner, *view, f.sibling, child, detachId(112)), blue, Source::mode, "sibling theme");
    auto blockedBackground = background; blockedBackground.color = {0.1F,0.2F,0.3F,1.0F};
    const Operation blockedOperation{OperationId{detachId(231)}, owner.documentId(), 1, 1, SetDocumentBackgroundOp{blockedBackground}};
    require(owner.applyExternalOperation(blockedOperation, ApplySource::kRemoteSync).disposition == ApplyDisposition::kRejected && view->isCurrent(),
            "design-bearing document remains closed to ordinary mutation");
    auto wrongPath = child; wrongPath[0].definition_id = detachId(250);
    const auto invalidPath = read(owner, *view, f.instance, wrongPath, f.materialChild);
    require(invalidPath.issue == InstanceColorReadIssue::rejected &&
            invalidPath.reason == InstanceColorError::invalid_input && !invalidPath.value, "wrong path");
    noValue(read(owner, *view, f.instance, child, detachId(112)), "foreign mapping");
    noValue(readInstanceFillColor(owner, *view, DocumentId{detachId(250)}, owner.semanticGeneration(),
                                  f.instance, child, f.materialChild), "wrong document");
    noValue(readInstanceFillColor(owner, *view, owner.documentId(), beforeOperation->generation(),
                                  f.instance, child, f.materialChild), "wrong generation basis");

    f.before.active_mode_id = detachId(202);
    require(Access::replace(owner, f.before, f.beforeLive), "inject theme switch and invalidate");
    noValue(read(owner, *view, f.instance, child, f.materialChild), "stale after test injection");
    const auto switched = owner.captureSemanticReadView(); require(switched.has_value(), "recapture theme view");
    colorIs(read(owner, *switched, f.instance, child, f.materialChild), blue, Source::override_value, "equal override retained");
    colorIs(read(owner, *switched, f.sibling, child, detachId(112)), green, Source::mode, "sibling adopts new theme");
    first.overrides.clear();
    for (auto& item : f.before.document_identities) if (item.key.id == detachId(204)) item.retired_by = OperationId{detachId(241)};
    require(Access::replace(owner, f.before, f.beforeLive), "inject clear and invalidate");
    const auto cleared = owner.captureSemanticReadView(); require(cleared.has_value(), "recapture clear view");
    colorIs(read(owner, *cleared, f.instance, child, f.materialChild), green, Source::mode, "clear restores inheritance");

    f.before.bindings.push_back({detachId(205), target(f.instance, child), detachId(200)});
    f.before.document_identities.push_back(detachIdentity(detachId(205), IdentityRole::kBinding));
    sortIdentities(f.before);
    require(Access::replace(owner, f.before, f.beforeLive), "inject ambiguous bindings and invalidate");
    const auto ambiguous = owner.captureSemanticReadView(); require(ambiguous.has_value(), "recapture ambiguous view");
    result = read(owner, *ambiguous, f.instance, child, f.materialChild);
    require(result.issue == InstanceColorReadIssue::rejected && result.reason == InstanceColorError::ambiguous_binding &&
            !result.value, "ambiguous bindings reject without value");
    colorIs(read(owner, *ambiguous, f.sibling, child, detachId(112)), green, Source::mode, "ambiguous binding stays isolated");
    f.before.bindings.pop_back();
    for (auto& item : f.before.document_identities) if (item.key.id == detachId(205)) item.retired_by = OperationId{detachId(242)};
    InstanceOverride mask; mask.override_id = detachId(206); mask.action = InstanceOverrideAction::kMaskChild; mask.masked_child = child;
    first.overrides = {mask};
    f.before.document_identities.push_back(detachIdentity(detachId(206), IdentityRole::kInstanceOverride));
    sortIdentities(f.before);
    require(Access::replace(owner, f.before, f.beforeLive), "inject mask and invalidate");
    const auto masked = owner.captureSemanticReadView(); require(masked.has_value(), "recapture mask view");
    noValue(read(owner, *masked, f.instance, child, f.materialChild), "masked target yields no value");
    colorIs(read(owner, *masked, f.sibling, child, detachId(112)), green, Source::mode, "mask stays isolated");
    auto brokenLive = f.beforeLive;
    std::get<ComponentInstanceContentV1>(brokenLive[0].content).mappings.pop_back();
    require(Access::replace(owner, f.before, brokenLive), "inject incomplete mapping and invalidate");
    const auto broken = owner.captureSemanticReadView(); require(broken.has_value(), "recapture broken graph");
    const auto rejectedGraph = read(owner, *broken, f.sibling, child, detachId(112));
    require(rejectedGraph.issue == InstanceColorReadIssue::unavailable && !rejectedGraph.value,
            "whole-graph audit rejects before a sibling value can escape");
    std::cout << "Real Runtime owner read completed with test-injected design state; no design operation was admitted\n";
}
