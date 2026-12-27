// Private Session consumer. All positive fixtures originate in this executable
// from a first component receipt and the same owner's accepted design intents.
#include "session.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "document_variable_theme_intent.hpp"
#include "document_variable_instance_colors.hpp"
#include "document_variable_object_values.hpp"
#include "document_variable_frame_values.hpp"
#include "first_component_intent.hpp"
#include "component_expansion_after_audit.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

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
    static auto history(const interaction::CanvasEditingRuntime& owner) { return owner.history_.size(); }
};
}
}

namespace {
using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::internal;
using Access = ink_playground::InkPlaygroundHistoryTestAccess;
namespace vars = canvas::interaction::document_variables;
using sdk::Json;
using Bytes = std::vector<std::uint8_t>;
using Owner = interaction::CanvasEditingRuntime;
const std::string document(32, '9');

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class Raster final : public sdk::SessionPlatform {
    runtime::RuntimeComposition* owner_ = nullptr;
public:
    Json open(runtime::RuntimeComposition& owner, const Json&) override {
        owner_ = &owner;
        return {{"ok", owner.bindSurface(512, 400)}};
    }
    bool resize(float w, float h, float) override { return owner_ && owner_->bindSurface(unsigned(w), unsigned(h)); }
    bool lose() override { return false; }
    Json frame(bool) override { return owner_ && owner_->ownerPump() ? Json{{"ok",true}} : Json{{"ok",false}}; }
    bool shutdown() override { return true; }
    void release() noexcept override { owner_ = nullptr; }
    std::uint64_t nowNs() const noexcept override { return 1000000000; }
};

Json call(sdk::Session& session, const Json& request, std::span<const std::uint8_t> bytes = {}) {
    auto result = Json::parse(session.call(request.dump(), bytes));
    if (!result.value("ok", false)) throw std::runtime_error(request.dump() + " " + result.dump());
    return result;
}

Owner& attach(sdk::Session& session) {
    call(session, {{"command","multi"},{"action","permission"},{"mode",1}});
    call(session, {{"command","data"},{"action","attach"}});
    return runtime::RuntimePlatformAccess::core(*session.composition()).qualificationRuntime();
}

Operation drain(sdk::Session& session, unsigned ordinal) {
    const auto packet = call(session, {{"command","data"},{"action","next"}}).at("value");
    auto decoded = SemanticCodec::decodeProtobufOperation(Bytes(session.bytes().begin(),session.bytes().end()));
    check(decoded.ok() && decoded.operation.kind() == OperationKind::kEditDesignState &&
          packet.at("commit").at("ordinal") == std::to_string(ordinal), "wrong Session packet");
    call(session, {{"command","data"},{"action","release"},{"packet",packet}});
    return std::move(decoded.operation);
}

ThemeRequest request() {
    const auto fonts = semantic::internal::managedFonts();
    const auto face = std::ranges::find(fonts, true, &semantic::internal::ManagedFont::defaultFace);
    check(face != fonts.end() && face->key == "noto-sans-latin" && face->asset.empty(), "installed startup face");
    const auto font = face->entry.resource_id;
    return {{1,50,32,{}}, {{1,0,0,1},4,{font,14,400,false,false,{0,0,0,1}}},
        {{0,0,1,1},26,{font,30,400,false,false,{0,0.5F,0,1}}},
        "Measured text wraps onto more lines at the larger size"};
}

struct Projection {
    std::size_t lines;
    float height;
    bool operator==(const Projection&) const = default;
};

// One owner read and one callback. Do not invoke helpers which reacquire
// independent audited views, even when their generation happens to match.
Projection inspect(Owner& owner, const ThemeValues& expected, ObjectId mode) {
    const auto view = owner.captureSemanticReadView();
    check(view && view->isCurrent(), "view");
    const auto result = owner.withAuditedDesignDocument(*view, [&](const DesignStateV1& state,
        std::span<const ObjectRecord> live, const ResourceManifest& manifest) {
        check(live.size() == 4 && state.document_identities.size() == 19 && state.scoped_identities.size() == 1 &&
              state.active_mode_id == mode && state.bindings.size() == 4, "combined identity inventory");
        const auto find = [&](ObjectKind kind) -> const ObjectRecord& {
            const auto it = std::ranges::find(live, kind, &ObjectRecord::kind);
            check(it != live.end(), "missing object");
            return *it;
        };
        const auto& root = find(ObjectKind::kComponentInstance);
        const auto& frame = find(ObjectKind::kFrame);
        const auto& shape = find(ObjectKind::kShape);
        const auto& text = find(ObjectKind::kRichText);
        const auto& mapping = std::get<ComponentInstanceContentV1>(root.content).mappings.at(0);
        const auto expansion = semantic::internal::expandComponentAfterAudit(state,live,root.id);
        const auto occurrence = vars::calculateInstanceFillColor(state,live,expansion,root.id,mapping.source,mapping.materialized_id);
        const auto fill = vars::calculateObjectColors(state,shape);
        const auto spacing = vars::calculateFrameValues(state,frame);
        vars::TextStyleProjectionBudget budget;
        const auto rich = vars::resolveTextStyleProjection(state,text,budget);
        const FillStyleValue wanted = SolidFill{expected.fill};
        const auto& scene = Access::scene(owner).runtimeScene();
        const auto* child = scene.find(mapping.materialized_id);
        const auto* painted = scene.find(shape.id);
        const auto* label = scene.find(text.id);
        const auto* boundary = scene.find(frame.id);
        check(scene.generation() == view->generation() && scene.records().size() == 5 && child && painted &&
              label && boundary && scene.find(root.id) && child->placement.parent_id == root.id &&
              painted->placement.parent_id == frame.id && label->placement.parent_id == frame.id, "published hierarchy");
        check(occurrence.value && occurrence.value->source == vars::Source::mode && occurrence.value->fill == wanted &&
              fill.object && fill.object->properties == painted->properties &&
              std::get<FillStyleValue>(child->properties.entries.at(0).value) == wanted &&
              std::get<FillStyleValue>(painted->properties.entries.at(0).value) == wanted, "shared fill");
        check(spacing.values && spacing.values->gap == expected.spacing && label->transform.ty == expected.spacing + 32 &&
              text.transform.ty == 0 && rich.content && rich.content->document.paragraphs.at(0).runs.at(0).style == expected.style,
              "gap and style");
        const auto* face = semantic::internal::resolveFontResource(manifest,*expected.style.font_resource_id);
        const auto& layout = label->textLayout;
        check(face && layout && !layout->usesSubstitutedFont && layout->diagnostics.empty() &&
              !layout->runs.empty() && !layout->fonts.empty() && layout->lines.size() >= 2 &&
              boundary->worldBounds.bottom > label->transform.ty, "layout and font");
        for (const auto& font : layout->fonts)
            check(font.resourceId == face->resource_id && font.bytes && font.bytes->size() == face->byte_length &&
                  "sha256:" + font.sha256 == face->content_hash, "font provenance");
        for (const auto& run : layout->runs)
            check(!run.glyphs.empty() && run.fontSize == expected.style.font_size && run.color == expected.style.color,
                  "actual glyph style");
        return Projection{layout->lines.size(),boundary->worldBounds.bottom};
    });
    check(result.has_value(), "combined audited projection");
    return *result;
}

// Observe actual consumer pixels without trusting layout diagnostics or
// reconstructing colors from the request. Glyph ink must occupy more rows.
unsigned paint(sdk::Session& session, Owner& owner, unsigned frame, bool large) {
    check(owner.presentCanonicalFrame(frame,0,false), "canonical presentation");
    const Json options{{"format","png"},{"padding",0},{"scale",1},{"background","transparent"},
                       {"bounds",{0,0,400,350}}};
    const auto exportResult = call(session,{{"command","exportImage"},{"options",options}}).at("value");
    check(exportResult.at("width") == 400 && exportResult.at("height") == 350, "PNG bounds");
    runtime::MemoryResourceProvider provider;
    const ResourceId id{ObjectId::fromUint64(1)};
    provider.publish(id.value,Bytes(session.bytes().begin(),session.bytes().end()));
    render::ImageResourceResolver decoder(provider);
    const auto image = decoder.resolve(id);
    check(image && image->state == render::ImageResourceState::kReady && image->rgba.size() == 400*350*4,
          "PNG decode");
    const auto& pixels = image->rgba;
    for (unsigned x : {20U,320U}) {
        const auto i = (400*12+x)*4;
        check(pixels[i] == (large ? 0 : 255) && pixels[i+1] == 0 &&
              pixels[i+2] == (large ? 255 : 0) && pixels[i+3] == 255, "shape and occurrence pixels");
    }
    unsigned bottom = 0;
    for (unsigned y = 34; y < 350; ++y)
        for (unsigned x = 0; x < 240; ++x) {
            const auto i = (400*y+x)*4;
            if (pixels[i+3] > 200 && (!large || pixels[i+1] > 80)) bottom = y;
        }
    check(bottom > 40, "no glyph pixels");
    return bottom;
}

Json save(sdk::Session& session, unsigned generation) {
    const Json frontier = {8,1,16,1,24,3};
    const auto receipt = call(session, {{"command","snapshot"},{"generation",std::to_string(generation)},
        {"documentRevision","3"},{"recoveryFrontier",frontier}});
    return {{"bytes",Bytes(session.bytes().begin(),session.bytes().end())},
            {"restore",{{"documentRevision","3"},{"recoveryFrontier",frontier},
                        {"checkpointDigest",receipt.at("checkpointDigest")},{"resourceBinding","1"}}}};
}

void reopen(const Json& fixture) {
    const auto bytes = fixture.at("bytes").get<Bytes>();
    constexpr auto cap = SnapshotCapability::kCurrent;
    const auto decoded = SnapshotCodec::decode(bytes,cap);
    check(decoded.ok() && decoded.snapshot->schema_version == 4 && decoded.snapshot->design_state &&
          !SnapshotCodec::decode(bytes,SnapshotCapability::kAllWithFlowchartV1).ok(), "v4 requires design");
    const auto& snapshot = *decoded.snapshot;
    auto bad = snapshot;
    bad.design_state->scoped_identities.front().key.owner.reset();
    check(!SnapshotCodec::bindDigests(bad,cap), "foreign paragraph");
    bad = snapshot;
    for (auto& binding : bad.design_state->bindings)
        if (binding.target.instance_source) binding.target.instance_source->front().source_object_id = binding.target.object_id;
    check(!SnapshotCodec::bindDigests(bad,cap), "foreign source");
    bad = snapshot;
    bad.design_state->document_identities.pop_back();
    check(!SnapshotCodec::bindDigests(bad,cap), "missing identity");
    bad = snapshot;
    bad.objects.pop_back();
    check(!SnapshotCodec::bindDigests(bad,cap), "incomplete layout");
    bad = snapshot;
    for (auto& binding : bad.design_state->bindings)
        if (binding.target.instance_source) binding.target.instance_source.reset();
    check(!SnapshotCodec::bindDigests(bad,cap), "lost occurrence scope");
    bad = snapshot;
    for (auto& object : bad.objects)
        if (object.kind == ObjectKind::kFrame) object.placement.order_key = OrderKey({1});
    check(!SnapshotCodec::bindDigests(bad,cap), "ambiguous sibling order");
    // The bare composition has no Session installation supplying startup bytes.
    runtime::RuntimeComposition noFonts;
    runtime::DocumentRestoreRequest unbound;
    unbound.bytes = bytes;
    unbound.expectedDocumentId = snapshot.document_id.value();
    unbound.documentRevision = snapshot.document_revision;
    unbound.recoveryFrontier = snapshot.recovery_frontier;
    unbound.checkpointDigest = snapshot.checkpoint_digest;
    unbound.resourceBinding = 1;
    check(noFonts.openDocumentFromSnapshot(unbound) == runtime::DocumentRestoreStatus::kInvalidSnapshot &&
          !noFonts.documentId(), "missing font provider granted admission");
    sdk::Session fresh(std::make_unique<Raster>());
    call(fresh,{{"command","open"},{"documentId",document},{"restore",fixture.at("restore")}},bytes);
    auto& owner = attach(fresh);
    const auto values = request();
    const auto& state = *snapshot.design_state;
    const auto alternate = *state.active_mode_id;
    const auto initial = state.modes.at(0).mode_id == alternate ? state.modes.at(1).mode_id : state.modes.at(0).mode_id;
    check(!owner.canonicalCommitOrdinal() && !owner.canUndo() && !owner.canRedo(), "restored history");
    const auto wide = inspect(owner,values.alternate,alternate);
    const auto tall = paint(fresh,owner,100,true);
    check(save(fresh,0) == fixture && inspect(owner,values.alternate,alternate) == wide, "exact recapture");
    const auto reverse = ThemeSubmitter::select(owner,*owner.captureSemanticReadView(),initial);
    check(reverse && reverse->generation.value() == 1 && drain(fresh,1).id == reverse->operation, "reverse selection");
    const auto small = inspect(owner,values.initial,initial);
    check(tall > paint(fresh,owner,101,false) + 22, "reverse glyph pixels");
    check(small.lines < wide.lines && small.height + 22 < wide.height, "reverse text reflow");
    call(fresh,{{"command","close"}});
}

Json create() {
    sdk::Session session(std::make_unique<Raster>());
    call(session,{{"command","open"},{"documentId",document}});
    auto& owner = attach(session);
    FirstComponentRequest component;
    component.shape = {1,40,25,{}};
    component.instanceTransform.tx = 300;
    component.properties.entries = {{0x100U,FillStyleValue{SolidFill{{0,1,0,1}}}}};
    const auto first = FirstComponentSubmitter::submit(owner,component,&buildFirstComponentOperation);
    check(first && first->ids.operation == drain(session,1).id, "first component");
    const auto before = owner.captureSemanticReadView();
    const auto layout = request();
    auto wrong = *first;
    wrong.ids.materialized = first->ids.source;
    auto missing = layout;
    missing.alternate.style.font_resource_id = ResourceId{first->ids.source};
    check(before && !ThemeSubmitter::bindLayout(owner,*before,wrong,layout) &&
          !ThemeSubmitter::bindLayout(owner,*before,*first,missing) && before->isCurrent() &&
          owner.canonicalCommitOrdinal() == 1, "forged or missing basis");
    const auto bound = ThemeSubmitter::bindLayout(owner,*before,*first,layout);
    check(bound && !before->isCurrent() && drain(session,2).id == bound->operation, "bind combined layout");
    const auto small = inspect(owner,layout.initial,bound->initial);
    const auto shortInk = paint(session,owner,100,false);
    const auto current = owner.captureSemanticReadView();
    const auto revision = owner.sceneRevision();
    auto& scene = Access::scene(owner);
    IncrementalRuntimeTestAccess::fail(scene);
    check(!ThemeSubmitter::select(owner,*current,bound->alternate), "Scene failure");
    IncrementalRuntimeTestAccess::clear(scene);
    check(current->isCurrent() && owner.sceneRevision() == revision && owner.canonicalCommitOrdinal() == 2 &&
          Access::history(owner) == 2 && inspect(owner,layout.initial,bound->initial) == small, "atomic failure");
    const auto selected = ThemeSubmitter::select(owner,*current,bound->alternate);
    check(selected && selected->generation.value() == 3 && !current->isCurrent(), "single switch");
    auto operation = drain(session,3);
    const auto& edit = std::get<EditDesignStateOpV1>(operation.payload);
    check(edit.objects.empty() && edit.before && edit.after && selected->operation == operation.id, "one receipt");
    auto expected = *edit.before;
    expected.active_mode_id = bound->alternate;
    check(expected == *edit.after, "selection rewrote authored data");
    const auto wide = inspect(owner,layout.alternate,bound->alternate);
    check(wide.lines > small.lines && wide.height > small.height + 22, "forward reflow");
    const auto fixture = save(session,3);
    check(paint(session,owner,101,true) > shortInk + 22, "saved glyph reflow");
    const auto last = owner.captureSemanticReadView();
    const auto sceneRevision = owner.sceneRevision();
    const auto status = [&] { return call(session,{{"command","data"},{"action","status"}}).at("value"); };
    const auto queue = status();
    operation.id = OperationId{ObjectId::fromUint64(800)};
    std::get<EditDesignStateOpV1>(operation.payload).after->document_identities.clear();
    const auto unchanged = [&] {
        return last->isCurrent() && owner.canonicalCommitOrdinal() == 3 && Access::history(owner) == 3 &&
            sceneRevision == owner.sceneRevision() && queue == status() && save(session,3) == fixture &&
            inspect(owner,layout.alternate,bound->alternate) == wide;
    };
    check(owner.applyExternalOperation(operation,ApplySource::kRemoteSync).disposition == ApplyDisposition::kRejected &&
          unchanged(), "malformed external edit");
    check(!ThemeSubmitter::select(owner,*current,bound->initial) && unchanged(), "stale switch");
    check(!FirstComponentSubmitter::edit(owner,*last,*first,ComponentEdit::detach) && unchanged(), "theme detach");
    check(!owner.undo() && unchanged(), "unsupported theme undo");
    check(!owner.redo() && unchanged(), "unsupported theme redo");
    call(session,{{"command","close"}});
    return fixture;
}
}

int main(int argc,char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--reopen") {
        canvas::sdk::Json fixture;
        std::cin >> fixture;
        reopen(fixture);
        std::cout << "cross-target W19 reopen passed\n";
        return 0;
    }
    check(argc == 1, "usage");
    const auto fixture = create();
    reopen(fixture);
    std::cout << fixture.dump() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
