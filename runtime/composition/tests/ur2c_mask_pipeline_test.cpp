#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "../../render/src/selection_region_geometry_internal.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include "../../interaction/src/pending_scene_preparation.hpp"
#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include <stdexcept>
#include <cstdio>
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
 public:
 static auto& compiler(interaction::CanvasEditingRuntime& r){return *r.sceneCompiler_;}
 static const auto& sceneRecord(const interaction::CanvasEditingRuntime& r, foundation::ObjectId id){
  return *r.sceneCoordinator_->runtimeScene().find(id);
 }
 static auto contentRevision(const interaction::CanvasEditingRuntime& r, foundation::ObjectId id){
  return r.runtimeSceneHost_->read().find(id)->contentRevision;
 }
 static auto work(const interaction::CanvasEditingRuntime& r){return r.skiaRenderer_.renderCacheWork();}
 static auto scene(const interaction::CanvasEditingRuntime& r){return r.sceneCoordinator_->runtimeScene().publicationWork();}
 static bool stampParity(const interaction::CanvasEditingRuntime& r){
  auto full=r.sceneCompiler_->compileFull(semantic::SemanticReadView(r.semanticObjects_,r.semanticGeneration_.current(),r.resourceManifestPort_));
  if(!full)return false;const auto visible=r.runtimeSceneHost_->read();
  for(const auto& record:full.value().records){const auto* actual=visible.find(record.objectId);if(!actual||actual->contentRevision!=record.contentRevision||actual->renderPayload!=record.renderPayload||actual->hitGeometry!=record.hitGeometry)return false;}return true;
 }
 static auto preview(const interaction::CanvasEditingRuntime& r, foundation::ObjectId id, std::size_t first=0) {
  std::array<render::ReferenceTraversalEntry, 2> entries{};
  for (auto& entry : entries) entry.record=sceneRecord(r,id);
  if (!r.appendPartialEraseMasks(entries)) throw std::runtime_error("preview conversion");
  if (entries[0].presentationEraseMasks.identity()!=entries[1].presentationEraseMasks.identity())
   throw std::runtime_error("identical transforms duplicated a preview");
  if (entries[0].presentationEraseFirstSegment!=first) throw std::runtime_error("wrong first affected segment");
  return entries[0].presentationEraseMasks;
 }
 static auto history(const interaction::CanvasEditingRuntime& r){return r.history_.size();}
};
}
using namespace canvas;
namespace {
using Access=ink_playground::InkPlaygroundHistoryTestAccess;
void require(bool v,const char* s){if(!v)throw std::runtime_error(s);}
struct Host {
 runtime::RuntimeCompositionCore core;std::uint64_t seq=0,request=0;
 Host(){
  require(core.open(),"open");auto canonical=std::make_unique<render::RasterSkiaSurfaceProvider>();auto preview=std::make_unique<render::TransparentOverlaySkiaSurfaceProvider>();
  require(canonical->resize(256,128).code==render::BackendSubmissionCode::kAccepted&&preview->resize(256,128).code==render::BackendSubmissionCode::kAccepted,"resize");
  require(core.registerSurfaceProvider("ur2b-canonical",std::move(canonical))&&core.registerPreviewSurfaceProvider("ur2b-preview",std::move(preview)),"providers");
  require(core.bindSurface(256,128)&&core.registerSource(71)&&core.setPlatformPresentationDeferred(true),"source/bind");
  runtime::CanvasControlPayload p{};p.kind=runtime::CanvasControlPayloadKind::kSelectPreset;p.preset={"round-handdrawn",4};control(p);
  p={};p.kind=runtime::CanvasControlPayloadKind::kInkOptions;p.ink.size=runtime::OptionPatch<float>::set(24);control(p);
  require(pointer(input::PointerPhase::kDown,20,64),"brush down");for(unsigned i=1;i<25;++i)require(pointer(input::PointerPhase::kMove,20+i*8,64),"brush move");require(pointer(input::PointerPhase::kUp,220,64),"brush up");settle();
  p={};p.kind=runtime::CanvasControlPayloadKind::kSelectTool;p.tool=runtime::CanvasToolKind::kEraser;control(p);
  p={};p.kind=runtime::CanvasControlPayloadKind::kEraserOptions;p.eraser.mode=runtime::OptionPatch<std::uint32_t>::set(2);p.eraser.diameterLogicalPx=runtime::OptionPatch<float>::set(20);control(p);settle();
 }
 void control(runtime::CanvasControlPayload p){auto& f=core.controlFacade();runtime::CanvasControlRequest r{};r.clientId=72;r.requestId=++request;r.target=f.mountedCanvasTargets().front();r.payload=std::move(p);require(f.submitCanvasControl(r).state==runtime::ProductControlState::kQueued&&core.ownerPump(),"control");}
 bool pointer(input::PointerPhase phase,float x,float y){input::PlatformPointerSample s{};s.source=71;s.pointer=1;s.sequence=++seq;s.timestampNs=seq*8000000;s.x=x;s.y=y;s.pressure=.5F;s.phase=phase;return core.submit({{s}});}
 void settle(){for(unsigned i=0;i<8192;++i){runtime::RuntimeFrameOpportunity f;require(core.serviceFrameOpportunity(false,f),"opportunity");if(f.previewWork)require(core.finishFrameOpportunity({f.previewWork,true}),"preview ack");if(f.canonicalWork)require(core.receivePlatformPresented({*f.canonicalWork,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}),"strict work ack");if(!core.canonicalPresentationDirty()&&!core.lastSubmittedCanonicalWork()&&!core.previewActive()&&core.qualificationRuntime().pendingCanonicalHandoffCount()==0)return;}require(false,"settle progress");}
 void erase(float x){require(pointer(input::PointerPhase::kDown,x,45)&&pointer(input::PointerPhase::kMove,x,83)&&pointer(input::PointerPhase::kUp,x,83),"actual partial erase");}
};

void incrementalPreview() {
    Host host;
    auto& editor = host.core.qualificationRuntime();
    const auto id = editor.snapshotObjects().front().id;
    const auto& pose = Access::sceneRecord(editor,id).transform;
    require(host.pointer(input::PointerPhase::kDown,90,4), "outside down");
    require(Access::preview(editor,id).empty(), "unvisited stroke received a mask");
    require(host.pointer(input::PointerPhase::kMove,130,4), "outside move");
    require(Access::preview(editor,id).empty(), "unrelated move touched a stroke");
    require(host.pointer(input::PointerPhase::kMove,90,122), "sparse move");
    const auto crossing = Access::preview(editor,id,1);
    require(crossing.size()==1, "query omitted the bridge between samples");
    require(Access::preview(editor,id,1).identity()==crossing.identity(), "idle frame rebuilt the mask");
    require(host.pointer(input::PointerPhase::kMove,185,122), "move beyond stroke");
    const auto later = Access::preview(editor,id,1);
    const foundation::WorldPoint path[]{{90,4},{130,4},{90,122},{185,122}};
    require(later.size()==1 && later[0].geometry==interaction::partialEraseGeometry(path,pose,10),
            "old hit lost or converted differently");
    require(crossing[0].geometry==interaction::partialEraseGeometry({path,3},pose,10),
            "later frame mutated a retained preview");
    require(host.pointer(input::PointerPhase::kCancel,185,122), "first cancel");
    require(host.pointer(input::PointerPhase::kDown,150,64), "tap");
    const auto tap = Access::preview(editor,id);
    require(host.pointer(input::PointerPhase::kMove,155,60), "tap to drag");
    const auto drag = Access::preview(editor,id);
    const foundation::WorldPoint restarted[]{{150,64},{155,60}};
    require(tap.size()==1 && tap[0].geometry==interaction::partialEraseGeometry({restarted,1},pose,10) &&
            drag.size()==1 && drag[0].geometry==interaction::partialEraseGeometry(restarted,pose,10),
            "tap was retained as an extra segment or an old gesture leaked");
    require(host.pointer(input::PointerPhase::kCancel,155,60), "second cancel");
}

void preparedMaskReusesOnlyTheUnchangedPrefix() {
    Host host;
    auto& editor = host.core.qualificationRuntime();
    const auto id = editor.snapshotObjects().front().id;
    const auto addition = [&](unsigned number, float x) {
        const foundation::WorldPoint points[]{{x,45},{x,83}};
        const auto sweep = interaction::partialEraseGeometry(points, {}, 10);
        require(bool(sweep), "build erase geometry");
        semantic::EraseMaskRecord mask{foundation::ObjectId::fromUint64(number), *sweep};
        return semantic::Operation{semantic::OperationId{foundation::ObjectId::fromUint64(9000 + number)},
            editor.documentId(), 1, 1, semantic::AddEraseMasksOp{{{id, {mask}}}}};
    };
    const auto apply = [&](const semantic::Operation& op) {
        require(host.core.applyExternalOperation(op, semantic::ApplySource::kRemoteSync).disposition ==
                semantic::ApplyDisposition::kApplied, "apply independent mask");
    };
    apply(addition(10, 55));
    const auto prepare = [&](const semantic::Operation& op, bool append) {
        const std::vector<RuntimeSceneRecord> proofs{Access::sceneRecord(editor, id)};
        auto owner = std::make_shared<const semantic::Operation>(op);
        interaction::PendingSceneStampPreparation cursor;
        const auto step = [&] {
            return interaction::preparePendingMaskStamps(Access::compiler(editor), proofs, owner,
                                                         cursor, 1, 1000000);
        };
        // One quantum can cover just one mask. An insertion in the middle must
        // also revisit the suffix, whose starting hash has changed.
        require(step() == append, "unexpected work for an unchanged mask prefix");
        if (!append) require(step(), "insertion did not resume at the changed suffix");
        apply(op);
        require(Access::stampParity(editor), "prepared masks disagree with full scene");
    };
    prepare(addition(30, 145), true);
    prepare(addition(20, 105), false);
    auto filled = addition(40, 115);
    auto& mask = std::get<semantic::AddEraseMasksOp>(filled.payload).items.front().masks.front();
    semantic::FilledPathMask path;
    path.path.commands = {semantic::MoveTo{{1, 1}}, semantic::LineTo{{20, 1}},
                          semantic::QuadTo{{30, 4}, {20, 15}},
                          semantic::CubicTo{{10, 20}, {3, 18}, {1, 1}}, semantic::ClosePath{}};
    mask.geometry = path;
    prepare(filled, true);
    const auto revision = Access::contentRevision(editor, id);
    apply({semantic::OperationId{foundation::ObjectId::fromUint64(9050)}, editor.documentId(),
           1, 1, semantic::RemoveEraseMasksOp{{{id, {mask.id}}}}});
    filled.id = semantic::OperationId{foundation::ObjectId::fromUint64(9060)};
    std::get<semantic::QuadTo>(path.path.commands[2]).control.x += 1;
    mask.geometry = path;
    prepare(filled, true);
    require(Access::contentRevision(editor, id) != revision,
            "same mask ID and command count hid a changed control point");
}
}
int main(int argc,char** argv){try{
 incrementalPreview();
 preparedMaskReusesOnlyTheUnchangedPrefix();
 const bool probe=argc>1&&std::string_view(argv[1])=="--probe";
 Host h;auto& runtime=h.core.qualificationRuntime();const auto initial=runtime.snapshotObjects();require(initial.size()==1,"real brush object");
 const auto gen=runtime.semanticGeneration().value();const auto hist=Access::history(runtime);
 h.erase(90);const auto first=runtime.snapshotObjects();require(first.size()==1&&first[0].erase_masks.size()==1&&runtime.semanticGeneration().value()==gen+1&&Access::history(runtime)==hist+1,"one Up exactly one mutation");
 const auto sw=Access::scene(runtime);
 const auto w=Access::work(runtime);h.erase(150);const auto second=runtime.snapshotObjects();const auto after=Access::work(runtime);
 const auto endScene=Access::scene(runtime);std::printf("{\"scene_materializations\":%llu,\"scene_records\":%llu,\"body_clone_bytes\":%llu,\"mask_only_hits\":%llu}\n",(unsigned long long)(endScene.materializationCalls-sw.materializationCalls),(unsigned long long)(endScene.materializationRecords-sw.materializationRecords),(unsigned long long)(endScene.bodyCloneBytes-sw.bodyCloneBytes),(unsigned long long)(endScene.maskOnlyHits-sw.maskOnlyHits));
 if(!probe)require(endScene.materializationCalls==sw.materializationCalls&&endScene.maskOnlyHits>sw.maskOnlyHits,"mask-only Up rebuilt Scene body");
 require(after.exactBodyUses>w.exactBodyUses,"actual Runtime Up did not consume prepared body");
 require(second[0].content==initial[0].content&&second[0].erase_masks.size()==2&&runtime.semanticGeneration().value()==gen+2&&Access::history(runtime)==hist+2,"second Up source/commit identity");
 RuntimeSceneRecord original;original.kind=initial[0].kind;original.content=initial[0].content;original.eraseMasks=first[0].erase_masks;
 const foundation::WorldPoint points[]{{150,45},{150,83}};const auto mask=interaction::partialEraseGeometry(points,initial[0].transform,10);
 require(mask&&render::internal::intersectEraseGeometryComponentOracle(original,*mask)==render::SelectionGeometryHit::kHit,"Runtime target differs from old CPU oracle");
 require(h.pointer(input::PointerPhase::kDown,200,45)&&h.pointer(input::PointerPhase::kMove,200,83)&&h.pointer(input::PointerPhase::kCancel,200,83),"cancel terminal");require(runtime.snapshotObjects()==second,"cancel mutated canonical");
 runtime::CanvasControlPayload undo{};undo.kind=runtime::CanvasControlPayloadKind::kUndo;h.control(undo);require(runtime.snapshotObjects()==first,"Undo exact query mutation");undo.kind=runtime::CanvasControlPayloadKind::kRedo;h.control(undo);require(runtime.snapshotObjects()==second,"Redo exact query mutation");
 require(Access::stampParity(runtime),"incremental stamp differs from independent full serialization");
 h.settle();std::printf("{\"actual_Runtime_Up_prepared_uses\":%llu,\"full_validation_calls\":%llu,\"source_unchanged\":true,\"exactly_once_history\":true,\"cancel_undo_redo\":true}\n",static_cast<unsigned long long>(after.exactBodyUses-w.exactBodyUses),static_cast<unsigned long long>(after.exactFullValidations-w.exactFullValidations));return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
