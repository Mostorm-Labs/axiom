#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/runtime_facade.hpp"
#include <gtest/gtest.h>
#include <thread>

namespace {
using namespace canvas;
TEST(FC08SectionConsumer, EmptyCreateRenameResizeReleaseUseRealHistory) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    runtime::RuntimeFacade& f=c.controlFacade();
    const auto readPixels = [&] {
        runtime::RuntimeFrameOpportunity frame;
        EXPECT_TRUE(c.serviceFrameOpportunity(true, frame));
        std::vector<std::uint8_t> pixels(800 * 600 * 4);
        EXPECT_TRUE(c.readCanonicalRgba(pixels));
        return pixels;
    };
    const auto emptyCanvas = readPixels();
    const auto emptyBoard = f.readBoardOverview();
    EXPECT_TRUE(emptyBoard.available);
    EXPECT_FALSE(emptyBoard.bounds.has_value());
    EXPECT_TRUE(emptyBoard.sections.empty());
    runtime::SectionIntent intent;intent.objectId=foundation::ObjectId::fromUint64(5100);
    intent.transform.tx=50;intent.transform.ty=60;
    auto submit=[&](std::uint64_t request) {
        EXPECT_EQ(f.submitSectionIntent(intent,request,8800).state,runtime::ProductControlState::kQueued);
        EXPECT_TRUE(c.ownerPump());
        const auto receipt=f.canvasControlReceipt({8800,request});
        EXPECT_TRUE(receipt.has_value());
        if(receipt)EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied)<<receipt->detail;
    };
    submit(1);ASSERT_EQ(c.semanticObjectCount(),1U);
    auto s=f.readSection(intent.objectId);ASSERT_TRUE(s.available);ASSERT_TRUE(s.projectionReady);
    EXPECT_EQ(s.content.title,"Section");EXPECT_FLOAT_EQ(s.worldQuad[0].x,50);
    EXPECT_EQ(s.content.boundary.width, 320);
    EXPECT_EQ(s.content.boundary.height, 240);
    const auto summary = f.readSelectionSummary();
    EXPECT_EQ(summary.roots, s.selectedRoots);
    EXPECT_EQ(summary.primary, intent.objectId);
    EXPECT_NE(readPixels(), emptyCanvas);
    intent.action=runtime::SectionAction::kRename;intent.content.title="区域 A";submit(2);
    EXPECT_EQ(f.readSection(intent.objectId).content.title,"区域 A");
    const auto overview = f.readBoardOverview();
    ASSERT_TRUE(overview.available);
    ASSERT_TRUE(overview.bounds.has_value());
    EXPECT_EQ(overview.semanticGeneration, f.readSection(intent.objectId).semanticGeneration);
    ASSERT_EQ(overview.sections.size(), 1U);
    EXPECT_EQ(overview.sections.front().objectId, intent.objectId);
    EXPECT_EQ(overview.sections.front().title, "区域 A");
    intent.action=runtime::SectionAction::kResize;intent.content.boundary={-20,0,120,80};submit(3);
    EXPECT_DOUBLE_EQ(f.readSection(intent.objectId).content.boundary.x,-20);
    const auto state=f.readRuntimeState();
    EXPECT_EQ(f.undo(4,state.identity.runtimeGeneration,8800).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_DOUBLE_EQ(f.readSection(intent.objectId).content.boundary.x,0);
    intent.action=runtime::SectionAction::kRelease;submit(5);EXPECT_EQ(c.semanticObjectCount(),0U);
    EXPECT_TRUE(f.readBoardOverview().sections.empty());
    EXPECT_EQ(readPixels(), emptyCanvas);
    EXPECT_EQ(f.undo(6,state.identity.runtimeGeneration,8800).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(f.readSection(intent.objectId).content.title,"区域 A");
    EXPECT_NE(readPixels(), emptyCanvas);
    EXPECT_EQ(f.redo(7, state.identity.runtimeGeneration, 8800).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    EXPECT_EQ(c.semanticObjectCount(), 0U);
    EXPECT_EQ(readPixels(), emptyCanvas);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, TitleAuthoringLimitsApplyToWholeUnicodeCharactersAndOneLine) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade(); std::uint64_t request=0;
    runtime::SectionIntent intent; intent.objectId=foundation::ObjectId::fromUint64(5127);
    auto submit=[&](bool accepted) {
        ASSERT_EQ(f.submitSectionIntent(intent,++request,8819).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());
        const auto r=f.canvasControlReceipt({8819,request});
        ASSERT_TRUE(r && r->section);
        EXPECT_EQ(r->section->failure==runtime::SectionFailure::kNone,accepted);
    };
    std::string fifty;
    // UTF-8 for U+7532 and U+1F600, independent of the compiler code page.
    for(int i=0;i<25;++i) fifty+="\xe7\x94\xb2\xf0\x9f\x98\x80";
    intent.content.title=fifty+"a"; submit(false);
    intent.content.title=fifty; submit(true);
    const auto generation=c.readback().semanticGeneration;
    intent.action=runtime::SectionAction::kRename;
    // Unicode NEL, line separator and paragraph separator in UTF-8.
    for(const auto* invalid:{"a\nb","a\rb","a\xc2\x85" "b","a\xe2\x80\xa8" "b","a\xe2\x80\xa9" "b"}) {
        intent.content.title=invalid;submit(false);
    }
    EXPECT_EQ(c.readback().semanticGeneration,generation);
    EXPECT_EQ(f.readSection(intent.objectId).content.title,fifty);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, WrapReparentReleasePreserveWorldAndRejectCycleAtomically) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade();
    const auto a=foundation::ObjectId::fromUint64(5200),b=foundation::ObjectId::fromUint64(5201);
    runtime::StickyCreateRequest sticky;sticky.objectId=a;sticky.content={80,80};sticky.transform.tx=40;sticky.transform.ty=60;
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    sticky.objectId=b;sticky.transform.tx=240;
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    auto command=[&](runtime::SectionIntent intent,std::uint64_t n,bool accepted=true) {
        EXPECT_EQ(f.submitSectionIntent(intent,n,8801).state,runtime::ProductControlState::kQueued);
        EXPECT_TRUE(c.ownerPump());const auto receipt=f.canvasControlReceipt({8801,n});
        EXPECT_TRUE(receipt);if(receipt)EXPECT_EQ(receipt->state==runtime::CanvasControlReceiptState::kApplied,accepted)<<receipt->detail;
    };
    runtime::SectionIntent wrap;wrap.action=runtime::SectionAction::kWrap;wrap.objects={a,b};
    wrap.objectId=foundation::ObjectId::fromUint64(5300);command(wrap,1);
    auto s=f.readSection(wrap.objectId);ASSERT_TRUE(s.available);ASSERT_EQ(s.members.size(),2U);
    EXPECT_DOUBLE_EQ(s.members[0].worldTransform.tx,40);EXPECT_DOUBLE_EQ(s.members[1].worldTransform.tx,240);
    runtime::SectionIntent create;create.objectId=foundation::ObjectId::fromUint64(5301);create.transform={0,2,-2,0,400,300};command(create,2);
    runtime::SectionIntent move;move.action=runtime::SectionAction::kReparent;move.objects={a};move.parentId=create.objectId;command(move,3);
    auto target=f.readSection(create.objectId);ASSERT_EQ(target.members.size(),1U);
    EXPECT_DOUBLE_EQ(target.members[0].worldTransform.tx,40);EXPECT_DOUBLE_EQ(target.members[0].worldTransform.ty,60);
    const auto before=c.readback().semanticGeneration;
    move.objects={create.objectId};move.parentId=create.objectId;command(move,4,false);
    EXPECT_EQ(c.readback().semanticGeneration,before);EXPECT_TRUE(f.readCanvasControlSnapshot(f.mountedCanvasTargets()[0]).canUndo);
    runtime::SectionIntent release;release.action=runtime::SectionAction::kRelease;release.objectId=create.objectId;command(release,5);
    EXPECT_FALSE(f.readSection(create.objectId).available);EXPECT_EQ(c.semanticObjectCount(),3U);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, DuplicateCollisionStaleAndRecoveryHaveTruthfulReceipts) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    runtime::SectionIntent intent;intent.objectId=foundation::ObjectId::fromUint64(5400);
    EXPECT_EQ(f.submitSectionIntent(intent,1,8802).state,runtime::ProductControlState::kQueued);
    EXPECT_EQ(f.submitSectionIntent(intent,1,8802).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto generation=c.readback().semanticGeneration;
    EXPECT_EQ(f.submitSectionIntent(intent,1,8802).state,runtime::ProductControlState::kApplied);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(c.readback().semanticGeneration,generation);
    intent.content.title="collision";
    EXPECT_EQ(f.submitSectionIntent(intent,1,8802).state,runtime::ProductControlState::kRejected);
    EXPECT_EQ(f.readSection(intent.objectId).content.title,"Section");
    intent.action=runtime::SectionAction::kRename;intent.expectedSemanticGeneration=generation+50;
    EXPECT_EQ(f.submitSectionIntent(intent,2,8802).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto stale=f.canvasControlReceipt({8802,2});ASSERT_TRUE(stale&&stale->section);
    EXPECT_EQ(stale->section->failure,runtime::SectionFailure::kStale);EXPECT_EQ(c.readback().semanticGeneration,generation);
    ASSERT_TRUE(c.loseSurface());ASSERT_TRUE(c.rebindSurface());ASSERT_TRUE(c.ownerPump());
    EXPECT_TRUE(f.readSection(intent.objectId).projectionReady);EXPECT_EQ(c.readback().semanticGeneration,generation);
    runtime::RuntimeFrameOpportunity frame;EXPECT_TRUE(c.serviceFrameOpportunity(true,frame));
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, BoundaryPointerChangesOnlyBoundaryAndCancelWritesNothing) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    runtime::SectionIntent create;create.objectId=foundation::ObjectId::fromUint64(5500);create.content.boundary={0,0,200,160};create.transform.tx=40;create.transform.ty=50;
    ASSERT_EQ(f.submitSectionIntent(create,1,8803).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    auto state=f.readRuntimeState();ASSERT_EQ(f.setSelectionMode(true,2,state.identity.runtimeGeneration,8803).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    auto view=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
    ASSERT_TRUE(c.registerSource(8803));
    std::uint64_t sequence=0;
    const auto pointer=[&](input::PointerPhase phase,float x,float y) {
        input::PlatformPointerBatch batch;
        ++sequence;batch.samples.push_back({8803,99,sequence,sequence*1000000,x*view.cameraScale+view.cameraTranslationX,y*view.cameraScale+view.cameraTranslationY,0,0,0,{},{},input::SampleProvenance::kConfirmedCurrent,phase});
        return c.submit(batch);
    };
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,240,210));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,300,250));
    EXPECT_DOUBLE_EQ(f.readSection(create.objectId).content.boundary.width,200); // transient only
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,300,250));
    const auto resized=f.readSection(create.objectId);EXPECT_DOUBLE_EQ(resized.content.boundary.width,260);EXPECT_DOUBLE_EQ(resized.content.boundary.height,200);
    EXPECT_EQ(resized.localTransform,create.transform);
    const auto generation=c.readback().semanticGeneration;
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,300,250));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,350,300));
    (void)pointer(input::PointerPhase::kCancel,350,300);
    EXPECT_EQ(c.readback().semanticGeneration,generation);EXPECT_EQ(f.readSection(create.objectId).content,resized.content);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, DefaultSectionRemovalReleasesChildren) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    const auto a=foundation::ObjectId::fromUint64(5600),section=foundation::ObjectId::fromUint64(5601);
    runtime::StickyCreateRequest sticky;sticky.objectId=a;sticky.content={80,80};
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    runtime::SectionIntent wrap;wrap.action=runtime::SectionAction::kWrap;wrap.objects={a};wrap.objectId=section;
    ASSERT_EQ(f.submitSectionIntent(wrap,1,8804).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    runtime::CanvasControlRequest remove;remove.clientId=8804;remove.requestId=2;remove.target=f.mountedCanvasTargets()[0];
    remove.payload.kind=runtime::CanvasControlPayloadKind::kDeleteSelected;
    ASSERT_EQ(f.submitCanvasControl(remove).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    EXPECT_EQ(c.semanticObjectCount(),1U);EXPECT_FALSE(f.readSection(section).available);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, MixedRemovalAndInvalidResizePreserveRedo) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    std::uint64_t n=0;
    auto command=[&](runtime::SectionIntent intent) {
        const auto request=++n;EXPECT_EQ(f.submitSectionIntent(intent,request,8805).state,runtime::ProductControlState::kQueued);
        EXPECT_TRUE(c.ownerPump());return f.canvasControlReceipt({8805,request});
    };
    runtime::SectionIntent outer;outer.objectId=foundation::ObjectId::fromUint64(5700);ASSERT_TRUE(command(outer));
    runtime::SectionIntent inner;inner.objectId=foundation::ObjectId::fromUint64(5701);inner.parentId=outer.objectId;ASSERT_TRUE(command(inner));
    runtime::StickyCreateRequest sticky;sticky.objectId=foundation::ObjectId::fromUint64(5702);sticky.content={80,80};
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    runtime::SectionIntent move;move.action=runtime::SectionAction::kReparent;move.objects={sticky.objectId};move.parentId=outer.objectId;ASSERT_TRUE(command(move));
    auto rename=outer;rename.action=runtime::SectionAction::kRename;rename.content.title="Redo retained";ASSERT_TRUE(command(rename));
    const auto target=f.mountedCanvasTargets().front();
    EXPECT_EQ(f.undo(++n,target.runtimeEpoch,8805).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    auto invalid=outer;invalid.action=runtime::SectionAction::kResize;invalid.content.boundary.width=0;
    const auto before=c.readback().semanticGeneration;
    const auto rejected=command(invalid);ASSERT_TRUE(rejected&&rejected->section);
    EXPECT_EQ(rejected->section->canonical,runtime::SectionCanonicalOutcome::kNotCommitted);
    EXPECT_EQ(c.readback().semanticGeneration,before);EXPECT_TRUE(f.readCanvasControlSnapshot(target).canRedo);
    auto select=outer;select.action=runtime::SectionAction::kSelectChildren;ASSERT_TRUE(command(select));
    ASSERT_EQ(f.readCanvasControlSnapshot(target).selectedObjectCount,2U);
    runtime::CanvasControlRequest remove;remove.clientId=8805;remove.requestId=++n;remove.target=target;remove.payload.kind=runtime::CanvasControlPayloadKind::kDeleteSelected;
    ASSERT_EQ(f.submitCanvasControl(remove).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto mixed=f.canvasControlReceipt({8805,n});ASSERT_TRUE(mixed&&mixed->section);
    EXPECT_EQ(mixed->section->failure,runtime::SectionFailure::kUnsupportedMixedRemoval);
    EXPECT_EQ(c.readback().semanticGeneration,before);EXPECT_EQ(c.semanticObjectCount(),3U);EXPECT_TRUE(f.readCanvasControlSnapshot(target).canRedo);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, ExistingGroupScopeResolvesSectionWithoutNewMembershipModel) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    semantic::ObjectRecord group;group.id=foundation::ObjectId::fromUint64(5800);group.kind=semantic::ObjectKind::kGroup;group.kind_version=1;
    group.placement.order_key=semantic::OrderKey({1});group.transform={0,2,-2,0,100,200};group.content=semantic::GroupContent{};
    auto section=group;section.id=foundation::ObjectId::fromUint64(5801);section.kind=semantic::ObjectKind::kSection;section.placement.parent_id=group.id;
    section.transform={1,0,0,1,10,20};section.content=semantic::SectionContent{{0,0,100,80},"Nested",0,0};
    semantic::EditContainerTopologyOp topology;topology.effect=semantic::IntroduceWrappersEffect{{group,section}};
    topology.guard.child_sets.push_back({std::nullopt,{}});
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(5802)},semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,topology};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    std::uint64_t request=0;
    const auto command=[&](runtime::SectionAction action,foundation::ObjectId id) {
        runtime::SectionIntent intent;intent.action=action;intent.objectId=id;
        EXPECT_EQ(f.submitSectionIntent(intent,++request,8807).state,runtime::ProductControlState::kQueued);EXPECT_TRUE(c.ownerPump());
        const auto receipt=f.canvasControlReceipt({8807,request});EXPECT_TRUE(receipt);if(receipt)EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    };
    const auto snapshot=f.readSection(section.id);ASSERT_TRUE(snapshot.projectionReady);
    EXPECT_DOUBLE_EQ(snapshot.worldTransform.tx,60);EXPECT_DOUBLE_EQ(snapshot.worldTransform.ty,220);
    runtime::SectionIntent createNested;createNested.objectId=foundation::ObjectId::fromUint64(5803);createNested.parentId=group.id;
    ASSERT_EQ(f.submitSectionIntent(createNested,++request,8807).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    EXPECT_EQ(f.readSection(createNested.objectId).selectedRoots,std::vector{group.id})<<"Created child follows existing root-first Group selection";
    command(runtime::SectionAction::kRelease,createNested.objectId);
    createNested.objectId=foundation::ObjectId::fromUint64(5804);createNested.parentId.reset();
    ASSERT_EQ(f.submitSectionIntent(createNested,++request,8807).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    runtime::SectionIntent move;move.action=runtime::SectionAction::kReparent;move.objects={createNested.objectId};move.parentId=group.id;
    ASSERT_EQ(f.submitSectionIntent(move,++request,8807).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    EXPECT_EQ(f.readSection(createNested.objectId).selectedRoots,std::vector{group.id})<<"Reparent consequence follows the same Group scope";
    command(runtime::SectionAction::kRelease,createNested.objectId);
    command(runtime::SectionAction::kSelect,section.id);
    EXPECT_EQ(f.readSection(section.id).selectedRoots,std::vector{group.id});
    command(runtime::SectionAction::kEnterGroupScope,group.id);command(runtime::SectionAction::kSelect,section.id);
    EXPECT_EQ(f.readSection(section.id).groupScope,group.id);EXPECT_EQ(f.readSection(section.id).selectedRoots,std::vector{section.id});
    command(runtime::SectionAction::kLeaveGroupScope,{});EXPECT_FALSE(f.readSection(section.id).groupScope);
    EXPECT_TRUE(c.close());
}
TEST(FC08SectionConsumer, ProducerOnlyQueuesAndClosingRetiresPendingRequest) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));auto& f=c.controlFacade();
    runtime::SectionIntent intent;intent.objectId=foundation::ObjectId::fromUint64(5900);
    runtime::ProductControlReceipt accepted;
    std::thread producer([&]{accepted=f.submitSectionIntent(intent,1,8808);});producer.join();
    ASSERT_EQ(accepted.state,runtime::ProductControlState::kQueued);EXPECT_EQ(c.semanticObjectCount(),0U);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(c.semanticObjectCount(),1U);
    const auto generation=c.readback().semanticGeneration;
    auto stale=intent;stale.action=runtime::SectionAction::kRename;stale.content.title="stale selection";
    stale.selectionRevision=f.readSection(intent.objectId).selectionRevision-1;
    ASSERT_EQ(f.submitSectionIntent(stale,1,8809).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    const auto rejected=f.canvasControlReceipt({8809,1});ASSERT_TRUE(rejected&&rejected->section);
    EXPECT_EQ(rejected->section->failure,runtime::SectionFailure::kStale);EXPECT_EQ(c.readback().semanticGeneration,generation);
    intent.action=runtime::SectionAction::kRename;intent.content.title="Must not execute after close";
    std::thread second([&]{accepted=f.submitSectionIntent(intent,2,8808);});second.join();
    ASSERT_EQ(accepted.state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.close());
    const auto retired=f.canvasControlReceipt({8808,2});ASSERT_TRUE(retired);
    EXPECT_EQ(retired->state,runtime::CanvasControlReceiptState::kTargetDestroyed);
    EXPECT_EQ(c.readback().semanticGeneration,generation);EXPECT_TRUE(f.mountedCanvasTargets().empty());
}
class SectionDropTest : public testing::Test {
protected:
    runtime::RuntimeCompositionCore c;
    runtime::RuntimeFacade& f=c.controlFacade();
    std::uint64_t request=0,sequence=0;
    const foundation::ObjectId actor=foundation::ObjectId::fromUint64(6601);
    const foundation::ObjectId section=foundation::ObjectId::fromUint64(6602);
    void SetUp() override {
        ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));ASSERT_TRUE(c.registerSource(6600));
        ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,6600).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());
    }
    void seed(bool ink=false) {
        semantic::ObjectRecord object;object.id=actor;object.kind_version=1;
        object.placement.order_key=semantic::OrderKey({1});object.transform.tx=20;object.transform.ty=40;
        if(ink) {
            semantic::StrokeRecord stroke;stroke.brush.brush_family_id=1;stroke.brush.brush_version=1;
            stroke.brush.color={0,0,0,1};stroke.brush.nominal_size=2;stroke.brush.opacity=1;
            stroke.data=semantic::VectorStrokeData{{{{0,0},1,{0,0}},{{80,60},1,{0,0}}}};
            object.kind=semantic::ObjectKind::kVectorStroke;object.content=semantic::VectorStrokeContent{stroke};
        } else {object.kind=semantic::ObjectKind::kShape;object.content=semantic::ShapeContent{1,80,60};}
        semantic::Operation operation{semantic::OperationId{foundation::ObjectId::fromUint64(6603)},
            semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{object}}};
        ASSERT_EQ(c.applyExternalOperation(operation,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    }
    void command(runtime::SectionIntent intent) {
        const auto n=++request;ASSERT_EQ(f.submitSectionIntent(intent,n,6600).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());const auto receipt=f.canvasControlReceipt({6600,n});
        ASSERT_TRUE(receipt&&receipt->section);ASSERT_EQ(receipt->section->failure,runtime::SectionFailure::kNone);
    }
    void create(semantic::Transform2D transform={1,0,0,1,300,200},semantic::Rect2 boundary={0,0,240,220}) {
        runtime::SectionIntent intent;intent.objectId=section;intent.transform=transform;intent.content.boundary=boundary;command(intent);
    }
    bool pointer(input::PointerPhase phase,float x,float y) {
        const auto view=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
        input::PlatformPointerBatch batch;++sequence;
        batch.samples.push_back({6600,1,sequence,sequence*1000000,x*view.cameraScale+view.cameraTranslationX,
            y*view.cameraScale+view.cameraTranslationY,0,0,0,{},{},input::SampleProvenance::kConfirmedCurrent,phase});
        return c.submit(batch);
    }
    bool click(float x,float y) {return pointer(input::PointerPhase::kDown,x,y)&&pointer(input::PointerPhase::kUp,x,y);}
    bool drag(float x,float y,float tx,float ty) {return pointer(input::PointerPhase::kDown,x,y)&&pointer(input::PointerPhase::kMove,tx,ty)&&pointer(input::PointerPhase::kUp,tx,ty);}
    void undo() {ASSERT_EQ(f.undo(++request,f.readRuntimeState().identity.runtimeGeneration,6600).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());}
    void redo() {ASSERT_EQ(f.redo(++request,f.readRuntimeState().identity.runtimeGeneration,6600).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());}
    void exercise(bool ink) {
        seed(ink);create();ASSERT_TRUE(click(60,70));
        const auto before=c.readback().semanticGeneration;
        ASSERT_TRUE(pointer(input::PointerPhase::kDown,60,70));ASSERT_TRUE(pointer(input::PointerPhase::kMove,390,290));
        EXPECT_TRUE(f.readSection(section).directChildren.empty());EXPECT_EQ(c.readback().semanticGeneration,before);
        ASSERT_TRUE(pointer(input::PointerPhase::kUp,390,290));
        auto s=f.readSection(section);ASSERT_EQ(s.directChildren,std::vector{actor});ASSERT_EQ(s.members.size(),1U);
        EXPECT_DOUBLE_EQ(s.members[0].localTransform.tx,50);EXPECT_DOUBLE_EQ(s.members[0].localTransform.ty,60);
        EXPECT_DOUBLE_EQ(s.members[0].worldTransform.tx,350);EXPECT_DOUBLE_EQ(s.members[0].worldTransform.ty,260);
        EXPECT_EQ(c.readback().semanticGeneration,before+1); // final pose + parent is ONE operation
        undo();EXPECT_TRUE(f.readSection(section).directChildren.empty());
        auto control=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
        EXPECT_DOUBLE_EQ(control.selectedTransform[4],20);EXPECT_DOUBLE_EQ(control.selectedTransform[5],40);
        redo();ASSERT_EQ(f.readSection(section).directChildren,std::vector{actor});
        runtime::SectionIntent select;select.action=runtime::SectionAction::kSelect;select.objectId=section;command(select);
        ASSERT_TRUE(drag(310,210,340,250));s=f.readSection(section);ASSERT_EQ(s.members.size(),1U);
        EXPECT_DOUBLE_EQ(s.members[0].localTransform.tx,50);EXPECT_DOUBLE_EQ(s.members[0].worldTransform.tx,380);
        EXPECT_DOUBLE_EQ(s.members[0].worldTransform.ty,300);
        ASSERT_TRUE(click(420,330));const auto preExit=c.readback().semanticGeneration;
        ASSERT_TRUE(drag(420,330,100,120));EXPECT_TRUE(f.readSection(section).directChildren.empty());
        control=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
        EXPECT_DOUBLE_EQ(control.selectedTransform[4],60);EXPECT_DOUBLE_EQ(control.selectedTransform[5],90);
        EXPECT_EQ(c.readback().semanticGeneration,preExit+1);
        undo();s=f.readSection(section);ASSERT_EQ(s.members.size(),1U);
        EXPECT_DOUBLE_EQ(s.members[0].worldTransform.tx,380);EXPECT_DOUBLE_EQ(s.members[0].worldTransform.ty,300);
    }
};
TEST_F(SectionDropTest, ShapeDropUpdatesMembershipAndFollowsSectionWithOneStepHistory) {exercise(false);}
TEST_F(SectionDropTest, StrokeDropUpdatesMembershipAndFollowsSectionWithOneStepHistory) {exercise(true);}
TEST_F(SectionDropTest, GroupDropIntoSectionKeepsSubtreeAndOneStepHistory) {
    seed();
    const auto sticky=foundation::ObjectId::fromUint64(6610),group=foundation::ObjectId::fromUint64(6611);
    runtime::StickyCreateRequest second;second.objectId=sticky;second.content={80,80};second.transform.tx=130;second.transform.ty=40;
    ASSERT_EQ(f.createSticky(second).state,runtime::ConnectorCommandState::kApplied);
    ASSERT_EQ(f.groupObjects({actor,sticky},group,++request,6600).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({6600,request})->state,runtime::CanvasControlReceiptState::kApplied);
    create();ASSERT_TRUE(click(60,70));const auto before=c.readback().semanticGeneration;
    ASSERT_TRUE(drag(60,70,390,290));
    auto after=f.readSection(section);ASSERT_EQ(after.directChildren,std::vector{group});
    EXPECT_EQ(c.readback().semanticGeneration,before+1);
    undo();EXPECT_TRUE(f.readSection(section).directChildren.empty());
    redo();EXPECT_EQ(f.readSection(section).directChildren,std::vector{group});
    ASSERT_TRUE(click(390,290));const auto beforeExit=c.readback().semanticGeneration;
    ASSERT_TRUE(drag(390,290,100,120));
    EXPECT_TRUE(f.readSection(section).directChildren.empty());
    EXPECT_EQ(c.readback().semanticGeneration,beforeExit+1);
    undo();EXPECT_EQ(f.readSection(section).directChildren,std::vector{group});
}
TEST_F(SectionDropTest, DroppingSectionOverGroupMemberDoesNotImplicitlyJoinGroup) {
    const auto first=foundation::ObjectId::fromUint64(6620),second=foundation::ObjectId::fromUint64(6621);
    const auto group=foundation::ObjectId::fromUint64(6622);
    runtime::StickyCreateRequest sticky;sticky.content={80,80};sticky.objectId=first;
    sticky.transform.tx=300;sticky.transform.ty=200;
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    sticky.objectId=second;sticky.transform.tx=450;
    ASSERT_EQ(f.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    ASSERT_EQ(f.groupObjects({first,second},group,++request,6600).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({6600,request})->state,runtime::CanvasControlReceiptState::kApplied);
    create({1,0,0,1,20,40},{0,0,80,60});
    ASSERT_TRUE(click(30,50));const auto generation=c.readback().semanticGeneration;
    ASSERT_TRUE(drag(30,50,340,240));
    auto moved=f.readSection(section);ASSERT_FALSE(moved.parentId);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,330);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,230);
    EXPECT_EQ(f.readSelectionSummary().primary,section);
    EXPECT_EQ(c.readback().semanticGeneration,generation+1);
    undo();moved=f.readSection(section);EXPECT_FALSE(moved.parentId);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,20);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,40);
    redo();moved=f.readSection(section);EXPECT_FALSE(moved.parentId);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,330);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,230);
}
TEST_F(SectionDropTest, ActualAffineBoundaryAndFinalPreviewPoseDetermineDrop) {
    seed();create({1,1,-1,1,400,200},{0,0,100,100});ASSERT_TRUE(click(60,70));
    ASSERT_TRUE(drag(60,70,310,210)); // inside AABB, outside the actual parallelogram
    EXPECT_TRUE(f.readSection(section).directChildren.empty());
    ASSERT_TRUE(drag(310,210,400,300));auto s=f.readSection(section);ASSERT_EQ(s.members.size(),1U);
    const semantic::Transform2D expected{.5,-.5,.5,.5,15,55};EXPECT_EQ(s.members[0].localTransform,expected);
    EXPECT_DOUBLE_EQ(s.members[0].worldTransform.tx,360);EXPECT_DOUBLE_EQ(s.members[0].worldTransform.ty,270);
}
TEST_F(SectionDropTest, CancelAndLateUpNeverChangeMembershipOrHistory) {
    seed();create();ASSERT_TRUE(click(60,70));const auto before=c.readback().semanticGeneration;
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,60,70));ASSERT_TRUE(pointer(input::PointerPhase::kMove,390,290));
    (void)pointer(input::PointerPhase::kCancel,390,290);(void)pointer(input::PointerPhase::kUp,390,290);
    EXPECT_EQ(c.readback().semanticGeneration,before);EXPECT_TRUE(f.readSection(section).directChildren.empty());
    const auto control=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
    EXPECT_DOUBLE_EQ(control.selectedTransform[4],20);EXPECT_DOUBLE_EQ(control.selectedTransform[5],40);
}

