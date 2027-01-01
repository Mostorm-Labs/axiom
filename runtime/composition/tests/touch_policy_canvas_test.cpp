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
struct ReplaySink final:interaction::LocalOperationSink {
  std::vector<semantic::Operation> operations;bool failed=false;
  void applied(const semantic::Operation& operation,const semantic::CanonicalCommitRecord&) noexcept override {
    try {operations.push_back(operation);}catch(...){failed=true;}
  }
  interaction::AxisOperationStatus status(const semantic::OperationId&,const semantic::CanonicalCommitStamp&) const noexcept override{return {};}
};
void separatedFingerSelection() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(811);
  shape.kind=semantic::ObjectKind::kShape;shape.kind_version=1;
  shape.content=semantic::ShapeContent{1,80,35};shape.placement.order_key=semantic::OrderKey({127});
  shape.transform.tx=40;shape.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(812)},
      h.core.documentId(),1,1,semantic::InsertObjectsOp{{shape}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed touch shape");
  h.qualifyAll();runtime::RuntimeCompositionCore remote;
  require(remote.openDocument(h.core.documentId())&&remote.bindSurface(256,128),"open selection replica");
  semantic::Operation replicaSeed{semantic::OperationId{foundation::ObjectId::fromUint64(813)},h.core.documentId(),1,1,semantic::InsertObjectsOp{q.snapshotObjects()}};
  require(remote.applyExternalOperation(replicaSeed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed selection replica");
  ReplaySink sink;require(h.core.setLocalOperationSink(&sink),"attach selection operation sink");std::size_t replayed=0;
  const auto compare=[&]{
    while(replayed<sink.operations.size()) require(remote.applyExternalOperation(sink.operations[replayed++],semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"replay selection operation");
    require(remote.qualificationRuntime().snapshotObjects()==q.snapshotObjects(),"remote selection move agrees with local");
  };
  interaction::TouchPolicy policy;policy.penFingerMode=interaction::PenFingerMode::kSeparated;
  require(q.setTouchPolicy(policy),"enable separated selection");const auto gen=h.core.readback().semanticGeneration;
  const auto finger=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,80,20,42,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,80,20,42,finger,8,8),"touch selection click");
  require(q.selectedPrimaryObject()==shape.id,"BEHAVIOR: separated finger tap selects shape while ink remains active");
  require(h.core.readback().semanticGeneration==gen,"selection does not mutate document");
  h.qualifyAll();
  require(q.selectionOverlay()!=nullptr && q.selectionOverlay()->selectionOutline().visible,"touch selection frame survives canonical presentation");
  const auto startCamera=q.viewportGesture();const auto history=Access::history(q);
  require(h.pointer(input::PointerPhase::kDown,80,20,43,finger,8,8)&&
          h.pointer(input::PointerPhase::kMove,110,20,43,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,110,20,43,finger,8,8),"move previously selected object");
  h.qualifyAll();auto objects=q.snapshotObjects();auto moved=std::find_if(objects.begin(),objects.end(),[&](const auto& item){return item.id==shape.id;});
  require(moved!=objects.end() && moved->transform.tx!=shape.transform.tx,"selected object moved");
  require(q.viewportGesture().translationX==startCamera.translationX,"selected drag does not pan");
  require(Access::history(q)==history+1 && !sink.failed && sink.operations.size()==1,"one move has one history entry and operation");compare();
  runtime::CanvasControlPayload undo{};undo.kind=runtime::CanvasControlPayloadKind::kUndo;h.control(undo);h.qualifyAll();
  objects=q.snapshotObjects();moved=std::find_if(objects.begin(),objects.end(),[&](const auto& item){return item.id==shape.id;});
  require(moved!=objects.end() && moved->transform.tx==shape.transform.tx,"undo restores object");compare();
  undo.kind=runtime::CanvasControlPayloadKind::kRedo;h.control(undo);h.qualifyAll();
  objects=q.snapshotObjects();moved=std::find_if(objects.begin(),objects.end(),[&](const auto& item){return item.id==shape.id;});
  require(moved!=objects.end() && moved->transform.tx!=shape.transform.tx,"redo restores move");compare();
  const auto movedGeneration=h.core.readback().semanticGeneration;
  require(h.pointer(input::PointerPhase::kDown,220,20,44,finger,8,8)&&
          h.pointer(input::PointerPhase::kMove,240,20,44,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,240,20,44,finger,8,8),"blank drag pans");
  require(q.selectedPrimaryObject()==shape.id && q.viewportGesture().translationX!=startCamera.translationX &&
          h.core.readback().semanticGeneration==movedGeneration,"blank drag preserves selection and document");
  // Viewport settling is time-budgeted; give its asynchronous work real time
  // instead of exhausting the fixture's tight frame-opportunity loop.
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  bool settled=false;
  while(std::chrono::steady_clock::now()<deadline) {
    runtime::RuntimeFrameOpportunity frame;require(h.core.serviceFrameOpportunity(false,frame),"viewport frame opportunity");
    if(frame.previewWork)require(h.core.finishFrameOpportunity({frame.previewWork,true}),"viewport preview acknowledgement");
    if(frame.canonicalWork)require(h.core.receivePlatformPresented({*frame.canonicalWork,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}),"viewport presented acknowledgement");
    if(!h.core.canonicalPresentationDirty()&&!h.core.lastSubmittedCanonicalWork()&&!h.core.previewActive()&&q.pendingCanonicalHandoffCount()==0) {settled=true;break;}
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  require(settled&&q.selectionOverlay()!=nullptr && q.selectionOverlay()->selectionOutline().visible,
          "touch selection frame survives viewport presentation");
  require(h.pointer(input::PointerPhase::kDown,230,100,45,finger,8,8)&&
          h.pointer(input::PointerPhase::kUp,230,100,45,finger,8,8),"blank tap");
  require(q.selectedPrimaryObject().isZero()&&h.core.readback().semanticGeneration==movedGeneration,"blank tap clears selection without history");
  require(sink.operations.size()==3,"selection and pan do not publish operations");compare();require(h.core.setLocalOperationSink(nullptr),"detach selection sink");
}
void separatedFingerCancellation() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(901);shape.kind=semantic::ObjectKind::kShape;
  shape.kind_version=1;shape.content=semantic::ShapeContent{1,80,35};shape.placement.order_key=semantic::OrderKey({127});
  shape.transform.tx=40;shape.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(902)},h.core.documentId(),1,1,semantic::InsertObjectsOp{{shape}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed cancellation shape");h.qualifyAll();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;require(q.setTouchPolicy(p),"cancellation policy");
  const auto f=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,80,20,50,f,8,8)&&h.pointer(input::PointerPhase::kMove,82,20,50,f,8,8)&&h.pointer(input::PointerPhase::kUp,82,20,50,f,8,8),"jitter tap");
  require(q.selectedPrimaryObject()==shape.id,"jitter retains tap intent");
  const auto generation=h.core.readback().semanticGeneration;const auto history=Access::history(q);const auto initial=q.snapshotObjects();
  require(h.pointer(input::PointerPhase::kDown,80,20,51,f,8,8)&&h.pointer(input::PointerPhase::kMove,95,20,51,f,8,8),"pending selected translation");
  require(h.pointer(input::PointerPhase::kDown,170,20,52,f,8,8)&&h.pointer(input::PointerPhase::kMove,195,20,52,f,8,8),"second finger takes gesture");
  require(h.pointer(input::PointerPhase::kUp,95,20,51,f,8,8)&&h.pointer(input::PointerPhase::kUp,195,20,52,f,8,8),"finish gesture");
  require(q.snapshotObjects()==initial&&h.core.readback().semanticGeneration==generation&&Access::history(q)==history,"pinch cancels object move without history");
  require(q.selectedPrimaryObject()==shape.id,"pinch preserves prior selection");
  require(q.viewportGesture().scale>1,"second finger controls viewport");
  const auto camera=q.viewportGesture();const float x=80*camera.scale+camera.translationX,y=20*camera.scale+camera.translationY;
  require(h.pointer(input::PointerPhase::kDown,x,y,53,f,8,8)&&h.pointer(input::PointerPhase::kMove,x+20,y,53,f,8,8)&&h.pointer(input::PointerPhase::kCancel,x+20,y,53,f,8,8),"cancel selected drag");
  require(q.snapshotObjects()==initial&&h.core.readback().semanticGeneration==generation&&Access::history(q)==history,"cancel leaves no object move or history");
  require(h.pointer(input::PointerPhase::kDown,x,y,54,f,8,8)&&h.pointer(input::PointerPhase::kMove,x+20,y,54,f,8,8)&&h.core.cancelAllPointers(),"focus loss during selected drag");
  require(q.snapshotObjects()==initial&&h.core.readback().semanticGeneration==generation&&Access::history(q)==history,"focus loss leaves no move or history");
}
void separatedFingerLocksAndPen() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(903);shape.kind=semantic::ObjectKind::kShape;
  shape.kind_version=1;shape.content=semantic::ShapeContent{1,80,35};shape.placement.order_key=semantic::OrderKey({127});shape.transform.tx=40;shape.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(904)},h.core.documentId(),1,1,semantic::InsertObjectsOp{{shape}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed lock shape");h.qualifyAll();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;require(q.setTouchPolicy(p),"lock policy");const auto f=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,80,20,60,f,8,8)&&h.pointer(input::PointerPhase::kUp,80,20,60,f,8,8),"select before lock");
  const auto beforeRevoke=h.core.readback().semanticGeneration;const auto original=q.snapshotObjects();
  require(h.pointer(input::PointerPhase::kDown,80,20,63,f,8,8)&&h.pointer(input::PointerPhase::kMove,100,20,63,f,8,8),"begin move before revoke");
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable),"revoke move permission");
  require(h.pointer(input::PointerPhase::kUp,100,20,63,f,8,8),"release after revoke");
  require(q.snapshotObjects()==original&&h.core.readback().semanticGeneration==beforeRevoke,"revoked move cancelled without commit");
  require(h.core.controlFacade().setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser),"restore move permission");
  require(h.core.multiSelectionPort().setReadOnlyObjects({shape.id}),"lock selected object");const auto generation=h.core.readback().semanticGeneration;
  require(h.pointer(input::PointerPhase::kDown,80,20,61,f,8,8)&&h.pointer(input::PointerPhase::kMove,110,20,61,f,8,8)&&h.pointer(input::PointerPhase::kUp,110,20,61,f,8,8),"locked drag");
  require(h.core.readback().semanticGeneration==generation,"locked object not modified");
  require(h.core.multiSelectionPort().setReadOnlyObjects({}),"unlock selected object");
  const auto camera=q.viewportGesture();const float x=80+camera.translationX,y=20+camera.translationY;
  require(h.pointer(input::PointerPhase::kDown,x,y,62,input::PointerTool::kPen)&&h.pointer(input::PointerPhase::kMove,x+30,y,62,input::PointerTool::kPen)&&h.pointer(input::PointerPhase::kUp,x+30,y,62,input::PointerTool::kPen),"pen over selected shape");
  require(h.core.readback().semanticGeneration==generation+1 && q.snapshotObjects().size()==3,"pen over selected object writes");
  require(h.pointer(input::PointerPhase::kDown,x,y,64,f,3,3)&&h.pointer(input::PointerPhase::kMove,x+15,y,64,f,3,3)&&h.pointer(input::PointerPhase::kMove,x+30,y,64,f,3,3)&&h.pointer(input::PointerPhase::kUp,x+30,y,64,f,3,3),"passive pen over selected shape");
  require(h.core.readback().semanticGeneration==generation+2&&q.snapshotObjects().size()==4,"passive pen over selected object writes");
}
void separatedFingerObjects() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord ellipse;ellipse.id=foundation::ObjectId::fromUint64(905);ellipse.kind=semantic::ObjectKind::kShape;
  ellipse.kind_version=1;ellipse.content=semantic::ShapeContent{2,65,35};ellipse.placement.order_key=semantic::OrderKey({127});ellipse.transform.tx=20;ellipse.transform.ty=5;
  semantic::ObjectRecord sticky;sticky.id=foundation::ObjectId::fromUint64(906);sticky.kind=semantic::ObjectKind::kSticky;
  sticky.kind_version=1;sticky.content=semantic::StickyContent{55,55};sticky.placement.order_key=semantic::OrderKey({200});sticky.transform.tx=150;sticky.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(907)},h.core.documentId(),1,1,semantic::InsertObjectsOp{{ellipse,sticky}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed ellipse and sticky");h.qualifyAll();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;require(q.setTouchPolicy(p),"object policy");const auto f=input::PointerTool::kFinger;
  const auto gen=h.core.readback().semanticGeneration;const auto camera=q.viewportGesture();
  require(h.pointer(input::PointerPhase::kDown,52,22,70,f,8,8)&&h.pointer(input::PointerPhase::kUp,52,22,70,f,8,8),"ellipse tap");
  require(q.selectedPrimaryObject()==ellipse.id,"ellipse selected");
  require(h.pointer(input::PointerPhase::kDown,175,25,71,f,8,8)&&h.pointer(input::PointerPhase::kMove,200,25,71,f,8,8)&&h.pointer(input::PointerPhase::kUp,200,25,71,f,8,8),"drag unselected sticky");
  require(q.selectedPrimaryObject()==ellipse.id&&q.viewportGesture().translationX!=camera.translationX&&h.core.readback().semanticGeneration==gen,"unselected drag pans preserving selection");
  const auto offset=q.viewportGesture().translationX;
  require(h.pointer(input::PointerPhase::kDown,175+offset,25,72,f,8,8)&&h.pointer(input::PointerPhase::kUp,175+offset,25,72,f,8,8),"sticky tap");
  require(q.selectedPrimaryObject()==sticky.id,"sticky selected");
}
void separatedPenInterruptsMove() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(908);shape.kind=semantic::ObjectKind::kShape;
  shape.kind_version=1;shape.content=semantic::ShapeContent{1,80,35};shape.placement.order_key=semantic::OrderKey({127});shape.transform.tx=40;shape.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(909)},h.core.documentId(),1,1,semantic::InsertObjectsOp{{shape}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed interruption shape");h.qualifyAll();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;require(q.setTouchPolicy(p),"interruption policy");const auto f=input::PointerTool::kFinger;
  require(h.pointer(input::PointerPhase::kDown,80,20,80,f,8,8)&&h.pointer(input::PointerPhase::kUp,80,20,80,f,8,8),"select before interruption");
  const auto generation=h.core.readback().semanticGeneration;const auto initial=q.snapshotObjects();
  require(h.pointer(input::PointerPhase::kDown,80,20,81,f,8,8)&&h.pointer(input::PointerPhase::kMove,100,20,81,f,8,8),"begin move before pen");
  require(h.pointer(input::PointerPhase::kDown,25,100,82,input::PointerTool::kPen)&&h.pointer(input::PointerPhase::kMove,75,100,82,input::PointerTool::kPen),"pen starts while touch moves");
  require(h.pointer(input::PointerPhase::kUp,100,20,81,f,8,8)&&h.pointer(input::PointerPhase::kUp,75,100,82,input::PointerTool::kPen),"finish interrupted contacts");
  const auto objects=q.snapshotObjects();const auto old=std::find_if(objects.begin(),objects.end(),[&](const auto& v){return v.id==shape.id;});
  require(old!=objects.end()&&old->transform==shape.transform&&h.core.readback().semanticGeneration==generation+1,"pen cancels move and commits only ink");
}
void separatedSelectionAndConcurrentPalm() {
  Host h;inkTool(h);auto& q=h.core.qualificationRuntime();
  semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(910);shape.kind=semantic::ObjectKind::kShape;
  shape.kind_version=1;shape.content=semantic::ShapeContent{1,80,35};shape.placement.order_key=semantic::OrderKey({127});shape.transform.tx=40;shape.transform.ty=5;
  semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(911)},h.core.documentId(),1,1,semantic::InsertObjectsOp{{shape}}};
  require(h.core.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"seed selected shape before palm");h.qualifyAll();
  interaction::TouchPolicy p;p.penFingerMode=interaction::PenFingerMode::kSeparated;p.palmMode=interaction::PalmMode::kSmartEraser;p.eraserSize=20;p.minMoveDistance=12;
  require(q.setTouchPolicy(p),"selected palm policy");const auto f=input::PointerTool::kFinger,pen=input::PointerTool::kPen;
  require(h.pointer(input::PointerPhase::kDown,80,20,90,f,8,8)&&h.pointer(input::PointerPhase::kUp,80,20,90,f,8,8),"select before concurrent erase");h.qualifyAll();
  require(q.selectionOverlay()!=nullptr&&q.selectionOverlay()->selectionOutline().visible,"frame presented before concurrent erase");
  require(h.pointer(input::PointerPhase::kDown,20,105,91,pen)&&h.pointer(input::PointerPhase::kMove,80,105,91,pen),"first pen with selection");
  require(h.pointer(input::PointerPhase::kDown,90,42,92,f,30,20)&&h.pointer(input::PointerPhase::kMove,90,85,92,f,30,20),"palm while writing and selection visible");
  runtime::RuntimeFrameOpportunity frame;require(h.core.serviceFrameOpportunity(false,frame)&&q.previewActive(),"pen preview persists alongside palm and selection");
  require(h.pointer(input::PointerPhase::kDown,150,105,93,pen),"second pen stops palm with selection");
  const auto first=q.snapshotObjects();auto old=std::find_if(first.begin(),first.end(),[](const auto& v){return std::holds_alternative<semantic::CompactStrokeContent>(v.content);});
  require(old!=first.end()&&!old->erase_masks.empty(),"palm erased committed ink with selection");const auto oldId=old->id;const auto masks=old->erase_masks;
  require(h.pointer(input::PointerPhase::kMove,200,105,93,pen)&&h.pointer(input::PointerPhase::kUp,200,105,93,pen),"second pen completes");
  require(h.pointer(input::PointerPhase::kMove,160,85,92,f,30,20)&&h.pointer(input::PointerPhase::kUp,160,85,92,f,30,20),"palm remains stopped until lift");
  require(h.pointer(input::PointerPhase::kMove,110,105,91,pen)&&h.pointer(input::PointerPhase::kUp,110,105,91,pen),"first pen completes");
  const auto last=q.snapshotObjects();old=std::find_if(last.begin(),last.end(),[&](const auto& v){return v.id==oldId;});
  require(last.size()==4&&old!=last.end()&&old->erase_masks==masks,"both pens finish and no further palm erase");
  h.qualifyAll();require(q.selectedPrimaryObject()==shape.id&&q.selectionOverlay()!=nullptr&&q.selectionOverlay()->selectionOutline().visible,"selection frame persists after concurrent edits");
}
void palmModes() {
  using interaction::PalmEraserMode;
  for (bool queued : {false,true}) {
    for (auto mode : {PalmEraserMode::kFollowTool,PalmEraserMode::kObject,PalmEraserMode::kPartial}) {
      Host h;
      auto& q=h.core.qualificationRuntime();
      interaction::TouchPolicy policy;
      policy.palmMode=interaction::PalmMode::kSmartEraser;
      policy.eraserSize=20;
      if (mode!=PalmEraserMode::kFollowTool) policy.palmEraserMode=mode;
      require(q.setTouchPolicy(policy),"set palm mode once before tool changes");
      const auto initial=q.snapshotObjects();
      if (queued) require(Access::bindEraseQueue(q,h.core.cpuWorkerBasis()),"bind pending erase");
      const auto drain=[&] {
        for (unsigned i=0;i<512 && h.core.cpuPendingFacts().pending;++i) {
          q.serviceCpuPendingErases();
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(!h.core.cpuPendingFacts().pending&&!h.core.cpuPendingFacts().failed,"pending edit settled");
      };
      for (auto tool : {1U,2U}) {
        require(q.setEraserOptions(tool,37),"change ordinary eraser");
        inkTool(h);
        const auto finger=input::PointerTool::kFinger;
        require(h.pointer(input::PointerPhase::kDown,90,42,2,finger,30,20)&&
                h.pointer(input::PointerPhase::kMove,90,85,2,finger,30,20),"smart palm sweep");
        runtime::RuntimeFrameOpportunity frame;
        require(h.core.serviceFrameOpportunity(false,frame),"palm preview");
        if(frame.previewWork) require(h.core.finishFrameOpportunity({frame.previewWork,true}),"present palm");
        require(q.snapshotObjects()==initial,"preview leaves committed ink unchanged");
        require(h.pointer(input::PointerPhase::kUp,90,85,2,finger,30,20),"finish palm");
        require(q.eraserMode()==tool && q.eraserDiameterLogicalPx()==37 &&
                q.toolMode()==interaction::CanvasEditingRuntime::ToolMode::kBrush,"tool unchanged");
        if (queued) {
          require(h.core.cpuPendingFacts().pending==1 && q.snapshotObjects()==initial,"queued before commit");
          require(q.setEraserMode(3U-tool),"change preference after lift");
          drain();
        }
        const bool object=mode==PalmEraserMode::kObject || (mode==PalmEraserMode::kFollowTool && tool==1);
        const auto after=q.snapshotObjects();
        require(object ? after.empty() : after.size()==1 && !after.front().erase_masks.empty(),"palm mode result");
        h.qualifyAll();
        runtime::CanvasControlPayload undo{};
        undo.kind=runtime::CanvasControlPayloadKind::kUndo;
        h.control(undo);
        drain();
        require(q.snapshotObjects()==initial,"undo restores ink");
        h.qualifyAll();
      }
    }
  }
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
  if(mode=="palm-modes")palmModes();else if(mode=="finger-palm")separatedSelectionAndConcurrentPalm();else if(mode=="finger-selection")separatedFingerSelection();else if(mode=="finger-cancel")separatedFingerCancellation();else if(mode=="finger-objects")separatedFingerObjects();else if(mode=="finger-pen-interrupt")separatedPenInterruptsMove();else if(mode=="finger-lock-pen")separatedFingerLocksAndPen();else if(mode=="matrix")matrix();else if(mode=="gesture")gesture(false);else if(mode=="gesture-separated")gesture(true);else if(mode=="stability")stability();else if(mode=="pen-cancel")penAndCancel();else if(mode=="settings")settingsDuringContact();else if(mode=="permissions")permissions();else if(mode=="replay")replay();else if(mode=="off-width")offWidth();else if(mode=="zoom")zoomClassification();else if(mode=="palm-first")palmFirst();else if(mode=="readonly")readonlyModes();else if(mode=="passive-second")passiveSecondPen();else if(mode=="focus-loss")focusLoss();else require(false,"unknown touch test");
  return 0;
 } catch(const std::exception& e){std::fprintf(stderr,"TOUCH_TEST_FAILURE %s\n",e.what());return 1;}
}
