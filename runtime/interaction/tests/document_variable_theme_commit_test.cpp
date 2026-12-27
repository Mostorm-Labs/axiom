#include "../src/document_variable_theme_intent.hpp"
#include "../src/document_variable_object_values.hpp"
#include "../src/document_variable_resolution.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <fstream>
#include "../src/document_variable_frame_values.hpp"
#include "../src/document_variable_instance_colors_owner.hpp"

#ifdef NDEBUG
#error Active assertions required
#endif

namespace canvas {
class IncrementalRuntimeTestAccess final {
 public:
    static void fail(IncrementalRuntimeCoordinator& scene) { scene.setCheckpointFailure(RuntimeCheckpoint::kBeforeBoundsPrepare); }
    static void clear(IncrementalRuntimeCoordinator& scene) { scene.clearCheckpointFailure(); }
};
namespace ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
    static auto& scene(interaction::CanvasEditingRuntime& owner) { return *owner.sceneCoordinator_; }
    static std::size_t history(const interaction::CanvasEditingRuntime& owner) { return owner.history_.size(); }
};
}
}
namespace {
using namespace canvas::semantic;
using Access = canvas::ink_playground::InkPlaygroundHistoryTestAccess;
using Fault = canvas::IncrementalRuntimeTestAccess;
using Core = canvas::runtime::RuntimeCompositionCore;
using Permission = canvas::runtime::MultiSelectionPermissionMode;
using Runtime = canvas::interaction::CanvasEditingRuntime;
using Submit = canvas::interaction::internal::ThemeSubmitter;
using Values = canvas::interaction::internal::ThemeValues;
using Request = canvas::interaction::internal::ThemeRequest;
constexpr auto capability = SnapshotCapability::kCurrent;
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }

void verify(Runtime& owner, ObjectId mode, const Values& expected) {
    auto view = owner.captureSemanticReadView();
    assert(view);
    const auto checked = owner.withAuditedDesignDocument(*view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> live, const ResourceManifest&) {
        assert(state.active_mode_id == mode && live.size() == 1);
        const auto result = canvas::interaction::document_variables::calculateObjectColors(state, live.front());
        assert(result.object);
        const auto& fill = std::get<FillStyleValue>(result.object->properties.entries.at(0).value);
        assert(std::get<SolidFill>(fill).color == expected.fill);
        const auto* record = Access::scene(owner).runtimeScene().find(live.front().id);
        assert(record && record->properties == result.object->properties);
        const auto selected = std::ranges::find(state.modes, mode, &ThemeModeV1::mode_id);
        assert(selected != state.modes.end() && selected->values.size() == 3);
        namespace vars = canvas::interaction::document_variables;
        const auto check = [&]<typename T>(VariableType type, const T& wanted) {
            const auto variable = std::ranges::find(state.variables, type, &VariableV1::type);
            assert(variable != state.variables.end());
            const auto value = std::ranges::find(selected->values, variable->variable_id, &ModeValueV1::variable_id);
            assert(value != selected->values.end());
            const auto base = std::get<T>(variable->default_value);
            const auto resolved = vars::resolve({base, base, std::get<T>(value->value), {}});
            assert(resolved.source == vars::Source::mode && resolved.value && std::get<T>(*resolved.value) == wanted);
        };
        check(VariableType::kColor, expected.fill);
        check(VariableType::kSpacing, expected.spacing);
        check(VariableType::kTextStyle, expected.style);
        return true;
    });
    assert(checked && *checked);
}