TEST_F(SectionDropTest, NestedSectionWinsAndCannotBecomeDescendantOfItsOwnChild) {
    seed();create({1,0,0,1,250,150},{0,0,400,300});
    const auto inner=foundation::ObjectId::fromUint64(6604);
    runtime::SectionIntent nested;nested.objectId=inner;nested.parentId=section;
    nested.transform.tx=50;nested.transform.ty=50;nested.content.boundary={0,0,200,160};command(nested);
    ASSERT_TRUE(click(60,70));ASSERT_TRUE(drag(60,70,390,290));
    ASSERT_EQ(f.readSection(inner).directChildren,std::vector{actor});
    EXPECT_EQ(f.readSection(section).directChildren,std::vector{inner});
    runtime::SectionIntent select;select.action=runtime::SectionAction::kSelect;select.objectId=section;command(select);
    ASSERT_TRUE(drag(260,160,390,280)); // release inside committed child; must not introduce a cycle
    EXPECT_FALSE(f.readSection(section).parentId);
    const auto child=f.readSection(inner);ASSERT_EQ(child.members.size(),1U);
    EXPECT_DOUBLE_EQ(child.members[0].worldTransform.tx,480);EXPECT_DOUBLE_EQ(child.members[0].worldTransform.ty,380);
}
TEST_F(SectionDropTest, SurfaceMetricsChangeInvalidatesDropAndLateUp) {
    seed();create();ASSERT_TRUE(click(60,70));const auto before=c.readback().semanticGeneration;
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,60,70));ASSERT_TRUE(pointer(input::PointerPhase::kMove,390,290));
    ASSERT_TRUE(c.resizeSurface(810,610));(void)pointer(input::PointerPhase::kUp,390,290);
    EXPECT_EQ(c.readback().semanticGeneration,before);EXPECT_TRUE(f.readSection(section).directChildren.empty());
}

}

