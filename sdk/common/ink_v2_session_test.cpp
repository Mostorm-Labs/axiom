#include "../../runtime/interaction/src/document_variable_instance_colors_owner.hpp"
#include "session.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "../../runtime/semantic/src/object_store_mutator.hpp"
#include "../../runtime/interaction/src/first_component_intent.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <iostream>
#include <fstream>

using namespace canvas;
namespace {
// This host provides a real shared Runtime raster surface. It does not own
// editing or document state and is not a renderer/pressure test double.
class RasterHost final : public sdk::SessionPlatform {
    runtime::RuntimeComposition* owner_=nullptr;
public:
    sdk::Json open(runtime::RuntimeComposition& owner,const sdk::Json&) override {
        owner_=&owner;return {{"ok",owner.bindSurface(256,256)}};
    }
    bool resize(float w,float h,float) override{return owner_&&owner_->bindSurface(unsigned(w),unsigned(h));}
    bool lose() override{return false;}
    sdk::Json frame(bool) override{return {{"ok",owner_&&owner_->ownerPump()}};}
    bool shutdown() override{return true;}
    void release() noexcept override{owner_=nullptr;}
    std::uint64_t nowNs()const noexcept override{return 1'000'000'000;}
};
void require(bool v,const char* m){if(!v)throw std::runtime_error(m);}
// An accepted empty Frame has a hit region, but no drawable bounds or ink.
// Select it only in the authoring Session. A checkpoint has no History.
void checkFrameProjection(sdk::Session& session, semantic::ObjectId id) {
    auto& owner = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    const auto generation = owner.semanticGeneration().value();
    const auto ordinal = owner.canonicalCommitOrdinal();
    const auto objects = owner.snapshotObjects();
    const bool undo = owner.canUndo(), redo = owner.canRedo();
    const auto camera = owner.viewportGesture();
    if (!id.isZero()) require(owner.setSelectionMode(true) &&
            owner.selectAtViewPoint(camera.translationX + 50 * camera.scale, camera.translationY + 15 * camera.scale) &&
            owner.selectedPrimaryObject() == id, "live Frame scene hit");
    const auto image = [&](sdk::Json options, int width, int height, std::array<std::uint8_t, 4> pixel) {
        options["generation"] = std::to_string(generation);
        const sdk::Json request{{"command","exportImage"},{"options",options}};
        const auto result = sdk::Json::parse(session.call(request.dump()));
        if (!result.at("ok").get<bool>()) throw std::runtime_error("Frame export failed " + result.dump());
        require(result.at("value").at("width") == width &&
                result.at("value").at("height") == height &&
                result.at("value").at("generation") == std::to_string(generation), "Frame export region");
        runtime::MemoryResourceProvider resources;
        const semantic::ResourceId key{foundation::ObjectId::fromUint64(1)};
        resources.publish(key.value, {session.bytes().begin(), session.bytes().end()});
        render::ImageResourceResolver decoder(resources);
        const auto decoded = decoder.resolve(key);
        require(decoded && decoded->state == render::ImageResourceState::kReady &&
                decoded->width == width && decoded->height == height &&
                decoded->rgba.size() == std::size_t(width * height * 4), "Frame PNG decode");
        for (std::size_t i = 0; i < decoded->rgba.size(); ++i)
            require(decoded->rgba[i] == pixel[i % 4], "Frame or selection contributed export ink");
    };
    for (const auto& [width, code] : {std::pair{0, "INVALID_ARGUMENT"}, std::pair{8193, "EXPORT_TOO_LARGE"}}) {
        const sdk::Json invalid{{"command","exportImage"},{"options",{{"bounds",{0,0,width,1}},{"padding",0}}}};
        const auto result = sdk::Json::parse(session.call(invalid.dump()));
        if (result.value("code", "") != code) throw std::runtime_error("unexpected export rejection " + result.dump());
        require(session.bytes().empty(), "rejected export leaked bytes");
    }
    image({{"format","png"},{"background","transparent"},{"padding",0},{"scale",1}}, 256, 256, {0,0,0,0});
    image({{"format","png"},{"background",{1,0,1,1}},{"bounds",{-4,-4,104,34}},{"padding",0},{"scale",2}},
          216, 76, {255,0,255,255});
    require(owner.selectedPrimaryObject() == id && (id.isZero() || owner.setSelectionMode(false)) &&
            owner.semanticGeneration().value() == generation && owner.canonicalCommitOrdinal() == ordinal &&
            owner.snapshotObjects() == objects && owner.canUndo() == undo && owner.canRedo() == redo,
            "export changed Frame state");
}
void frameTransactionSession(bool limited) {
    using namespace semantic;
    struct Trace {
        sdk::Session* session = nullptr;
        interaction::CanvasEditingRuntime* editor = nullptr;
        std::vector<Operation> events;
        std::vector<unsigned> stages;
        bool coherent = true;
        std::uint64_t sceneBasis = 0;
        unsigned loseAt = 0;
        bool lost = false;
    } trace;
    trace.stages.reserve(64);
    sdk::SessionCallbacks callbacks;
    callbacks.context = &trace;
    callbacks.operation = +[](void* ctx, const std::uint8_t* data, std::size_t size) noexcept {
        auto& t = *static_cast<Trace*>(ctx);
        try {
            const auto decoded = SemanticCodec::decodeProtobufOperation({data, data + size});
            if (!decoded.ok()) { t.coherent = false; return; }
            t.events.push_back(decoded.operation);
            const auto n = t.events.size();
            auto& port = static_cast<interaction::HistorySubmitPort&>(*t.editor);
            const auto accepted = port.acceptedOperations()->find(decoded.operation.id);
            t.coherent = t.coherent && accepted && accepted->canonical_operation.payload == decoded.operation.payload &&
                t.editor->canonicalCommitOrdinal() == n && t.editor->semanticGeneration().value() == n &&
                t.editor->semanticObjectCount() == n % 2 && t.editor->sceneRevision() > t.sceneBasis &&
                sdk::Json::parse(t.session->call(R"({"command":"data","action":"next"})")).value("code", "") == "BUSY" &&
                sdk::Json::parse(t.session->call(R"({"command":"close"})")).value("code", "") == "BUSY" &&
                t.editor->exportImage({}).status == runtime::ImageExportStatus::kBusy &&
                !t.editor->undo() && !t.editor->redo();
        } catch (...) { t.coherent = false; }
    };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    trace.session = &session;
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    const std::string document(32, '7');
    require(send({{"command","open"},{"documentId",document}}).at("ok"), "frame transaction open");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).at("ok"), "frame permission");
    require(send({{"command","data"},{"action","attach"},{"capacity",limited ? 1 : 3}}).at("ok"), "frame data attach");
    auto& editor = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    trace.editor = &editor;
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 100};
    frame.height = {DesignSizing::kFixed, 30};
    frame.main_align = frame.cross_align = DesignAlign::kStart;
    semantic::internal::setIntentPrepareTestObserver(+[](void* ctx, unsigned phase, std::size_t) noexcept {
        auto& t = *static_cast<Trace*>(ctx);
        if (phase == 134 || phase == 137) t.sceneBasis = t.editor->sceneRevision();
        if (phase == t.loseAt) t.lost = t.editor->loseSurface();
        if (phase >= 130 && phase <= 144 && t.stages.size() < t.stages.capacity()) t.stages.push_back(phase);
    }, &trace);
    std::uint64_t frameId = 100;
    auto& port = static_cast<interaction::HistorySubmitPort&>(editor);
    const auto recover = [&] {
        require(editor.rebindSurface() && editor.presentCanonicalFrame(++frameId, 0, false), "recover Frame projection");
        require(!trace.stages.empty() && trace.stages.back() == 135, "missing owner recovery");
    };
    const auto cancel = [&](unsigned phase, unsigned committed) {
        const auto before = send({{"command","data"},{"action","status"}}).at("value");
        const auto revision = editor.sceneRevision();
        const auto image = editor.snapshotObjects();
        const auto view = editor.captureSemanticReadView();
        require(view && view->designState(), "missing Frame basis");
        const auto root = *view->designState();
        auto token = port.reserveDesignCompensationId();
        require(token != nullptr, "reserve compensation ID");
        const auto id = token->id();
        token.reset();
        trace.loseAt = phase;
        trace.lost = false;
        const bool accepted = committed == 1 ? editor.undo() : editor.redo();
        trace.loseAt = 0;
        require(!accepted && trace.lost && trace.stages.back() == phase && !view->isCurrent() &&
            editor.sceneRevision() == revision && editor.snapshotObjects() == image &&
            editor.canonicalCommitOrdinal() == committed && editor.semanticGeneration().value() == committed &&
            trace.events.size() == committed && !port.acceptedOperations()->find(id) &&
            send({{"command","data"},{"action","status"}}).at("value") == before, "partial compensation");
        recover();
        const auto after = editor.captureSemanticReadView();
        auto retry = port.reserveDesignCompensationId();
        require(after && after->designState() && *after->designState() == root && retry && retry->id() == id &&
            editor.canUndo() == (committed == 1) && editor.canRedo() == (committed == 2), "failed compensation consumed state");
        return id;
    };
    const auto release = [&](unsigned n) {
        const auto packet = send({{"command","data"},{"action","next"}}).at("value");
        const auto encoded = SemanticCodec::encodeProtobufOperation(trace.events.at(n-1));
        require(encoded.ok() && std::equal(encoded.bytes.begin(), encoded.bytes.end(),
            session.bytes().begin(), session.bytes().end()), "Frame packet mismatch");
        require(packet.at("commit").at("ordinal") == std::to_string(n) &&
            packet.at("beforeGeneration") == std::to_string(n-1) && packet.at("afterGeneration") == std::to_string(n),
            "Frame packet order");
        require(send({{"command","data"},{"action","release"},{"packet",packet}}).at("ok"), "Frame packet release");
    };
    const auto backpressure = [&](unsigned n) {
        if (!limited) return;
        const auto before = send({{"command","data"},{"action","status"}}).at("value");
        const auto revision = editor.sceneRevision();
        const auto view = editor.captureSemanticReadView();
        auto reserved = port.reserveDesignCompensationId();
        require(reserved != nullptr, "backpressure reservation");
        const auto id = reserved->id();
        reserved.reset();
        const bool applied = n == 1 ? editor.undo() : editor.redo();
        require(!applied && view && view->isCurrent() && editor.sceneRevision() == revision &&
            !port.acceptedOperations()->find(id) && editor.canonicalCommitOrdinal() == n &&
            editor.canUndo() == (n == 1) && editor.canRedo() == (n == 2) &&
            trace.events.size() == n && send({{"command","data"},{"action","status"}}).at("value") == before,
            "queue rejection changed Frame state");
        auto retry = port.reserveDesignCompensationId();
        require(retry && retry->id() == id, "queue rejection consumed ID");
        retry.reset();
        release(n);
    };
    if (limited) {
        auto initial = port.reserveDesignCompensationId();
        require(initial != nullptr, "initial Frame ID");
        const auto firstId = initial->id();
        initial.reset();
        const auto queue = send({{"command","data"},{"action","status"}}).at("value");
        const auto scene = editor.sceneRevision();
        for (const auto width : {-1.0, 1000001.0, std::numeric_limits<double>::quiet_NaN()}) {
            auto invalid = frame;
            invalid.width = {DesignSizing::kFixed, width};
            require(!editor.createEmptyFrame(invalid, OrderKey({1}), {}) &&
                    !editor.semanticObjectCount() && !editor.semanticGeneration().value() &&
                    !editor.canonicalCommitOrdinal() && !editor.canUndo() && !editor.canRedo() &&
                    trace.events.empty() && editor.sceneRevision() == scene && !port.acceptedOperations()->find(firstId) &&
                    send({{"command","data"},{"action","status"}}).at("value") == queue,
                    "invalid Frame changed owner or publication queue");
        }
        for (unsigned phase : {130U,131U,136U,132U,133U,134U}) {
            trace.loseAt = phase;
            trace.lost = false;
            const auto revision = editor.sceneRevision();
            require(!editor.createEmptyFrame(frame, OrderKey({1}), {}) && trace.lost &&
                editor.sceneRevision() == revision && !editor.canonicalCommitOrdinal() &&
                !editor.semanticObjectCount() && !editor.canUndo() && !editor.canRedo() && trace.events.empty(),
                "partial forward publication");
            require(!port.acceptedOperations()->find(firstId), "failed forward reached ledger");
            trace.loseAt = 0;
            require(editor.rebindSurface() && editor.presentCanonicalFrame(++frameId, 0, false), "forward rebind");
            auto retry = port.reserveDesignCompensationId();
            require(retry && retry->id() == firstId, "failed forward consumed ID");
        }
        trace.stages.clear();
    }
    const auto created = editor.createEmptyFrame(frame, OrderKey({1}), {});
    require(created.has_value() && editor.canUndo() && !editor.canRedo(), "real Frame acceptance");
    require(trace.events.size() == 1 && trace.coherent, "forward notification");
    checkFrameProjection(session, *created);
    OperationId undoId{}, redoId{};
    if (limited) {
        // Equal operation IDs alone cannot authorize construction of an inverse.
        struct Copy final : interaction::HistorySubmitPort::DesignOperationIdReservation {
            OperationId value{};
            OperationId id() const noexcept override { return value; }
        } copy;
        auto local = port.reserveDesignCompensationId();
        require(local != nullptr, "missing local token");
        copy.value = local->id();
        sdk::Session peer(std::make_unique<RasterHost>());
        require(sdk::Json::parse(peer.call(sdk::Json{{"command","open"},{"documentId",document}}.dump())).at("ok"),
                "open peer owner");
        auto& other = runtime::RuntimePlatformAccess::core(*peer.composition()).qualificationRuntime();
        auto foreign = static_cast<interaction::HistorySubmitPort&>(other).reserveDesignCompensationId();
        require(foreign && !port.constructReservedDesignHistoryInverse(trace.events.front(), *foreign) &&
            !port.constructReservedDesignHistoryInverse(trace.events.front(), copy) &&
            port.constructReservedDesignHistoryInverse(trace.events.front(), *local).has_value(),
            "inverse did not require the exact live token");
        foreign.reset();
        local.reset();
        require(sdk::Json::parse(peer.call(R"({"command":"close"})")).at("ok"), "close peer");
        require(editor.loseSurface() && editor.rebindSurface(), "Frame surface cycle");
        const auto revision = editor.sceneRevision();
        trace.loseAt = 135;
        require(!editor.presentCanonicalFrame(++frameId, 0, false) && trace.lost &&
            editor.sceneRevision() == revision && trace.events.size() == 1, "partial recovery");
        trace.loseAt = 0;
        recover();
        backpressure(1);
        undoId = cancel(142, 1);
        require(cancel(144, 1) == undoId && cancel(137, 1) == undoId, "undo ID consumed");
    }
    const auto undone = limited ? editor.undo() : send({{"command","control"},{"kind","undo"}}).value("ok", false);
    require(undone && !editor.canUndo() && editor.canRedo(), "real Frame undo");
    require(trace.events.size() == 2 && trace.coherent, "undo notification");
    const auto saved = send({{"command","snapshot"},{"generation","2"},{"documentRevision","7"},
                             {"recoveryFrontier",{8,1,16,1,24,7}}});
    require(saved.at("ok") && saved.at("throughCommit").at("ordinal") == "2", "real undo snapshot");
    const std::vector<std::uint8_t> bytes(session.bytes().begin(), session.bytes().end());
    const auto checkpoint = SnapshotCodec::decode(bytes, SnapshotCapability::kCurrent);
    require(checkpoint.ok() && checkpoint.snapshot->schema_version == 4 && checkpoint.snapshot->objects.empty() &&
        checkpoint.snapshot->design_state && checkpoint.snapshot->design_state->document_identities.size() == 1,
        "retired root missing");
    const auto& identity = checkpoint.snapshot->design_state->document_identities.front();
    require(identity.key.id == *created && identity.origin.creation_operation == trace.events[0].id &&
        identity.retired_by == trace.events[1].id, "wrong actual retirement");
    if (limited) {
        backpressure(2);
        redoId = cancel(142, 2);
        require(cancel(144, 2) == redoId && cancel(137, 2) == redoId, "redo ID consumed");
    }
    const auto redone = limited ? editor.redo() : send({{"command","control"},{"kind","redo"}}).value("ok", false);
    require(redone && !editor.canRedo() && !editor.canUndo() && !editor.undo(), "real Frame redo");
    require(editor.loseSurface(), "lose redo surface");
    recover();
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(trace.events.size() == 3 && trace.coherent && (!limited || (trace.events[1].id == undoId && trace.events[2].id == redoId)),
            "redo notification");
    require(std::count(trace.stages.begin(), trace.stages.end(), 134U) == 1 &&
        std::count(trace.stages.begin(), trace.stages.end(), 142U) == (limited ? 10 : 2) &&
        std::count(trace.stages.begin(), trace.stages.end(), 144U) == (limited ? 8 : 2) &&
        std::count(trace.stages.begin(), trace.stages.end(), 137U) == (limited ? 4 : 2), "missing compensation phase");
    checkFrameProjection(session, *created);
    const auto live = send({{"command","snapshot"},{"generation","3"},{"documentRevision","8"},
                            {"recoveryFrontier",{8,1,16,1,24,8}}});
    require(live.at("ok") && live.at("throughCommit").at("ordinal") == "3", "live Frame snapshot");
    const std::vector<std::uint8_t> liveBytes(session.bytes().begin(), session.bytes().end());
    sdk::Session fresh(std::make_unique<RasterHost>());
    const sdk::Json restore{{"command","open"},{"documentId",document},{"restore",{
        {"documentRevision","8"},{"recoveryFrontier",{8,1,16,1,24,8}},
        {"checkpointDigest",live.at("checkpointDigest")},{"resourceBinding","1"}}}};
    require(sdk::Json::parse(fresh.call(restore.dump(), liveBytes)).at("ok"), "live Frame fresh Session");
    auto& restored = runtime::RuntimePlatformAccess::core(*fresh.composition()).qualificationRuntime();
    require(restored.snapshotObjects() == editor.snapshotObjects() && restored.canonicalCommitOrdinal() == 0 &&
            !restored.canUndo() && !restored.canRedo() && !restored.undo() && !restored.redo(),
            "live checkpoint restored history or changed objects");
    require(restored.presentCanonicalFrame(1, 0, false), "live checkpoint presentation");
    checkFrameProjection(fresh, {});
    require(sdk::Json::parse(fresh.call(R"({"command":"close"})")).at("ok"), "close fresh Session");
    const auto& forward = std::get<EditDesignStateOpV1>(trace.events[0].payload);
    const auto& undo = std::get<EditDesignStateOpV1>(trace.events[1].payload);
    const auto& redo = std::get<EditDesignStateOpV1>(trace.events[2].payload);
    require(!forward.before && forward.after && undo.before == forward.after && undo.after == checkpoint.snapshot->design_state &&
        undo.inverse_of_operation_id == trace.events[0].id && redo.inverse_of_operation_id == trace.events[1].id &&
        redo.before == undo.after && redo.after == forward.after && redo.objects == forward.objects &&
        undo.objects.front().before == forward.objects.front().after && !undo.objects.front().after &&
        trace.events[2].id != trace.events[0].id && trace.events[2].id != trace.events[1].id, "Frame inverse chain");
    for (unsigned n = limited ? 3 : 1; n <= 3; ++n) release(n);
    require(send({{"command","close"}}).at("ok"), "close Frame");
    const sdk::Json open{{"command","open"},{"documentId",document},{"restore",{
        {"documentRevision","7"},{"recoveryFrontier",{8,1,16,1,24,7}},
        {"checkpointDigest",checkpoint.snapshot->checkpoint_digest},{"resourceBinding","1"}}}};
    require(sdk::Json::parse(session.call(open.dump(),bytes)).at("ok"), "real retired reopen");
    auto& reopened = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    require(!reopened.canUndo() && !reopened.canRedo() && !reopened.redo() && !reopened.undo() &&
        reopened.canonicalCommitOrdinal()==0 && trace.events.size()==3, "retired reopen invented history");
    // Keep the previously attached Session's close fence intact. Check the
    // retired projection independently with a new transport and owner.
    sdk::Session retired(std::make_unique<RasterHost>());
    require(sdk::Json::parse(retired.call(open.dump(), bytes)).at("ok"), "fresh retired checkpoint");
    checkFrameProjection(retired, {});
    require(sdk::Json::parse(retired.call(R"({"command":"close"})")).at("ok"), "close fresh retired Session");
    require(send({{"command","close"}}).at("ok"), "close reopened Frame");
    std::cout << "Frame transaction stages";
    for (auto phase : trace.stages) std::cout << ' ' << phase;
    std::cout << std::endl;
}
void frameCheckpointSession(bool retired) {
    using namespace semantic;
    SemanticSnapshot checkpoint;
    ObjectId document;
    document.bytes.fill(0x66);
    checkpoint.document_id = DocumentId{document};
    checkpoint.schema_version = 4;
    checkpoint.manifest_present = true;
    checkpoint.document_revision = 7;
    checkpoint.recovery_frontier = {8, 1, 16, 1, 24, 7};
    checkpoint.digest_algorithm = 1;
    semantic::internal::IdentityRecord identity;
    identity.key.id = ObjectId::fromUint64(801);
    identity.origin.creation_operation = OperationId{ObjectId::fromUint64(802)};
    if (retired) {
        identity.retired_by = OperationId{ObjectId::fromUint64(803)};
    } else {
        ObjectRecord object;
        object.id = identity.key.id;
        object.kind = ObjectKind::kFrame;
        object.kind_version = 1;
        object.placement.order_key = OrderKey({1});
        FrameContentV1 frame;
        frame.axis = DesignAxis::kHorizontal;
        frame.width = {DesignSizing::kFixed, 100};
        frame.height = {DesignSizing::kHug, {}};
        frame.padding_top = 12;
        frame.main_align = frame.cross_align = DesignAlign::kStart;
        object.content = frame;
        checkpoint.objects.push_back(object);
    }
    checkpoint.design_state.emplace().document_identities.push_back(identity);
    constexpr auto reader = SnapshotCapability::kCurrent;
    require(SnapshotCodec::populateRequirements(checkpoint) && SnapshotCodec::bindDigests(checkpoint, reader),
            "bind Frame checkpoint");
    const auto wire = SnapshotCodec::encode(checkpoint, reader);
    require(wire.ok() && !SnapshotCodec::decode(wire.bytes, SnapshotCapability::kAllWithFlowchartV1).ok(),
            "Frame capability required");
    unsigned notifications = 0;
    sdk::SessionCallbacks callbacks;
    callbacks.context = &notifications;
    callbacks.operation = +[](void* context, const std::uint8_t*, std::size_t) noexcept { ++*static_cast<unsigned*>(context); };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    const sdk::Json open{{"command", "open"}, {"documentId", std::string(32, '6')}, {"restore", {
        {"documentRevision", "7"}, {"recoveryFrontier", checkpoint.recovery_frontier},
        {"checkpointDigest", checkpoint.checkpoint_digest}, {"resourceBinding", "1"}}}};
    auto wrong = open;
    wrong["restore"]["documentRevision"] = "8";
    require(!sdk::Json::parse(session.call(wrong.dump(), wire.bytes)).value("ok", false) && !session.composition(),
            "foreign Frame checkpoint binding replaced owner");
    auto corrupt = wire.bytes;
    corrupt.back() ^= 1;
    require(!sdk::Json::parse(session.call(open.dump(), corrupt)).value("ok", false) && !session.composition(),
            "corrupt Frame checkpoint replaced owner");
    require(sdk::Json::parse(session.call(open.dump(), wire.bytes)).value("ok", false), "restore Frame checkpoint");
    auto& editor = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    const auto view = editor.captureSemanticReadView();
    auto& history = static_cast<interaction::HistorySubmitPort&>(editor);
    const auto* ledger = history.acceptedOperations();
    require(ledger && !ledger->find(*identity.origin.creation_operation) &&
            (!identity.retired_by || !ledger->find(*identity.retired_by)), "snapshot invented accepted operations");
    bool reached = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* value, unsigned phase, std::size_t) noexcept {
        if (phase == 135U || phase == 137U || phase == 142U || phase == 144U) *static_cast<bool*>(value) = true;
    }, &reached);
    const bool rejected = !editor.canUndo() && !editor.canRedo() && !editor.undo() && !editor.redo();
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(rejected && !reached && view && view->designState() && *view->designState() == *checkpoint.design_state &&
        view->size() == checkpoint.objects.size(), "snapshot restored History or lost Frame lineage");
    runtime::DocumentSnapshotRequest stale{};
    stale.expectedSemanticGeneration = 1;
    stale.documentRevision = 7;
    stale.recoveryFrontier = checkpoint.recovery_frontier;
    require(session.composition()->captureDocumentSnapshot(stale).status == runtime::DocumentSnapshotStatus::kStale,
            "stale Frame generation captured");
    stale.expectedSemanticGeneration = 0;
    stale.capabilityRequirements = {10, 1, 'x'};
    const auto unsupported = session.composition()->captureDocumentSnapshot(stale);
    require(unsupported.status == runtime::DocumentSnapshotStatus::kInvalidCheckpoint && unsupported.bytes.empty(),
            "Frame checkpoint omitted capability");
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    require(send({{"command", "data"}, {"action", "attach"}}).value("ok", false), "attach reopened Frame");
    const auto saved = send({{"command", "snapshot"}, {"generation", "0"}, {"documentRevision", "7"},
                             {"recoveryFrontier", checkpoint.recovery_frontier}});
    require(saved.value("ok", false) && saved.at("checkpointDigest") == checkpoint.checkpoint_digest &&
        saved.at("throughCommit").at("ordinal") == "0" &&
        std::equal(wire.bytes.begin(), wire.bytes.end(), session.bytes().begin(), session.bytes().end()),
        "reopened Frame did not round trip");
    require(notifications == 0 && send({{"command", "data"}, {"action", "status"}}).at("value").at("pending") == 0,
            "Frame checkpoint published an operation");
    require(send({{"command", "close"}}).value("ok", false), "close reopened Frame");
}
void componentOwnerPreparationSession() {
    using namespace interaction::internal;
    unsigned notifications = 0;
    sdk::SessionCallbacks callbacks;
    callbacks.context = &notifications;
    callbacks.operation = +[](void* context, const std::uint8_t*, std::size_t) noexcept { ++*static_cast<unsigned*>(context); };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    const auto send = [&](const sdk::Json& value) { return sdk::Json::parse(session.call(value.dump())); };
    require(send({{"command", "open"}, {"documentId", std::string(32, '4')}, {"builtinFonts", false}}).value("ok", false), "open component session");

    auto& runtime = runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
    FirstComponentRequest request;
    request.shape = semantic::ShapeContent{1, 20, 30, {}};
    request.properties.entries = {{3, semantic::PropertyValue{0.5F}},
        {0x100U, semantic::PropertyValue{semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}}}};
    require(!FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation), "unknown permission accepted");
    require(send({{"command", "multi"}, {"action", "permission"}, {"mode", 1}}).value("ok", false), "component permission");
    static unsigned untrustedCalls = 0;
    const auto untrusted = +[](semantic::DocumentId, const FirstComponentRequest&, const FirstComponentIds&)
        -> std::optional<semantic::Operation> { ++untrustedCalls; return std::nullopt; };
    require(!FirstComponentSubmitter::submit(runtime, request, untrusted) && untrustedCalls == 0, "untrusted component builder ran");
    const auto view = runtime.captureSemanticReadView();
    const auto scene = runtime.qualificationSceneGeneration();
    struct Probe { interaction::CanvasEditingRuntime* owner; FirstComponentRequest* request;
        bool built = false, audited = false, reentryRejected = false, invalidate = false; } probe{&runtime, &request, false, false, false, false};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<Probe*>(context);
        if (phase == 138U) {
            probe.built = true;
            probe.reentryRejected = !FirstComponentSubmitter::submit(*probe.owner, *probe.request, &buildFirstComponentOperation);
        }
        if (phase == 139U) { probe.audited = true; if (probe.invalidate) probe.owner->invalidateResourceReadViews(); }
    }, &probe);
    const auto first = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!first && probe.built && probe.audited && probe.reentryRejected && view && runtime.ownsSemanticReadView(*view) &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
        runtime.qualificationSceneGeneration() == scene && !runtime.canUndo() && notifications == 0 &&
        send({{"command", "data"}, {"action", "status"}}).at("value").at("pending") == 0,
        "component preparation must not publish");
    probe.built = probe.audited = false; probe.invalidate = true;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<Probe*>(context);
        if (phase == 138U) probe.built = true;
        if (phase == 139U) { probe.audited = true; probe.owner->invalidateResourceReadViews(); }
    }, &probe);
    const auto stale = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!stale && probe.built && probe.audited && !runtime.ownsSemanticReadView(*view) &&
        runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 && notifications == 0 &&
        send({{"command", "data"}, {"action", "status"}}).at("value").at("pending") == 0,
        "stale component preparation published");
    require(runtime.refreshResourceDerivedState(), "restore ordinary resource state");
    require(send({{"command", "data"}, {"action", "attach"}}).value("ok", false), "attach component session");
    const auto receipt = FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation);
    require(receipt && notifications == 1 && runtime.canUndo() && runtime.canonicalCommitOrdinal() == 1 &&
        receipt->generation == runtime.semanticGeneration() && receipt->stamp.ordinal.value() == 1 &&
        !FirstComponentSubmitter::submit(runtime, request, &buildFirstComponentOperation), "component retry");
    const auto& ids = receipt->ids;
    const auto accepted = runtime.captureSemanticReadView();
    require(accepted && accepted->designState() && accepted->size() == 1 && accepted->find(ids.instance) &&
        !accepted->find(ids.materialized) && accepted->designState()->document_identities.size() == 4 &&
        accepted->designState()->definitions.front().source_objects.front().properties == request.properties,
        "component identity or appearance");
    const semantic::SourcePath path{{ids.definition, ids.source}};
    const auto color = interaction::document_variables::readInstanceFillColor(runtime, *accepted,
        runtime.documentId(), receipt->generation, ids.instance, path, ids.materialized);
    require(color.value && color.value->color.fill == semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}} &&
        !interaction::document_variables::readInstanceFillColor(runtime, *accepted, runtime.documentId(),
            receipt->generation, ids.instance, path, ids.source).value, "real instance fill provenance");
    const auto saved = send({{"command","snapshot"},{"generation","1"},{"documentRevision","7"},
                             {"recoveryFrontier",{8,1,16,1,24,7}}});
    require(saved.value("ok", false) && saved.at("throughCommit").at("ordinal") == "1", "component snapshot");
    const std::vector<std::uint8_t> bytes(session.bytes().begin(), session.bytes().end());
    const auto checkpoint = semantic::SnapshotCodec::decode(bytes, semantic::SnapshotCapability::kCurrent);
    require(checkpoint.ok() && checkpoint.snapshot->schema_version == 4 &&
        *checkpoint.snapshot->design_state == *accepted->designState() &&
        !semantic::SnapshotCodec::decode(bytes, semantic::SnapshotCapability::kAllWithFlowchartV1).ok(),
        "component checkpoint version and capability");
    auto forged = *checkpoint.snapshot;
    forged.design_state->document_identities.front().origin.creation_operation =
        semantic::OperationId{semantic::ObjectId::fromUint64(41)};
    require(!semantic::SnapshotCodec::populateRequirements(forged), "foreign component origin");
    sdk::Session reopened(std::make_unique<RasterHost>(), callbacks);
    sdk::Json open{{"command", "open"}, {"documentId", std::string(32, '4')}, {"restore", {
        {"documentRevision", "7"}, {"recoveryFrontier", checkpoint.snapshot->recovery_frontier},
        {"checkpointDigest", checkpoint.snapshot->checkpoint_digest}, {"resourceBinding", "1"}}}};
    auto wrong = open;
    wrong["restore"]["documentRevision"] = "9";
    require(!sdk::Json::parse(reopened.call(wrong.dump(), bytes)).value("ok", false) && !reopened.composition(),
        "wrong component checkpoint accepted");
    require(sdk::Json::parse(reopened.call(open.dump(), bytes)).value("ok", false), "open component checkpoint");
    auto& fresh = canvas::runtime::RuntimePlatformAccess::core(*reopened.composition()).qualificationRuntime();
    const auto restored = fresh.captureSemanticReadView();
    auto& port = static_cast<interaction::HistorySubmitPort&>(fresh);
    require(restored && restored->designState() && *restored->designState() == *accepted->designState() &&
        fresh.snapshotObjects() == runtime.snapshotObjects() && !fresh.canUndo() && !fresh.canRedo() &&
        !port.acceptedOperations()->find(ids.operation) && notifications == 1 && !fresh.ownsSemanticReadView(*accepted),
        "component reopen invented authority or lost state");
    require(sdk::Json::parse(reopened.call(R"({"command":"close"})")).value("ok", false), "close fresh component");
    const auto packet = send({{"command", "data"}, {"action", "next"}}).at("value");
    require(send({{"command", "data"}, {"action", "release"}, {"packet", packet}}).value("ok", false), "release component");
    require(runtime.undo() && runtime.canRedo() && !runtime.canUndo() && runtime.snapshotObjects().empty() &&
        notifications == 2, "component undo");
    const auto retired = runtime.captureSemanticReadView();
    require(retired && retired->designState() && retired->designState()->definitions.empty() &&
        retired->designState()->document_identities.size() == 4 &&
        std::all_of(retired->designState()->document_identities.begin(), retired->designState()->document_identities.end(),
            [](const auto& value) { return value.retired_by.has_value(); }), "component retirement");
    const auto undoSaved = send({{"command","snapshot"},{"generation","2"},{"documentRevision","7"},
                                 {"recoveryFrontier",{8,1,16,1,24,7}}});
    require(undoSaved.value("ok", false), "retired component snapshot");
    require(runtime.redo() && !runtime.canRedo() && !runtime.canUndo() && !runtime.undo() && notifications == 3 &&
        runtime.snapshotObjects() == checkpoint.snapshot->objects, "component redo");
    require(runtime.loseSurface() && runtime.rebindSurface() && runtime.presentCanonicalFrame(110, 0, false),
        "recover redone component");
    for (unsigned i = 0; i < 2; ++i) {
        const auto next = send({{"command", "data"}, {"action", "next"}}).at("value");
        require(send({{"command", "data"}, {"action", "release"}, {"packet", next}}).value("ok", false), "release compensation");
    }
    require(send({{"command", "close"}}).value("ok", false), "close component session");
}
void frameRequestReentrantCloseSession() {
    unsigned notifications = 0;
    sdk::SessionCallbacks callbacks;
    callbacks.context = &notifications;
    callbacks.operation = +[](void* context, const std::uint8_t*, std::size_t) noexcept {
        ++*static_cast<unsigned*>(context);
    };
    sdk::Session session(std::make_unique<RasterHost>(), callbacks);
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    require(send({{"command", "open"}, {"documentId", std::string(32, '6')}, {"builtinFonts", false}}).value("ok", false), "open frame session");
    require(send({{"command", "multi"}, {"action", "permission"}, {"mode", 1}}).value("ok", false), "frame permission");
    auto* const owner = session.composition();
    auto& runtime = runtime::RuntimePlatformAccess::core(*owner).qualificationRuntime();
    const auto beforeScene = runtime.qualificationSceneGeneration();
    semantic::FrameContentV1 frame;
    frame.axis = semantic::DesignAxis::kHorizontal;
    frame.width = {semantic::DesignSizing::kFixed, 100};
    frame.height = {semantic::DesignSizing::kHug, {}};
    frame.main_align = semantic::DesignAlign::kStart;
    frame.cross_align = semantic::DesignAlign::kStart;
    struct DetachedProbe { bool encoded = false, reserved = false; } detached;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<DetachedProbe*>(context);
        if (phase == 133U) probe.encoded = true;
        if (phase == 134U) probe.reserved = true;
    }, &detached);
    const auto noPort = runtime.createEmptyFrame(frame, semantic::OrderKey({1}), semantic::Transform2D{});
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!noPort && detached.encoded && !detached.reserved && notifications == 0, "detached Session reserved frame");
    require(send({{"command", "data"}, {"action", "attach"}}).value("ok", false), "attach frame session");
    struct Probe {
        sdk::Session* session;
        interaction::CanvasEditingRuntime* runtime;
        bool reached = false, reserved = false, closeBlocked = false, replacementBlocked = false;
        bool invalidated = false;
    } probe{&session, &runtime, false, false, false, false, false};
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<Probe*>(context);
        if (phase == 133U) {
            probe.reached = true;
            try {
                const auto reply = sdk::Json::parse(probe.session->call(R"({"command":"close"})"));
                probe.closeBlocked = reply.value("code", std::string{}) == "BUSY";
                probe.replacementBlocked = !probe.session->composition()->setLocalOperationCallback(nullptr, nullptr);
            } catch (...) {}
        } else if (phase == 134U) {
            probe.reserved = true;
            probe.runtime->invalidateResourceReadViews();
        }
    }, &probe);
    const auto created = runtime.createEmptyFrame(frame, semantic::OrderKey({1}), semantic::Transform2D{});
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!created && probe.reached && probe.reserved && probe.closeBlocked && probe.replacementBlocked && session.composition() == owner, "frame preparation must protect Session owner, sink and reserved node");
    const auto data = send({{"command", "data"}, {"action", "status"}}).at("value");
    require(data.at("pending") == 0 && data.at("pendingBytes") == 0 && notifications == 0 &&
            runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 &&
            runtime.qualificationSceneGeneration() == beforeScene && !runtime.canUndo(), "cancelled frame published");
    require(runtime.refreshResourceDerivedState(), "recover first cancelled Frame");
    probe.reserved = false;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<Probe*>(context);
        if (phase == 134U) { probe.reserved = true; (void)probe.runtime->refreshResourceDerivedState(); probe.invalidated = true; }
    }, &probe);
    const auto stale = runtime.createEmptyFrame(frame, semantic::OrderKey({1}), semantic::Transform2D{});
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!stale && probe.reserved && probe.invalidated && notifications == 0 &&
            runtime.semanticGeneration().value() == 0 && runtime.canonicalCommitOrdinal() == 0 && !runtime.canUndo() &&
            send({{"command", "data"}, {"action", "status"}}).at("value").at("pending") == 0,
            "stale frame reservation published");
    require(send({{"command", "createShape"}, {"kind", "rectangle"},
                  {"bounds", {{"x", 10}, {"y", 10}, {"width", 20}, {"height", 20}}}}).value("ok", false), "ordinary shape after frame cancellation");
    const auto after = send({{"command", "data"}, {"action", "status"}}).at("value");
    require(after.at("pending") == 1 && notifications == 1, "ordinary sink changed after rejected replacement");
    const auto packet = send({{"command", "data"}, {"action", "next"}}).at("value");
    require(send({{"command", "data"}, {"action", "release"}, {"packet", packet}}).value("ok", false), "release ordinary packet");
    require(send({{"command", "close"}}).value("ok", false), "close frame session");
}
void frameRequestReplacedSinkSession() {
    sdk::Session session(std::make_unique<RasterHost>(), {});
    const auto send = [&](const sdk::Json& request) { return sdk::Json::parse(session.call(request.dump())); };
    require(send({{"command", "open"}, {"documentId", std::string(32, '5')}, {"builtinFonts", false}}).value("ok", false), "open replaced sink session");
    require(send({{"command", "multi"}, {"action", "permission"}, {"mode", 1}}).value("ok", false), "replaced sink permission");
    require(send({{"command", "data"}, {"action", "attach"}}).value("ok", false), "attach replaced sink session");
    auto* const owner = session.composition();
    auto& runtime = runtime::RuntimePlatformAccess::core(*owner).qualificationRuntime();
    require(owner->setLocalOperationCallback(nullptr, nullptr), "replace Session sink");
    semantic::FrameContentV1 frame;
    frame.axis = semantic::DesignAxis::kHorizontal;
    frame.width = {semantic::DesignSizing::kFixed, 100};
    frame.height = {semantic::DesignSizing::kHug, {}};
    frame.main_align = semantic::DesignAlign::kStart;
    frame.cross_align = semantic::DesignAlign::kStart;
    struct Probe { bool encoded = false, reserved = false; } probe;
    semantic::internal::setIntentPrepareTestObserver(+[](void* context, unsigned phase, std::size_t) noexcept {
        auto& probe = *static_cast<Probe*>(context);
        if (phase == 133U) probe.encoded = true;
        if (phase == 134U) probe.reserved = true;
    }, &probe);
    const auto result = runtime.createEmptyFrame(frame, semantic::OrderKey({1}), semantic::Transform2D{});
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    require(!result && probe.encoded && !probe.reserved && runtime.canonicalCommitOrdinal() == 0 &&
            send({{"command", "data"}, {"action", "status"}}).at("value").at("pending") == 0,
            "replaced Session sink retained frame authority");
    require(send({{"command", "close"}}).value("ok", false), "close replaced sink session");
}
void programmaticImageSession() {
    std::ifstream stream(AXIOM_193_IMAGE_FIXTURE,std::ios::binary);
    const std::vector<std::uint8_t> png((std::istreambuf_iterator<char>(stream)),{});
    require(!png.empty(),"image fixture missing");
    sdk::Session session(std::make_unique<RasterHost>(),{});
    const auto send=[&](const sdk::Json& input,std::span<const std::uint8_t> bytes=std::span<const std::uint8_t>{}){return sdk::Json::parse(session.call(input.dump(),bytes));};
    require(send({{"command","open"},{"documentId",std::string(32,'7')},{"builtinFonts",false}}).value("ok",false),"open image session");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false),"image permission");
    const auto first=send({{"command","image"},{"action","import"},{"mime","image/png"}},png);
    const auto second=send({{"command","image"},{"action","import"},{"mime","image/png"}},png);
    require(first.value("ok",false)&&second.value("ok",false),"import image fixture");
    const auto before=send({{"command","state"}}).at("value");
    const sdk::Json request={{"command","replaceImageById"},{"objectId",first.at("objectId")},{"generation",before.at("generation")},{"mime","image/png"}};
    const auto noop=send(request,png);
    require(noop.value("ok",false)&&!noop.at("changed").get<bool>()&&!noop.contains("commit"),"identical image must be a no-op");
    const std::vector<std::uint8_t> redPng{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130};
    const auto changed=send(request,redPng);
    require(changed.value("ok",false)&&changed.at("changed").get<bool>()&&changed.contains("commit"),"replace image by ID");
    const auto after=send({{"command","state"}}).at("value");
    require(after.at("selected")==before.at("selected")&&after.at("tool")==before.at("tool")&&after.at("text")==before.at("text"),"image replacement disturbed state");
    require(send(request,redPng).value("code",std::string{})=="STALE","stale image replace accepted");
    auto invalid=request;invalid["generation"]=after.at("generation");
    require(!send(invalid,std::vector<std::uint8_t>{1,2,3}).value("ok",true),"invalid image accepted");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false)&&send({{"command","control"},{"kind","redo"}}).value("ok",false),"image replacement undo redo");
    const auto selectedBefore=send({{"command","state"}}).at("value").at("selected");
    const auto sticky=send({{"command","sticky"},{"action","create"},{"size",40},{"x",20},{"y",20},{"preserveSelection",true}});
    require(sticky.value("ok",false)&&send({{"command","state"}}).at("value").at("selected")==selectedBefore,"sticky creation changed unrelated selection");
    require(send({{"command","close"}}).value("ok",false),"close image session");
}
void programmaticSession() {
    std::vector<std::uint8_t> operation;
    sdk::SessionCallbacks callbacks; callbacks.context=&operation;
    callbacks.operation=[](void* context,const std::uint8_t* data,std::size_t size) noexcept {
        *static_cast<std::vector<std::uint8_t>*>(context)={data,data+size};
    };
    sdk::Session session(std::make_unique<RasterHost>(),callbacks);
    const auto send=[&](const sdk::Json& input){return sdk::Json::parse(session.call(input.dump()));};
    require(send({{"command","open"},{"documentId",std::string(32,'8')},{"builtinFonts",false}}).value("ok",false),"open programmatic session");
    const sdk::Json input={{"command","submitStroke"},
      {"brush",{{"size",4},{"color",{.1,.2,.8,1}},{"pressureSource",2}}},
      {"samples",{{{"x",30},{"y",50},{"tMs",0},{"pressure",.4}},
                  {{"x",80},{"y",70},{"tMs",16},{"pressure",.6}}}}};
    require(send(input).value("code",std::string{})=="PERMISSION_DENIED", "stroke without permission accepted");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false),"enable permission");
    const auto before=send({{"command","state"}}).at("value");
    auto invalid=input; invalid["samples"][1]["tMs"]=-1;
    const auto invalidResult=send(invalid);
    if(invalidResult.value("code",std::string{})!="INVALID_ARGUMENT" || !operation.empty())
        throw std::runtime_error("invalid sample result: "+invalidResult.dump()+" bytes="+std::to_string(operation.size()));
    const auto result=send(input);
    require(result.value("ok",false) && result.at("objectId").get<std::string>().size()==32 &&
            result.at("commit").at("operationId").get<std::string>().size()==32 && !operation.empty(),"stroke receipt");
    const auto after=send({{"command","state"}}).at("value");
    require(after.at("objects")==1 && after.at("selected")==before.at("selected") &&
            after.at("tool")==before.at("tool") && after.at("text")==before.at("text") &&
            after.at("lastCommit").at("ordinal")==result.at("commit").at("ordinal"),"stroke state isolation");
    const auto miss=send({{"command","erasePath"},{"points",{{5,5},{10,5}}},{"diameter",4}});
    require(miss.value("ok",false) && !miss.at("changed").get<bool>() && !miss.contains("commit"),"erase miss must not commit");
    const auto erase=send({{"command","erasePath"},{"points",{{55,40},{55,80}}},{"diameter",8}});
    require(erase.value("ok",false) && erase.at("changed").get<bool>() &&
            erase.at("affectedObjectIds").at(0)==result.at("objectId") && erase.contains("commit"),"erase stroke receipt");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false) &&
            send({{"command","control"},{"kind","redo"}}).value("ok",false) &&
            send({{"command","control"},{"kind","undo"}}).value("ok",false),"session erase history");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false) &&
            send({{"command","state"}}).at("value").at("objects")==0 &&
            send({{"command","control"},{"kind","redo"}}).value("ok",false) &&
            send({{"command","state"}}).at("value").at("objects")==1,"session stroke undo redo");
    std::vector<std::string> boxes;
    std::vector<std::string> wires;
    for (int x : {10,90,170}) {
        const auto shape=send({{"command","createShape"},{"kind","rectangle"},
          {"bounds",{{"x",x},{"y",160},{"width",50},{"height",40}}}});
        require(shape.value("ok",false),"session shape create");
        boxes.push_back(shape.at("objectId").get<std::string>());
    }
    for (unsigned i=0;i<2;++i) {
        const auto wire=send({{"command","connector"},{"action","create"},{"routing",1},
          {"start",{{"objectId",boxes[i]},{"port",2}}},{"end",{{"objectId",boxes[i+1]},{"port",4}}}});
        require(wire.value("ok",false),"session bound connector create");
        wires.push_back(wire.at("objectId").get<std::string>());
        const auto read=send({{"command","connector"},{"action","read"},{"objectId",wire.at("objectId")}}).at("value");
        require(read.at("start").at("objectId")==boxes[i] && read.at("end").at("objectId")==boxes[i+1],"bound connector readback");
    }
    const auto afterShapes=send({{"command","state"}}).at("value");
    require(afterShapes.at("objects")==6 && afterShapes.at("selected")==before.at("selected") &&
            afterShapes.at("text")==before.at("text"),"shape creation must preserve selection and text");
    const auto query=send({{"command","queryObjects"},{"kinds",{"shape"}}});
    if (!query.value("ok",false) || query.at("value").at("objects").size()!=3 ||
        query.at("value").at("generation")!=afterShapes.at("generation"))
      throw std::runtime_error("read-only shape query: "+query.dump());
    const auto moved=send({{"command","transformObjects"},{"objectIds",{boxes[1]}},
      {"matrix",{1,0,0,1,10,0}},{"generation",afterShapes.at("generation")}});
    require(moved.value("ok",false) && moved.at("changed").get<bool>() && moved.contains("commit"),"shape ID transform");
    require(send({{"command","transformObjects"},{"objectIds",{boxes[1]}},
      {"matrix",{1,0,0,1,10,0}},{"generation",afterShapes.at("generation")}}).value("code",std::string{})=="STALE","stale transform accepted");
    auto movedState=send({{"command","state"}}).at("value");
    const auto noMove=send({{"command","transformObjects"},{"objectIds",{boxes[1]}},
      {"matrix",{1,0,0,1,0,0}},{"generation",movedState.at("generation")}});
    require(noMove.value("ok",false) && !noMove.at("changed").get<bool>() && !noMove.contains("commit"),"identity transform committed");
    const auto rewire=send({{"command","connector"},{"action","endpoint"},{"objectId",wires[0]},
      {"side","end"},{"generation",movedState.at("generation")},{"endpoint",{{"objectId",boxes[2]},{"port",4}}}});
    require(rewire.value("ok",false),"connector rewire");
    require(send({{"command","connector"},{"action","read"},{"objectId",wires[0]}}).at("value").at("end").at("objectId")==boxes[2],"rewire readback");
    const auto spare=send({{"command","createShape"},{"kind","ellipse"},
      {"bounds",{{"x",200},{"y",20},{"width",30},{"height",30}}}});
    require(spare.value("ok",false),"delete target create");
    const auto deleteBasis=send({{"command","state"}}).at("value");
    const auto badDelete=send({{"command","deleteObjects"},{"objectIds",{spare.at("objectId"),std::string(32,'6')}},
      {"generation",deleteBasis.at("generation")}});
    require(badDelete.value("code",std::string{})=="STALE" && send({{"command","state"}}).at("value").at("generation")==deleteBasis.at("generation"),"delete rejects missing target atomically");
    const auto deleted=send({{"command","deleteObjects"},{"objectIds",{spare.at("objectId")}},
      {"generation",deleteBasis.at("generation")}});
    require(deleted.value("ok",false) && deleted.at("changed").get<bool>() &&
      send({{"command","control"},{"kind","undo"}}).value("ok",false),"ID delete and undo");
    const auto another=send({{"command","createShape"},{"kind","ellipse"},
      {"bounds",{{"x",150},{"y",20},{"width",30},{"height",30}}}});
    require(another.value("ok",false),"group target create");
    const auto groupBasis=send({{"command","state"}}).at("value");
    const auto group=send({{"command","groupObjects"},{"objectIds",{spare.at("objectId"),another.at("objectId")}},
      {"generation",groupBasis.at("generation")}});
    if (!group.value("ok",false)) throw std::runtime_error("ID group: "+group.dump());
    require(send({{"command","state"}}).at("value").at("selected")==groupBasis.at("selected") &&
      send({{"command","control"},{"kind","undo"}}).value("ok",false),"ID group preserves selection and undo");
    auto orderBasis=send({{"command","state"}}).at("value");
    const auto order=send({{"command","orderObjects"},{"objectIds",{boxes[0],boxes[1]}},{"generation",orderBasis.at("generation")},{"placement","front"}});
    require(order.value("ok",false)&&order.at("changed").get<bool>(),"ID order");
    require(send({{"command","orderObjects"},{"objectIds",{boxes[0]}},{"generation",orderBasis.at("generation")},{"placement","back"}}).value("code",std::string{})=="STALE","order stale");
    orderBasis=send({{"command","state"}}).at("value");
    const auto style=send({{"command","styleObjects"},{"objectIds",{boxes[0],boxes[1]}},{"generation",orderBasis.at("generation")},{"patch",{{"opacity",.4}}}});
    require(style.value("ok",false)&&style.at("changed").get<bool>()&&send({{"command","state"}}).at("value").at("selected")==orderBasis.at("selected"),"ID style or selection");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false)&&send({{"command","control"},{"kind","redo"}}).value("ok",false),"ID style history");
    require(send({{"command","close"}}).value("ok",false),"close programmatic session");
}
void programmaticTextSession() {
    sdk::Session session(std::make_unique<RasterHost>(),{});
    const auto send=[&](const sdk::Json& input,std::span<const std::uint8_t> bytes=std::span<const std::uint8_t>{}){return sdk::Json::parse(session.call(input.dump(),bytes));};
    require(send({{"command","open"},{"documentId",std::string(32,'7')}}).value("ok",false),"text test open");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false),"text permission");
    std::ifstream fontStream(AXIOM_193_FONT_FIXTURE,std::ios::binary);
    const std::vector<std::uint8_t> font((std::istreambuf_iterator<char>(fontStream)),{});
    require(!font.empty(),"font fixture missing");
    const auto imported=send({{"command","text"},{"action","importFont"}},font);
    require(imported.value("ok",false),"import test font");
    require(send({{"command","text"},{"action","setCreationDefaults"},{"defaults",{{"font",imported.at("value").at("fontId")},{"color",{0,0,0,1}}}}}).value("ok",false),"set test font");
    const auto before=send({{"command","state"}}).at("value");
    const auto made=send({{"command","createTextObject"},{"x",20},{"y",30},{"width",180},{"content","Start"}});
    if (!made.value("ok",false)) throw std::runtime_error("text creation: "+made.dump());
    const auto id=made.at("objectId");
    const auto generation=[&]{return send({{"command","state"}}).at("value").at("generation");};
    const auto staleGeneration=generation();
    const auto updated=send({{"command","updateTextObject"},{"objectId",id},{"content","Done"},{"generation",staleGeneration}});
    require(updated.value("ok",false) && updated.at("changed").get<bool>(),"direct text update");
    require(send({{"command","updateTextObject"},{"objectId",id},{"content","stale"},{"generation",staleGeneration}}).value("code",std::string{})=="STALE","stale text update accepted");
    const auto read=send({{"command","readTextObject"},{"objectId",id}});
    require(read.value("ok",false) && read.at("value").at("content")=="Done","direct text read");
    const auto stable=send({{"command","state"}}).at("value").at("generation");
    const auto unchanged=send({{"command","updateTextObject"},{"objectId",id},{"content","Done"},{"generation",generation()}});
    require(unchanged.value("ok",false) && !unchanged.at("changed").get<bool>() && !unchanged.contains("commit") &&
            send({{"command","state"}}).at("value").at("generation")==stable,"text no-op created a commit");
    require(send({{"command","updateTextObject"},{"objectId",std::string(32,'6')},{"content","foreign"},{"generation",generation()}}).value("code",std::string{})=="STALE","foreign text target accepted");
    const auto state=send({{"command","state"}}).at("value");
    require(state.at("text")==before.at("text") && state.at("selected")==before.at("selected"),"text session disturbed");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false) &&
            send({{"command","readTextObject"},{"objectId",id}}).at("value").at("content")=="Start", "direct text undo");
    require(send({{"command","control"},{"kind","redo"}}).value("ok",false) &&
            send({{"command","readTextObject"},{"objectId",id}}).at("value").at("content")=="Done", "direct text redo");
    require(send({{"command","updateTextObject"},{"objectId",id},{"content","完成\n阶段"},{"generation",generation()}}).value("ok",false) &&
            send({{"command","readTextObject"},{"objectId",id}}).at("value").at("content")=="完成\n阶段", "Unicode multiline text");
    const auto table=send({{"command","table"},{"action","create"},{"x",5},{"y",5},{"rows",2},{"columns",2},{"generation",generation()}});
    require(table.value("ok",false),"create table for direct cell edit");
    const auto tableId=table.at("objectId");
    const auto cells=send({{"command","table"},{"action","read"},{"objectId",tableId}}).at("value");
    const auto cellBefore=send({{"command","state"}}).at("value");
    sdk::Json cell={{"command","updateTableCell"},{"objectId",tableId},{"rowId",cells.at("rows")[0].at("id")},
        {"columnId",cells.at("columns")[0].at("id")},{"content","阶段 one"},{"generation",generation()}};
    require(send(cell).value("code",std::string{})=="BUSY","active cell editor should reject direct edit");
    const auto editor=send({{"command","text"},{"action","snapshot"}}).at("value");
    require(send({{"command","text"},{"action","intent"},{"intent",{{"kind",2},{"clientId","17"},{"requestId","1"},{"target",editor.at("target")},{"token",editor.at("token")}}}}).value("ok",false),"finish cell editor");
    cell["generation"]=generation();
    const auto written=send(cell);
    if(!written.value("ok",false)||!written.value("changed",false)||!written.contains("commit"))throw std::runtime_error("direct cell write: "+written.dump());
    auto updatedCell=send({{"command","table"},{"action","read"},{"objectId",tableId}}).at("value");
    require(updatedCell.at("cells")[0].at("text")=="阶段 one" && send({{"command","state"}}).at("value").at("selected")==cellBefore.at("selected"),"direct cell readback and selection");
    require(send(cell).value("code",std::string{})=="STALE","stale cell write accepted");
    cell["generation"]=generation();const auto noChange=send(cell);
    require(noChange.value("ok",false)&&!noChange.at("changed").get<bool>()&&!noChange.contains("commit"),"cell no-op committed");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false) && send({{"command","table"},{"action","read"},{"objectId",tableId}}).at("value").at("cells")[0].at("text")=="", "cell undo");
    require(send({{"command","control"},{"kind","redo"}}).value("ok",false) && send({{"command","table"},{"action","read"},{"objectId",tableId}}).at("value").at("cells")[0].at("text")=="阶段 one", "cell redo");
    const auto priorSelection=send({{"command","state"}}).at("value").at("selected");
    const auto sticky=send({{"command","sticky"},{"action","create"},{"size",80},{"x",100},{"y",100},{"preserveSelection",true}});
    require(sticky.value("ok",false),"create sticky for direct text");
    const auto note=send({{"command","updateStickyText"},{"objectId",sticky.at("objectId")},{"content","Note"},{"generation",generation()}});
    require(note.value("ok",false)&&note.at("changed").get<bool>()&&!note.at("childId").is_null(),"create sticky text child");
    const auto child=note.at("childId");
    require(send({{"command","readTextObject"},{"objectId",child}}).at("value").at("content")=="Note"&&
       send({{"command","state"}}).at("value").at("selected")==priorSelection,"sticky text changed unrelated selection");
    const auto noopNote=send({{"command","updateStickyText"},{"objectId",sticky.at("objectId")},{"content","Note"},{"generation",generation()}});
    require(noopNote.value("ok",false)&&!noopNote.at("changed").get<bool>()&&!noopNote.contains("commit"),"sticky text no-op");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false)&&send({{"command","control"},{"kind","redo"}}).value("ok",false)&&
       send({{"command","readTextObject"},{"objectId",child}}).at("value").at("content")=="Note","sticky text history");
    require(send({{"command","close"}}).value("ok",false),"close text session");
}
void atomicShapeSession() {
    std::vector<std::uint8_t> bytes;
    sdk::SessionCallbacks callbacks; callbacks.context=&bytes;
    callbacks.operation=[](void* context,const std::uint8_t* data,std::size_t size) noexcept {
        *static_cast<std::vector<std::uint8_t>*>(context)={data,data+size};
    };
    sdk::Session session(std::make_unique<RasterHost>(),callbacks);
    const auto send=[&](const sdk::Json& input){return sdk::Json::parse(session.call(input.dump()));};
    require(send({{"command","open"},{"documentId",std::string(32,'a')},{"builtinFonts",false}}).value("ok",false),"atomic open");
    require(send({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false),"atomic permission");
    require(send({{"command","version"}}).at("features").at("scenePatchAtomic")==1,"atomic capability");
    require(send({{"command","data"},{"action","attach"},{"capacity",1}}).value("ok",false),"atomic data attach");
    const auto before=send({{"command","state"}}).at("value");
    const sdk::Json basis={{"documentId",before.at("documentId")},{"target",before.at("target")},{"generation",before.at("generation")}};
    const sdk::Json shape={{"id",std::string(31,'0')+"1"},{"kind","shape"},{"transform",{1,0,0,1,10,20}},
      {"shape","rectangle"},{"width",30},{"height",40},{"style",{{"fill",{1,1,1,1}},{"stroke",{0,0,0,1}},
      {"fillEnabled",true},{"strokeEnabled",true},{"strokeWidth",1},{"opacity",1}}}};
    auto second=shape; second["id"]=std::string(31,'0')+"2";
    sdk::Json request={{"command","insertSceneShapesAtomic"},{"basis",basis},{"objects",{shape,second}}};
    auto invalid=request;invalid["objects"][1]["width"]=-1;
    require(!send(invalid).value("ok",true) && bytes.empty() && send({{"command","state"}}).at("value").at("generation")==before.at("generation"),"atomic invalid write");
    auto foreign=request;foreign["basis"]["target"]["viewEpoch"]="999";
    require(send(foreign).value("code",std::string{})=="STALE" && bytes.empty(),"atomic target fence");
    const auto receipt=send(request);
    const auto decoded=semantic::SemanticCodec::decodeProtobufOperation(bytes);
    require(receipt.value("ok",false) && receipt.value("changed",false) && receipt.contains("commit") && decoded.ok() &&
      std::get<semantic::InsertObjectsOp>(decoded.operation.payload).objects.size()==2,"atomic session insert");
    require(send(request).value("code",std::string{})=="STALE","atomic stale fence");
    const auto fullState=send({{"command","state"}}).at("value");
    const auto fullData=send({{"command","data"},{"action","status"}}).at("value");
    auto next=request;next["basis"]["generation"]=fullState.at("generation");
    next["objects"][0]["id"]=std::string(31,'0')+"3";
    next["objects"][1]["id"]=std::string(31,'0')+"4";
    require(!send(next).value("ok",true) && send({{"command","state"}}).at("value").at("generation")==fullState.at("generation") &&
      send({{"command","state"}}).at("value").at("objects")==2 &&
      send({{"command","data"},{"action","status"}}).at("value")==fullData,"full DataPort must reject before write");
    const auto packet=send({{"command","data"},{"action","next"}}).at("value");
    require(send({{"command","data"},{"action","release"},{"packet",packet}}).value("ok",false),"release atomic packet");
    require(send({{"command","control"},{"kind","undo"}}).value("ok",false) &&
      send({{"command","state"}}).at("value").at("objects")==0,"atomic session undo");
    const auto undoPacket=send({{"command","data"},{"action","next"}}).at("value");
    require(send({{"command","data"},{"action","release"},{"packet",undoPacket}}).value("ok",false),"release undo packet");
    require(send({{"command","control"},{"kind","redo"}}).value("ok",false) &&
      send({{"command","state"}}).at("value").at("objects")==2,"atomic session history");
}
}
int main(){
    frameTransactionSession(false);
    frameTransactionSession(true);
    frameCheckpointSession(false);
    frameCheckpointSession(true);
    componentOwnerPreparationSession();
    frameRequestReentrantCloseSession();
    frameRequestReplacedSinkSession();
    atomicShapeSession();
    programmaticSession();
    programmaticTextSession();
    programmaticImageSession();
    std::vector<std::uint8_t> lastOperation;
    sdk::SessionCallbacks callbacks;callbacks.context=&lastOperation;
    callbacks.operation=[](void* context,const std::uint8_t* data,std::size_t size)noexcept{
        *static_cast<std::vector<std::uint8_t>*>(context)={data,data+size};
    };
    sdk::Session session(std::make_unique<RasterHost>(),callbacks);
    const auto call=[&](sdk::Json j){const auto reply=sdk::Json::parse(session.call(j.dump()));require(reply.value("ok",false),reply.dump().c_str());return reply;};
    call({{"command","open"},{"documentId",std::string(32,'9')},{"builtinFonts",false}});
    const auto diagnostic = [&](const char* action) {
        return call({{"command", "diagnostics"}, {"action", action}}).at("value");
    };
    const auto setPreviewColor = [&](const sdk::Json& color) {
        return call({{"command", "diagnostics"}, {"action", "setInkPreviewColor"}, {"color", color}}).at("value");
    };
    const auto initialState = call({{"command", "state"}}).at("value");
    const auto initialBrush = call({{"command", "readInkBrush"}}).at("value");
    require(initialState.at("eraserMode")==1,"the first eraser should remove whole objects");
    require(initialBrush.is_object() && initialBrush.at("size")==4 && initialBrush.at("thinning")==0 &&
            initialBrush.at("roundMode")==2, "a new SDK session starts with the fixed-width handdrawn pen");
    const auto readMode = [&] {
        return call({{"command", "boardColorMode"}, {"action", "read"}}).at("value");
    };
    const auto setMode = [&](const char* mode) {
        return call({{"command", "boardColorMode"}, {"action", "set"}, {"mode", mode}}).at("value");
    };
    require(readMode() == "light" && call({{"command","version"}}).at("features").at("boardColorMode") == 1,
            "original document colors must be the default");
    require(setMode("dark") == "dark" && setMode("dark") == "dark" && readMode() == "dark",
            "setting the same presentation mode twice must be idempotent");
    for (const auto& mode : {sdk::Json("auto"), sdk::Json(1), sdk::Json(false), sdk::Json(nullptr)}) {
        const sdk::Json request{{"command", "boardColorMode"}, {"action", "set"}, {"mode", mode}};
        require(sdk::Json::parse(session.call(request.dump())).at("code") == "INVALID_ARGUMENT",
                "unsupported board color mode accepted");
    }
    const std::vector<std::uint8_t> extraBytes{1};
    require(sdk::Json::parse(session.call(R"({"command":"boardColorMode","action":"set","mode":"light"})",
                                          extraBytes)).at("code") == "INVALID_ARGUMENT",
            "unexpected binary payload accepted");
    require(readMode() == "dark" && setMode("light") == "light" && lastOperation.empty() &&
            call({{"command","state"}}).at("value") == initialState, "color mode mutated document or camera");
    require(diagnostic("readInkPreviewColor").is_null(), "ink preview must follow committed paint by default");
    const auto tint = sdk::Json::array({.125, .75, .25, .5});
    require(setPreviewColor(tint) == tint && diagnostic("readInkPreviewColor") == tint,
            "fixed ink preview paint round trip");
    require(call({{"command","version"}}).at("features").at("inkPreviewHold") == 1 &&
            diagnostic("readInkPreviewHoldMs") == 0, "default preview hold");
    const auto hold = [](const sdk::Json& ms) {
        return sdk::Json{{"command","diagnostics"},{"action","setInkPreviewHoldMs"},{"ms",ms}};
    };
    for (const int ms : {250, 251, 1000, 0, 93})
        require(call(hold(ms)).at("value") == ms && diagnostic("readInkPreviewHoldMs") == ms,
                "preview hold round trip");
    for (const auto& invalid : sdk::Json::array({-1, 1001, 1.5, true, nullptr, "80"}))
        require(sdk::Json::parse(session.call(hold(invalid).dump())).at("code") == "INVALID_ARGUMENT",
                "invalid hold accepted");
    require(sdk::Json::parse(session.call(hold(1).dump(), extraBytes)).at("code") == "INVALID_ARGUMENT" &&
            diagnostic("readInkPreviewHoldMs") == 93 && diagnostic("readInkPreviewColor") == tint,
            "rejected hold must preserve live presentation options");
    for (const auto& invalid : {sdk::Json::array({0, 1, 0}), sdk::Json::array({0, false, 0, 1}),
                                sdk::Json::array({0, 1.1, 0, 1}), sdk::Json::array({0, 1, 0, -.01})}) {
        const auto request = sdk::Json{{"command", "diagnostics"}, {"action", "setInkPreviewColor"}, {"color", invalid}};
        const auto reply = sdk::Json::parse(session.call(request.dump()));
        require(!reply.value("ok", true) && reply.at("code") == "INVALID_ARGUMENT",
                "invalid ink preview paint must be rejected");
        require(diagnostic("readInkPreviewColor") == tint, "invalid preview setting changed paint");
    }
    require(setPreviewColor(nullptr).is_null() && diagnostic("readInkPreviewColor").is_null(),
            "captured ink preview paint round trip");
    const auto updatedState = call({{"command", "state"}}).at("value");
    for (const char* key : {"generation", "objects", "canUndo", "canRedo"})
        require(updatedState.at(key) == initialState.at(key), "preview setting changed document or history");
    require(lastOperation.empty() && call({{"command", "readInkBrush"}}).at("value") == initialBrush,
            "preview setting published an operation or changed brush defaults");
    const auto presetConfig = [&](const char* profile, unsigned revision) {
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",revision}});
        return call({{"command","readInkBrush"}}).at("value");
    };
    require(presetConfig("round-handdrawn",7)==initialBrush, "startup brush and current round preset diverged");
    auto regular=presetConfig("round-regular",5);
    require(regular.at("size")==4 && regular.at("roundMode")==1, "fixed round width");
    regular["size"]=9;
    call({{"command","control"},{"kind","inkBrush"},{"value",regular}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==9, "fixed round width override");
    const auto oldRound=presetConfig("round-handdrawn",6);
    require(oldRound.at("size")==16 && oldRound.at("thinning")==.5 &&
            presetConfig("fountain-pen-v1",9).at("size")==8 && presetConfig("pencil-compact-v1",3).at("size")==16 &&
            presetConfig("chalk-compact-v1",5).at("size")==24, "previous presets changed");
    const auto laserDefaults=presetConfig("laser-transient",3);
    require(laserDefaults.at("size")==16 && laserDefaults.at("opacity")==.75 &&
            laserDefaults.at("laserTailLength")==4000 && laserDefaults.at("laserFadeMs")==4000,
            "updated laser trail length and lifetime");
    call({{"command","control"},{"kind","eraser"},{"mode",2}});
    call({{"command","control"},{"kind","tool"},{"value",0}});
    call({{"command","control"},{"kind","tool"},{"value",2}});
    require(call({{"command","state"}}).at("value").at("eraserMode")==2, "reselecting eraser retains partial mode");
    call({{"command","control"},{"kind","eraser"},{"mode",1}});
    std::uint64_t timestamp=1'000'000;
    unsigned pointer=1;
    for(const auto profile:{"round-regular","round-handdrawn","marker-compact-v1","chalk-compact-v1","crayon-wax-v1","watercolor-lite-v1","laser-transient"}){
        const bool laser=std::string_view(profile)=="laser-transient";
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",laser?2:1}});
        const auto c=call({{"command","readInkBrush"}}).at("value");require(c.at("pressureSource")==1,"native default pressure source");
        if(laser)require(c.at("size")==16&&c.at("opacity")==.75&&c.at("laserTailLength")==1500&&
            c.at("laserFadeMs")==1500,"native laser preset defaults");
        call({{"command","control"},{"kind","inkBrush"},{"value",c}});
        const auto count=call({{"command","state"}}).at("value").at("objects");
        for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",90},{"pressure",.99},{"pressureAvailable",false}});}
        const auto state=call({{"command","state"}}).at("value");
        require(state.at("objects").get<unsigned>()==count.get<unsigned>()+(laser?0:1),"native family canonical mutation");
        const auto snapshot=call({{"command","snapshot"},{"generation",state.at("generation")},{"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}}});
        require(!session.bytes().empty()&&snapshot.contains("checkpointDigest"),"native snapshot bytes");++pointer;
    }
    // Editing public controls after selecting visual revision 2 must preserve
    // its private evaluator/resource binding through real operation encoding.
    call({{"command","control"},{"kind","preset"},{"profileId","chalk-compact-v1"},{"revision",2}});
    auto config=call({{"command","readInkBrush"}}).at("value");config["size"]=30;
    call({{"command","control"},{"kind","inkBrush"},{"value",config}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==30,"visual preset config edit rejected");
    for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",130},{"pressure",.99},{"pressureAvailable",false}});}
    const auto visual=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(visual.ok(),"visual operation encoding");
    const auto& bound=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(visual.operation.payload).object.content).stroke.config;
    require(bound.algorithmVersion==2&&bound.materialVersion==2&&bound.materialResourceId==foundation::kInkMaterialV2ResourceId,"public config edit reverted visual preset binding");
    // Real SDK decoding must admit the shared vector controls, preserve them
    // through AddStroke, and not inflate the last knot on a delayed release.
    call({{"command","control"},{"kind","preset"},{"profileId","round-handdrawn"},{"revision",2}});
    auto tuned=call({{"command","readInkBrush"}}).at("value");
    tuned["thinning"]=.99;tuned["streamline"]=.13;tuned["smoothing"]=.61;
    tuned["easing"]=1;tuned["pressureModel"]=2;
    tuned["startTaper"]=0;tuned["endTaper"]=16;tuned["startCap"]=true;tuned["endCap"]=true;
    call({{"command","control"},{"kind","inkBrush"},{"value",tuned}});
    const auto tuning=call({{"command","readInkBrush"}}).at("value");
    for(const char* key:{"thinning","streamline","smoothing","easing","pressureModel","startTaper","endTaper","startCap","endCap"})
        require(tuning.at(key)==tuned.at(key),"vector tuning readback lost a parameter");
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){timestamp+=phase==2?200'000'000:10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",phase?180:30},{"y",180},{"pressure",.5},{"pressureAvailable",false}});}
    const auto tunedOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(tunedOperation.ok(),"tuned operation encoding");
    const auto& stroke=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(tunedOperation.operation.payload).object.content).stroke;
    require(stroke.config.algorithmVersion==4&&stroke.config.signalVersion==3,"public tuning promotion missed quality evaluator");
    require(stroke.knots.back().pressure<=stroke.knots.front().pressure,"stationary release inflated pressure");

    call({{"command","control"},{"kind","preset"},{"profileId","round-handdrawn"},{"revision",7}});
    auto round=call({{"command","readInkBrush"}}).at("value");
    require(round.at("size")==4&&round.at("opacity")==1&&round.at("thinning")==0&&
        round.at("streamline")==0&&round.at("smoothing")==.5,"general round pen defaults");
    round["size"]=8;
    call({{"command","control"},{"kind","inkBrush"},{"value",round}});
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",195},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto roundOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(roundOperation.ok(),"general round pen operation encoding");
    const auto& roundConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(roundOperation.operation.payload).object.content).stroke.config;
    require(roundConfig.algorithmVersion==4&&roundConfig.size==8&&roundConfig.thinning==0&&
        std::lround(roundConfig.color[0]*255)==10&&std::lround(roundConfig.color[1]*255)==62&&
        std::lround(roundConfig.color[2]*255)==219,
        "general round pen did not retain its evaluator, width and color in AddStroke");

    call({{"command","control"},{"kind","preset"},{"profileId","highlighter-compact-v1"},{"revision",1}});
    auto highlighter=call({{"command","readInkBrush"}}).at("value");
    require(highlighter.at("family")==2&&highlighter.at("size")==24&&
        std::abs(highlighter.at("opacity").get<double>()-.45)<1e-6&&
        highlighter.at("markerAngle")==std::numbers::pi/4&&highlighter.at("markerFlatness")==.6&&
        highlighter.at("thinning")==0&&highlighter.at("streamline")==0&&highlighter.at("smoothing")==.5&&
        highlighter.at("startTaper")==0&&highlighter.at("endTaper")==0&&
        highlighter.at("startCap")==false&&highlighter.at("endCap")==false&&
        highlighter.at("pressureSource")==1&&highlighter.at("pressureModel")==2&&highlighter.at("easing")==1,
        "highlighter defaults");
    highlighter["size"]=32;
    call({{"command","control"},{"kind","inkBrush"},{"value",highlighter}});
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",220+10*phase},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto highlightOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(highlightOperation.ok(),"highlighter operation encoding");
    const auto& highlightConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(highlightOperation.operation.payload).object.content).stroke.config;
    require(highlightConfig.family==foundation::InkFamily::kMarker&&highlightConfig.algorithmVersion==4&&
        highlightConfig.size==32&&highlightConfig.markerAngle==std::numbers::pi/4&&highlightConfig.markerFlatness==.6&&
        !highlightConfig.startCap&&!highlightConfig.endCap&&std::abs(highlightConfig.opacity-.45)<1e-6&&
        std::lround(highlightConfig.color[0]*255)==255&&std::lround(highlightConfig.color[1]*255)==235&&
        std::lround(highlightConfig.color[2]*255)==59,"highlighter stroke lost its preset parameters");

    call({{"command","control"},{"kind","preset"},{"profileId","fountain-pen-v1"},{"revision",6}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==10,"existing fountain pen revision changed");
    const auto presets=call({{"command","presets"}}).at("value");
    require(std::any_of(presets.begin(),presets.end(),[](const auto& preset){
        return preset.at("profileId")=="fountain-pen-v1"&&preset.at("revision")==10;
    }),"dense fountain preset missing from the consumer catalog");
    call({{"command","control"},{"kind","preset"},{"profileId","fountain-pen-v1"},{"revision",10}});
    auto fountain=call({{"command","readInkBrush"}}).at("value");
    require(fountain.at("family")==1&&fountain.at("size")==4&&fountain.at("color")==sdk::Json::array({0,0,0,1}),
            "fountain pen defaults");
    fountain["size"]=12;
    call({{"command","control"},{"kind","inkBrush"},{"value",fountain}});
    const auto verticalPressure=[&](int startY,int stepY){
        ++pointer;
        for(unsigned i=0;i<=12;++i){
            timestamp+=10'000'000;
            call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
                {"phase",i==0?0:i==12?2:1},{"x",200},{"y",startY+int(i)*stepY},
                {"pressure",.5},{"pressureAvailable",false}});
        }
        const auto decoded=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
        require(decoded.ok(),"fountain pen operation encoding");
        const auto& stroke=std::get<semantic::CompactStrokeContent>(
            std::get<semantic::AddStrokeOp>(decoded.operation.payload).object.content).stroke;
        require(stroke.config.size==12&&stroke.config.color==std::array<double,4>{0,0,0,1}&&
                stroke.config.signalVersion==5&&stroke.knots.size()>=2,
                "fountain pen changed preset during width edit");
        return stroke.knots[stroke.knots.size()/2].pressure;
    };
    const auto down=verticalPressure(35,7), up=verticalPressure(119,-7);
    require(down>49000&&up<16000,"fountain pen downstroke must be thicker than its upstroke");

    unsigned latestPencilRevision=0;
    for(const auto& preset:presets){
        if(preset.at("profileId")=="pencil-compact-v1")
            latestPencilRevision=std::max(latestPencilRevision,preset.at("revision").get<unsigned>());
    }
    call({{"command","control"},{"kind","preset"},{"profileId","pencil-compact-v1"},{"revision",latestPencilRevision}});
    ++pointer;
    for(unsigned i=0;i<=10;++i){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",i==0?0:i==10?2:1},{"x",20+20*i},{"y",155},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto fastPencilOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(fastPencilOperation.ok(),"fast graphite stroke operation encoding");
    const auto& fastPencil=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(fastPencilOperation.operation.payload).object.content).stroke;
    require(fastPencil.config.materialResourceId==foundation::kInkPencilGraphiteResourceId&&
        fastPencil.config.size==12&&fastPencil.config.thinning==1&&fastPencil.config.minWidthRatio==.1&&
        fastPencil.config.maxWidthRatio==1,"default fast pencil stroke changed its graphite material or nominal width range");
    require(fastPencil.knots.size()>2&&fastPencil.knots.back().pressure>=13107,
        "fast default Pencil collapses below the simulated pressure floor");

    call({{"command","control"},{"kind","preset"},{"profileId","pencil-compact-v1"},{"revision",2}});
    auto pencil=call({{"command","readInkBrush"}}).at("value");
    require(pencil.at("size")==16&&pencil.at("thinning")==1&&pencil.at("minWidthRatio")==.1&&
        pencil.at("maxWidthRatio")==1&&pencil.at("pressureModel")==2,"historical pencil defaults");
    pencil["minWidthRatio"]=.25;pencil["maxWidthRatio"]=3;
    call({{"command","control"},{"kind","inkBrush"},{"value",pencil}});
    const auto adjustedPencil=call({{"command","readInkBrush"}}).at("value");
    require(adjustedPencil.at("minWidthRatio")==.25&&adjustedPencil.at("maxWidthRatio")==3,"pencil limits lost in readback");
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",175},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto pencilOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(pencilOperation.ok(),"graphite operation encoding");
    const auto& pencilConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(pencilOperation.operation.payload).object.content).stroke.config;
    require(pencilConfig.materialResourceId==foundation::kInkPencilGraphiteResourceId&&
        pencilConfig.minWidthRatio==.25&&pencilConfig.maxWidthRatio==3,"pencil tuning lost its captured graphite binding");
    pencil["maxWidthRatio"]=.2;
    const auto invalidPencil=sdk::Json::parse(session.call(sdk::Json{{"command","control"},{"kind","inkBrush"},{"value",pencil}}.dump()));
    require(!invalidPencil.value("ok",true)&&call({{"command","readInkBrush"}}).at("value")==adjustedPencil,
        "inverted pencil limits changed live config");
    pencil["maxWidthRatio"]=3.01;
    require(!sdk::Json::parse(session.call(sdk::Json{{"command","control"},{"kind","inkBrush"},{"value",pencil}}.dump())).value("ok",true),
        "accepted pencil maximum beyond three times the size");
    pencil["minWidthRatio"]=0;pencil["maxWidthRatio"]=0;
    call({{"command","control"},{"kind","inkBrush"},{"value",pencil}});
    require(call({{"command","readInkBrush"}}).at("value").at("maxWidthRatio")==0,"zero pencil width limit rejected");

    for(unsigned revision:{6U,7U,8U}){
        call({{"command","control"},{"kind","preset"},{"profileId","crayon-wax-v1"},{"revision",revision}});
        auto wax=call({{"command","readInkBrush"}}).at("value");
        require(wax.at("size")== (revision==8 ? 18 : 16),"crayon preset default width");
        wax["size"]=24;
        wax["thinning"]=.5;
        call({{"command","control"},{"kind","inkBrush"},{"value",wax}});
        ++pointer;
        for(unsigned phase:{0U,1U,2U}){
            timestamp+=10'000'000;
            call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},
                {"x",30+40*phase},{"y",210},{"pressure",.5},{"pressureAvailable",false}});
        }
        const auto operation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
        require(operation.ok(),"wax operation encoding");
        const auto& bound=std::get<semantic::CompactStrokeContent>(
            std::get<semantic::AddStrokeOp>(operation.operation.payload).object.content).stroke.config;
        const auto material=revision>=7?foundation::kInkMottledCrayonResourceId:foundation::kInkDryEdgeCrayonResourceId;
        require(bound.materialResourceId==material&&bound.thinning==.5,"SDK config edit discarded the selected crayon material");
        require(std::lround(bound.color[0]*255)==224&&std::lround(bound.color[1]*255)==49&&
            std::lround(bound.color[2]*255)==49,"crayon did not retain default red in AddStroke");
    }
    for(const auto profile:{"chalk-compact-v1","watercolor-lite-v1"}){
        const bool chalk=std::string_view(profile)=="chalk-compact-v1";
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",chalk?6:4}});
        auto config=call({{"command","readInkBrush"}}).at("value");config["thinning"]=.4;config["streamline"]=.2;
        call({{"command","control"},{"kind","inkBrush"},{"value",config}});
        ++pointer;for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",210},{"pressure",.5},{"pressureAvailable",false}});}
        const auto decoded=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);require(decoded.ok(),"drywet operation codec");
        const auto& bound=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(decoded.operation.payload).object.content).stroke.config;
        require(bound.algorithmVersion==6&&bound.materialVersion==(chalk?7:10)&&bound.thinning==.4,
                "SDK lost pressure texture evaluator");
        if(chalk)require(bound.size==12&&std::lround(bound.color[0]*255)==47&&std::lround(bound.color[1]*255)==158&&
            std::lround(bound.color[2]*255)==68,"chalk did not retain default green in AddStroke");
        else require(std::lround(bound.color[0]*255)==115&&std::lround(bound.color[1]*255)==185&&
            std::lround(bound.color[2]*255)==239,"watercolor did not retain default light blue in AddStroke");
    }
    const auto before=call({{"command","state"}}).at("value").at("generation");
    const auto rejected=sdk::Json::parse(session.call(R"({"command":"control","kind":"inkBrush","value":{"family":7}})"));
    require(!rejected.value("ok",true)&&call({{"command","state"}}).at("value").at("generation")==before,"invalid native config mutated document");
    const auto stateNow=[&] {return call({{"command","state"}}).at("value");};
    require(call({{"command","version"}}).at("features").at("clearInk")==1, "missing ink clear support");
    for (unsigned size : {24,40,56,72,80}) {
        call({{"command","control"},{"kind","eraser"},{"mode",2},{"diameter",size}});
        require(stateNow().at("eraserDiameter")==size, "eraser diameter did not round trip");
    }
    call({{"command","control"},{"kind","eraser"},{"mode",1}});
    require(stateNow().at("eraserDiameter")==80 && stateNow().at("generation")==before, "mode reset diameter or edited board");
    const auto inkCount=stateNow().at("inkStrokeCount").get<unsigned>();
    require(inkCount>1 && stateNow().at("objects")==inkCount, "committed vector and material ink count");
    call({{"command","control"},{"kind","shape"},{"value",0}});
    ++pointer;
    for (unsigned phase:{0U,1U,2U}) {
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
              {"phase",phase},{"x",15+55*phase},{"y",25+30*phase},{"pressure",.5}});
        if(!phase)require(!sdk::Json::parse(session.call(R"({"command":"control","kind":"clearInk"})")).at("ok").get<bool>(),
                          "clear accepted while drawing");
    }
    require(stateNow().at("objects")==inkCount+1,"missing non-ink object");
    call({{"command","control"},{"kind","clearInk"}});
    const auto cleared=stateNow();
    require(cleared.at("objects")==1 && cleared.at("inkStrokeCount")==0,"clear must preserve non-ink objects");
    const auto deletion=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(deletion.ok() && std::get<semantic::DeleteObjectsOp>(deletion.operation.payload).object_ids.size()==inkCount,
            "clear must commit one deletion of ink only");
    call({{"command","control"},{"kind","clearInk"}});
    require(stateNow().at("generation")==cleared.at("generation"), "empty clear changed history");
    call({{"command","control"},{"kind","undo"}});
    require(stateNow().at("objects")==inkCount+1 && stateNow().at("inkStrokeCount")==inkCount, "undo did not restore all ink");
    call({{"command","control"},{"kind","redo"}});
    require(stateNow().at("objects")==1 && stateNow().at("inkStrokeCount")==0, "redo affected other objects");
    call({{"command","close"}});
    std::cout<<"InkV2NativeSession: brush presets, default simulated, real ingress, snapshot, invalid rejection PASS\n";
}