struct Sink final : canvas::interaction::LocalOperationSink {
    bool accept = false;
    unsigned prepared = 0, published = 0;
    bool preparePublication(std::span<const Operation> operations) noexcept override {
        assert(operations.size() == 1 && operations.front().kind() == OperationKind::kEditDesignState);
        ++prepared;
        return accept;
    }
    void abortPreparedPublication() noexcept override {}
    void applied(const Operation& op, const CanonicalCommitRecord& record) noexcept override {
        assert(record.operation_id == op.id && record.source == ApplySource::kLocalInteraction);
        assert(record.change_set.designStateChanged() && record.after_generation.value() == published + 1);
        const auto& edit = std::get<EditDesignStateOpV1>(op.payload);
        assert(edit.after && bool(edit.before) == bool(published));
        if (!published) {
            assert(edit.objects.size() == 1 && record.change_set.objects().size() == 1);
            for (const auto& identity : edit.after->document_identities)
                assert(identity.origin.creation_operation == op.id);
        } else {
            assert(edit.objects.empty() && record.change_set.objects().empty());
            assert(edit.before->document_identities == edit.after->document_identities);
        }
        ++published;
    }
    canvas::interaction::AxisOperationStatus status(const OperationId&, const CanonicalCommitStamp&) const noexcept override { return {}; }
};
#ifdef W19_FONT_PATH
namespace vars = canvas::interaction::document_variables;

double verifyLayout(Runtime& owner, ObjectId mode, const Values& expected) {
    const auto view = owner.captureSemanticReadView();
    assert(view);
    const auto height = owner.withAuditedDesignDocument(*view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> live, const ResourceManifest& manifest) {
        assert(state.active_mode_id == mode && live.size() == 3 && manifest.entries.size() == 1);
        auto find = [&](ObjectKind kind) -> const ObjectRecord& {
            const auto it = std::ranges::find(live, kind, &ObjectRecord::kind);
            assert(it != live.end());
            return *it;
        };
        const auto& frame = find(ObjectKind::kFrame);
        const auto& box = find(ObjectKind::kShape);
        const auto& label = find(ObjectKind::kRichText);
        const auto& scene = Access::scene(owner).runtimeScene();
        const auto* root = scene.find(frame.id);
        const auto* painted = scene.find(box.id);
        const auto* text = scene.find(label.id);
        assert(root && painted && text && painted->placement.parent_id == frame.id && text->placement.parent_id == frame.id);
        const auto color = vars::calculateObjectColors(state, box);
        assert(color.object && color.object->properties == painted->properties);
        assert(std::get<SolidFill>(std::get<FillStyleValue>(painted->properties.entries.front().value)).color == expected.fill);
        const auto gap = vars::calculateFrameValues(state, frame);
        assert(gap.values && gap.values->gap == expected.spacing);
        assert(text->transform.ty == std::get<ShapeContent>(box.content).height + expected.spacing);
        assert(label.transform.ty == 0);
        vars::TextStyleProjectionBudget budget;
        const auto style = vars::resolveTextStyleProjection(state, label, budget);
        assert(style.content && style.content->document.paragraphs.front().runs.front().style == expected.style);
        assert(text->textLayout && !text->textLayout->usesSubstitutedFont && !text->textLayout->runs.empty());
        for (const auto& run : text->textLayout->runs)
            assert(!run.glyphs.empty() && run.fontSize == expected.style.font_size && run.color == expected.style.color);
        assert(root->worldBounds.bottom > text->transform.ty);
        return root->worldBounds.bottom;
    });
    assert(height);
    return *height;
}