TEST(FC08SectionConsumer, GroupSelectedRootsAdvertisesCapability) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    semantic::InsertObjectsOp insert;
    for (std::uint64_t i=1;i<=2;++i) {
        semantic::ObjectRecord object;
        object.id=foundation::ObjectId::fromUint64(i); object.kind=semantic::ObjectKind::kShape;
        object.kind_version=1; object.content=semantic::ShapeContent{1,40,30};
        object.transform.tx=static_cast<double>(i*100);
        object.placement.order_key=semantic::OrderKey({static_cast<std::uint8_t>(i)});
        insert.objects.push_back(object);
    }
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(3900)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,std::move(insert)};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(c.registerSource(3900)); auto& f=c.controlFacade();
    ASSERT_EQ(f.setSelectionMode(true,1,f.readRuntimeState().identity.runtimeGeneration,3900).state,
              runtime::ProductControlState::kQueued);ASSERT_TRUE(c.ownerPump());
    std::uint64_t sequence=0;
    const auto pointer=[&](input::PointerPhase phase,float x,bool shift) {
        input::PlatformPointerSample s; s.source=3900;s.pointer=1;s.sequence=++sequence;
        s.timestampNs=sequence*1000000;s.x=x;s.y=15;s.phase=phase;
        s.modifiers=shift?input::PointerModifiers::kShift:input::PointerModifiers::kNone;
        input::PlatformPointerBatch batch;batch.samples.push_back(s);return c.submit(batch);
    };
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,120,false));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,120,false));
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,220,true));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,220,true));
    const auto summary=f.readSelectionSummary();ASSERT_EQ(summary.count,2U);
    EXPECT_TRUE(summary.capability(runtime::SelectionAction::kGroup).available());
    const auto groupId=foundation::ObjectId::fromUint64(3901);
    ASSERT_EQ(f.groupObjects(summary.roots,groupId,2,3900,summary.selectionRevision).state,
              runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto receipt=f.canvasControlReceipt({3900,2});
    ASSERT_TRUE(receipt);ASSERT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),3U);
    const auto selected=f.readSelectionSummary();ASSERT_EQ(selected.count,1U);
    EXPECT_EQ(selected.primary,groupId);ASSERT_EQ(selected.kindCounts.size(),1U);
    EXPECT_EQ(selected.kindCounts.front().kind,static_cast<std::uint32_t>(semantic::ObjectKind::kGroup));
    ASSERT_EQ(f.undo(3,f.readRuntimeState().identity.runtimeGeneration,3900).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump()); EXPECT_EQ(c.semanticObjectCount(),2U);
    ASSERT_EQ(f.redo(4,f.readRuntimeState().identity.runtimeGeneration,3900).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump()); EXPECT_EQ(c.semanticObjectCount(),3U);
    ASSERT_EQ(f.ungroupObject(groupId,5,3900).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto released=f.canvasControlReceipt({3900,5});
    ASSERT_TRUE(released);ASSERT_EQ(released->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),2U);EXPECT_EQ(f.readSelectionSummary().count,2U);
    ASSERT_EQ(f.undo(6,f.readRuntimeState().identity.runtimeGeneration,3900).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump()); EXPECT_EQ(c.semanticObjectCount(),3U);
    ASSERT_EQ(f.redo(7,f.readRuntimeState().identity.runtimeGeneration,3900).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump()); EXPECT_EQ(c.semanticObjectCount(),2U);
    const auto beforeStale=c.readback();const auto historyBefore=f.readRuntimeState().history;
    ASSERT_EQ(f.groupObjects(summary.roots,foundation::ObjectId::fromUint64(3902),8,3900,
                             summary.selectionRevision).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto stale=f.canvasControlReceipt({3900,8});
    ASSERT_TRUE(stale);EXPECT_NE(stale->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.readback().semanticGeneration,beforeStale.semanticGeneration);
    EXPECT_EQ(c.readback().sceneRevision,beforeStale.sceneRevision);
    EXPECT_EQ(f.readRuntimeState().history.canUndo,historyBefore.canUndo);
    EXPECT_EQ(f.readRuntimeState().history.canRedo,historyBefore.canRedo);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, GroupAcceptsVisualOrderDifferentFromObjectIdOrder) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    semantic::InsertObjectsOp insert;
    const auto visualFirst=foundation::ObjectId::fromUint64(200);
    const auto visualSecond=foundation::ObjectId::fromUint64(100);
    for (const auto [id, order, x] : std::array<std::tuple<foundation::ObjectId, std::uint8_t, double>, 2>{
             std::tuple{visualFirst, 1U, 40.0}, std::tuple{visualSecond, 2U, 180.0}}) {
        semantic::ObjectRecord object;
        object.id=id; object.kind=semantic::ObjectKind::kShape; object.kind_version=1;
        object.content=semantic::ShapeContent{1,40,30}; object.transform.tx=x;
        object.placement.order_key=semantic::OrderKey({order}); insert.objects.push_back(object);
    }
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(3990)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,std::move(insert)};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    auto& f=c.controlFacade();
    const auto groupId=foundation::ObjectId::fromUint64(3991);
    ASSERT_EQ(f.groupObjects({visualFirst,visualSecond},groupId,1,3990).state,
              runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({3990,1}); ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),3U);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, GroupSerializesUnselectedSiblingGuardsByObjectIdentity) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    semantic::InsertObjectsOp insert;
    const std::array<std::pair<std::uint64_t, bool>, 4> values{{{400, true}, {100, true}, {300, true}, {200, false}}};
    std::uint8_t order=1;
    for (const auto [raw, selected] : values) {
        semantic::ObjectRecord object;
        object.id=foundation::ObjectId::fromUint64(raw); object.kind=semantic::ObjectKind::kShape;
        object.kind_version=1; object.content=semantic::ShapeContent{1,40,30};
        object.transform.tx=static_cast<double>(order*60); object.placement.order_key=semantic::OrderKey({order++});
        insert.objects.push_back(object); static_cast<void>(selected);
    }
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(3992)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,std::move(insert)};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    auto& f=c.controlFacade();
    ASSERT_EQ(f.groupObjects({foundation::ObjectId::fromUint64(400),
                              foundation::ObjectId::fromUint64(100),
                              foundation::ObjectId::fromUint64(300)},
                             foundation::ObjectId::fromUint64(3993),1,3992).state,
              runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({3992,1}); ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),5U);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, GroupAcceptsVectorStrokeWithShapeRoots) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    semantic::InsertObjectsOp insert;
    semantic::ObjectRecord stroke; stroke.id=foundation::ObjectId::fromUint64(700);
    stroke.kind=semantic::ObjectKind::kVectorStroke; stroke.kind_version=1;
    stroke.placement.order_key=semantic::OrderKey({1});
    semantic::StrokeRecord vector; vector.brush.brush_family_id=1; vector.brush.brush_version=1;
    vector.brush.color={0,0,0,1}; vector.brush.nominal_size=2; vector.brush.opacity=1;
    vector.data=semantic::VectorStrokeData{{{{0,0},1,{0,0}},{{80,60},1,{0,0}}}};
    stroke.content=semantic::VectorStrokeContent{vector}; insert.objects.push_back(stroke);
    for (const auto [raw, order, x] : std::array<std::tuple<std::uint64_t, std::uint8_t, double>, 2>{
             std::tuple{1000, 2U, 100.0}, std::tuple{1100, 3U, 240.0}}) {
        semantic::ObjectRecord shape; shape.id=foundation::ObjectId::fromUint64(raw);
        shape.kind=semantic::ObjectKind::kShape; shape.kind_version=1;
        shape.content=semantic::ShapeContent{1,40,30}; shape.transform.tx=x;
        shape.placement.order_key=semantic::OrderKey({order}); insert.objects.push_back(shape);
    }
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(7990)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,std::move(insert)};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    auto& f=c.controlFacade();
    ASSERT_EQ(f.groupObjects({foundation::ObjectId::fromUint64(700),
                              foundation::ObjectId::fromUint64(1000),
                              foundation::ObjectId::fromUint64(1100)},
                             foundation::ObjectId::fromUint64(7991),1,7990).state,
              runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({7990,1}); ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),4U);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, GroupAcceptsCompactInkV2WithShapeRoots) {
    runtime::RuntimeCompositionCore c; ASSERT_TRUE(c.open()); ASSERT_TRUE(c.bindSurface(800,600));
    semantic::InsertObjectsOp insert;
    semantic::ObjectRecord compact; compact.id=foundation::ObjectId::fromUint64(900);
    compact.kind=semantic::ObjectKind::kVectorStroke; compact.kind_version=3;
    compact.placement.order_key=semantic::OrderKey({1});
    semantic::CompactStrokeContent content; content.stroke.config.version=2;
    content.stroke.config.algorithmVersion=4; content.stroke.config.signalVersion=3;
    content.stroke.config.materialVersion=2;
    content.stroke.config.materialResourceId=foundation::kInkMaterialV2ResourceId;
    content.stroke.config.materialResourceSha256=foundation::kInkMaterialV2ResourceSha256;
    content.stroke.knots={{0,0,32768},{80,60,65535}}; compact.content=content;
    insert.objects.push_back(compact);
    semantic::ObjectRecord shape; shape.id=foundation::ObjectId::fromUint64(901);
    shape.kind=semantic::ObjectKind::kShape; shape.kind_version=1;
    shape.content=semantic::ShapeContent{1,40,30}; shape.transform.tx=180;
    shape.placement.order_key=semantic::OrderKey({2}); insert.objects.push_back(shape);
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8990)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,std::move(insert)};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    auto& f=c.controlFacade();
    ASSERT_EQ(f.groupObjects({compact.id,shape.id},foundation::ObjectId::fromUint64(8991),1,8990).state,
              runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    const auto receipt=f.canvasControlReceipt({8990,1}); ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_EQ(c.semanticObjectCount(),3U);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, UngroupTransformedGroupPreservesSectionWorldPose) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade();
    semantic::ObjectRecord group;group.id=foundation::ObjectId::fromUint64(4001);
    group.kind=semantic::ObjectKind::kGroup;group.kind_version=1;
    group.placement.order_key=semantic::OrderKey({1});group.transform={0,2,-2,0,100,200};
    group.content=semantic::GroupContent{};
    semantic::ObjectRecord section;section.id=foundation::ObjectId::fromUint64(4002);
    section.kind=semantic::ObjectKind::kSection;section.kind_version=1;
    section.placement.parent_id=group.id;section.placement.order_key=semantic::OrderKey({1});
    section.transform={1,0,0,1,10,20};section.content=semantic::SectionContent{{0,0,100,80},"Nested",0,0};
    semantic::EditContainerTopologyOp topology;topology.effect=semantic::IntroduceWrappersEffect{{group,section}};
    topology.guard.child_sets.push_back({std::nullopt,{}});
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(4003)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,topology};
    ASSERT_EQ(c.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    auto before=f.readSection(section.id);ASSERT_TRUE(before.projectionReady);
    EXPECT_DOUBLE_EQ(before.worldTransform.tx,60);EXPECT_DOUBLE_EQ(before.worldTransform.ty,220);
    ASSERT_EQ(f.ungroupObject(group.id,1,4004).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());const auto released=f.canvasControlReceipt({4004,1});
    ASSERT_TRUE(released);ASSERT_EQ(released->state,runtime::CanvasControlReceiptState::kApplied);
    auto after=f.readSection(section.id);ASSERT_TRUE(after.projectionReady);
    EXPECT_FALSE(after.parentId);EXPECT_EQ(after.worldTransform,before.worldTransform);
    ASSERT_EQ(f.undo(2,f.readRuntimeState().identity.runtimeGeneration,4004).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());auto restored=f.readSection(section.id);
    EXPECT_EQ(restored.parentId,group.id);EXPECT_EQ(restored.worldTransform,before.worldTransform);
    ASSERT_EQ(f.redo(3,f.readRuntimeState().identity.runtimeGeneration,4004).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());after=f.readSection(section.id);
    EXPECT_FALSE(after.parentId);EXPECT_EQ(after.worldTransform,before.worldTransform);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, NestedGroupAndSectionKeepWorldPoseAcrossUndoRedo) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade();
    const auto sectionA=foundation::ObjectId::fromUint64(4101);
    const auto sectionB=foundation::ObjectId::fromUint64(4102);
    const auto sectionC=foundation::ObjectId::fromUint64(4103);
    const auto inner=foundation::ObjectId::fromUint64(4104);
    const auto outer=foundation::ObjectId::fromUint64(4105);
    std::uint64_t n=0;constexpr std::uint64_t client=4100;
    for (const auto id:{sectionA,sectionB,sectionC}) {
        runtime::SectionIntent create;create.objectId=id;
        create.transform.tx=static_cast<double>((++n)*100);create.transform.ty=50;
        ASSERT_EQ(f.submitSectionIntent(create,n,client).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());
        ASSERT_EQ(f.canvasControlReceipt({client,n})->state,runtime::CanvasControlReceiptState::kApplied);
    }
    const auto worldA=f.readSection(sectionA).worldTransform;
    const auto worldB=f.readSection(sectionB).worldTransform;
    const auto worldC=f.readSection(sectionC).worldTransform;
    const auto group=[&](std::vector<foundation::ObjectId> ids,foundation::ObjectId target) {
        const auto request=++n;
        EXPECT_EQ(f.groupObjects(std::move(ids),target,request,client).state,runtime::ProductControlState::kQueued);
        EXPECT_TRUE(c.ownerPump());const auto receipt=f.canvasControlReceipt({client,request});
        EXPECT_TRUE(receipt);if(receipt)EXPECT_EQ(receipt->state,runtime::CanvasControlReceiptState::kApplied)<<receipt->detail;
    };
    group({sectionA,sectionB},inner);
    group({inner,sectionC},outer);
    EXPECT_EQ(f.readSection(sectionA).parentId,inner);
    EXPECT_EQ(f.readSection(sectionB).parentId,inner);
    EXPECT_EQ(f.readSection(sectionC).parentId,outer);
    EXPECT_EQ(f.readSection(sectionA).worldTransform,worldA);
    EXPECT_EQ(f.readSection(sectionB).worldTransform,worldB);
    EXPECT_EQ(f.readSection(sectionC).worldTransform,worldC);
    ASSERT_EQ(f.ungroupObject(outer,++n,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({client,n})->state,runtime::CanvasControlReceiptState::kApplied);
    EXPECT_FALSE(f.readSection(sectionC).parentId);
    EXPECT_EQ(f.readSection(sectionA).parentId,inner);
    EXPECT_EQ(f.readSection(sectionA).worldTransform,worldA);
    EXPECT_EQ(f.readSection(sectionC).worldTransform,worldC);
    ASSERT_EQ(f.undo(++n,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_EQ(f.readSection(sectionC).parentId,outer);
    EXPECT_EQ(f.readSection(sectionA).worldTransform,worldA);EXPECT_EQ(f.readSection(sectionC).worldTransform,worldC);
    ASSERT_EQ(f.redo(++n,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());EXPECT_FALSE(f.readSection(sectionC).parentId);
    EXPECT_EQ(f.readSection(sectionA).worldTransform,worldA);EXPECT_EQ(f.readSection(sectionC).worldTransform,worldC);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, DragGroupedSectionsMovesEachOnceAndUndoRestores) {
    runtime::RuntimeCompositionCore c;ASSERT_TRUE(c.open());ASSERT_TRUE(c.bindSurface(800,600));
    auto& f=c.controlFacade();constexpr std::uint64_t client=4200;
    const auto a=foundation::ObjectId::fromUint64(4201),b=foundation::ObjectId::fromUint64(4202);
    const auto group=foundation::ObjectId::fromUint64(4203);
    std::uint64_t request=0;
    for (const auto id:{a,b}) {
        runtime::SectionIntent create;create.objectId=id;create.content.boundary={0,0,80,60};
        create.transform.tx=id==a?100:260;create.transform.ty=100;
        ASSERT_EQ(f.submitSectionIntent(create,++request,client).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({client,request})->state,runtime::CanvasControlReceiptState::kApplied);
    }
    ASSERT_EQ(f.groupObjects({a,b},group,++request,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_EQ(f.canvasControlReceipt({client,request})->state,runtime::CanvasControlReceiptState::kApplied);
    ASSERT_EQ(f.setSelectionMode(true,++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());ASSERT_TRUE(c.registerSource(client));
    std::uint64_t sequence=0;
    const auto pointer=[&](input::PointerPhase phase,float x,float y) {
        const auto view=f.readCanvasControlSnapshot(f.mountedCanvasTargets().front());
        input::PlatformPointerBatch batch;++sequence;
        batch.samples.push_back({client,1,sequence,sequence*1000000,x*view.cameraScale+view.cameraTranslationX,
            y*view.cameraScale+view.cameraTranslationY,0,0,0,{},{},input::SampleProvenance::kConfirmedCurrent,phase});
        return c.submit(batch);
    };
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,700,500));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,700,500));
    ASSERT_EQ(f.readSelectionSummary().count,0U);
    ASSERT_TRUE(pointer(input::PointerPhase::kDown,110,110));
    ASSERT_TRUE(pointer(input::PointerPhase::kMove,150,140));
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,150,140));
    EXPECT_DOUBLE_EQ(f.readSection(a).worldTransform.tx,140);EXPECT_DOUBLE_EQ(f.readSection(a).worldTransform.ty,130);
    EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.tx,300);EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.ty,130);
    ASSERT_EQ(f.undo(++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());
    EXPECT_DOUBLE_EQ(f.readSection(a).worldTransform.tx,100);EXPECT_DOUBLE_EQ(f.readSection(a).worldTransform.ty,100);
    EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.tx,260);EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.ty,100);
    EXPECT_TRUE(c.close());
}

