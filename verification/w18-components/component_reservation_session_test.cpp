#include "../../runtime/semantic/src/component_profile.hpp"
#include "session.hpp"
#include "../../runtime/interaction/src/document_variable_theme_intent.hpp"
#include "../../runtime/interaction/src/document_variable_instance_colors_owner.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "../../runtime/semantic/src/object_store_mutator.hpp"
#include "../../runtime/interaction/src/first_component_intent.hpp"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
public:
    static auto& scene(interaction::CanvasEditingRuntime& owner) { return *owner.sceneCoordinator_; }
};
}
using namespace canvas;
namespace {
class RasterHost final : public sdk::SessionPlatform {
    runtime::RuntimeComposition* owner_ = nullptr;
public:
    sdk::Json open(runtime::RuntimeComposition& owner, const sdk::Json&) override {
        owner_ = &owner; return {{"ok", owner.bindSurface(256, 256)}};
    }
    bool resize(float w, float h, float) override { return owner_ && owner_->bindSurface(unsigned(w), unsigned(h)); }
    bool lose() override { return false; }
    sdk::Json frame(bool) override { return {{"ok", owner_ && owner_->ownerPump()}}; }
    bool shutdown() override { return true; }
    void release() noexcept override { owner_ = nullptr; }
    std::uint64_t nowNs() const noexcept override { return 1000000000; }
};
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void instanceThemeSession(bool detach) {
    using namespace interaction::internal;
    namespace vars = interaction::document_variables;
    unsigned notifications = 0;
    sdk::SessionCallbacks callbacks;
    callbacks.context = &notifications;
    callbacks.operation = +[](void* context, const std::uint8_t*, std::size_t) noexcept {
        ++*static_cast<unsigned*>(context);
    };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    require(send({{"command","open"},{"documentId",std::string(32,'7')},{"builtinFonts",false}}).value("ok",false), "open theme");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false), "theme permission");
    require(send({{"command","data"},{"action","attach"}}).value("ok",false), "theme attach");
    auto& owner = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    const semantic::ColorValue red{1,0,0,1}, blue{0,0,1,1}, green{0,1,0,1};
    FirstComponentRequest request;
    request.shape = semantic::ShapeContent{1,20,30,{}};
    request.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{red}}}};
    const auto receipt = FirstComponentSubmitter::submit(owner, request, &buildFirstComponentOperation);
    require(receipt && notifications == 1, "theme component receipt");
    const auto& ids = receipt->ids;
    const auto before = owner.captureSemanticReadView();
    require(before && before->isCurrent(), "component read");
    const auto read = [&](auto& runtime, const auto& view, auto expected, auto source) {
        const auto result = vars::readDirectInstanceFillColor(runtime, view, ids.instance, ids.source);
        const semantic::FillStyleValue fill = semantic::SolidFill{expected};
        require(result.value && result.value->color.fill == fill && result.value->color.source == source &&
            result.value->generation == view.generation(), "live direct color");
        const auto audit = runtime.withAuditedDesignDocument(view, [&](const auto& state, auto live, const auto&) {
            const auto& mapping = std::get<semantic::ComponentInstanceContentV1>(live.front().content).mappings.front();
            require(mapping.materialized_id == ids.materialized &&
                mapping.source == semantic::SourcePath{{ids.definition,ids.source}}, "receipt vs mapping");
            const auto& scene = ink_playground::InkPlaygroundHistoryTestAccess::scene(runtime).runtimeScene();
            const auto* child = scene.find(mapping.materialized_id);
            require(child && child->placement.parent_id == ids.instance && scene.generation() == view.generation() &&
                std::get<semantic::FillStyleValue>(child->properties.entries.front().value) == fill, "painted occurrence");
            require(std::get<semantic::FillStyleValue>(state.definitions.front().source_objects.front().properties.entries.front().value)
                == semantic::FillStyleValue{semantic::SolidFill{red}}, "authored definition changed");
            if (source == vars::Source::mode) {
                require(state.bindings.size() == 1 && state.bindings.front().target.instance_source == mapping.source &&
                    state.bindings.front().target.object_id == ids.instance && state.active_mode_id, "occurrence binding");
                const auto mode = std::ranges::find(state.modes, *state.active_mode_id, &semantic::ThemeModeV1::mode_id);
                require(mode != state.modes.end() && std::get<semantic::ColorValue>(mode->values.front().value) == expected,
                    "mode and projection disagree");
            }
            return true;
        });
        require(audit && *audit, "theme scope");
    };
    read(owner, *before, red, vars::Source::authored);
    const auto expectedPackets = detach ? 2U : 3U;
    if (detach) {
        require(FirstComponentSubmitter::edit(owner, *before, *receipt, ComponentEdit::detach).has_value(), "theme detach");
        const auto after = owner.captureSemanticReadView();
        require(after && !before->isCurrent() && !vars::readDirectInstanceFillColor(owner, *after, ids.instance, ids.source).value &&
            !ThemeSubmitter::bindInstance(owner, *after, *receipt, blue, green) && after->isCurrent() && notifications == 2,
            "detached mapping reused");
    } else {
        auto forged = *receipt;
        forged.ids.materialized = ids.source;
        require(!ThemeSubmitter::bindInstance(owner, *before, forged, blue, green) && before->isCurrent() &&
            notifications == 1 && owner.canonicalCommitOrdinal() == 1, "forged occurrence");
        const auto bound = ThemeSubmitter::bindInstance(owner, *before, *receipt, blue, green);
        require(bound && bound->generation.value() == 2 && !before->isCurrent() && notifications == 2, "theme binding");
        const auto current = owner.captureSemanticReadView();
        require(current && !vars::readDirectInstanceFillColor(owner, *before, ids.instance, ids.source).value &&
            !ThemeSubmitter::bindInstance(owner, *current, *receipt, red, green) &&
            !ThemeSubmitter::select(owner, *before, bound->alternate), "expired occurrence");
        read(owner, *current, blue, vars::Source::mode);
        const auto switched = ThemeSubmitter::select(owner, *current, bound->alternate);
        require(switched && switched->stamp.ordinal.value() == 3 && notifications == 3, "theme selection");
        read(owner, *owner.captureSemanticReadView(), green, vars::Source::mode);
        const auto saved = send({{"command","snapshot"},{"generation","3"},{"documentRevision","3"},
                                 {"recoveryFrontier",{8,1,16,1,24,3}}});
        require(saved.value("ok",false) && saved.at("throughCommit").at("ordinal") == "3", "theme checkpoint");
        const auto wire = std::vector<std::uint8_t>(session.bytes().begin(), session.bytes().end());
        const auto decoded = semantic::SnapshotCodec::decode(wire, semantic::SnapshotCapability::kCurrent);
        require(decoded.ok() && decoded.snapshot->schema_version == 4 &&
            !semantic::SnapshotCodec::decode(wire, semantic::SnapshotCapability::kAllWithFlowchartV1).ok(), "component v4");
        auto invalid = *decoded.snapshot;
        invalid.design_state->bindings.front().target.instance_source->front().source_object_id = ids.materialized;
        require(!semantic::SnapshotCodec::bindDigests(invalid, semantic::SnapshotCapability::kCurrent), "forged binding");
        invalid = *decoded.snapshot;
        invalid.design_state->document_identities.pop_back();
        require(!semantic::SnapshotCodec::bindDigests(invalid, semantic::SnapshotCapability::kCurrent), "missing theme identity");
        sdk::Session reopened(std::make_unique<RasterHost>(), callbacks);
        const sdk::Json open{{"command","open"},{"documentId",std::string(32,'7')},{"builtinFonts",false},{"restore",{
            {"documentRevision","3"},{"recoveryFrontier",{8,1,16,1,24,3}},
            {"checkpointDigest",saved.at("checkpointDigest")},{"resourceBinding","1"}}}};
        const auto reply = sdk::Json::parse(reopened.call(open.dump(),session.bytes()));
        if (!reply.value("ok",false)) std::cerr << reply.dump() << std::endl;
        require(reply.value("ok",false), "reopen occurrence");
        auto& fresh = runtime::RuntimePlatformAccess::core(*reopened.composition()).qualificationRuntime();
        const auto again = [&](const sdk::Json& request) { return sdk::Json::parse(reopened.call(request.dump())); };
        require(again({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false) &&
            again({{"command","data"},{"action","attach"}}).value("ok",false), "fresh session permission");
        const auto restored = fresh.captureSemanticReadView();
        require(restored && !fresh.canUndo() && !ThemeSubmitter::bindInstance(fresh, *restored, *receipt, red, green) &&
            !vars::readDirectInstanceFillColor(owner, *restored, ids.instance, ids.source).value, "foreign basis");
        read(fresh, *restored, green, vars::Source::mode);
        require(ThemeSubmitter::select(fresh, *restored, bound->initial).has_value() &&
            !restored->isCurrent() && notifications == 4, "switch reopened occurrence");
        read(fresh, *fresh.captureSemanticReadView(), blue, vars::Source::mode);
        const auto packet = again({{"command","data"},{"action","next"}}).at("value");
        require(again({{"command","data"},{"action","release"},{"packet",packet}}).value("ok",false), "release fresh theme");
        require(sdk::Json::parse(reopened.call(R"({"command":"close"})")).value("ok", false), "close reopened theme");
    }
    require(send({{"command","data"},{"action","status"}}).at("value").at("pending") == expectedPackets,
        "theme packets");
    for (unsigned i = 0; i < expectedPackets; ++i) {
        const auto packet = send({{"command","data"},{"action","next"}}).at("value");
        require(send({{"command","data"},{"action","release"},{"packet",packet}}).value("ok",false), "release theme");
    }
    require(send({{"command","close"}}).value("ok",false), "close theme");
}
class InspectRuntime final : public interaction::CanvasEditingRuntime {
public:
    void allowComponents() noexcept { multiSelectionPermissionAllowed_ = true; ++multiSelectionPermissionRevision_; }
    std::uint64_t objectOrdinal() const noexcept { return nextObjectIdentityOrdinal_; }
    std::uint64_t operationOrdinal() const noexcept { return nextHistoryOperationOrdinal_; }
};
struct Probe {
    sdk::Session* session;
    interaction::HistorySubmitPort* port;
    bool tryNested = false;
    bool built = false;
    bool audited = false;
    bool reserveRejected = false;
    bool closeRejected = false;
    bool replacementRejected = false;
};
void observe(void* context, unsigned phase, std::size_t) noexcept {
    auto& p = *static_cast<Probe*>(context);
    if (phase == 138U) {
        p.built = true;
        if (p.tryNested) {
            p.reserveRejected = !p.port->reserveDesignCompensationId();
            try {
                const auto reply = sdk::Json::parse(p.session->call(R"({"command":"close"})"));
                p.closeRejected = !reply.value("ok", false) && reply.value("code", std::string{}) == "BUSY";
                p.replacementRejected = !p.session->composition()->setLocalOperationCallback(nullptr, nullptr);
            } catch (...) { }
        }
    }
    if (phase == 139U) p.audited = true;
}
}

