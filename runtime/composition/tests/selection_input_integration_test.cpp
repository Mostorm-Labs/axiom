#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include <gtest/gtest.h>
#include <algorithm>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
public:
    static std::size_t historySize(const interaction::CanvasEditingRuntime& runtime) {return runtime.history_.size();}
    static bool canUndo(const interaction::CanvasEditingRuntime& runtime) {return runtime.history_.canUndo();}
    static bool canRedo(const interaction::CanvasEditingRuntime& runtime) {return runtime.history_.canRedo();}
};
}

namespace {
using namespace canvas;
class SelectionInput : public testing::Test {
protected:
    runtime::RuntimeCompositionCore c;
    runtime::RuntimeFacade& f=c.controlFacade();
    std::uint64_t seq=0,request=0;
    const foundation::ObjectId a=foundation::ObjectId::fromUint64(9101);
    const foundation::ObjectId b=foundation::ObjectId::fromUint64(9102);
    void SetUp() override {
        ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));ASSERT_TRUE(c.registerSource(9100));
        semantic::InsertObjectsOp insert;
        for (unsigned i=0;i<3;++i) {
            semantic::ObjectRecord r;r.id=foundation::ObjectId::fromUint64(9101+i);
            r.kind=semantic::ObjectKind::kShape;r.kind_version=i==2?2:1;
            r.content=semantic::ShapeContent{i+1,80,60};r.placement.order_key=semantic::OrderKey({static_cast<std::uint8_t>(i+1)});
            r.transform.tx=100+i*160;r.transform.ty=100;insert.objects.push_back(r);
        }
        semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9200)},
            semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,insert};
        ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
        ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());
    }
    runtime::CanvasControlSnapshot snapshot() {return f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());}
    std::vector<foundation::ObjectId> selected() {return f.readSection().selectedRoots;}
    bool pointer(input::PointerPhase phase,float x,float y,bool shift=false,std::uint64_t pointerId=1,
                 std::uint64_t source=9100,input::PointerTool tool=input::PointerTool::kUnknown) {
        const auto s=snapshot();input::PlatformPointerBatch batch;
        input::PlatformPointerSample p;p.source=source;p.pointer=pointerId;p.sequence=++seq;p.timestampNs=seq*1000000;
        p.phase=phase;p.x=x*s.cameraScale+s.cameraTranslationX;p.y=y*s.cameraScale+s.cameraTranslationY;
        p.modifiers=shift?input::PointerModifiers::kShift:input::PointerModifiers::kNone;p.capabilities.tool=tool;
        batch.samples.push_back(p);return c.submit(batch);
    }
    void click(float x,float y,bool shift=false) {
        ASSERT_TRUE(pointer(input::PointerPhase::kDown,x,y,shift));ASSERT_TRUE(pointer(input::PointerPhase::kUp,x,y,shift));
    }
    void rectangle(float x,float y,float r,float btm,bool shift=false) {
        ASSERT_TRUE(pointer(input::PointerPhase::kDown,x,y,shift));
        ASSERT_TRUE(pointer(input::PointerPhase::kMove,r,btm));ASSERT_TRUE(pointer(input::PointerPhase::kUp,r,btm));
    }
    void mode(runtime::CanvasSelectionMode value) {
        ASSERT_EQ(f.setSelectionAcquisitionMode(value,++request,9100).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());ASSERT_EQ(snapshot().selectionAcquisitionMode,value);
        ASSERT_EQ(f.readRuntimeState().control.selectionAcquisitionMode,value);
    }
    void checkOverlappingEllipsePoints() {
        semantic::Transform2D pose;pose.tx=100;pose.ty=100;
        semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9210)},
            semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,
            semantic::SetTransformsOp{{{b,pose}}}};
        ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
        click(105,105);EXPECT_EQ(selected(),std::vector{a});
        click(20,20);click(140,130);EXPECT_EQ(selected(),std::vector{b});
    }
    void TearDown() override {EXPECT_TRUE(c.close());}
};
TEST_F(SelectionInput, BlankDownIsPendingUpClearsAndShiftEmptyPreserves) {
    click(140,130);ASSERT_EQ(selected(),std::vector{a});
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));EXPECT_EQ(selected(),std::vector{a});
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,20,20));EXPECT_TRUE(selected().empty());
    click(140,130);click(20,20,true);EXPECT_EQ(selected(),std::vector{a});
}
TEST_F(SelectionInput, InspectSelectsButNeverTransformsOrConsumesHistory) {
    runtime::StickyCreateRequest create;create.objectId=foundation::ObjectId::fromUint64(9300);
    create.transform.tx=580;create.transform.ty=350;
    ASSERT_EQ(f.createSticky(create).state,runtime::ConnectorCommandState::kApplied);
    create.objectId=foundation::ObjectId::fromUint64(9301);
    ASSERT_EQ(f.createSticky(create).state,runtime::ConnectorCommandState::kApplied);
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.undo());
    ASSERT_TRUE(ink_playground::InkPlaygroundHistoryTestAccess::canUndo(editor));
    ASSERT_TRUE(ink_playground::InkPlaygroundHistoryTestAccess::canRedo(editor));
    ASSERT_TRUE(editor.configureInteractionMode(interaction::InteractionMode::kInspect));
    EXPECT_FALSE(editor.configureInteractionMode(interaction::InteractionMode::kEdit));
    EXPECT_EQ(editor.interactionMode(),interaction::InteractionMode::kInspect);
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto original=*editor.qualificationObjectRecord(a);
    const auto before=snapshot();
    const auto history=ink_playground::InkPlaygroundHistoryTestAccess::historySize(editor);
    click(140,130);ASSERT_EQ(selected(),std::vector{a});
    rectangle(140,130,200,190);
    EXPECT_EQ(selected(),std::vector{a});
    EXPECT_EQ(*editor.qualificationObjectRecord(a),original);
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
    EXPECT_EQ(ink_playground::InkPlaygroundHistoryTestAccess::historySize(editor),history);
    EXPECT_FALSE(snapshot().canUndo);EXPECT_FALSE(snapshot().canRedo);
    EXPECT_FALSE(editor.undo());EXPECT_FALSE(editor.redo());
    EXPECT_TRUE(ink_playground::InkPlaygroundHistoryTestAccess::canUndo(editor));
    EXPECT_TRUE(ink_playground::InkPlaygroundHistoryTestAccess::canRedo(editor));
}
TEST_F(SelectionInput, EditStillTransformsSelectedObject) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.configureInteractionMode(interaction::InteractionMode::kEdit));
    const auto original=*editor.qualificationObjectRecord(a);
    const auto before=snapshot();
    click(140,130);ASSERT_EQ(selected(),std::vector{a});
    rectangle(140,130,200,190);
    EXPECT_NE(editor.qualificationObjectRecord(a)->transform,original.transform);
    EXPECT_GT(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, EditUsesShapeGeometryForOverlappingEllipse) {
    ASSERT_TRUE(c.qualificationRuntime().configureInteractionMode(interaction::InteractionMode::kEdit));
    checkOverlappingEllipsePoints();
}
TEST_F(SelectionInput, LegacyPointSelectionRetainsItsExistingHitPath) {
    semantic::Transform2D pose;pose.tx=100;pose.ty=100;
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9210)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,
        semantic::SetTransformsOp{{{b,pose}}}};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    click(105,105);EXPECT_EQ(selected(),std::vector{b});
}
TEST_F(SelectionInput, InspectUsesShapeGeometryForOverlappingEllipse) {
    ASSERT_TRUE(c.qualificationRuntime().configureInteractionMode(interaction::InteractionMode::kInspect));
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());checkOverlappingEllipsePoints();
}
TEST_F(SelectionInput, MultiPermissionDoesNotControlSingleObjectDrag) {
    ASSERT_TRUE(f.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    ASSERT_TRUE(f.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable));
    auto& editor=c.qualificationRuntime();const auto before=*editor.qualificationObjectRecord(b);
    const auto generation=snapshot().semanticGeneration;
    click(300,130);ASSERT_EQ(selected(),std::vector{b});rectangle(300,130,350,180);
    EXPECT_NE(editor.qualificationObjectRecord(b)->transform,before.transform);
    EXPECT_GT(snapshot().semanticGeneration,generation);
}
TEST_F(SelectionInput, ViewNeverSelectsAndCanPanOverObjects) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.configureInteractionMode(interaction::InteractionMode::kView));
    const auto before=snapshot();
    EXPECT_FALSE(editor.selectAtViewPoint(140,130));
    rectangle(140,130,180,150);
    EXPECT_TRUE(selected().empty());
    EXPECT_NE(snapshot().cameraTranslationX,before.cameraTranslationX);
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, InspectRegionAndChromeRemainReadOnly) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.configureInteractionMode(interaction::InteractionMode::kInspect));
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    rectangle(90,90,185,165);ASSERT_EQ(selected(),std::vector{a});
    ASSERT_TRUE(editor.renderSelectionOverlay());
    const auto* overlay=editor.selectionOverlay();ASSERT_TRUE(overlay);
    ASSERT_FALSE(overlay->readOnlyOutlines.empty());
    EXPECT_EQ(overlay->hitTest({100,100}),render::HandleKind::kNone);
    const auto summary=f.readSelectionSummary();
    EXPECT_TRUE(summary.actions[static_cast<std::size_t>(runtime::SelectionAction::kFit)].available());
    EXPECT_FALSE(summary.actions[static_cast<std::size_t>(runtime::SelectionAction::kDelete)].available());
    rectangle(250,90,345,165,true);ASSERT_EQ(selected(),(std::vector{a,b}));
    ASSERT_TRUE(editor.renderSelectionOverlay());overlay=editor.selectionOverlay();ASSERT_TRUE(overlay);
    const auto& frame=overlay->selectionOutline();ASSERT_TRUE(frame.visible);
    for (const auto& corner:frame.corners) EXPECT_EQ(overlay->hitTest(corner),render::HandleKind::kNone);
    click(20,20);EXPECT_TRUE(selected().empty());
}
TEST_F(SelectionInput, BlankDragUsesPreciseRegionAndShiftDownIsLatched) {
    rectangle(90,90,185,165);EXPECT_EQ(selected(),std::vector{a});
    rectangle(250,90,345,165,true);EXPECT_EQ(selected(),(std::vector{a,b}));
    rectangle(250,90,345,165,true);EXPECT_EQ(selected(),(std::vector{a,b}));
}
TEST_F(SelectionInput, CancelAndLateUpPreserveSelectionAndDocument) {
    click(140,130);const auto before=snapshot();
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    (void)pointer(input::PointerPhase::kCancel,500,200);(void)pointer(input::PointerPhase::kUp,500,200);
    EXPECT_EQ(selected(),std::vector{a});const auto after=snapshot();
    EXPECT_EQ(after.semanticGeneration,before.semanticGeneration);EXPECT_EQ(after.lastAppliedOperation,before.lastAppliedOperation);
    EXPECT_EQ(after.canUndo,before.canUndo);EXPECT_EQ(after.canRedo,before.canRedo);
    EXPECT_EQ(c.semanticObjectCount(),3U);
}
TEST_F(SelectionInput, SwitchToHandPreservesSelection) {
    click(140,130);
    ASSERT_EQ(f.setTool(4103,++request,f.readRuntimeState().identity.runtimeGeneration).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(selected(),std::vector{a});
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(selected(),std::vector{a});
}
TEST_F(SelectionInput, ExplicitRegionStartsOverObjectWithoutTransformingIt) {
    click(140,130);const auto before=snapshot();mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(120,120,330,155);EXPECT_EQ(selected(),(std::vector{b,a}));
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
    mode(runtime::CanvasSelectionMode::kFreeform);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,90,90));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,185,90));ASSERT_TRUE(pointer(input::PointerPhase::kMove,185,165));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,90,165));EXPECT_EQ(selected(),std::vector{a});
}
TEST_F(SelectionInput, EllipseTriangleCornersAndZoomDprHaveSamePreciseResult) {
    mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(260,100,264,104);EXPECT_TRUE(selected().empty());
    rectangle(420,100,424,104);EXPECT_TRUE(selected().empty());
    runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
    q.payload.kind=runtime::CanvasControlPayloadKind::kSetZoom;q.payload.scale=2;q.payload.x=400;q.payload.y=300;
    ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    ASSERT_TRUE(c.resizeSurface(render::SurfaceMetrics{800,600,1600,1200,2,1}));
    rectangle(90,90,185,165);EXPECT_EQ(selected(),std::vector{a});
    rectangle(260,100,264,104);EXPECT_TRUE(selected().empty());
}
TEST_F(SelectionInput, NewSelectionAndDeletionCannotBeOverwrittenByOldRegion) {
    const auto section=foundation::ObjectId::fromUint64(9301);
    runtime::SectionIntent create;create.objectId=section;create.transform.tx=620;create.transform.ty=300;
    ASSERT_EQ(f.submitSectionIntent(create,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    click(140,130);ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    runtime::SectionIntent select;select.action=runtime::SectionAction::kSelect;select.objectId=section;
    ASSERT_EQ(f.submitSectionIntent(select,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({9100,request});ASSERT_TRUE(receipt&&receipt->section);
    ASSERT_EQ(receipt->section->failure,runtime::SectionFailure::kNone);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,500,200));EXPECT_EQ(selected(),std::vector{section});
    ASSERT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kStale);
    runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(c.serviceFrameOpportunity(true,frame));
    EXPECT_FALSE(c.qualificationRuntime().previewSurfaceProvider()->overlayVisible());
}
TEST_F(SelectionInput, MetricsAndSourceLossCancelOnlyOwnedRegion) {
    click(140,130);ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    ASSERT_TRUE(c.registerSource(9109));++seq;ASSERT_TRUE(c.unregisterSource(9109,seq,seq*1000000));
    EXPECT_TRUE(snapshot().regionSelectionActive);
    ASSERT_TRUE(c.resizeSurface(810,610));(void)pointer(input::PointerPhase::kUp,500,200);
    EXPECT_EQ(selected(),std::vector{a});EXPECT_FALSE(snapshot().regionSelectionActive);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));
    ++seq;ASSERT_TRUE(c.unregisterSource(9100,seq,seq*1000000));
    EXPECT_FALSE(snapshot().regionSelectionActive);EXPECT_EQ(selected(),std::vector{a});
}
TEST_F(SelectionInput, RegionDoesNotConsumeRedoOrChangeCanonicalOutcome) {
    runtime::StickyCreateRequest create;create.objectId=foundation::ObjectId::fromUint64(9300);
    ASSERT_EQ(f.createSticky(create).state,runtime::ConnectorCommandState::kApplied);
    const auto expectedSticky=*c.qualificationRuntime().qualificationObjectRecord(create.objectId);
    ASSERT_EQ(f.undo(++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_TRUE(snapshot().canRedo);const auto before=snapshot();
    const auto historySize=ink_playground::InkPlaygroundHistoryTestAccess::historySize(c.qualificationRuntime());
    std::vector<semantic::ObjectRecord> records;
    for(std::uint64_t i=9101;i<=9103;++i)records.push_back(*c.qualificationRuntime().qualificationObjectRecord(foundation::ObjectId::fromUint64(i)));
    rectangle(90,90,185,165);rectangle(250,90,345,165,true);
    const auto after=snapshot();EXPECT_EQ(after.semanticGeneration,before.semanticGeneration);
    EXPECT_EQ(after.lastAppliedOperation,before.lastAppliedOperation);EXPECT_EQ(after.appliedCommitEpoch,before.appliedCommitEpoch);
    EXPECT_EQ(after.appliedCommitOrdinal,before.appliedCommitOrdinal);EXPECT_EQ(after.canUndo,before.canUndo);EXPECT_EQ(after.canRedo,before.canRedo);
    EXPECT_EQ(ink_playground::InkPlaygroundHistoryTestAccess::historySize(c.qualificationRuntime()),historySize);
    for(const auto& record:records)EXPECT_EQ(*c.qualificationRuntime().qualificationObjectRecord(record.id),record);
    ASSERT_EQ(f.redo(++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(c.semanticObjectCount(),4U);
    EXPECT_EQ(*c.qualificationRuntime().qualificationObjectRecord(create.objectId),expectedSticky);
}
TEST_F(SelectionInput, DeletingOriginalSelectionDoesNotRestoreDeletedIdentity) {
    click(140,130);ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9400)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::DeleteObjectsOp{{a}}};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,500,200));EXPECT_TRUE(selected().empty());
    EXPECT_EQ(c.semanticObjectCount(),2U);
    runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(c.serviceFrameOpportunity(true,frame));
    EXPECT_FALSE(c.qualificationRuntime().previewSurfaceProvider()->overlayVisible());
}
TEST_F(SelectionInput, SceneMutationRequeriesAtUpButCameraMutationCancels) {
    mode(runtime::CanvasSelectionMode::kRectangle);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,90,90));ASSERT_TRUE(pointer(input::PointerPhase::kMove,185,165));
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9401)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::SetTransformsOp{{{b,{1,0,0,1,100,100}}}}};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,185,165));EXPECT_EQ(selected(),(std::vector{b,a}));
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
    q.payload.kind=runtime::CanvasControlPayloadKind::kZoomAt;q.payload.scale=2;
    ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,500,200));EXPECT_EQ(selected(),(std::vector{b,a}));
}
TEST_F(SelectionInput, SecondFingerNavigationCancelsRegionBeforeTakingOver) {
    click(140,130);mode(runtime::CanvasSelectionMode::kRectangle);const auto before=snapshot();
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20,false,1,9100,input::PointerTool::kFinger));
    // Region slop is crossed, while the existing 8px Ink slop is not.
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,24,24,false,1,9100,input::PointerTool::kFinger));
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,600,220,false,2,9100,input::PointerTool::kFinger));
    EXPECT_FALSE(snapshot().regionSelectionActive);EXPECT_FLOAT_EQ(snapshot().cameraScale,before.cameraScale);
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,620,240,false,2,9100,input::PointerTool::kFinger));
    (void)pointer(input::PointerPhase::kUp,500,200,false,1,9100,input::PointerTool::kFinger);
    (void)pointer(input::PointerPhase::kUp,620,240,false,2,9100,input::PointerTool::kFinger);
    EXPECT_EQ(selected(),std::vector{a});EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, SectionRegionBackgroundIsSelectableWithoutContent) {
    runtime::SectionIntent create;create.objectId=foundation::ObjectId::fromUint64(9302);
    create.transform.tx=20;create.transform.ty=300;create.content.boundary={0,0,100,100};
    ASSERT_EQ(f.submitSectionIntent(create,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    click(140,130);mode(runtime::CanvasSelectionMode::kRectangle);const auto before=snapshot();
    rectangle(10,290,130,410);EXPECT_EQ(selected(),std::vector{create.objectId});
    EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    EXPECT_TRUE(snapshot().regionUnsupportedKinds.empty());
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, SurfaceResizeKeepsCameraAndViewCoordinates) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.setViewportZoomAt(2.0F,200.0F,150.0F));
    const auto before=snapshot();
    const auto worldBefore=editor.viewportGesture();
    for(const auto metrics : {render::SurfaceMetrics{920,680,1840,1360,2,1},
                              render::SurfaceMetrics{600,400,1200,800,2,1},
                              render::SurfaceMetrics{800,600,800,600,1,1}}) {
        ASSERT_TRUE(c.resizeSurface(metrics));
        const auto after=snapshot();
        EXPECT_FLOAT_EQ(after.cameraScale,before.cameraScale);
        EXPECT_FLOAT_EQ(after.cameraTranslationX,before.cameraTranslationX);
        EXPECT_FLOAT_EQ(after.cameraTranslationY,before.cameraTranslationY);
        EXPECT_EQ(after.semanticGeneration,before.semanticGeneration);
        EXPECT_EQ(editor.viewportGesture().translationX,worldBefore.translationX);
        EXPECT_EQ(editor.viewportGesture().translationY,worldBefore.translationY);
    }
}
TEST_F(SelectionInput, UnsupportedTextureKeepsSupportedRectangleAndLassoSelection) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.setSelectionMode(false));
    ASSERT_TRUE(editor.selectTool(interaction::CanvasEditingRuntime::ToolMode::kBrush));
    ASSERT_TRUE(editor.selectBrushProfile("chalk-grain-v1",3));
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,205,125));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,225,140));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,240,150));
    ASSERT_EQ(c.semanticObjectCount(),4U);
    const auto generation=snapshot().semanticGeneration;
    mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(90,90,350,170);
    EXPECT_EQ(selected().size(),2U);
    EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kPartial);
    EXPECT_FALSE(snapshot().regionUnsupportedKinds.empty());
    EXPECT_EQ(snapshot().semanticGeneration,generation);
    mode(runtime::CanvasSelectionMode::kFreeform);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,90,90));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,350,90));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,350,170));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,90,170));
    EXPECT_EQ(selected().size(),2U);
    EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kPartial);
    EXPECT_EQ(snapshot().semanticGeneration,generation);
}
TEST_F(SelectionInput, MultipleRootsRejectSingleObjectEditingAtRuntimeAndFacade) {
    rectangle(90,90,345,165);ASSERT_EQ(selected().size(),2U);const auto before=snapshot();
    runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;
    for (const auto kind:{runtime::CanvasControlPayloadKind::kSelectedSize,runtime::CanvasControlPayloadKind::kSelectedTransform,
         runtime::CanvasControlPayloadKind::kSelectedAppearance,runtime::CanvasControlPayloadKind::kSelectedOrder,
         runtime::CanvasControlPayloadKind::kSelectedLock,runtime::CanvasControlPayloadKind::kUnlockSelected}) {
        q.requestId=++request;q.payload.kind=kind;q.payload.width=500;q.payload.height=400;
        ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
        const auto receipt=f.canvasControlReceipt({9100,request});ASSERT_TRUE(receipt);
        EXPECT_EQ(receipt->error,runtime::CanvasControlError::kUnsupported);
    }
    auto& editor=c.qualificationRuntime();
    EXPECT_FALSE(editor.setSelectedObjectSize(400,300));EXPECT_FALSE(editor.setSelectedTransform({1,0,0,1,10,10}));
    EXPECT_FALSE(editor.patchSelectedProperty(2,semantic::PropertyValue{true}));
    EXPECT_FALSE(editor.setSelectedAppearance({}));EXPECT_FALSE(editor.setSelectedOrder(true));
    EXPECT_FALSE(editor.selectionPointer(input::PointerKey{9100,77,1},input::PointerPhase::kDown,300,130));
    EXPECT_FALSE(editor.selectionTransformActive());
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, QueuedPropertyEditRejectsChangedSemanticGeneration) {
    click(140,130);
    ASSERT_EQ(selected(),std::vector{a});
    const auto selectedBefore=snapshot();
    const auto original=*c.qualificationRuntime().qualificationObjectRecord(a);
    runtime::CanvasControlRequest q;
    q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
    q.payload.kind=runtime::CanvasControlPayloadKind::kSelectedVisible;q.payload.flag=false;
    ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);
    semantic::Operation external{semantic::OperationId{foundation::ObjectId::fromUint64(9501)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,
        semantic::SetTransformsOp{{{b,{1,0,0,1,300,100}}}}};
    ASSERT_EQ(c.applyExternalOperation(external,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    const auto afterExternal=snapshot();
    ASSERT_EQ(afterExternal.selectionRevision,selectedBefore.selectionRevision);
    ASSERT_GT(afterExternal.semanticGeneration,selectedBefore.semanticGeneration);
    ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({9100,request});ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kStaleTarget);
    EXPECT_EQ(snapshot().semanticGeneration,afterExternal.semanticGeneration);
    EXPECT_EQ(*c.qualificationRuntime().qualificationObjectRecord(a),original);
}
TEST_F(SelectionInput, SectionHasResizeHandlesOnlyAndTitleFocusKeepsHistory) {
    using Mode=runtime::SectionTitleEditorMode;
    const auto id=foundation::ObjectId::fromUint64(9340);
    runtime::SectionIntent intent;
    intent.objectId=id;
    intent.transform={1,0,0,1,320,260};
    auto submit=[&]() {
        ASSERT_EQ(f.submitSectionIntent(intent,++request,9100).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());
        const auto receipt=f.canvasControlReceipt({9100,request});
        ASSERT_TRUE(receipt && receipt->section);
        EXPECT_EQ(receipt->section->failure,runtime::SectionFailure::kNone);
        if (intent.action==runtime::SectionAction::kSetTitleEditor) {
            EXPECT_EQ(receipt->section->canonical,runtime::SectionCanonicalOutcome::kNoChange);
            EXPECT_TRUE(receipt->section->operationId.isZero());
        }
    };
    submit();
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.renderSelectionOverlay());
    ASSERT_TRUE(editor.selectionOverlay());
    const auto outline=editor.selectionOverlay()->selectionOutline();
    const render::ScreenPoint formerRotationHandle{outline.corners[1].x+20.0F,outline.corners[1].y-20.0F};
    const auto state=snapshot();
    const auto history=ink_playground::InkPlaygroundHistoryTestAccess::historySize(editor);
    auto checkHandles=[&](bool visible) {
        const auto* overlay=editor.selectionOverlay();
        ASSERT_TRUE(overlay);
        EXPECT_EQ(overlay->selectionOutline(),outline);
        EXPECT_EQ(overlay->hitTest(outline.corners[0]),visible?render::HandleKind::kTopLeft:render::HandleKind::kNone);
        EXPECT_EQ(overlay->handle(render::HandleKind::kRotation).kind,render::HandleKind::kNone);
        EXPECT_EQ(overlay->hitTest(formerRotationHandle),render::HandleKind::kNone);
        EXPECT_EQ(overlay->hitTest(outline.rotationAnchor),render::HandleKind::kNone);
    };
    checkHandles(true);
    intent.action=runtime::SectionAction::kSetTitleEditor;
    intent.selectionRevision=state.selectionRevision;
    intent.titleEditorMode=Mode::kInline;
    submit();
    checkHandles(false);
    intent.titleEditorMode=Mode::kClosed;
    intent.selectionRevision=state.selectionRevision+1;
    submit();
    checkHandles(false);
    intent.selectionRevision=state.selectionRevision;
    submit();
    checkHandles(true);
    EXPECT_EQ(snapshot().semanticGeneration,state.semanticGeneration);
    EXPECT_EQ(ink_playground::InkPlaygroundHistoryTestAccess::historySize(editor),history);
}
TEST_F(SelectionInput, MultipleRootsShareOneFrameAndOnlyWritableCorners) {
    rectangle(90,90,345,165);ASSERT_EQ(selected().size(),2U);
    auto& editor=c.qualificationRuntime();
    const auto check=[&](bool writable) {
        ASSERT_TRUE(editor.renderSelectionOverlay());
        const auto* overlay=editor.selectionOverlay();ASSERT_TRUE(overlay);
        EXPECT_TRUE(overlay->attachmentPoints().empty());
        EXPECT_TRUE(overlay->readOnlyOutlines.empty());
        const auto& frame=overlay->selectionOutline();
        ASSERT_TRUE(frame.visible);
        EXPECT_GT(frame.corners[2].x-frame.corners[0].x,200);
        using H=render::HandleKind;
        const std::array corners{H::kTopLeft,H::kTopRight,H::kBottomRight,H::kBottomLeft};
        for (std::size_t i=0;i<corners.size();++i)
            EXPECT_EQ(overlay->hitTest(frame.corners[i]),writable?corners[i]:H::kNone);
        EXPECT_EQ(overlay->handle(H::kTop).kind,H::kNone);
        EXPECT_EQ(overlay->handle(H::kRotation).kind,writable ? H::kRotation : H::kNone);
    };
    ASSERT_TRUE(f.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable));
    check(false);
    ASSERT_TRUE(f.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    check(true);
}
TEST_F(SelectionInput, FitSelectionIncludesAllRootsWithoutChangingDocument) {
    rectangle(90,90,345,165);ASSERT_EQ(selected().size(),2U);const auto before=snapshot();
    runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
    q.payload.kind=runtime::CanvasControlPayloadKind::kFit;q.payload.fitTarget=runtime::CanvasFitTarget::kSelection;
    ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto after=snapshot();EXPECT_LT(after.cameraScale,3.34F);
    EXPECT_GE(100*after.cameraScale+after.cameraTranslationX,0);
    EXPECT_LE(340*after.cameraScale+after.cameraTranslationX,800);
    EXPECT_EQ(after.semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, MixedSelectionDoesNotExposePrimaryConnectorAsSingleEditableTarget) {
    runtime::ConnectorCreateRequest q;q.objectId=foundation::ObjectId::fromUint64(9600);
    q.content.start.value=semantic::FreePointEndpoint{{20,300}};q.content.end.value=semantic::FreePointEndpoint{{120,300}};
    ASSERT_EQ(f.createConnector(q).state,runtime::ConnectorCommandState::kApplied);
    click(60,300);ASSERT_TRUE(f.readSelectedConnector().available);
    click(140,130,true);ASSERT_EQ(selected().size(),2U);EXPECT_FALSE(f.readSelectedConnector().available);
}
TEST_F(SelectionInput, RegionExcludesHiddenAndLockedWhilePointCanInspectLockedObject) {
    semantic::PatchPropertiesOp patch{{{a,1,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{false}},
        {b,2,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{true}}}};
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9601)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,patch};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    const auto before=snapshot();mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(90,90,510,170);EXPECT_EQ(selected(),std::vector{foundation::ObjectId::fromUint64(9103)});
    mode(runtime::CanvasSelectionMode::kPoint);click(300,130);EXPECT_EQ(selected(),std::vector{b});
    EXPECT_TRUE(snapshot().selectedLocked);EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