void layoutRoundTrip() {
    Core core;
    assert(core.open() && core.bindSurface(320, 320));
    std::ifstream file(W19_FONT_PATH, std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    assert(!bytes.empty());
    ResourceManifest manifest;
    auto& font = manifest.entries.emplace_back();
    font.resource_id = ResourceId{id(500)};
    font.resource_kind = ResourceKind::kFont;
    font.resource_revision = font.decode_version = font.layout_version = 1;
    font.content_hash = "sha256:" + std::string(canvas::text::kRobotoSha256);
    font.metadata = {8,1,16,0,24,1};
    font.byte_length = bytes.size();
    const Request request{{1,40,30,{}},
        {{1,0,0,1}, 3, {font.resource_id,16,400,false,false,{0,0,0,1}}},
        {{0,0,1,1}, 27, {font.resource_id,26,400,false,false,{1,0,0,1}}}, "Theme layout"};
    assert(core.bindManifest(manifest, 1));
    auto& owner = core.qualificationRuntime();
    assert(core.controlFacade().setMultiSelectionPermission(Permission::kLocalSingleUser));
    assert(!Submit::create(owner, *owner.captureSemanticReadView(), request));
    assert(!owner.semanticObjectCount() && !owner.canonicalCommitOrdinal());
    assert(core.publishResource(font.resource_id.value, bytes) && core.ownerPump());
    const auto initial = owner.captureSemanticReadView();
    assert(initial);
    const auto first = Submit::create(owner, *initial, request);
    assert(first && first->generation.value() == 1 && Access::history(owner) == 1);
    const auto h1 = verifyLayout(owner, first->initial, request.initial);
    const auto current = owner.captureSemanticReadView();
    assert(current);
    const auto revision = owner.sceneRevision();
    Fault::fail(Access::scene(owner));
    assert(!Submit::select(owner, *current, first->alternate));
    Fault::clear(Access::scene(owner));
    assert(current->isCurrent() && owner.sceneRevision() == revision && Access::history(owner) == 1);
    assert(verifyLayout(owner, first->initial, request.initial) == h1);
    const auto second = Submit::select(owner, *current, first->alternate);
    assert(second && second->generation.value() == 2 && Access::history(owner) == 2);
    const auto h2 = verifyLayout(owner, first->alternate, request.alternate);
    assert(h2 > h1 + 24);
    canvas::runtime::DocumentSnapshotRequest save{2, 2, {8,1,16,1,24,2}, {}};
    const auto wire = core.captureDocumentSnapshot(save);
    assert(wire.status == canvas::runtime::DocumentSnapshotStatus::kCaptured);
    const auto decoded = SnapshotCodec::decode(wire.bytes, capability);
    assert(decoded.ok());
    const auto& snapshot = *decoded.snapshot;
    assert(snapshot.objects == owner.captureSemanticReadView()->allObjects());
    auto bad = snapshot;
    bad.design_state->scoped_identities.front().key.owner = id(999);
    assert(!SnapshotCodec::bindDigests(bad, capability));
    bad = snapshot;
    bad.design_state->ranges.front().end.scalar_offset--;
    assert(!SnapshotCodec::bindDigests(bad, capability));
    bad = snapshot;
    bad.manifest.entries.clear();
    assert(!SnapshotCodec::bindDigests(bad, capability));
    Core restored;
    assert(restored.openDocument(snapshot.document_id));
    SnapshotBootstrapper::CheckpointBinding checkpoint{snapshot.document_id, snapshot.document_revision,
        snapshot.recovery_frontier, snapshot.checkpoint_digest};
    using Outcome = canvas::runtime::DocumentRestoreStatus;
    auto& reopened = restored.qualificationRuntime();
    assert(restored.restoreSnapshotBeforeSurface(snapshot, checkpoint, 1) == Outcome::kInvalidSnapshot);
    assert(restored.bindManifest(manifest, 1));
    assert(restored.restoreSnapshotBeforeSurface(snapshot, checkpoint, 1) == Outcome::kInvalidSnapshot);
    assert(!reopened.semanticObjectCount() && !reopened.canonicalCommitOrdinal());
    assert(!restored.supplyThemeFontBeforeSurface(snapshot, 2, bytes));
    assert(!restored.supplyThemeFontBeforeSurface(snapshot, 1, {1,2,3}));
    assert(restored.supplyThemeFontBeforeSurface(snapshot, 1, bytes));
    assert(restored.restoreSnapshotBeforeSurface(snapshot, checkpoint, 1) == Outcome::kRestored);
    assert(restored.bindSurface(320,320));
    assert(verifyLayout(reopened, first->alternate, request.alternate) == h2);
    save.expectedSemanticGeneration = reopened.semanticGeneration().value();
    const auto again = restored.captureDocumentSnapshot(save);
    assert(again.status == canvas::runtime::DocumentSnapshotStatus::kCaptured && again.bytes == wire.bytes);
    assert(restored.controlFacade().setMultiSelectionPermission(Permission::kLocalSingleUser));
    assert(Submit::select(reopened, *reopened.captureSemanticReadView(), first->initial));
    assert(verifyLayout(reopened, first->initial, request.initial) == h1);
}
#endif
} // namespace