TEST(FC08SectionConsumer, DoubleClickEntersGroupAndDraggingChildNeverRemovesMembership) {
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
    runtime::TextIntent doubleClick;doubleClick.clientId=client;doubleClick.requestId=++request;
    doubleClick.target=f.mountedCanvasTargets().front();doubleClick.kind=runtime::TextIntentKind::kEditAtPoint;
    doubleClick.viewX=110;doubleClick.viewY=110;
    ASSERT_EQ(f.submitTextIntent(doubleClick).status,runtime::TextStatus::kQueued);ASSERT_TRUE(c.ownerPump());
    ASSERT_EQ(f.readSelectionSummary().groupScope,group);
    ASSERT_EQ(f.readSelectionSummary().primary,a);
    EXPECT_EQ(f.readTextEditor().phase,runtime::TextPhase::kClosed);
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
    ASSERT_TRUE(pointer(input::PointerPhase::kUp,610,410));
    auto moved=f.readSection(a);EXPECT_EQ(moved.parentId,group);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,600);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,400);
    EXPECT_DOUBLE_EQ(f.readSection(b).worldTransform.tx,260);
    ASSERT_EQ(f.undo(++request,f.readRuntimeState().identity.runtimeGeneration,client).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(c.ownerPump());moved=f.readSection(a);EXPECT_EQ(moved.parentId,group);
    EXPECT_DOUBLE_EQ(moved.worldTransform.tx,100);EXPECT_DOUBLE_EQ(moved.worldTransform.ty,100);
    EXPECT_TRUE(c.close());
}