TEST_F(SelectionInput, InspectPreservesLockedAndHiddenHitRules) {
    semantic::PatchPropertiesOp patch{{{a,1,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{false}},
        {b,2,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{true}}}};
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9601)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,patch};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(c.qualificationRuntime().configureInteractionMode(interaction::InteractionMode::kInspect));
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto before=snapshot();mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(90,90,510,170);EXPECT_EQ(selected(),std::vector{foundation::ObjectId::fromUint64(9103)});
    mode(runtime::CanvasSelectionMode::kPoint);click(300,130);EXPECT_EQ(selected(),std::vector{b});
    rectangle(300,130,320,150);EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}

TEST_F(SelectionInput, AddResolvesRetainedRootsAfterExternalReparent) {
    const auto groupId=foundation::ObjectId::fromUint64(9700);
    semantic::ObjectRecord group;group.id=groupId;group.kind=semantic::ObjectKind::kGroup;group.kind_version=1;
    group.content=semantic::GroupContent{};group.placement.order_key=semantic::OrderKey({4});
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(9701)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{group}}};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    click(140,130);ASSERT_EQ(selected(),std::vector{a});
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,250,90,true));ASSERT_TRUE(pointer(input::PointerPhase::kMove,345,165));
    const auto before=*c.qualificationRuntime().qualificationObjectRecord(a);
    semantic::EditContainerTopologyOp move;move.effect=semantic::RelocateObjectsEffect{};
    move.guard.nodes={{a,before.kind,before.kind_version,before.placement,before.transform},
        {groupId,group.kind,group.kind_version,group.placement,group.transform}};
    move.guard.child_sets={{{},{{a,semantic::OrderKey({1})},{b,semantic::OrderKey({2})},
        {foundation::ObjectId::fromUint64(9103),semantic::OrderKey({3})},{groupId,semantic::OrderKey({4})}}},{groupId,{}}};
    move.relocations={{a,{groupId,semantic::OrderKey({1})},before.transform}};
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9702)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,move};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,345,165));
    EXPECT_EQ(selected(),(std::vector{groupId,b}));
    EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    // Clicking an already acquired Group never leaves its old child selected too.
    click(140,130,true);EXPECT_EQ(selected(),(std::vector{groupId,b}));
    runtime::SectionIntent enter;enter.action=runtime::SectionAction::kEnterGroupScope;enter.objectId=groupId;
    ASSERT_EQ(f.submitSectionIntent(enter,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    semantic::Operation overlap{semantic::OperationId{foundation::ObjectId::fromUint64(9704)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::SetTransformsOp{{{b,{1,0,0,1,100,100}}}}};
    ASSERT_EQ(c.applyExternalOperation(overlap,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    overlap.id=semantic::OperationId{foundation::ObjectId::fromUint64(9705)};
    overlap.payload=semantic::SetPlacementsOp{{{b,{{},semantic::OrderKey({5})}}}};
    ASSERT_EQ(c.applyExternalOperation(overlap,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    click(140,130);EXPECT_EQ(selected(),std::vector{a});
}
TEST_F(SelectionInput, StaleRegionRetiresVisiblePreviewAfterCanonicalReplacement) {
    auto& editor=c.qualificationRuntime();
    click(140,130);mode(runtime::CanvasSelectionMode::kRectangle);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,20,20));ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,200));
    ASSERT_TRUE(editor.previewSurfaceProvider()->overlayVisible());ASSERT_FALSE(editor.transientOverlayDirty());
    runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
    q.payload.kind=runtime::CanvasControlPayloadKind::kZoomAt;q.payload.scale=2;
    ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(c.serviceFrameOpportunity(true,frame));
    EXPECT_FALSE(snapshot().regionSelectionActive);EXPECT_FALSE(editor.previewSurfaceProvider()->overlayVisible());
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,500,200));
    EXPECT_EQ(selected(),std::vector{a});EXPECT_FALSE(editor.previewSurfaceProvider()->overlayVisible());
}
TEST_F(SelectionInput, MixedLockedSelectionRejectsDeletionInBothOrdersWithoutHistoryMutation) {
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9703)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,
        semantic::PatchPropertiesOp{{{b,2,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{true}}}}};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    for (bool lockedFirst:{false,true}) {
        mode(runtime::CanvasSelectionMode::kPoint);
        click(lockedFirst?300.F:140.F,130);click(lockedFirst?140.F:300.F,130,true);
        ASSERT_EQ(selected().size(),2U);EXPECT_TRUE(snapshot().selectedLocked);
        const auto before=snapshot();const auto historySize=ink_playground::InkPlaygroundHistoryTestAccess::historySize(c.qualificationRuntime());
        EXPECT_FALSE(c.qualificationRuntime().deleteSelectedObjects());
        runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=9100;q.requestId=++request;
        q.payload.kind=runtime::CanvasControlPayloadKind::kDeleteSelected;
        ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
        const auto receipt=f.canvasControlReceipt({9100,request});ASSERT_TRUE(receipt);EXPECT_NE(receipt->error,runtime::CanvasControlError::kNone);
        EXPECT_EQ(c.semanticObjectCount(),3U);EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
        EXPECT_EQ(snapshot().canUndo,before.canUndo);EXPECT_EQ(snapshot().canRedo,before.canRedo);
        EXPECT_EQ(ink_playground::InkPlaygroundHistoryTestAccess::historySize(c.qualificationRuntime()),historySize);
        ASSERT_TRUE(c.qualificationRuntime().qualificationObjectRecord(a));ASSERT_TRUE(c.qualificationRuntime().qualificationObjectRecord(b));
    }
}
TEST_F(SelectionInput, SectionBackgroundDoesNotMaskContentAndBoundaryRemainsSelectable) {
    const auto section=foundation::ObjectId::fromUint64(9800);
    runtime::SectionIntent create;create.objectId=section;create.content.boundary={50,50,500,200};
    ASSERT_EQ(f.submitSectionIntent(create,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    click(140,130);EXPECT_EQ(selected(),std::vector{a});
    // A Section created later is above unrelated content in paint order.
    click(300,130);EXPECT_EQ(selected(),std::vector{b});
    click(70,210);EXPECT_EQ(selected(),std::vector{section});
    click(140,130);EXPECT_EQ(selected(),std::vector{a});
    click(50,200);EXPECT_EQ(selected(),std::vector{section});
    const auto before=snapshot();ASSERT_TRUE(pointer(input::PointerPhase::kDown,50,200));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,40,200));ASSERT_TRUE(pointer(input::PointerPhase::kCancel,40,200));
    EXPECT_EQ(selected(),std::vector{section});EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
    // Hidden children are skipped; existing point inspection of locked ones remains.
    semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(9801)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,
        semantic::PatchPropertiesOp{{{a,1,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{false}},
            {b,2,semantic::PropertyPatchAction::kSet,semantic::PropertyValue{true}}}}};
    ASSERT_EQ(c.applyExternalOperation(op,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    click(140,130);EXPECT_EQ(selected(),std::vector{section});
    click(300,130);EXPECT_EQ(selected(),std::vector{b});EXPECT_TRUE(snapshot().selectedLocked);
}

TEST_F(SelectionInput, PointSelectsVisibleInkOrTheObjectUnderItsGap) {
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.setSelectionMode(false));
    ASSERT_TRUE(editor.selectTool(interaction::CanvasEditingRuntime::ToolMode::kBrush));
    ASSERT_TRUE(editor.selectBrushProfile("round-handdrawn",4));
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,80,75));
    for (int i=1; i<=14; ++i) {
        const float step = static_cast<float>(i);
        ASSERT_TRUE(pointer(input::PointerPhase::kMove,80.0F+step*10.0F,75.0F+step*7.5F));
    }
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,220,180));
    ASSERT_EQ(c.semanticObjectCount(),4U);
    mode(runtime::CanvasSelectionMode::kPoint);
    const auto generation=snapshot().semanticGeneration;
    click(140,120);
    ASSERT_EQ(selected().size(),1U);
    const auto stroke=selected().front();
    ASSERT_EQ(editor.qualificationObjectRecord(stroke)->kind,semantic::ObjectKind::kVectorStroke);
    click(155,108);
    EXPECT_EQ(selected(),std::vector{a});
    click(215,90);
    EXPECT_TRUE(selected().empty());
    click(155,108);
    click(140,120,true);
    EXPECT_EQ(selected(),(std::vector{a,stroke}));
    EXPECT_EQ(snapshot().semanticGeneration,generation);
}