int main() {
    Sink sink;
    Core core;
    Runtime foreign;
    assert(core.open() && core.bindSurface(256, 256) && foreign.bindSurface(256, 256));
    auto& owner = core.qualificationRuntime();
    assert(core.setLocalOperationSink(&sink));
    const auto font = internal::managedFonts().front().entry.resource_id;
    const Request request{{1, 40, 30, {}},
        {{1, 0, 0, 1}, 0, {font, 16, 400, false, false, {0,0,0,1}}},
        {{0, 0, 1, 1}, 24, {font, 22, 500, false, false, {1,1,1,1}}}};
    const auto initial = owner.captureSemanticReadView();
    const auto revision = owner.sceneRevision();
    assert(initial && !Submit::create(owner, *initial, request) && !sink.prepared);
    assert(core.controlFacade().setMultiSelectionPermission(Permission::kLocalSingleUser));
    assert(!Submit::create(owner, *initial, request) && sink.prepared == 1);
    sink.accept = true;
    Fault::fail(Access::scene(owner));
    assert(!Submit::create(owner, *initial, request));
    Fault::clear(Access::scene(owner));
    assert(!Access::history(owner) && sink.prepared == 2);
    assert(!Submit::create(owner, *foreign.captureSemanticReadView(), request));
    auto missing = request;
    missing.alternate.style.font_resource_id = ResourceId{id(999)};
    assert(!Submit::create(owner, *initial, missing) && sink.prepared == 2);
    assert(initial->isCurrent() && !initial->designState() && !owner.semanticObjectCount() &&
           !owner.canonicalCommitOrdinal() && revision == owner.sceneRevision() && !sink.published);
    const auto first = Submit::create(owner, *initial, request);
    assert(first && first->generation.value() == 1 && first->stamp.ordinal.value() == 1 &&
           owner.sceneRevision() > revision && sink.published == 1);
    assert(Access::history(owner) == 1 && owner.operationOutcome().applied->operation_id == first->operation);
    verify(owner, first->initial, request.initial);
    const auto current = owner.captureSemanticReadView();
    assert(current && !Submit::select(owner, *initial, first->alternate));
    assert(!Submit::select(owner, *current, first->initial));
    assert(!Submit::select(owner, *current, id(555)));
    sink.accept = false;
    assert(!Submit::select(owner, *current, first->alternate));
    assert(current->isCurrent() && owner.canonicalCommitOrdinal() == 1 && sink.published == 1);
    assert(Access::history(owner) == 1 && owner.operationOutcome().applied->operation_id == first->operation);
    verify(owner, first->initial, request.initial);
    sink.accept = true;
    Fault::fail(Access::scene(owner));
    assert(!Submit::select(owner, *current, first->alternate));
    Fault::clear(Access::scene(owner));
    assert(current->isCurrent() && owner.canonicalCommitOrdinal() == 1 && sink.published == 1);
    assert(Access::history(owner) == 1 && owner.operationOutcome().applied->operation_id == first->operation);
    verify(owner, first->initial, request.initial);
    const auto second = Submit::select(owner, *current, first->alternate);
    assert(second && second->generation.value() == 2 && second->stamp.ordinal.value() == 2 &&
           first->operation != second->operation && sink.published == 2 && !current->isCurrent());
    assert(Access::history(owner) == 2 && owner.operationOutcome().applied->operation_id == second->operation);
    verify(owner, first->alternate, request.alternate);

    const auto view = owner.captureSemanticReadView();
    assert(view && view->designState());
    canvas::runtime::DocumentSnapshotRequest save{2, 2, {8, 1, 16, 1, 24, 2}, {}};
    auto stale = save;
    --stale.expectedSemanticGeneration;
    assert(core.captureDocumentSnapshot(stale).status == canvas::runtime::DocumentSnapshotStatus::kStale);
    const auto wire = core.captureDocumentSnapshot(save);
    assert(wire.status == canvas::runtime::DocumentSnapshotStatus::kCaptured);
    assert(!SnapshotCodec::decode(wire.bytes, SnapshotCapability::kAllWithFlowchartV1).ok());
    const auto decoded = SnapshotCodec::decode(wire.bytes, capability);
    assert(decoded.ok());
    const auto& snapshot = *decoded.snapshot;
    assert(snapshot.schema_version == 4 && snapshot.objects == view->allObjects() &&
           snapshot.design_state == *view->designState());
    auto invalid = snapshot;
    invalid.design_state->document_identities.pop_back();
    assert(!SnapshotCodec::bindDigests(invalid, capability));
    invalid = snapshot;
    invalid.design_state->document_identities.front().key.scope = internal::IdentityScope::kParagraph;
    assert(!SnapshotCodec::bindDigests(invalid, capability));
    invalid = snapshot;
    invalid.design_state->document_identities.front().origin.creation_operation.reset();
    assert(!SnapshotCodec::bindDigests(invalid, capability));
    invalid = snapshot;
    invalid.design_state->bindings.front().target.object_id = id(777);
    assert(!SnapshotCodec::bindDigests(invalid, capability));
    invalid = snapshot;
    invalid.schema_version = 3;
    assert(!SnapshotCodec::encode(invalid, capability).ok());
    invalid = snapshot;
    invalid.design_state->active_mode_id = first->initial;
    assert(!SnapshotCodec::encode(invalid, capability).ok());
    Core restored;
    assert(restored.openDocument(snapshot.document_id));
    auto& reopened = restored.qualificationRuntime();
    SnapshotBootstrapper::CheckpointBinding checkpoint{snapshot.document_id, snapshot.document_revision,
        snapshot.recovery_frontier, snapshot.checkpoint_digest};
    using Outcome = canvas::runtime::DocumentRestoreStatus;
    auto wrong = checkpoint;
    wrong.document = DocumentId{id(88)};
    assert(restored.restoreSnapshotBeforeSurface(snapshot, wrong, 1) == Outcome::kInvalidSnapshot);
    assert(restored.restoreSnapshotBeforeSurface(invalid, checkpoint, 1) == Outcome::kInvalidSnapshot);
    assert(!reopened.semanticObjectCount() && !reopened.canonicalCommitOrdinal());
    Fault::fail(Access::scene(reopened));
    assert(restored.restoreSnapshotBeforeSurface(snapshot, checkpoint, 1) == Outcome::kSceneFailed);
    Fault::clear(Access::scene(reopened));
    assert(!reopened.semanticObjectCount() && !restored.resources().documentBinding);
    assert(restored.restoreSnapshotBeforeSurface(snapshot, checkpoint, 1) == Outcome::kRestored);
    assert(restored.bindSurface(256, 256) && !Access::history(reopened));
    verify(reopened, first->alternate, request.alternate);
    assert(*reopened.captureSemanticReadView()->designState() == *snapshot.design_state);
    save.expectedSemanticGeneration = reopened.semanticGeneration().value();
    const auto again = restored.captureDocumentSnapshot(save);
    assert(again.status == canvas::runtime::DocumentSnapshotStatus::kCaptured && again.bytes == wire.bytes);
    assert(restored.controlFacade().setMultiSelectionPermission(Permission::kLocalSingleUser));
    const auto switched = Submit::select(reopened, *reopened.captureSemanticReadView(), first->initial);
    assert(switched && switched->operation != first->operation && switched->operation != second->operation);
    verify(reopened, first->initial, request.initial);
#ifdef W19_FONT_PATH
    layoutRoundTrip();
#endif
    std::cout << "Runtime creation, mode change, v4 reopen and audited values passed\n";
}
