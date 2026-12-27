// Private verification executable. The browser receives only checkpoints
// captured from accepted operations, never an editor handle or a creation API.
#include "session.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/semantic/codec.hpp"
#include "frame_layout_audited_text.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace canvas;
using namespace canvas::semantic;
using sdk::Json;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class Raster final : public sdk::SessionPlatform {
    runtime::RuntimeComposition* owner_ = nullptr;
public:
    Json open(runtime::RuntimeComposition& owner, const Json&) override {
        owner_ = &owner;
        return {{"ok", owner.bindSurface(256, 256)}};
    }
    bool resize(float w, float h, float) override { return owner_ && owner_->bindSurface(unsigned(w), unsigned(h)); }
    bool lose() override { return false; }
    Json frame(bool) override { return {{"ok", owner_ && owner_->ownerPump()}}; }
    bool shutdown() override { return true; }
    void release() noexcept override { owner_ = nullptr; }
    std::uint64_t nowNs() const noexcept override { return 1000000000; }
};

Json call(sdk::Session& s, const Json& request, std::span<const std::uint8_t> bytes = {}) {
    const auto result = Json::parse(s.call(request.dump(), bytes));
    if (!result.value("ok", false)) throw std::runtime_error(request.dump() + " " + result.dump());
    return result;
}

void pixels(sdk::Session& s, bool transparent) {
    Json options{{"format","png"},{"padding",0},{"scale",1},{"background","transparent"}};
    if (!transparent) {
        options["bounds"] = {-5,-5,125,45};
        options["background"] = {1,0,1,1};
    }
    const auto result = call(s, {{"command","exportImage"},{"options",options}}).at("value");
    const int w = transparent ? 256 : 130, h = transparent ? 256 : 50;
    check(result.at("mimeType") == "image/png" && result.at("width") == w && result.at("height") == h,
          "export bounds");
    runtime::MemoryResourceProvider resources;
    const ResourceId key{ObjectId::fromUint64(1)};
    resources.publish(key.value, Bytes(s.bytes().begin(), s.bytes().end()));
    render::ImageResourceResolver decoder(resources);
    const auto image = decoder.resolve(key);
    check(image && image->state == render::ImageResourceState::kReady && image->width == w &&
          image->height == h && image->rgba.size() == std::size_t(w * h * 4), "PNG decode");
    for (std::size_t i = 0; i < image->rgba.size(); ++i)
        check(image->rgba[i] == (transparent || i % 4 == 1 ? 0 : 255), "unexpected Frame pixels");
}

void projected(sdk::Session& session, ObjectId id, double width) {
    using namespace interaction::internal;
    auto& core = runtime::RuntimePlatformAccess::core(*session.composition());
    auto& editor = core.qualificationRuntime();
    const auto view = editor.captureSemanticReadView();
    check(view && view->documentId() && view->resourceEpoch() && view->manifestRevision(), "missing owner basis");
    const FrameReadBasis basis{*view->documentId(), view->generation(), *view->resourceEpoch(), *view->manifestRevision()};
    const auto layout = calculateAuditedFrameCandidate(core, editor, *view, id, basis);
    check(layout.status == FrameCandidateStatus::kNeedsFinalValidation && layout.boxes.size() == 1 &&
          layout.boxes[0].id == id && layout.boxes[0].width == width && layout.boxes[0].height == 30,
          "accepted owner layout");
    // Independently query the published Scene. Never feed diagnostic geometry to it.
    const auto camera = editor.viewportGesture();
    const auto select = [&](double x) {
        return editor.selectAtViewPoint(camera.translationX + camera.scale * x,
                                        camera.translationY + camera.scale * 15);
    };
    check(editor.setSelectionMode(true) && select(width + 10) && !editor.selectedObjectCount() &&
          select(width - 10) && editor.selectedPrimaryObject() == id, "published extent");
    pixels(session, true);
    pixels(session, false);
    check(editor.setSelectionMode(false) && view->isCurrent(), "projection read changed owner");
}

void reopen(const Json& fixture, const interaction::CanvasEditingRuntime* source = nullptr) {
    const auto& metadata = fixture.at("metadata");
    const auto& document = fixture.at("documentId");
    const auto bytes = fixture.at("bytes").get<Bytes>();
    sdk::Session fresh(std::make_unique<Raster>());
    call(fresh, {{"command","open"},{"documentId",document},{"restore",metadata}}, bytes);
    auto& restored = runtime::RuntimePlatformAccess::core(*fresh.composition()).qualificationRuntime();
    check((!source || restored.snapshotObjects() == source->snapshotObjects()) &&
          !restored.canonicalCommitOrdinal() && restored.presentCanonicalFrame(1, 0, false), "fresh owner");
    const auto state = call(fresh, {{"command","state"}}).at("value");
    check(state.at("documentId") == document && state.at("objects") == (fixture.at("retired").get<bool>() ? 0 : 1) &&
          state.at("generation") == "0" && !state.at("canUndo").get<bool>() && !state.at("canRedo").get<bool>(),
          "restored Session state");
    pixels(fresh, true);
    pixels(fresh, false);
    const auto saved = call(fresh, {{"command","snapshot"},{"generation","0"},
        {"documentRevision",metadata.at("documentRevision")},{"recoveryFrontier",metadata.at("recoveryFrontier")}});
    check(saved.at("throughCommit").at("ordinal") == "0" &&
          std::equal(bytes.begin(), bytes.end(), fresh.bytes().begin(), fresh.bytes().end()), "checkpoint drift");
    call(fresh, {{"command","close"}});
}

