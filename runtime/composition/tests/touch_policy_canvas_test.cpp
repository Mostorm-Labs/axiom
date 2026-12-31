#define main touchPolicyHandoffFixtureMain
#include "ur2a_handoff_test.cpp"
#undef main
#include "canvas/runtime/internal/multi_selection_port.hpp"

namespace {
void inkTool(Host& h) {
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser),"enable edit permission");
  runtime::CanvasControlPayload tool{};tool.kind=runtime::CanvasControlPayloadKind::kSelectTool;
  tool.tool=runtime::CanvasToolKind::kInk;h.control(tool);
}
void matrix() {
  using interaction::PalmMode;using interaction::PenFingerMode;
  for(const auto mode:{PenFingerMode::kUnified,PenFingerMode::kSeparated})
    for(const auto palm:{PalmMode::kOff,PalmMode::kReject,PalmMode::kSmartEraser}) {
      Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
      interaction::TouchPolicy policy;policy.penFingerMode=mode;policy.palmMode=palm;
      policy.eraserSize=20;policy.minMoveDistance=12;
      require(q.setTouchPolicy(policy),"matrix policy");
      const auto start=h.core.readback().semanticGeneration;
      const auto camera=q.viewportGesture();
      const auto finger=input::PointerTool::kFinger;
      require(h.pointer(input::PointerPhase::kDown,40,15,2,finger,8,8)&&
              h.pointer(input::PointerPhase::kMove,70,15,2,finger,8,8)&&
              h.pointer(input::PointerPhase::kUp,70,15,2,finger,8,8),"matrix finger");
      if(mode==PenFingerMode::kUnified)
        require(h.core.readback().semanticGeneration==start+1,"matrix finger writes");
      else require(h.core.readback().semanticGeneration==start&&
                   q.viewportGesture().translationX!=camera.translationX,"matrix finger pans");
    }
  for(const auto mode:{PenFingerMode::kUnified,PenFingerMode::kSeparated})
    for(const auto palm:{PalmMode::kOff,PalmMode::kReject,PalmMode::kSmartEraser}) {
      Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
      interaction::TouchPolicy policy;policy.penFingerMode=mode;policy.palmMode=palm;
      policy.eraserSize=20;policy.minMoveDistance=12;require(q.setTouchPolicy(policy),"matrix palm policy");
      const auto start=h.core.readback().semanticGeneration;const auto finger=input::PointerTool::kFinger;
      require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&
              h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20)&&
              h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"matrix palm");
      const bool mutates=palm==PalmMode::kSmartEraser || (palm==PalmMode::kOff&&mode==PenFingerMode::kUnified);
      require(h.core.readback().semanticGeneration==start+(mutates?1U:0U),"matrix palm result");
      if(palm==PalmMode::kSmartEraser){const auto objects=q.snapshotObjects();require(objects.size()==1&&!objects.front().erase_masks.empty(),"matrix erased ink");}
    }
}
void gesture(bool separated) {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy policy;policy.palmMode=interaction::PalmMode::kSmartEraser;
  if(separated)policy.penFingerMode=interaction::PenFingerMode::kSeparated;
  require(q.setTouchPolicy(policy),"gesture policy");const auto initial=q.viewportGesture();
  const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,60,30,2,finger,8,8)&&
          h.pointer(input::PointerPhase::kDown,160,30,3,finger,8,8)&&
          h.pointer(input::PointerPhase::kMove,40,30,2,finger,8,8)&&
          h.pointer(input::PointerPhase::kMove,180,30,3,finger,8,8),"gesture start");
  require((separated || q.viewportGestureClaimed())&&q.viewportGesture().scale>initial.scale,"two finger zoom");
  const auto before=h.core.readback().semanticGeneration;
  require(h.pointer(input::PointerPhase::kDown,90,42,4,finger,30,20)&&
          h.pointer(input::PointerPhase::kMove,90,85,4,finger,30,20)&&
          h.pointer(input::PointerPhase::kUp,90,85,4,finger,30,20),"palm during gesture");
  require(h.core.readback().semanticGeneration==before,"gesture excludes palm erase");
  require(h.pointer(input::PointerPhase::kUp,40,30,2,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,180,30,3,finger,8,8),"gesture release");
  require(h.core.readback().semanticGeneration==before,"gesture left no ink");
}
void penAndCancel() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;
  p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"separated policy");const auto camera=q.viewportGesture();
  const auto pen=input::PointerTool::kPen,finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,110,2,pen)&&h.pointer(input::PointerPhase::kMove,80,110,2,pen),"active pen");
  require(h.pointer(input::PointerPhase::kDown,30,15,3,finger,8,8)&&h.pointer(input::PointerPhase::kMove,70,15,3,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,70,15,3,finger,8,8),"finger beside pen");
  require(q.viewportGesture().translationX==camera.translationX&&q.viewportGesture().translationY==camera.translationY,"finger must not pan while pen writes");
  const auto gen=h.core.readback().semanticGeneration;
  require(h.pointer(input::PointerPhase::kDown,90,42,4,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,4,finger,30,20),"cancel palm begin");
  runtime::RuntimeFrameOpportunity f;require(h.core.serviceFrameOpportunity(false,f),"palm preview frame");
  require(h.pointer(input::PointerPhase::kCancel,90,85,4,finger,30,20),"cancel palm");
  require(h.core.readback().semanticGeneration==gen&&q.previewActive(),"cancel preserves document and pen");
  require(h.pointer(input::PointerPhase::kMove,150,110,2,pen)&&h.pointer(input::PointerPhase::kUp,150,110,2,pen),"pen completes after palm cancel");
  require(q.snapshotObjects().size()==2,"pen completes once");
}
void settingsDuringContact() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;
  require(q.setTouchPolicy(p),"separated policy");const auto before=h.core.readback().semanticGeneration;
  const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,10,2,finger,8,8),"contact before update");
  require(q.setTouchPolicy({}),"reset while down");
  require(h.pointer(input::PointerPhase::kMove,60,10,2,finger,8,8)&&h.pointer(input::PointerPhase::kUp,60,10,2,finger,8,8),"contact after update");
  require(h.core.readback().semanticGeneration==before,"existing contact retained policy");
  require(h.pointer(input::PointerPhase::kDown,20,10,3,finger,8,8)&&h.pointer(input::PointerPhase::kMove,60,10,3,finger,8,8)&&h.pointer(input::PointerPhase::kUp,60,10,3,finger,8,8),"new contact after reset");
  require(h.core.readback().semanticGeneration==before+1,"new contact uses updated policy");
}
struct ReplaySink final:interaction::LocalOperationSink {
  std::vector<semantic::Operation> operations;bool failed=false;
  void applied(const semantic::Operation& operation,const semantic::CanonicalCommitRecord&) noexcept override {
    try {operations.push_back(operation);}catch(...){failed=true;}
  }
  interaction::AxisOperationStatus status(const semantic::OperationId&,const semantic::CanonicalCommitStamp&) const noexcept override{return {};}
};
void replay() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  runtime::RuntimeCompositionCore remote;require(remote.openDocument(h.core.documentId())&&remote.bindSurface(256,128),"open replica");
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(999999)},h.core.documentId(),1,1,
      semantic::InsertObjectsOp{q.snapshotObjects()}};
  require(remote.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed replica");
  ReplaySink sink;require(h.core.setLocalOperationSink(&sink),"attach operation sink");
  interaction::TouchPolicy p;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"replay policy");const auto pen=input::PointerTool::kPen,finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,105,2,pen)&&h.pointer(input::PointerPhase::kMove,60,105,2,pen),"replay first pen");
  require(h.pointer(input::PointerPhase::kDown,90,42,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,3,finger,30,20),"replay palm");
  require(h.pointer(input::PointerPhase::kDown,180,105,4,pen)&&h.pointer(input::PointerPhase::kMove,210,105,4,pen)&&h.pointer(input::PointerPhase::kUp,210,105,4,pen),"replay second pen");
  require(h.pointer(input::PointerPhase::kUp,90,85,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,100,105,2,pen)&&h.pointer(input::PointerPhase::kUp,100,105,2,pen),"replay finish");
  require(!sink.failed&&sink.operations.size()==3,"three operations published");
  std::size_t applied=0;
  const auto compare=[&] {
    while(applied<sink.operations.size())require(remote.applyExternalOperation(sink.operations[applied++],semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"remote operation replay");
    auto a=q.snapshotObjects(),b=remote.qualificationRuntime().snapshotObjects();
    const auto order=[](const auto& l,const auto& r){return l.id<r.id;};std::sort(a.begin(),a.end(),order);std::sort(b.begin(),b.end(),order);
    require(a==b,"remote objects match local");
  };
  compare();h.qualifyAll();runtime::CanvasControlPayload c{};c.kind=runtime::CanvasControlPayloadKind::kUndo;h.control(c);h.control(c);h.control(c);compare();
  c.kind=runtime::CanvasControlPayloadKind::kRedo;h.control(c);h.control(c);h.control(c);compare();
  require(h.core.setLocalOperationSink(nullptr),"detach operation sink");
}
void passiveSecondPen() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();interaction::TouchPolicy p;
  p.penFingerMode=interaction::PenFingerMode::kSeparated;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"passive second pen policy");const auto pen=input::PointerTool::kPen,finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,105,2,pen)&&h.pointer(input::PointerPhase::kMove,80,105,2,pen),"first pen active");
  require(h.pointer(input::PointerPhase::kDown,90,42,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,3,finger,30,20),"palm sweep");
  require(h.pointer(input::PointerPhase::kDown,160,105,4,finger,3,3),"passive second pen physical down");
  auto sealed=q.snapshotObjects();require(sealed.size()==1&&!sealed[0].erase_masks.empty(),"passive down immediately seals palm");
  require(h.pointer(input::PointerPhase::kMove,150,85,3,finger,30,20),"palm cannot add while second pen stabilizes");
  require(h.pointer(input::PointerPhase::kMove,200,105,4,finger,3,3)&&h.pointer(input::PointerPhase::kUp,200,105,4,finger,3,3),"passive second pen completes");
  require(h.pointer(input::PointerPhase::kUp,150,85,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,110,105,2,pen)&&h.pointer(input::PointerPhase::kUp,110,105,2,pen),"finish remaining contacts");
  const auto after=q.snapshotObjects();const auto old=std::find_if(after.begin(),after.end(),[&](const auto& item){return item.id==sealed[0].id;});
  require(after.size()==3&&old!=after.end()&&old->erase_masks==sealed[0].erase_masks,"palm stays stopped while passive pen resolves");
}
void palmFirst() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;
  p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"palm-first policy");const auto pen=input::PointerTool::kPen,finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20),"palm first sweep");
  require(h.pointer(input::PointerPhase::kDown,20,105,3,pen)&&h.pointer(input::PointerPhase::kMove,80,105,3,pen),"first pen after palm");
  require(h.pointer(input::PointerPhase::kDown,150,105,4,pen),"second pen seals palm");
  auto items=q.snapshotObjects();require(items.size()==1&&!items[0].erase_masks.empty(),"palm first erase committed");const auto masks=items[0].erase_masks;
  require(h.pointer(input::PointerPhase::kMove,200,105,4,pen)&&h.pointer(input::PointerPhase::kUp,200,105,4,pen),"second pen completes");
  require(h.pointer(input::PointerPhase::kMove,160,85,2,finger,30,20)&&h.pointer(input::PointerPhase::kUp,160,85,2,finger,30,20),"interrupted palm lifts");
  require(h.pointer(input::PointerPhase::kMove,110,105,3,pen)&&h.pointer(input::PointerPhase::kUp,110,105,3,pen),"first pen completes");
  const auto after=q.snapshotObjects();auto old=std::find_if(after.begin(),after.end(),[&](const auto& item){return item.id==items[0].id;});
  require(after.size()==3&&old!=after.end()&&old->erase_masks==masks,"palm-first interruption remains final");
}
void offWidth() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  const auto old=q.snapshotObjects().front().id;const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,10,2,finger,8,8)&&h.pointer(input::PointerPhase::kMove,100,10,2,finger,8,8)&&h.pointer(input::PointerPhase::kUp,100,10,2,finger,8,8),"ordinary finger stroke");
  require(h.pointer(input::PointerPhase::kDown,20,30,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,100,30,3,finger,30,20)&&h.pointer(input::PointerPhase::kUp,100,30,3,finger,30,20),"large contact stroke");
  std::vector<double> sizes;
  for(const auto& item:q.snapshotObjects())if(item.id!=old) {
    const auto* stroke=std::get_if<semantic::CompactStrokeContent>(&item.content);
    require(stroke!=nullptr,"both contacts use the same brush");sizes.push_back(stroke->stroke.config.size);
  }
  require(sizes.size()==2&&sizes[0]==sizes[1],"off does not change brush width by contact size");
}
void zoomClassification() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p)&&q.setViewportZoomAt(2,90,64),"zoomed policy");
  const auto before=h.core.readback().semanticGeneration;const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20)&&h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"zoomed palm");
  require(h.core.readback().semanticGeneration==before+1&&!q.snapshotObjects().front().erase_masks.empty(),"logical contact thresholds survive zoom");
}
void focusLoss() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();interaction::TouchPolicy p;
  p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"focus policy");const auto before=h.core.readback().semanticGeneration;
  const auto pen=input::PointerTool::kPen,finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,20,105,2,pen)&&h.pointer(input::PointerPhase::kMove,80,105,2,pen),"focus active pen");
  require(h.pointer(input::PointerPhase::kDown,90,42,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,3,finger,30,20),"focus active palm");
  require(h.core.cancelAllPointers(),"focus loss cancel");
  require(h.core.readback().semanticGeneration==before&&q.snapshotObjects().front().erase_masks.empty()&&!q.previewActive(),"focus loss cancels provisional edits");
  require(h.pointer(input::PointerPhase::kDown,20,105,2,pen)&&h.pointer(input::PointerPhase::kMove,80,105,2,pen)&&h.pointer(input::PointerPhase::kUp,80,105,2,pen),"new stroke after focus loss");
  require(h.core.readback().semanticGeneration==before+1,"focus loss released pointer state");
}
void readonlyModes() {
  for(const auto mode:{interaction::InteractionMode::kView,interaction::InteractionMode::kInspect}) {
    Host h;auto& q=h.core.qualificationRuntime();interaction::TouchPolicy p;
    p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
    require(q.setTouchPolicy(p)&&q.configureInteractionMode(mode),"read-only policy and mode");
    require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser),"read-only local context");
    const auto before=h.core.readback().semanticGeneration;const auto finger=input::PointerTool::kFinger;
    require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20)&&h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"read-only palm input");
    require(h.core.readback().semanticGeneration==before&&q.snapshotObjects().front().erase_masks.empty(),"read-only mode cannot erase");
  }
}
void permissions() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"permission policy");const auto before=h.core.readback().semanticGeneration;
  const auto finger=input::PointerTool::kFinger;
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable),"deny permission");
  require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20)&&h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"denied palm input");
  require(h.core.readback().semanticGeneration==before,"denied palm cannot erase");
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser),"restore permission");
  require(h.pointer(input::PointerPhase::kDown,90,42,3,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,3,finger,30,20),"palm before revoke");
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable),"revoke during palm");
  require(h.pointer(input::PointerPhase::kUp,90,85,3,finger,30,20),"palm after revoke");
  require(h.core.readback().semanticGeneration==before,"revoked palm cannot commit");
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser),"restore for lock");
  const auto id=q.snapshotObjects().front().id;
  require(h.core.multiSelectionPort().setReadOnlyObjects({id}),"lock seed");
  require(h.pointer(input::PointerPhase::kDown,90,42,4,finger,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,4,finger,30,20)&&h.pointer(input::PointerPhase::kUp,90,85,4,finger,30,20),"locked palm input");
  require(h.core.readback().semanticGeneration==before&&q.snapshotObjects().front().erase_masks.empty(),"locked ink remains unchanged");
}
void stability() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  interaction::TouchPolicy p;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"stability policy");const auto gen=h.core.readback().semanticGeneration;
  const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,8,7)&&
          h.pointer(input::PointerPhase::kMove,90,50,2,finger,30,20)&&
          h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20)&&
          h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"growing palm");
  const auto objects=q.snapshotObjects();require(h.core.readback().semanticGeneration==gen+1&&objects.size()==1&&!objects[0].erase_masks.empty(),"stable large contact erases");
  const auto after=h.core.readback().semanticGeneration;
  require(h.pointer(input::PointerPhase::kDown,130,42,3,finger,30,20)&&
          h.pointer(input::PointerPhase::kUp,130,42,3,finger,30,20),"palm tap");
  require(h.core.readback().semanticGeneration==after,"palm tap has no history");
  const auto history=Access::history(q);
  require(h.pointer(input::PointerPhase::kDown,30,5,4,finger,30,20)&&
          h.pointer(input::PointerPhase::kMove,70,5,4,finger,30,20)&&
          h.pointer(input::PointerPhase::kUp,70,5,4,finger,30,20),"palm misses ink");
  require(h.core.readback().semanticGeneration==after&&Access::history(q)==history,"empty erase has no history");
}
}
int main(int argc,char** argv) {
 try {const std::string_view mode=argc>1?argv[1]:"";
  if(mode=="matrix")matrix();else if(mode=="gesture")gesture(false);else if(mode=="gesture-separated")gesture(true);else if(mode=="stability")stability();else if(mode=="pen-cancel")penAndCancel();else if(mode=="settings")settingsDuringContact();else if(mode=="permissions")permissions();else if(mode=="replay")replay();else if(mode=="off-width")offWidth();else if(mode=="zoom")zoomClassification();else if(mode=="palm-first")palmFirst();else if(mode=="readonly")readonlyModes();else if(mode=="passive-second")passiveSecondPen();else if(mode=="focus-loss")focusLoss();else require(false,"unknown touch test");
  return 0;
 } catch(const std::exception& e){std::fprintf(stderr,"TOUCH_TEST_FAILURE %s\n",e.what());return 1;}
}