int main() try {
    instanceThemeSession(true);
    instanceThemeSession(false);
    using namespace interaction::internal;
    {
        // Only permission is injected; counters and reservation belong to the
        // real Runtime, with no fabricated History or accepted operation.
        InspectRuntime owner;
        require(owner.setInitialOperationNamespace(foundation::ObjectId::fromUint64(921)), "runtime namespace");
        semantic::ResourceManifest manifest;
        owner.bindResourceManifest(&manifest);
        require(owner.bindSurface(256, 256), "runtime surface");
        owner.allowComponents();
        auto& port = static_cast<interaction::HistorySubmitPort&>(owner);
        FirstComponentRequest request;
        request.shape = semantic::ShapeContent{1, 20, 30, {}};
        request.properties.entries = {{3, semantic::PropertyValue{0.5F}}};
        const auto objects = owner.objectOrdinal();
        const auto operations = owner.operationOrdinal();
        auto token = port.reserveDesignCompensationId();
        require(token && !token->id().isZero(), "runtime reservation");
        const auto id = token->id();
        require(!FirstComponentSubmitter::submit(owner, request, &buildFirstComponentOperation) &&
            owner.objectOrdinal() == objects && owner.operationOrdinal() == operations && token->id() == id,
            "reserved runtime counters");
        token.reset();
        struct CounterProbe { bool built = false; bool audited = false; } probe;
        semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
            auto& value = *static_cast<CounterProbe*>(context);
            if (phase == 138U) value.built = true;
            if (phase == 139U) value.audited = true;
        }, &probe);
        const auto control = FirstComponentSubmitter::submit(owner, request, &buildFirstComponentOperation);
        semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
        require(!control && probe.built && probe.audited && owner.objectOrdinal() == objects &&
            owner.operationOrdinal() == operations && owner.canonicalCommitOrdinal() == 0 &&
            owner.semanticGeneration().value() == 0 && !owner.canUndo() && !owner.canRedo(), "runtime control counters");
        auto retry = port.reserveDesignCompensationId();
        require(retry && retry->id() == id, "runtime identity preserved");
    }
    unsigned notifications = 0;
    sdk::SessionCallbacks callbacks;
    callbacks.context = &notifications;
    callbacks.operation = +[](void* context, const std::uint8_t*, std::size_t) noexcept {
        ++*static_cast<unsigned*>(context);
    };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    require(send({{"command", "open"}, {"documentId", std::string(32, '4')}, {"builtinFonts", false}}).value("ok", false), "open");

    require(send({{"command", "multi"}, {"action", "permission"}, {"mode", 1}}).value("ok", false), "permission");
    auto* const owner = session.composition();
    auto& runtime = runtime::RuntimePlatformAccess::core(*owner).qualificationRuntime();
    auto& port = static_cast<interaction::HistorySubmitPort&>(runtime);
    FirstComponentRequest request;
    request.shape = semantic::ShapeContent{1, 20, 30, {}};
    request.properties.entries = {{3, semantic::PropertyValue{0.5F}}};
    const auto before = runtime.captureSemanticReadView();
    const auto scene = runtime.qualificationSceneGeneration();
    require(before && before->size() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        runtime.semanticGeneration().value() == 0 && !runtime.canUndo() && !runtime.canRedo(), "initial state");
    const auto unchanged = [&] {
        const auto data = send({{"command", "data"}, {"action", "status"}}).at("value");
        return session.composition() == owner && runtime.ownsSemanticReadView(*before) &&
            runtime.qualificationSceneGeneration() == scene && runtime.canonicalCommitOrdinal() == 0 &&
            runtime.semanticGeneration().value() == 0 && !runtime.canUndo() && !runtime.canRedo() &&
            notifications == 0 && data.at("pending") == 0 && data.at("pendingBytes") == 0;
    };
    // A real owner token supplies the same operation-ID namespace used by the
    // component candidate; no accepted History record is fabricated here.
    auto token = port.reserveDesignCompensationId();
    require(token && !token->id().isZero(), "baseline compensation reservation");
    const auto id = token->id();
    Probe held{&session, &port};
    semantic::internal::setIntentPrepareTestObserver(observe, &held);
    const auto blocked = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!blocked && !held.built && !held.audited && token->id() == id &&
        !port.reserveDesignCompensationId() && port.acceptedOperations() &&
        !port.acceptedOperations()->find(id) && unchanged(), "component must not displace token");
    token.reset();

    // The matching request must reach both preparation checkpoints once the
    // reservation is released. Probe competing reserve and Session lifetime.
    Probe active{&session, &port, true};
    semantic::internal::setIntentPrepareTestObserver(observe, &active);
    const auto prepared = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!prepared && active.built && active.audited && active.reserveRejected &&
        active.closeRejected && active.replacementRejected && unchanged(), "component preparation guards");
    auto retry = port.reserveDesignCompensationId();
    require(retry && retry->id() == id && port.acceptedOperations() &&
        !port.acceptedOperations()->find(id) && unchanged(), "operation identity consumed or reservation leaked");
    retry.reset();

    require(send({{"command", "data"}, {"action", "attach"}}).value("ok", false), "attach");
    struct Fault {
        interaction::CanvasEditingRuntime* owner;
        unsigned phase;
        bool lost;
    } fault{&runtime, 0, false};
    for (unsigned phase : {130U, 131U, 136U, 132U, 133U, 134U}) {
        fault.phase = phase;
        fault.lost = false;
        const auto revision = runtime.sceneRevision();
        semantic::internal::setIntentPrepareTestObserver(+[](void* value, unsigned current, std::size_t) noexcept {
            auto& f = *static_cast<Fault*>(value);
            if (current == f.phase) f.lost = f.owner->loseSurface();
        }, &fault);
        auto rejected = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
        semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
        require(!rejected && fault.lost && runtime.sceneRevision() == revision && !runtime.canUndo() &&
            !runtime.canRedo() && runtime.canonicalCommitOrdinal() == 0 && runtime.semanticGeneration().value() == 0 &&
            runtime.snapshotObjects().empty() && !port.acceptedOperations()->find(id) && notifications == 0 &&
            send({{"command","data"},{"action","status"}}).at("value").at("pending") == 0, "partial component publication");
        require(runtime.rebindSurface(), "rebind component surface");
        auto retained = port.reserveDesignCompensationId();
        require(retained && retained->id() == id, "cancel consumed operation identity");
    }
    const auto receipt = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    require(receipt && receipt->ids.operation == id && receipt->generation.value() == 1 &&
        receipt->stamp.ordinal.value() == 1 && receipt->stamp.runtime_epoch.value() &&
        port.acceptedOperations()->find(id) && runtime.canUndo() && !runtime.canRedo() &&
        runtime.qualificationSceneGeneration() != scene && !before->isCurrent(), "real component commit");
    const auto data = send({{"command", "data"}, {"action", "status"}}).at("value");
    require(data.at("pending") == 1 && notifications == 1, "original callback or queue lost");
    const auto packet = send({{"command", "data"}, {"action", "next"}}).at("value");
    require(send({{"command", "data"}, {"action", "release"}, {"packet", packet}}).value("ok", false), "release packet");
    require(runtime.loseSurface() && runtime.rebindSurface() && runtime.presentCanonicalFrame(100, 0, false),
        "recover linked component");
    const auto edit = [&](ComponentEdit action, float opacity = 0.0F) {
        const auto basis = runtime.captureSemanticReadView();
        return basis && FirstComponentSubmitter::edit(runtime, *basis, *receipt, action, opacity).has_value();
    };
    const auto inspect = [&](float opacity, bool overridden) {
        const auto view = runtime.captureSemanticReadView();
        require(view && view->designState() && view->size() == 1, "linked view");
        const auto* live = view->find(receipt->ids.instance);
        require(live && std::get<semantic::ComponentInstanceContentV1>(live->content).overrides.size() ==
            static_cast<std::size_t>(overridden), "override presence");
        const auto child = semantic::internal::componentOccurrence(*view->designState(), *live, *view->manifest());
        require(child && child->id == receipt->ids.materialized &&
            std::get<float>(child->properties.entries.at(0).value) == opacity, "resolved opacity");
    };
    const auto stale = runtime.captureSemanticReadView();
    auto wrong = *receipt;
    wrong.ids.materialized = wrong.ids.source;
    require(stale && !FirstComponentSubmitter::edit(runtime, *stale, wrong, ComponentEdit::detach) &&
        !edit(ComponentEdit::sourceOpacity, 1.5F) && stale->isCurrent() && notifications == 1, "bad edit credentials");
    inspect(.5F, false);
    require(edit(ComponentEdit::setOpacity, .5F), "equal SET");
    require(!FirstComponentSubmitter::edit(runtime, *stale, *receipt, ComponentEdit::detach), "stale detach");
    require(edit(ComponentEdit::sourceOpacity, .25F), "source change behind override");
    inspect(.5F, true);
    require(!runtime.canUndo() && !runtime.undo() && !runtime.canRedo() && notifications == 3,
        "unsupported inverse accepted");
    require(edit(ComponentEdit::clearOpacity), "override clear");
    inspect(.25F, false);
    require(edit(ComponentEdit::sourceOpacity, .75F), "linked update");
    inspect(.75F, false);
    require(edit(ComponentEdit::setOpacity, .375F), "new override after clear");
    inspect(.375F, true);
    const auto linked = send({{"command","snapshot"},{"generation","6"},{"documentRevision","7"},
                              {"recoveryFrontier",{8,1,16,1,24,7}}});
    require(linked.value("ok", false), "save with override");
    sdk::Session linkedOwner(std::make_unique<RasterHost>(), callbacks);
    const sdk::Json reopenLinked{{"command", "open"}, {"documentId", std::string(32, '4')}, {"restore", {
        {"documentRevision", "7"}, {"recoveryFrontier", {8,1,16,1,24,7}},
        {"checkpointDigest", linked.at("checkpointDigest")}, {"resourceBinding", "1"}}}};
    require(sdk::Json::parse(linkedOwner.call(reopenLinked.dump(), session.bytes())).value("ok", false), "reopen override");
    auto& editor = canvas::runtime::RuntimePlatformAccess::core(*linkedOwner.composition()).qualificationRuntime();
    const auto restoredView = editor.captureSemanticReadView();
    require(restoredView && restoredView->designState() && editor.snapshotObjects() == runtime.snapshotObjects() &&
        !editor.canUndo() && !FirstComponentSubmitter::edit(runtime, *restoredView, *receipt, ComponentEdit::detach) &&
        !FirstComponentSubmitter::edit(editor, *restoredView, *receipt, ComponentEdit::detach), "foreign basis accepted");
    require(sdk::Json::parse(linkedOwner.call(R"({"command":"close"})")).value("ok", false), "close restored override");
    const auto liveBasis = runtime.captureSemanticReadView();
    const auto acceptedCount = runtime.canonicalCommitOrdinal();
    const auto revision = runtime.sceneRevision();
    const auto pending = send({{"command", "data"}, {"action", "status"}}).at("value");
    auto reserved = port.reserveDesignCompensationId();
    require(reserved && liveBasis && !edit(ComponentEdit::detach) && liveBasis->isCurrent() &&
        !port.acceptedOperations()->find(reserved->id()) && notifications == acceptedCount &&
        runtime.canonicalCommitOrdinal() == acceptedCount && runtime.sceneRevision() == revision &&
        pending == send({{"command", "data"}, {"action", "status"}}).at("value"), "detach displaced reservation");
    const auto detachId = reserved->id();
    reserved.reset();
    require(edit(ComponentEdit::detach) && port.acceptedOperations()->find(detachId), "detach");
    const auto finalView = runtime.captureSemanticReadView();
    const auto* group = finalView ? finalView->find(receipt->ids.instance) : nullptr;
    const auto* child = finalView ? finalView->find(receipt->ids.materialized) : nullptr;
    require(group && group->kind == semantic::ObjectKind::kGroup && child &&
        child->placement.parent_id == group->id && std::get<float>(child->properties.entries.at(0).value) == .375F &&
        !edit(ComponentEdit::detach) && notifications == 7 && runtime.canonicalCommitOrdinal() == 7,
        "detach lost identity, appearance or notification");
    // The read view expires on surface loss. Keep an owned pre-recovery image.
    require(finalView->designState(), "missing detached design");
    const auto detachedDesign = *finalView->designState();
    const auto detachedObjects = runtime.snapshotObjects();
    for (unsigned n = 0; n < 6; ++n) {
        const auto next = send({{"command", "data"}, {"action", "next"}}).at("value");
        require(send({{"command", "data"}, {"action", "release"}, {"packet", next}}).value("ok", false), "release edit");
    }
    require(runtime.loseSurface() && !finalView->isCurrent() && !finalView->designState(),
        "detached view survived surface loss");
    require(runtime.rebindSurface() && runtime.presentCanonicalFrame(101, 0, false),
        "recover detached component");
    const auto recovered = runtime.captureSemanticReadView();
    require(recovered && recovered->designState() && *recovered->designState() == detachedDesign &&
        runtime.snapshotObjects() == detachedObjects, "surface recovery changed detached component");
    const auto saved = send({{"command","snapshot"},{"generation","7"},{"documentRevision","7"},
                             {"recoveryFrontier",{8,1,16,1,24,7}}});
    require(saved.value("ok", false), "save detached");
    sdk::Session reopened(std::make_unique<RasterHost>(), callbacks);
    const sdk::Json open{{"command", "open"}, {"documentId", std::string(32, '4')}, {"restore", {
        {"documentRevision", "7"}, {"recoveryFrontier", {8,1,16,1,24,7}},
        {"checkpointDigest", saved.at("checkpointDigest")}, {"resourceBinding", "1"}}}};
    require(sdk::Json::parse(reopened.call(open.dump(), session.bytes())).value("ok", false), "reopen detached");
    auto& fresh = canvas::runtime::RuntimePlatformAccess::core(*reopened.composition()).qualificationRuntime();
    const auto restored = fresh.captureSemanticReadView();
    require(restored && restored->designState() && *restored->designState() == detachedDesign &&
        fresh.snapshotObjects() == detachedObjects && runtime.snapshotObjects() == detachedObjects &&
        notifications == 7 && !fresh.canUndo() &&
        !FirstComponentSubmitter::edit(fresh, *restored, *receipt, ComponentEdit::detach), "fresh detached authority");
    require(sdk::Json::parse(reopened.call(R"({"command":"close"})")).value("ok", false), "close detached");
    require(send({{"command", "close"}}).value("ok", false), "close after release");
    return 0;
} catch (const std::exception& error) {
    std::cerr << "component reservation session: " << error.what() << '\n';
    return 1;
}