Json run(bool hug) {
    const std::string document(32, hug ? '6' : '7');
    sdk::Session s(std::make_unique<Raster>());
    call(s, {{"command","open"},{"documentId",document}});
    call(s, {{"command","multi"},{"action","permission"},{"mode",1}});
    auto& editor = runtime::RuntimePlatformAccess::core(*s.composition()).qualificationRuntime();
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 100};
    frame.height = {DesignSizing::kHug, {}};
    frame.padding_top = 12;
    frame.padding_bottom = 18;
    frame.padding_left = 25;
    frame.padding_right = 35;
    frame.main_align = frame.cross_align = DesignAlign::kStart;
    const auto create = [&](const FrameContentV1& f) { return editor.createEmptyFrame(f, OrderKey({1}), {}); };
    check(!create(frame), "unattached creation");
    call(s, {{"command","data"},{"action","attach"},{"capacity",1}});
    const auto status = [&] { return call(s, {{"command","data"},{"action","status"}}).at("value"); };
    const auto before = status();
    const auto revision = editor.sceneRevision();
    auto nested = frame;
    nested.children = {{ObjectId::fromUint64(13), DesignDimension{DesignSizing::kFill, {}}, {}}};
    check(!create(nested), "unowned child constraint accepted");
    auto overflow = frame;
    overflow.padding_left = 600000;
    overflow.padding_right = 600000;
    check(!create(overflow), "over-budget fixed-axis padding published");
    check(status() == before && !editor.semanticObjectCount() && !editor.canUndo() && !editor.canRedo() &&
          editor.sceneRevision() == revision && !editor.canonicalCommitOrdinal() && !editor.semanticGeneration().value(),
          "rejection changed Session");
    if (hug) frame.width = {DesignSizing::kHug, {}};
    const auto id = create(frame);
    check(id && editor.canUndo() && editor.sceneRevision() > revision, "first Frame admission");
    const auto drain = [&](unsigned ordinal) {
        const auto packet = call(s, {{"command","data"},{"action","next"}}).at("value");
        const auto decoded = SemanticCodec::decodeProtobufOperation(Bytes(s.bytes().begin(), s.bytes().end()));
        check(decoded.ok() && packet.at("commit").at("ordinal") == std::to_string(ordinal) &&
              editor.canonicalCommitOrdinal() == ordinal && editor.semanticGeneration().value() == ordinal,
              "missing committed packet");
        const auto& edit = std::get<EditDesignStateOpV1>(decoded.operation.payload);
        check(edit.objects.size() == 1 && edit.objects.front().object_id == *id &&
              edit.after && edit.after->document_identities.size() == 1, "wrong object inventory");
        call(s, {{"command","data"},{"action","release"},{"packet",packet}});
    };
    drain(1);
    const auto accepted = status();
    const auto scene = editor.sceneRevision();
    check(!create(frame) && !create(nested) && status() == accepted && editor.sceneRevision() == scene &&
          editor.semanticObjectCount() == 1 && editor.canUndo(), "second Frame bypassed first-object gate");
    projected(s, *id, hug ? 60 : 100);
    Json checkpoints = Json::array();
    for (unsigned ordinal : {2U, 3U}) {
        const bool retired = ordinal == 2;
        call(s, {{"command","control"},{"kind",retired ? "undo" : "redo"}});
        drain(ordinal);
        check(editor.loseSurface() && editor.rebindSurface() &&
              editor.presentCanonicalFrame(editor.nextCanonicalFrameId(), 0, false), "surface recovery");
        if (!retired) projected(s, *id, hug ? 60 : 100);
        const auto rev = std::to_string(ordinal);
        const Bytes frontier{8,1,16,1,24,static_cast<std::uint8_t>(ordinal)};
        const auto saved = call(s, {{"command","snapshot"},{"generation",rev},{"documentRevision",rev},
                                     {"recoveryFrontier",frontier}});
        const Bytes bytes(s.bytes().begin(), s.bytes().end());
        const auto decoded = SnapshotCodec::decode(bytes, SnapshotCapability::kCurrent);
        check(saved.at("throughCommit").at("ordinal") == rev && decoded.ok() &&
              decoded.snapshot->design_state && decoded.snapshot->objects.empty() == retired &&
              decoded.snapshot->design_state->document_identities.front().retired_by.has_value() == retired,
              "saved live/retired lineage");
        const Json metadata{{"documentRevision",rev},{"recoveryFrontier",frontier},
                            {"checkpointDigest",saved.at("checkpointDigest")},{"resourceBinding","1"}};
        checkpoints.push_back({{"documentId",document},{"retired",retired},{"metadata",metadata},{"bytes",bytes}});
        reopen(checkpoints.back(), &editor);
    }
    call(s, {{"command","close"}});
    return checkpoints;
}
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--reopen") {
        Json cases;
        std::cin >> cases;
        for (const auto* sizing : {"fixed","hug"}) {
            const auto& pair = cases.at(sizing);
            check(pair.size() == 2 && pair.at(0).at("retired") == true && pair.at(1).at("retired") == false,
                  "missing retired/live pair");
            for (const auto& fixture : pair) reopen(fixture);
        }
        std::cout << "4 cross-target reopens passed\n";
        return 0;
    }
    check(argc == 1, "expected --reopen or no arguments");
    const auto fixed = run(false);
    const auto hug = run(true);
    std::cout << Json{{"fixed",fixed},{"hug",hug}}.dump() << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
