// Runtime owner is real; Frame/variable state and theme edits are test-injected.
// Only the ordinary background operation below is a real committed operation.
#include "../src/document_variable_frame_subtree_owner.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
public:
    static bool seed(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& state,
                     const std::vector<semantic::ObjectRecord>& objects) {
        for (const auto& object : objects)
            if (!semantic::internal::ObjectStoreMutator::insertFresh(owner.semanticObjects_, object)) return false;
        std::optional<semantic::DesignStateV1> copy{state};
        semantic::internal::ObjectStoreMutator::swapDesignState(owner.semanticObjects_, copy); return true;
    }
    static void replace(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& state) {
        owner.invalidateResourceReadViews();
        std::optional<semantic::DesignStateV1> copy{state};
        semantic::internal::ObjectStoreMutator::swapDesignState(owner.semanticObjects_, copy);
    }
};
}
namespace {
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace fixture = canvas::interaction::document_variables::test;
using Runtime = canvas::interaction::CanvasEditingRuntime;
using Access = canvas::ink_playground::InkPlaygroundHistoryTestAccess;
void require(bool condition, std::string_view message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::exit(1); }
}
FrameSubtreeReadResult read(const Runtime& owner, const SemanticReadView& view, ObjectId root) {
    return readFrameSubtreeValues(owner, view, owner.documentId(), owner.semanticGeneration(), root);
}
const FrameValues& entry(const FrameSubtreeReadResult& result, ObjectId id) {
    require(result.issue == FrameSubtreeReadIssue::ready && result.value.has_value(), "ready result");
    for (const auto& item : result.value->entries) if (item.id == id) return item.values;
    require(false, "frame is present"); std::abort();
}
}
int main() {
    const auto fonts = canvas::semantic::internal::managedFonts(); require(!fonts.empty(), "managed font fixture");
    auto f = fixture::fixture(fonts.front().entry.resource_id);
    const auto original = f.records;
    Runtime owner, foreign;
    require(owner.bindSurface(256,256) && foreign.bindSurface(256,256), "bind real owners");
    const auto old = owner.captureSemanticReadView(); require(old.has_value(), "pre-operation view");
    auto background = owner.documentBackground(); background.color = {0.9F,0.8F,0.7F,1};
    const Operation ownOperation{OperationId{fixture::id(80)}, owner.documentId(), 1, 1, SetDocumentBackgroundOp{background}};
    const Operation otherOperation{OperationId{fixture::id(80)}, foreign.documentId(), 1, 1, SetDocumentBackgroundOp{background}};
    require(owner.applyExternalOperation(ownOperation, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied &&
            foreign.applyExternalOperation(otherOperation, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied,
            "real ordinary operations");
    require(!old->isCurrent() && owner.semanticGeneration().value() == old->generation().value() + 1, "real generation advanced");
    std::cout << "[real operation] ordinary background advanced generation; pre-operation view expired" << std::endl;
    require(Access::seed(owner, f.state, f.records), "test-only graph seed");
    const auto view = owner.captureSemanticReadView(), other = foreign.captureSemanticReadView();
    require(view && other && view->documentId() == other->documentId() && view->generation() == other->generation(), "same document and generation");
    const auto stale = read(owner, *old, fixture::id(1));
    require(stale.issue == FrameSubtreeReadIssue::stale && !stale.value, "old generation rejected");
    const auto wrong = read(owner, *other, fixture::id(1));
    require(wrong.issue == FrameSubtreeReadIssue::foreign_owner && !wrong.value, "foreign owner rejected");
    const auto absent = read(foreign, *other, fixture::id(1));
    require(absent.issue == FrameSubtreeReadIssue::unavailable && !absent.value, "absent design rejected");
    auto initial = read(owner, *view, fixture::id(1));
    require(initial.value && initial.value->entries.size() == 2 && initial.value->document == owner.documentId() &&
            initial.value->generation == owner.semanticGeneration() && initial.value->resource_epoch == *view->resourceEpoch() &&
            initial.value->manifest_revision == *view->manifestRevision(), "owned result and basis");
    const auto& light = entry(initial, fixture::id(1));
    require(light.gap == 12 && light.left == 0 && light.top == 12 && light.right == 12 && light.bottom == 12, "light values");
    // The same callback consumes the same audited state and records; no nested
    // owner read, retained borrow, or externally visible side effect occurs.
    const auto sameScope = owner.withAuditedDesignDocument(*view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> records, const ResourceManifest&) {
        auto candidate = calculateFrameSubtreeValues(state, records, fixture::id(1));
        return candidate.entries.has_value() && candidate.entries->size() == 2 && records.size() == original.size();
    });
    require(sameScope && *sameScope, "W17-style single audited callback");
    std::cout << "[owner read, injected graph] same-scope candidate, foreign/stale/absent views and five fields: passed" << std::endl;
    f.state.active_mode_id = fixture::id(22); Access::replace(owner, f.state);
    const auto oldAfterTheme = read(owner, *view, fixture::id(1));
    require(oldAfterTheme.issue == FrameSubtreeReadIssue::stale && !oldAfterTheme.value, "theme injection invalidates read");
    const auto darkView = owner.captureSemanticReadView(); require(darkView.has_value(), "recapture dark view");
    const auto darkResult = read(owner, *darkView, fixture::id(1)); const auto& dark = entry(darkResult, fixture::id(1));
    require(dark.gap == 12 && dark.left == 0 && dark.top == 24 && dark.right == 24 && dark.bottom == 24,
            "equal and zero overrides persist across theme");
    std::cout << "[owner read, injected state] theme switch preserves equal and zero overrides; old view rejected" << std::endl;
    for (const auto& object : original) { const auto* actual = darkView->find(object.id); require(actual && *actual == object, "unchanged text and geometry"); }
    const auto unrelated = read(owner, *darkView, fixture::id(5)); const auto& otherFrame = entry(unrelated, fixture::id(5));
    require(otherFrame.gap == 5 && otherFrame.left == 1 && otherFrame.bottom == 4, "unrelated frame unchanged");
    f.state.local_overrides.clear();
    for (auto& identity : f.state.document_identities) if (identity.key.id == fixture::id(28) || identity.key.id == fixture::id(29))
        identity.retired_by = OperationId{fixture::id(91)};
    Access::replace(owner, f.state);
    const auto clearedView = owner.captureSemanticReadView(); require(clearedView.has_value(), "recapture clear view");
    const auto clearedResult = read(owner, *clearedView, fixture::id(1)); const auto& cleared = entry(clearedResult, fixture::id(1));
    require(cleared.gap == 24 && cleared.left == 24 && cleared.top == 24 && cleared.right == 24 && cleared.bottom == 24,
            "clear restores inheritance");
    std::cout << "[owner read, injected state] clear restores inheritance; text/geometry and unrelated Frame unchanged" << std::endl;
    f.state.bindings[0].variable_id = fixture::id(99); Access::replace(owner, f.state);
    const auto invalidView = owner.captureSemanticReadView(); require(invalidView.has_value(), "recapture invalid state");
    const auto invalid = read(owner, *invalidView, fixture::id(1));
    require(invalid.issue != FrameSubtreeReadIssue::ready && !invalid.value, "bad binding produces no partial value");
    std::cout << "[owner read, injected invalid state] bad binding returned no partial value" << std::endl;
    std::cout << "Frame spacing owner read exercised with injected design state; no design edit was admitted\n";
}
