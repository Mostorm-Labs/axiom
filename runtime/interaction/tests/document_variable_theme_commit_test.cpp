#include "../src/document_variable_theme_intent.hpp"
#include "../src/document_variable_object_values.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "canvas/semantic/snapshot.hpp"
#include <cassert>
#include <iostream>

#ifdef NDEBUG
#error Active assertions required
#endif

namespace {
using namespace canvas::semantic;
using Runtime = canvas::interaction::CanvasEditingRuntime;
using Submit = canvas::interaction::internal::ThemeSubmitter;
using Values = canvas::interaction::internal::ThemeValues;
using Request = canvas::interaction::internal::ThemeRequest;
constexpr auto capability = SnapshotCapability::kAllWithDesignStateV1;
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }

void verify(const Runtime& owner, ObjectId mode, const Values& expected) {
    auto view = owner.captureSemanticReadView();
    assert(view);
    const auto checked = owner.withAuditedDesignDocument(*view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> live, const ResourceManifest&) {
        assert(state.active_mode_id == mode && live.size() == 1);
        const auto result = canvas::interaction::document_variables::calculateObjectColors(state, live.front());
        assert(result.object);
        const auto& fill = std::get<FillStyleValue>(result.object->properties.entries.at(0).value);
        assert(std::get<SolidFill>(fill).color == expected.fill);
        const auto selected = std::ranges::find(state.modes, mode, &ThemeModeV1::mode_id);
        assert(selected != state.modes.end() && selected->values.size() == 3);
        for (const auto& value : selected->values) {
            if (auto spacing = std::get_if<double>(&value.value)) assert(*spacing == expected.spacing);
            if (auto style = std::get_if<TextStyle>(&value.value)) assert(*style == expected.style);
        }
        return true;
    });
    assert(checked && *checked);
}

struct Sink final : canvas::interaction::LocalOperationSink {
    bool accept = false;
    unsigned published = 0;
    bool preparePublication(std::span<const Operation>) noexcept override { return accept; }
    void abortPreparedPublication() noexcept override {}
    void applied(const Operation&, const CanonicalCommitRecord&) noexcept override { ++published; }
    canvas::interaction::AxisOperationStatus status(const OperationId&, const CanonicalCommitStamp&) const noexcept override { return {}; }
};
} // namespace

int main() {
    Sink sink;
    Runtime owner, foreign;
    assert(owner.setInitialOperationNamespace(id(400)));
    assert(owner.bindSurface(256, 256) && foreign.bindSurface(256, 256));
    owner.setLocalOperationSink(&sink);
    const auto font = internal::managedFonts().front().entry.resource_id;
    const Request request{{1, 40, 30, {}},
        {{1, 0, 0, 1}, 0, {font, 16, 400, false, false, {0,0,0,1}}},
        {{0, 0, 1, 1}, 24, {font, 22, 500, false, false, {1,1,1,1}}}};
    const auto initial = owner.captureSemanticReadView();
    const auto revision = owner.sceneRevision();
    assert(initial && !Submit::create(owner, *initial, request));
    sink.accept = true;
    assert(!Submit::create(owner, *foreign.captureSemanticReadView(), request));
    auto missing = request;
    missing.alternate.style.font_resource_id = ResourceId{id(999)};
    assert(!Submit::create(owner, *initial, missing));
    assert(initial->isCurrent() && !initial->designState() && !owner.semanticObjectCount() &&
           !owner.canonicalCommitOrdinal() && revision == owner.sceneRevision() && !sink.published);
    const auto first = Submit::create(owner, *initial, request);
    assert(first && first->generation.value() == 1 && first->stamp.ordinal.value() == 1 &&
           owner.sceneRevision() > revision && sink.published == 1);
    verify(owner, first->initial, request.initial);
    const auto current = owner.captureSemanticReadView();
    assert(current && !Submit::select(owner, *initial, first->alternate));
    assert(!Submit::select(owner, *current, first->initial));
    assert(!Submit::select(owner, *current, id(555)));
    sink.accept = false;
    assert(!Submit::select(owner, *current, first->alternate));
    assert(current->isCurrent() && owner.canonicalCommitOrdinal() == 1 && sink.published == 1);
    verify(owner, first->initial, request.initial);
    sink.accept = true;
    const auto second = Submit::select(owner, *current, first->alternate);
    assert(second && second->generation.value() == 2 && second->stamp.ordinal.value() == 2 &&
           first->operation != second->operation && sink.published == 2 && !current->isCurrent());
    verify(owner, first->alternate, request.alternate);

    const auto view = owner.captureSemanticReadView();
    assert(view && view->designState());
    SemanticSnapshot snapshot;
    snapshot.schema_version = 4;
    snapshot.document_id = owner.documentId();
    snapshot.document_revision = owner.canonicalCommitOrdinal();
    snapshot.recovery_frontier = {8, 1, 16, 1, 24, 2};
    snapshot.digest_algorithm = 1;
    snapshot.objects = view->allObjects();
    snapshot.design_state = *view->designState();
    snapshot.manifest = *view->manifest();
    snapshot.manifest_present = true;
    snapshot.background = owner.documentBackground();
    assert(view->isCurrent() && SnapshotCodec::populateRequirements(snapshot));
    assert(SnapshotCodec::bindDigests(snapshot, capability));
    const auto wire = SnapshotCodec::encode(snapshot, capability);
    assert(wire.ok() && !SnapshotCodec::decode(wire.bytes, SnapshotCapability::kAllWithFlowchartV1).ok());
    const auto decoded = SnapshotCodec::decode(wire.bytes, capability);
    assert(decoded.ok() && *decoded.snapshot == snapshot);
    auto invalid = snapshot;
    invalid.design_state->document_identities.pop_back();
    assert(!SnapshotCodec::bindDigests(invalid, capability));
    invalid = snapshot;
    invalid.schema_version = 3;
    assert(!SnapshotCodec::encode(invalid, capability).ok());
    invalid = snapshot;
    invalid.design_state->active_mode_id = first->initial;
    assert(!SnapshotCodec::encode(invalid, capability).ok());
    ResourceManifest manifest;
    Runtime reopened;
    assert(reopened.setInitialOperationNamespace(id(401)));
    reopened.bindResourceManifest(&manifest);
    SnapshotBootstrapper::CheckpointBinding checkpoint{snapshot.document_id, snapshot.document_revision,
        snapshot.recovery_frontier, snapshot.checkpoint_digest};
    using Outcome = canvas::interaction::SnapshotRestoreOutcome;
    assert(reopened.restoreSnapshotBeforeSurface(invalid, checkpoint, manifest) == Outcome::kInvalid);
    assert(!reopened.semanticObjectCount() && !reopened.canonicalCommitOrdinal());
    assert(reopened.restoreSnapshotBeforeSurface(*decoded.snapshot, checkpoint, manifest) == Outcome::kRestored);
    assert(reopened.bindSurface(256, 256));
    verify(reopened, first->alternate, request.alternate);
    assert(*reopened.captureSemanticReadView()->designState() == *snapshot.design_state);
    std::cout << "Runtime creation, mode change, v4 reopen and audited values passed\n";
}