TEST_F(SelectionInput, PointAndRegionSkipTransformedDabsIncludingVisiblePigment) {
    semantic::StrokeRecord ink;
    ink.brush.brush_family_id=1;
    ink.brush.brush_version=1;
    ink.brush.color={0,0,0,1};
    ink.brush.opacity=1;
    ink.brush.nominal_size=6;

    semantic::ObjectRecord line;
    line.id=foundation::ObjectId::fromUint64(9501);
    line.kind=semantic::ObjectKind::kVectorStroke;
    line.kind_version=1;
    line.placement.order_key=semantic::OrderKey{{4}};
    line.transform={1,0,0,1,100,130};
    ink.data=semantic::VectorStrokeData{{{{0,0},1,{}},{{80,0},1,{}}}};
    line.content=semantic::VectorStrokeContent{ink};

    semantic::ObjectRecord stamps;
    stamps.id=foundation::ObjectId::fromUint64(9502);
    stamps.kind=semantic::ObjectKind::kDabStroke;
    stamps.kind_version=1;
    stamps.placement.order_key=semantic::OrderKey{{5}};
    stamps.transform={0,1,-1,0,150,110};
    ink.brush.brush_family_id=3;
    ink.brush.texture_resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(9505)};
    ink.data=semantic::DabStrokeData{{{{20,0},16,0,1},{{20,36},16,0,1}}};
    stamps.content=semantic::DabStrokeContent{ink};
    stamps.erase_masks.push_back({foundation::ObjectId::fromUint64(9503),semantic::FilledPathMask{
        semantic::VectorPathGeometry{semantic::FillRule::kEvenOdd,{semantic::MoveTo{{17,-3}},
            semantic::LineTo{{23,-3}},semantic::LineTo{{23,3}},semantic::LineTo{{17,3}},semantic::ClosePath{}}}}});
    const semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(9504)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{line,stamps}}};
    const auto applied=c.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync);
    ASSERT_EQ(applied.disposition,semantic::ApplyDisposition::kApplied) << static_cast<int>(applied.error.issue);
    auto& editor=c.qualificationRuntime();
    const auto pick=[&](float x,float y,foundation::ObjectId expected){
        ASSERT_TRUE(editor.selectAtViewPoint(x,y));
        EXPECT_EQ(selected(),std::vector{expected});
    };
    pick(114,130,line.id);   // Solid pigment also lets the line through.
    pick(150,130,line.id);   // The center of this stamp was erased.
    pick(150,136,a);         // Off the line, the shape underneath is selectable.
    pick(131,130,line.id);   // Between stamps, the underlying line is visible.
    pick(131,136,a);
    mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(90,90,190,170);
    const auto roots=selected();
    EXPECT_EQ(roots.size(),2U);
    EXPECT_NE(std::find(roots.begin(),roots.end(),a),roots.end());
    EXPECT_NE(std::find(roots.begin(),roots.end(),line.id),roots.end());
}

