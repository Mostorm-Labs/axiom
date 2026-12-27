#include "w19_owned_text_measurement.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include "canvas/text/text_layout.hpp"
#include <array>
#include <cassert>
#include <fstream>
#include <iterator>
#include <stdexcept>

// Test-only injection: design operations are still closed. This does not
// represent an admitted canonical design transaction.
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
public:
    static void inject(interaction::CanvasEditingRuntime& runtime, semantic::ObjectRecord object,
                       semantic::DesignStateV1 state) {
        assert(semantic::internal::ObjectStoreMutator::insertFresh(runtime.semanticObjects_, std::move(object)));
        std::optional<semantic::DesignStateV1> prepared{std::move(state)};
        semantic::internal::ObjectStoreMutator::swapDesignState(runtime.semanticObjects_, prepared);
    }
};
}
int main() {
    using namespace canvas;
    using namespace semantic;
    using runtime::internal::W19OwnedTextStatus;
    auto id = [](unsigned n) { return foundation::ObjectId::fromUint64(n); };
    std::ifstream in(W19_FONT_PATH, std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}}; assert(!bytes.empty());
    std::ifstream cjkIn(W19_CJK_FONT_PATH, std::ios::binary);
    std::vector<std::uint8_t> cjk{std::istreambuf_iterator<char>(cjkIn), {}}; assert(!cjk.empty());
    runtime::RuntimeCompositionCore owner; assert(owner.open() && owner.bindSurface(256,256));
    ResourceManifest manifest; ResourceManifestEntry font;
    font.resource_id=ResourceId{id(40)}; font.resource_kind=ResourceKind::kFont; font.resource_revision=1;
    font.content_hash="sha256:"+std::string(text::kRobotoSha256); font.byte_length=bytes.size();
    font.decode_version=1; font.layout_version=2; font.metadata={8,2,16,0,24,1,34,16};
    const auto fallbackId=id(43); font.metadata.insert(font.metadata.end(),fallbackId.bytes.begin(),fallbackId.bytes.end());
    ResourceManifestEntry fallback; fallback.resource_id=ResourceId{fallbackId}; fallback.resource_kind=ResourceKind::kFont;
    fallback.resource_revision=1; fallback.content_hash="sha256:"+std::string(text::kNotoSha256); fallback.byte_length=cjk.size();
    fallback.decode_version=1; fallback.layout_version=1; fallback.metadata={8,1,16,1,24,1};
    manifest.entries={font,fallback};
    assert(owner.bindManifest(manifest,13));
    const auto seedOrdinaryScene=[&](runtime::RuntimeCompositionCore& core) {
        ObjectRecord shape; shape.id=id(60); shape.kind=ObjectKind::kShape; shape.kind_version=1;
        shape.placement.order_key=OrderKey({1}); shape.content=ShapeContent{1,10,10};
        const Operation insert{OperationId{id(61)},core.documentId(),1,1,InsertObjectsOp{{shape}}};
        assert(core.applyExternalOperation(insert,ApplySource::kRemoteSync).disposition==ApplyDisposition::kApplied);
        assert(core.qualificationRuntime().fitViewportToObject(shape.id));
    };
    // A real ordinary document can publish and refresh resources successfully.
    // Its old scene is fenced between publication and the successful pump.
    runtime::RuntimeCompositionCore ordinary;
    assert(ordinary.open() && ordinary.bindSurface(256,256) && ordinary.bindManifest(manifest,15));
    seedOrdinaryScene(ordinary);
    auto& ordinaryRuntime=ordinary.qualificationRuntime();
    const auto ordinaryView=ordinaryRuntime.captureSemanticReadView();
    const auto ordinaryToken=ordinary.currentResourceToken(font.resource_id.value);
    assert(ordinaryView && ordinaryToken && ordinary.publishResource(*ordinaryToken,bytes));
    assert(!ordinaryView->isCurrent() && !ordinaryRuntime.fitViewportToObject(id(60)));
    assert(ordinary.ownerPump() && ordinaryRuntime.fitViewportToObject(id(60)));
    const auto ordinaryReceipt=ordinary.resourceReceipt(font.resource_id.value);
    assert(ordinaryReceipt && ordinaryReceipt->state==runtime::ResourceBindingState::kBytesValidated);
    seedOrdinaryScene(owner);
    auto& runtime=owner.qualificationRuntime();
    TextStyle base; base.font_resource_id=font.resource_id; base.font_size=14; base.weight=400; base.color={0,0,0,1};
    TextStyle selected=base; selected.font_size=20; selected.color={1,0,0,1};
    RichTextContent text; Paragraph p; p.id=id(41); p.style.alignment=ParagraphAlignment::kLeft; p.style.line_height=1; p.runs.push_back({"a\xe6\x98\xaf" "cdef",base}); text.document.paragraphs.push_back(p);
    ObjectRecord object; object.id=id(42); object.kind=ObjectKind::kRichText; object.kind_version=3; object.content=text;
    DesignTarget target; target.object_id=object.id; target.kind=DesignTargetKind::kTextStyle; target.text_range_id=id(52); target.text_container=TextContainer{TextContainerKind::kTextObject,{},{}};
    DesignStateV1 state; state.variables.push_back({id(50),VariableType::kTextStyle,selected}); state.bindings.push_back({id(51),target,id(50)});
    state.ranges.push_back({id(52),{id(53),id(41),1,EndpointAffinity::kBefore},{id(54),id(41),3,EndpointAffinity::kAfter}});
    ink_playground::InkPlaygroundHistoryTestAccess::inject(runtime,object,state);
    auto view=runtime.captureSemanticReadView(); assert(view && view->documentId());
    assert(runtime::internal::measureW19OwnedText(owner,*view,*view->documentId(),view->generation(),object.id,200)==W19OwnedTextStatus::kFontNotReady);
    auto token=owner.currentResourceToken(font.resource_id.value); assert(token && owner.publishResource(*token,bytes));
    // The injected design graph has no scene admission proof. Resource bytes
    // are accepted, but refreshing its derived scene must remain fail-closed.
    assert(!view->isCurrent()); assert(!owner.ownerPump());
    const auto fontReceipt=owner.resourceReceipt(font.resource_id.value);
    assert(fontReceipt && fontReceipt->state==runtime::ResourceBindingState::kBytesValidated);
    runtime::ImageExportOptions exportOptions; exportOptions.bounds=std::array<double,4>{-10,-10,100,100};
    const auto blocked=runtime.exportImage(exportOptions);
    assert(!runtime.fitViewportToObject(id(60)) && blocked.status==runtime::ImageExportStatus::kNotReady && blocked.bytes.empty());
    const auto awaitingFallback=runtime.captureSemanticReadView(); assert(awaitingFallback && awaitingFallback->isCurrent());
    assert(runtime::internal::measureW19OwnedText(owner,*awaitingFallback,*awaitingFallback->documentId(),awaitingFallback->generation(),object.id,200)==W19OwnedTextStatus::kFontNotReady);
    const auto fallbackToken=owner.currentResourceToken(fallbackId); assert(fallbackToken && owner.publishResource(*fallbackToken,cjk));
    assert(!awaitingFallback->isCurrent()); assert(!owner.ownerPump());
    const auto fallbackReceipt=owner.resourceReceipt(fallbackId);
    assert(fallbackReceipt && fallbackReceipt->state==runtime::ResourceBindingState::kBytesValidated);
    const auto stillBlocked=runtime.exportImage(exportOptions);
    assert(!runtime.fitViewportToObject(id(60)) && stillBlocked.status==runtime::ImageExportStatus::kNotReady && stillBlocked.bytes.empty());
    const auto fresh=runtime.captureSemanticReadView(); assert(fresh && fresh->isCurrent());
    const auto displayBefore=owner.withSemanticTextResources(*fresh,[&](auto& service, const auto&) {
        const auto* current=fresh->find(object.id); assert(current);
        const auto snapshot=service.resolve(object.id,std::get<RichTextContent>(current->content));
        assert(snapshot && !snapshot->runs.empty()); return std::make_pair(snapshot->digest,service.metrics().cacheHits);
    });
    assert(displayBefore);
    assert(runtime::internal::measureW19OwnedText(owner,*fresh,*fresh->documentId(),fresh->generation(),object.id,200)==W19OwnedTextStatus::kGraphUnverified);
    assert(runtime::internal::measureW19OwnedText(owner,*fresh,DocumentId{id(99)},fresh->generation(),object.id,200)==W19OwnedTextStatus::kInvalidDocument);
    assert(runtime::internal::measureW19OwnedText(owner,*fresh,*fresh->documentId(),SemanticGeneration{fresh->generation().value()+1},object.id,200)==W19OwnedTextStatus::kInvalidDocument);
    const auto measured=owner.withSemanticTextResources(*fresh,[&](auto& service, const auto&) {
        auto expected=text; expected.document.paragraphs[0].runs={{"a",base},{"\xe6\x98\xaf" "c",selected},{"def",base}};
        const auto hits=service.metrics().cacheHits;
        const auto snapshot=service.resolveFrameMeasurement(object.id,expected,200);
        bool red=false, usedFallback=false;
        for (const auto& run : snapshot->runs) {
            if (run.color==selected.color && run.fontSize==20 && !run.glyphs.empty()) red=true;
            if (run.font<snapshot->fonts.size() && snapshot->fonts[run.font].resourceId==fallback.resource_id &&
                snapshot->fonts[run.font].collectionIndex==1 && !run.glyphs.empty()) usedFallback=true;
        }
        return red && usedFallback && service.metrics().cacheHits>hits && snapshot->diagnostics.empty() && !snapshot->usesSubstitutedFont;
    });
    assert(measured && *measured);
    const auto displayAfter=owner.withSemanticTextResources(*fresh,[&](auto& service, const auto&) {
        const auto* current=fresh->find(object.id); assert(current);
        const auto snapshot=service.resolve(object.id,std::get<RichTextContent>(current->content));
        return std::make_pair(snapshot->digest,service.metrics().cacheHits);
    });
    assert(displayAfter && displayAfter->first==displayBefore->first && displayAfter->second>displayBefore->second);
    const auto thrown=owner.withSemanticTextResources(*fresh,[](auto&, const auto&) -> int {
        throw std::runtime_error("verification exception");
    });
    assert(!thrown);
    runtime::RuntimeCompositionCore foreign; assert(foreign.open() && foreign.bindSurface(256,256));
    const auto other=foreign.qualificationRuntime().captureSemanticReadView(); assert(other && other->documentId());
    assert(runtime::internal::measureW19OwnedText(owner,*other,*other->documentId(),other->generation(),object.id,200)==W19OwnedTextStatus::kUnavailable);
    assert(owner.publishResource(*token,bytes)); assert(!fresh->isCurrent());
    assert(runtime::internal::measureW19OwnedText(owner,*fresh,owner.documentId(),fresh->generation(),object.id,200)==W19OwnedTextStatus::kInvalidDocument);
    const auto beforeRemoval=runtime.captureSemanticReadView(); assert(beforeRemoval && beforeRemoval->isCurrent());
    ResourceManifest empty;
    assert(owner.bindManifest(empty,14));
    assert(!beforeRemoval->isCurrent());
    assert(runtime::internal::measureW19OwnedText(owner,*beforeRemoval,owner.documentId(),beforeRemoval->generation(),object.id,200)==W19OwnedTextStatus::kInvalidDocument);
}