TEST_F(SelectionInput, RealBrushRegionUsesPublishedVisibleOutlineWithoutDocumentWrites) {
    ASSERT_EQ(f.setTool(4101,++request,f.readRuntimeState().identity.runtimeGeneration,9100).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,50,300));ASSERT_TRUE(pointer(input::PointerPhase::kMove,500,500));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,500,500));ASSERT_EQ(c.semanticObjectCount(),4U);
    mode(runtime::CanvasSelectionMode::kRectangle);const auto before=snapshot();
    rectangle(40,290,510,510);EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    ASSERT_EQ(selected().size(),1U);
    const auto object=c.qualificationRuntime().qualificationObjectRecord(selected().front());ASSERT_TRUE(object);
    EXPECT_EQ(object->kind,semantic::ObjectKind::kVectorStroke);
    rectangle(40,480,65,500);EXPECT_TRUE(selected().empty());
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);EXPECT_EQ(snapshot().lastAppliedOperation,before.lastAppliedOperation);
    EXPECT_EQ(snapshot().canUndo,before.canUndo);EXPECT_EQ(snapshot().canRedo,before.canRedo);
}

TEST_F(SelectionInput, SectionAreaPrefersContentAndWholeBoundaryProducesNonredundantRoots) {
    runtime::SectionIntent section;section.objectId=foundation::ObjectId::fromUint64(9900);section.content.boundary={50,50,500,200};
    ASSERT_EQ(f.submitSectionIntent(section,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    runtime::SectionIntent move;move.action=runtime::SectionAction::kReparent;move.objects={a};move.parentId=section.objectId;
    ASSERT_EQ(f.submitSectionIntent(move,++request,9100).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto before=snapshot();mode(runtime::CanvasSelectionMode::kRectangle);
    rectangle(90,90,185,165);EXPECT_EQ(selected(),std::vector{a});
    rectangle(40,40,560,260);auto roots=selected();ASSERT_EQ(roots.size(),3U);
    EXPECT_NE(std::find(roots.begin(),roots.end(),section.objectId),roots.end());
    EXPECT_EQ(std::find(roots.begin(),roots.end(),a),roots.end());
    rectangle(40,40,560,260);EXPECT_EQ(selected(),roots);
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);EXPECT_EQ(snapshot().lastAppliedOperation,before.lastAppliedOperation);
}
TEST_F(SelectionInput, ParentedSectionBackgroundUsesComposedWorldTransform) {
    const auto group=foundation::ObjectId::fromUint64(9910),section=foundation::ObjectId::fromUint64(9911);
    semantic::ObjectRecord parent;parent.id=group;parent.kind=semantic::ObjectKind::kGroup;parent.kind_version=1;
    parent.content=semantic::GroupContent{};parent.transform.tx=100;parent.transform.ty=100;parent.placement.order_key=semantic::OrderKey({4});
    semantic::ObjectRecord container;container.id=section;container.kind=semantic::ObjectKind::kSection;container.kind_version=1;
    container.content=semantic::SectionContent{{0,0,200,140},"",0,0};container.placement={group,semantic::OrderKey({1})};
    semantic::ObjectRecord child;child.id=foundation::ObjectId::fromUint64(9912);child.kind=semantic::ObjectKind::kShape;child.kind_version=1;
    child.content=semantic::ShapeContent{1,20,20};child.placement.order_key=semantic::OrderKey({5});child.transform.tx=115;child.transform.ty=115;
    semantic::Operation operation{semantic::OperationId{foundation::ObjectId::fromUint64(9913)},semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{parent,container,child}}};
    ASSERT_EQ(c.applyExternalOperation(operation,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    mode(runtime::CanvasSelectionMode::kRectangle);rectangle(110,110,140,140);
    auto roots=selected();EXPECT_NE(std::find(roots.begin(),roots.end(),child.id),roots.end());
    EXPECT_EQ(std::find(roots.begin(),roots.end(),group),roots.end());
}
TEST_F(SelectionInput, ImportedCropFrameExcludesTrimmedSourceAndCropKeepsInputOwnership) {
    runtime::ImageImportRequest image;image.objectId=foundation::ObjectId::fromUint64(9902);
    image.bytes={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,4,0,0,0,181,28,12,2,0,0,0,11,73,68,65,84,120,218,99,100,248,15,0,1,5,1,1,39,24,227,102,0,0,0,0,73,69,78,68,174,66,96,130};
    image.width=100;image.height=100;image.transform.tx=550;image.transform.ty=300;
    image.sourceRect=semantic::NormalizedRect{.25,.25,.5,.5};image.contentMode=semantic::ImageContentMode::kStretch;
    ASSERT_EQ(f.importImage(image).state,runtime::ImageCommandState::kApplied);
    click(600,350);
    auto& editor=c.qualificationRuntime();
    ASSERT_TRUE(editor.renderSelectionOverlay());
    const auto* overlay=editor.selectionOverlay();
    ASSERT_TRUE(overlay);
    const auto corner=overlay->handle(render::HandleKind::kTopRight).center;
    const auto rotation=overlay->handle(render::HandleKind::kRotation);
    EXPECT_GT(rotation.center.x,corner.x);
    EXPECT_LT(rotation.center.y,corner.y);
    EXPECT_EQ(overlay->hitTest(rotation.center),render::HandleKind::kRotation);
    EXPECT_EQ(overlay->attachmentPoints().size(),4U);
    mode(runtime::CanvasSelectionMode::kRectangle);const auto before=snapshot();
    rectangle(510,330,530,350);EXPECT_TRUE(selected().empty());
    rectangle(555,305,645,395);EXPECT_EQ(selected(),std::vector{image.objectId});
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);EXPECT_EQ(snapshot().lastAppliedOperation,before.lastAppliedOperation);
    const auto begin=f.beginImageCrop({image.objectId});ASSERT_EQ(begin.state,runtime::ImageCommandState::kApplied);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,570,330));ASSERT_TRUE(pointer(input::PointerPhase::kMove,580,335));
    EXPECT_FALSE(snapshot().regionSelectionActive);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,580,335));
    ASSERT_TRUE(f.readImageCrop().active);EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
    ASSERT_EQ(f.cancelImageCrop(begin.cropToken).state,runtime::ImageCommandState::kApplied);
    const auto second=f.beginImageCrop({image.objectId});ASSERT_EQ(second.state,runtime::ImageCommandState::kApplied);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,570,330));ASSERT_TRUE(pointer(input::PointerPhase::kCancel,570,330));
    EXPECT_FALSE(f.readImageCrop().active);EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}

TEST_F(SelectionInput, MiterStrokeOutsideNominalBoundsStillReachesPreciseRegionQuery) {
    semantic::ObjectRecord triangle;triangle.id=foundation::ObjectId::fromUint64(9960);triangle.kind=semantic::ObjectKind::kShape;
    triangle.kind_version=2;triangle.content=semantic::ShapeContent{3,100,100};triangle.placement.order_key=semantic::OrderKey({4});
    triangle.transform.tx=600;triangle.transform.ty=300;
    triangle.properties.entries={{0x100U,semantic::FillStyleValue{semantic::NoFill{}}},
        {0x101U,semantic::StrokeStyleValue{semantic::SolidStroke{{0,0,0,1},20,semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}}}}};
    semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(9961)},semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{triangle}}};
    ASSERT_EQ(c.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    mode(runtime::CanvasSelectionMode::kRectangle);rectangle(647,278,653,284);
    EXPECT_EQ(snapshot().selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);EXPECT_EQ(selected(),std::vector{triangle.id});
}

TEST(SelectionBatch2Runtime, RealShapeCreationLeavesSectionTopologyAdmissible) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));ASSERT_TRUE(c.registerSource(6008));
    auto& f=c.controlFacade();std::uint64_t sequence=0,request=0;
    const auto pointer=[&](input::PointerPhase phase,float x,float y) {
        input::PlatformPointerSample p;p.source=6008;p.pointer=1;p.sequence=++sequence;p.timestampNs=sequence*1000000;p.phase=phase;p.x=x;p.y=y;
        input::PlatformPointerBatch batch;batch.samples={p};return c.submit(batch);
    };
    std::vector<foundation::ObjectId> createdIds;
    for(unsigned i=0;i<3;++i) {
        runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=6008;q.requestId=++request;
        q.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;q.payload.creationPreset=static_cast<runtime::CanvasCreationPreset>(i);
        ASSERT_EQ(f.submitCanvasControl(q).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
        const float x=100+static_cast<float>(i)*160;
        ASSERT_TRUE(pointer(input::PointerPhase::kDown,x,100));ASSERT_TRUE(pointer(input::PointerPhase::kMove,x+80,160));ASSERT_TRUE(pointer(input::PointerPhase::kUp,x+80,160));
        // Identity is opaque and Runtime-namespaced. Observe the newly committed
        // object without assuming allocator bits or changing the input sequence.
        const auto objects=c.qualificationRuntime().snapshotObjects();
        ASSERT_EQ(objects.size(),i+1U);
        const auto added=std::find_if(objects.begin(),objects.end(),[&](const auto& object) {
            return std::find(createdIds.begin(),createdIds.end(),object.id)==createdIds.end();
        });
        ASSERT_NE(added,objects.end());ASSERT_FALSE(added->id.isZero());
        createdIds.push_back(added->id);
    }
    ASSERT_EQ(c.semanticObjectCount(),3U);
    const auto* second=c.qualificationRuntime().qualificationObjectRecord(createdIds[1]);
    const auto* third=c.qualificationRuntime().qualificationObjectRecord(createdIds[2]);
    ASSERT_NE(second,nullptr);ASSERT_NE(third,nullptr);EXPECT_NE(second->placement.order_key,third->placement.order_key);
    EXPECT_LT(second->placement.order_key,third->placement.order_key);
    EXPECT_GT(second->placement.order_key,semantic::OrderKey({0xFEU,0xFFU,0xFFU}));
    runtime::SectionIntent create;create.objectId=foundation::ObjectId::fromUint64(6009);create.content.boundary={40,40,520,200};
    ASSERT_EQ(f.submitSectionIntent(create,++request,6008).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({6008,request});ASSERT_TRUE(receipt&&receipt->section);
    EXPECT_EQ(receipt->section->failure,runtime::SectionFailure::kNone);EXPECT_EQ(c.semanticObjectCount(),4U);
    EXPECT_TRUE(c.close());
}

}

TEST(SelectionGroupScope, KeepsAndUpdatesGroupOutlineDuringChildDrag) {
    using namespace canvas;
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade();constexpr std::uint64_t client=4300;
    const auto a=foundation::ObjectId::fromUint64(4301),b=foundation::ObjectId::fromUint64(4302);
    const auto group=foundation::ObjectId::fromUint64(4303);
    std::uint64_t request=0;
    for(const auto id:{a,b}) {
        runtime::SectionIntent create;create.objectId=id;create.content.boundary={0,0,80,60};
        create.transform.tx=id==a?100:260;create.transform.ty=100;
        ASSERT_EQ(f.submitSectionIntent(create,++request,client).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({client,request})->state,runtime::CanvasControlReceiptState::kApplied);
    }
    ASSERT_EQ(f.groupObjects({a,b},group,++request,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({client,request})->state,runtime::CanvasControlReceiptState::kApplied);
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_TRUE(c.registerSource(client));
    runtime::SectionIntent enter;enter.action=runtime::SectionAction::kEnterGroupScope;enter.objectId=group;
    ASSERT_EQ(f.submitSectionIntent(enter,++request,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.readSelectionSummary().count,0U);
    auto& editor=c.qualificationRuntime();ASSERT_TRUE(editor.renderSelectionOverlay());
    const auto scopeBounds=f.readSelectionSummary().groupScopeBounds;
    ASSERT_TRUE(scopeBounds);
    EXPECT_FALSE(f.readSelectionSummary().bounds.world);
    ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    runtime::SectionIntent leave;leave.action=runtime::SectionAction::kLeaveGroupScope;
    ASSERT_EQ(f.submitSectionIntent(leave,++request,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_FALSE(f.readSelectionSummary().groupScope);
    EXPECT_FALSE(f.readSelectionSummary().groupScopeBounds);
    runtime::TextIntent doubleClick;doubleClick.clientId=client;doubleClick.requestId=++request;
    doubleClick.target=f.mountedCanvasTargets().front();doubleClick.kind=runtime::TextIntentKind::kEditAtPoint;
    doubleClick.viewX=110;doubleClick.viewY=110;
    ASSERT_EQ(f.submitTextIntent(doubleClick).status,runtime::TextStatus::kQueued);ASSERT_TRUE(c.ownerPump());
    ASSERT_EQ(f.readSelectionSummary().groupScope,group);
    EXPECT_EQ(f.readSelectionSummary().groupScopeBounds,scopeBounds);
    ASSERT_EQ(f.readSelectionSummary().primary,a);
    EXPECT_EQ(f.readTextEditor().phase,runtime::TextPhase::kClosed);
    ASSERT_TRUE(editor.renderSelectionOverlay());
    ASSERT_NE(editor.selectionOverlay(),nullptr);
    ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    const auto beforeOutline=editor.selectionOverlay()->readOnlyOutlines.front();
    const auto beforeGeneration=c.readback().semanticGeneration;
    std::uint64_t seq=0;
    const auto pointer=[&](input::PointerPhase phase,float x,float y) {
        const auto view=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
        input::PlatformPointerBatch batch;++seq;
        batch.samples.push_back({client,1,seq,seq*1000000,x*view.cameraScale+view.cameraTranslationX,
            y*view.cameraScale+view.cameraTranslationY,0,0,0,{},{},input::SampleProvenance::kConfirmedCurrent,phase});
        return c.submit(batch);
    };
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,110,110));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,610,410));
    ASSERT_NE(editor.selectionOverlay(),nullptr);
    ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    const auto previewOutline=editor.selectionOverlay()->readOnlyOutlines.front();
    EXPECT_EQ(c.readback().semanticGeneration,beforeGeneration);
    EXPECT_GT(previewOutline.corners[1].x,beforeOutline.corners[1].x);
    EXPECT_GT(previewOutline.corners[2].y,beforeOutline.corners[2].y);
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,610,410));
    auto moved=f.readSection(a);EXPECT_EQ(moved.parentId,group);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,600);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,400);
    EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.tx,260);
    const auto movedScope=f.readSelectionSummary().groupScopeBounds;
    ASSERT_TRUE(movedScope);
    EXPECT_GT(movedScope->right,scopeBounds->right);
    EXPECT_GT(movedScope->bottom,scopeBounds->bottom);
    ASSERT_TRUE(editor.renderSelectionOverlay());
    ASSERT_NE(editor.selectionOverlay(),nullptr);
    ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[1].x,previewOutline.corners[1].x,0.1F);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[2].y,previewOutline.corners[2].y,0.1F);
    ASSERT_EQ(f.undo(++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());moved=f.readSection(a);EXPECT_EQ(moved.parentId,group);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,100);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,100);
    ASSERT_TRUE(editor.renderSelectionOverlay());ASSERT_NE(editor.selectionOverlay(),nullptr);
    ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[1].x,beforeOutline.corners[1].x,0.1F);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[2].y,beforeOutline.corners[2].y,0.1F);
    ASSERT_EQ(f.redo(++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_TRUE(editor.renderSelectionOverlay());
    ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_EQ(editor.selectionOverlay()->readOnlyOutlines.size(),1U);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[1].x,previewOutline.corners[1].x,0.1F);
    EXPECT_NEAR(editor.selectionOverlay()->readOnlyOutlines.front().corners[2].y,previewOutline.corners[2].y,0.1F);
    EXPECT_TRUE(c.close());
}

#if defined(AXIOM_ENABLE_FRAME_TIMING)
#include "canvas/foundation/internal/frame_timing.hpp"
namespace {
TEST_F(SelectionInput, TransientMovesDoNotEncodeDiscardedCanonicalBytes) {
    click(140,130);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,140,130));
    const auto before=snapshot();
    namespace timing=foundation::internal::frame_timing;
    timing::Context observed;
    const auto previous=timing::active;
    timing::active=&observed;
    const bool accepted=pointer(input::PointerPhase::kMove,168,149);
    timing::active=previous;
    ASSERT_TRUE(accepted);
    const auto bytes=observed.counters[static_cast<std::size_t>(timing::Counter::encoded_bytes)];
    EXPECT_EQ(bytes,0U) << "actual transient Move encoded then discarded canonical bytes";
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
    EXPECT_EQ(snapshot().lastAppliedOperation,before.lastAppliedOperation);
    ASSERT_TRUE(pointer(input::PointerPhase::kCancel,168,149));
    EXPECT_EQ(snapshot().semanticGeneration,before.semanticGeneration);
}
}
#endif
