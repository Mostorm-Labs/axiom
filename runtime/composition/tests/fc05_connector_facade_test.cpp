#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/runtime_facade.hpp"
#include <cassert>
#include <iostream>

using namespace canvas;
static foundation::ObjectId id(std::uint64_t v){return foundation::ObjectId::fromUint64(v);}
static runtime::ConnectorSnapshot settled(runtime::RuntimeCompositionCore& c,runtime::RuntimeFacade& f,
                                           foundation::ObjectId object) {
    for(unsigned i=0;i<64;++i) {
        assert(c.ownerPump());
        const auto snapshot=f.readConnectorState(object);
        assert(snapshot.available);
        if(snapshot.routeStatus!=runtime::ConnectorRouteStatus::kPending)return snapshot;
    }
    assert(false&&"route must terminate within work budget");return {};
}
// Sparse routes should reach the first frame. When bounds overlap and the
// scan still needs several opportunities, paint only changed frames.
static void largeBoardRouteFrames(bool overlappingBounds) {
    runtime::RuntimeCompositionCore c;
    assert(c.open() && c.bindSurface(256,256) && c.setPlatformPresentationDeferred(true));
    std::vector<semantic::ObjectRecord> records;
    for (unsigned i=0;i<10000;++i) {
        semantic::ObjectRecord shape;
        shape.id=id(1000+i);
        shape.kind=semantic::ObjectKind::kShape;
        shape.kind_version=1;
        shape.placement.order_key=semantic::OrderKey({128,std::uint8_t(i>>8),std::uint8_t(i),1});
        shape.content=semantic::ShapeContent{1,12,12};
        shape.transform.tx=10000+i*20;
        shape.transform.ty=10000;
        if(overlappingBounds && (i%2)) {
            shape.transform.tx=-shape.transform.tx;
            shape.transform.ty=-shape.transform.ty;
        }
        records.push_back(std::move(shape));
    }
    semantic::Operation insert{semantic::OperationId{id(830)},c.documentId(),1,1,
                               semantic::InsertObjectsOp{std::move(records)}};
    assert(c.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync).disposition==
           semantic::ApplyDisposition::kApplied);
    runtime::ConnectorCreateRequest wire{};
    wire.objectId=id(850);
    wire.content={{semantic::FreePointEndpoint{{10,10}}},{semantic::FreePointEndpoint{{200,100}}},
                  semantic::ConnectorRouting::kOrthogonal};
    auto& facade=c.controlFacade();
    assert(facade.createConnector(wire).state==runtime::ConnectorCommandState::kApplied);
    if(!overlappingBounds) {
        const auto check = [&](std::size_t minPoints) {
            const auto route=facade.readConnectorState(wire.objectId);
            assert(route.routeStatus==runtime::ConnectorRouteStatus::kReady);
            assert(route.route.size()>=minPoints && route.work.examined<=1024);
            runtime::RuntimeFrameOpportunity frame;
            assert(c.serviceFrameOpportunity(false,frame) && frame.canonicalRequested && frame.canonicalWork);
            assert(c.receivePlatformPresented({*frame.canonicalWork,render::PresentOutcome::kPresented,
                                             render::PresentEvidenceKind::kPlatformQualified,{}}));
            assert(facade.readConnectorState(wire.objectId).sceneRevision==route.sceneRevision);
            assert(c.serviceFrameOpportunity(false,frame) && !frame.canonicalRequested);
        };
        check(2);
        runtime::StickyCreateRequest blocker{};
        blocker.objectId=id(851);
        blocker.content={36,130};
        blocker.transform.tx=80;
        blocker.transform.ty=-10;
        assert(facade.createSticky(blocker).state==runtime::ConnectorCommandState::kApplied);
        check(4);
        return;
    }
    // Only one wire intersects the broad blocks. Finishing its delayed solve
    // must not enqueue or replace the already certified, distant wire.
    auto distant=wire;
    distant.objectId=id(852);
    distant.content={{semantic::FreePointEndpoint{{10,30000}}},{semantic::FreePointEndpoint{{200,30100}}},
                     semantic::ConnectorRouting::kOrthogonal};
    assert(facade.createConnector(distant).state==runtime::ConnectorCommandState::kApplied);
    const auto certified=facade.readConnectorState(distant.objectId);
    assert(certified.routeStatus==runtime::ConnectorRouteStatus::kReady && certified.work.examined<=1024);
    unsigned painted=0, skipped=0;
    for (unsigned i=0;i<64;++i) {
        runtime::RuntimeFrameOpportunity frame;
        assert(c.serviceFrameOpportunity(false,frame));
        const auto route=facade.readConnectorState(wire.objectId);
        assert(route.available);
        if(frame.canonicalRequested) ++painted;
        if(frame.canonicalWork) assert(c.receivePlatformPresented({*frame.canonicalWork,
            render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}));
        if(route.routeStatus==runtime::ConnectorRouteStatus::kReady) {
            assert(!route.route.empty() && frame.canonicalRequested && frame.canonicalWork);
            assert(painted==2 && skipped>0);
            for (unsigned step=0;step<8;++step) assert(c.ownerPump());
            const auto retained=facade.readConnectorState(distant.objectId);
            assert(retained.sceneRevision==route.sceneRevision && retained.work==certified.work);
            return;
        }
        assert(route.routeStatus==runtime::ConnectorRouteStatus::kPending && frame.needsPaint);
        if(i>0) {
            assert(!frame.canonicalRequested && !frame.canonicalWork);
            ++skipped;
        }
    }
    assert(false && "routing must progress without intermediate paint");
}
int main() {
    largeBoardRouteFrames(false);
    largeBoardRouteFrames(true);
    runtime::RuntimeCompositionCore c;assert(c.open()&&c.bindSurface(800,600));
    runtime::RuntimeFacade& f=c.controlFacade();
    runtime::StickyCreateRequest a{};a.objectId=id(100);a.content={80,80};a.transform.tx=20;a.transform.ty=100;
    auto b=a;b.objectId=id(101);b.transform.tx=400;
    assert(f.createSticky(a).state==runtime::ConnectorCommandState::kApplied);
    assert(f.createSticky(b).state==runtime::ConnectorCommandState::kApplied);
    runtime::ConnectorCreateRequest wire{};wire.objectId=id(102);
    wire.content.start.value=semantic::AttachedEndpoint{a.objectId,semantic::StablePortAnchor{2}};
    wire.content.end.value=semantic::AttachedEndpoint{b.objectId,semantic::StablePortAnchor{4}};
    wire.content.routing=semantic::ConnectorRouting::kOrthogonal;
    assert(f.createConnector(wire).state==runtime::ConnectorCommandState::kApplied);
    // The tool profiles are independent: a plain line is straight, a connection is orthogonal.
    const auto chooseTool=[&](runtime::CanvasCreationPreset preset,std::uint64_t sequence) {
        runtime::CanvasControlRequest q;q.target=f.mountedCanvasTargets().front();q.clientId=881;q.requestId=sequence;
        q.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;q.payload.creationPreset=preset;
        assert(f.submitCanvasControl(q).state==runtime::ProductControlState::kQueued && c.ownerPump());
    };
    chooseTool(runtime::CanvasCreationPreset::kLine,1);
    assert(f.readConnectorRoutingPreset()==semantic::ConnectorRouting::kStraight);
    chooseTool(runtime::CanvasCreationPreset::kArrow,2);
    assert(f.readConnectorRoutingPreset()==semantic::ConnectorRouting::kOrthogonal);
    const auto generation=c.readback().semanticGeneration;
    const auto snapshot=settled(c,f,wire.objectId);
    assert(snapshot.routeStatus==runtime::ConnectorRouteStatus::kReady);
    assert(snapshot.route.front().x==100&&snapshot.route.back().x==400);
    assert(snapshot.displayRoute.front().x==104 && snapshot.displayRoute.back().x==396);
    assert(snapshot.endArrow && !snapshot.startArrow);
    assert(c.readback().semanticGeneration==generation);

    // An unrelated obstacle invalidates the route without editing ConnectorContent.
    auto obstacle=a;obstacle.objectId=id(103);obstacle.transform.tx=200;
    assert(f.createSticky(obstacle).state==runtime::ConnectorCommandState::kApplied);
    const auto afterObstacle=c.readback().semanticGeneration;
    const auto avoiding=settled(c,f,wire.objectId);
    assert(avoiding.routeStatus==runtime::ConnectorRouteStatus::kReady);
    assert(avoiding.route.size()>=4);
    assert(avoiding.content==snapshot.content);
    assert(c.readback().semanticGeneration==afterObstacle);
    assert(avoiding.work.expanded<=8192&&avoiding.work.predicates<=65536);

    // Change routing once; derived publication is not another Undo step.
    runtime::ConnectorRoutingRequest change{wire.objectId,semantic::ConnectorRouting::kStraight,afterObstacle};
    assert(f.setConnectorRouting(change).historyChanged);
    assert(f.readConnectorState(wire.objectId).content.routing==semantic::ConnectorRouting::kStraight);
    auto state=f.readRuntimeState();
    assert(f.undo(901,state.identity.runtimeGeneration).state==runtime::ProductControlState::kQueued);
    assert(c.ownerPump());
    assert(settled(c,f,wire.objectId).content.routing==semantic::ConnectorRouting::kOrthogonal);
    state=f.readRuntimeState();
    assert(f.redo(902,state.identity.runtimeGeneration).state==runtime::ProductControlState::kQueued);
    assert(c.ownerPump());
    assert(f.readConnectorState(wire.objectId).content.routing==semantic::ConnectorRouting::kStraight);

    runtime::ConnectorRoutingRequest preset{};preset.routing=semantic::ConnectorRouting::kOrthogonal;
    const auto beforePreset=c.readback().semanticGeneration;
    assert(f.setConnectorRouting(preset).state==runtime::ConnectorCommandState::kApplied);
    assert(f.readConnectorRoutingPreset()==semantic::ConnectorRouting::kOrthogonal);
    assert(c.readback().semanticGeneration==beforePreset);

    // Invalid/no-route create fails atomically with a typed reason.
    auto invalid=wire;invalid.objectId=id(104);
    invalid.content.start.value=semantic::FreePointEndpoint{{230,130}};
    const auto count=c.semanticObjectCount();const auto before=c.readback().semanticGeneration;
    assert(f.createConnector(invalid).reason==runtime::ConnectorFailureReason::kNoRouteInDomain);
    assert(c.semanticObjectCount()==count&&c.readback().semanticGeneration==before);
    auto straight=invalid;straight.objectId=id(106);straight.content.routing=semantic::ConnectorRouting::kStraight;
    assert(f.createConnector(straight).state==runtime::ConnectorCommandState::kApplied);
    const auto beforeRejectedSwitch=c.readback().semanticGeneration;
    const auto rejection=f.setConnectorRouting({straight.objectId,semantic::ConnectorRouting::kOrthogonal,0});
    assert(rejection.reason==runtime::ConnectorFailureReason::kNoRouteInDomain);
    assert(c.readback().semanticGeneration==beforeRejectedSwitch);
    assert(f.readConnectorState(straight.objectId).content.routing==semantic::ConnectorRouting::kStraight);

    assert(f.setConnectorRouting({wire.objectId,semantic::ConnectorRouting::kOrthogonal,0}).historyChanged);
    auto blocking=a;blocking.objectId=id(105);blocking.transform.tx=90;
    assert(f.createSticky(blocking).state==runtime::ConnectorCommandState::kApplied);
    const auto blockedGeneration=c.readback().semanticGeneration;
    const auto through=settled(c,f,wire.objectId);
    assert(through.routeStatus==runtime::ConnectorRouteStatus::kReady);
    assert(through.route.size()==2 && through.route.front().x==100 && through.route.back().x==400);
    assert(through.content==wire.content);
    for(unsigned idle=0;idle<8;++idle)assert(c.ownerPump());
    assert(f.readConnectorState(wire.objectId).work==through.work);
    assert(c.readback().semanticGeneration==blockedGeneration);
    state=f.readRuntimeState();
    assert(f.undo(903,state.identity.runtimeGeneration).state==runtime::ProductControlState::kQueued);
    assert(c.ownerPump());
    assert(settled(c,f,wire.objectId).route==avoiding.route);
    // Object-scoped commands use connector-local endpoints and preserve the opposite end.
    auto degenerate=wire;degenerate.objectId=id(109);degenerate.content.end=degenerate.content.start;
    degenerate.content.routing=semantic::ConnectorRouting::kStraight;
    assert(f.createConnector(degenerate).reason==runtime::ConnectorFailureReason::kInvalidEndpoint);
    auto revision=c.readback().semanticGeneration;
    auto endpoint=runtime::ConnectorEndpointRequest{wire.objectId,false,wire.content.end,revision};
    assert(!f.setConnectorEndpoint(endpoint).historyChanged && c.readback().semanticGeneration==revision);
    endpoint.endpoint.value=semantic::FreePointEndpoint{{500,40}};
    assert(f.setConnectorEndpoint(endpoint).historyChanged && c.readback().semanticGeneration==revision+1);
    assert(f.setConnectorEndpoint(endpoint).reason==runtime::ConnectorFailureReason::kStale);
    auto revised=settled(c,f,wire.objectId);
    assert(revised.content.start==wire.content.start && revised.content.end==endpoint.endpoint);
    assert(f.setConnectorDecoration({wire.objectId,true,false,c.readback().semanticGeneration}).historyChanged);
    revised=settled(c,f,wire.objectId);
    assert(revised.startArrow && !revised.endArrow && f.readConnectorDefaults().endArrow);
    change.expectedSemanticGeneration=1;
    assert(f.setConnectorRouting(change).state==runtime::ConnectorCommandState::kRejected);
    const auto curveMode = semantic::ConnectorRouting::kCurved;
    const auto beforeCurve = c.readback().semanticGeneration;
    assert(f.setConnectorRouting({wire.objectId, curveMode, beforeCurve}).historyChanged);
    const auto curved = settled(c, f, wire.objectId);
    assert(curved.content.routing == curveMode && curved.route.size() > 2);
    assert(curved.content.start == revised.content.start && curved.content.end == revised.content.end);
    state = f.readRuntimeState();
    assert(f.undo(904, state.identity.runtimeGeneration).state == runtime::ProductControlState::kQueued);
    assert(c.ownerPump());
    assert(settled(c, f, wire.objectId).content == revised.content);

    using Marker = runtime::ConnectorMarker;
    assert(f.readConnectorDefaults().endMarker == Marker::kArrow);
    runtime::AppearanceRequest drawingStyle;
    drawingStyle.action = runtime::AppearanceAction::kDefaults;
    drawingStyle.patch.enabled = true;
    assert(f.appearanceCommand(drawingStyle).applied);
    assert(f.readConnectorDefaults().endMarker == Marker::kOpenArrow);
    chooseTool(runtime::CanvasCreationPreset::kLine, 3);
    assert(f.readConnectorDefaults().endMarker == Marker::kNone);
    assert(f.readConnectorDefaults(true).endMarker == Marker::kOpenArrow);
    chooseTool(runtime::CanvasCreationPreset::kArrow, 4);
    runtime::ConnectorCreateRequest sketchWire;
    sketchWire.objectId = id(110);
    sketchWire.content.start.value = semantic::FreePointEndpoint{{20, 470}};
    sketchWire.content.end.value = semantic::FreePointEndpoint{{220, 470}};
    assert(f.createConnector(sketchWire).state == runtime::ConnectorCommandState::kApplied);
    assert(settled(c, f, sketchWire.objectId).endMarker == Marker::kOpenArrow);
    auto legacyWire = sketchWire;
    legacyWire.objectId = id(111);
    legacyWire.content.end.value = semantic::FreePointEndpoint{{220, 520}};
    legacyWire.endArrow = true;
    assert(f.createConnector(legacyWire).state == runtime::ConnectorCommandState::kApplied);
    assert(settled(c, f, legacyWire.objectId).endMarker == Marker::kArrow);
    drawingStyle.patch.enabled = false;
    assert(f.appearanceCommand(drawingStyle).applied);
    assert(f.readConnectorDefaults().endMarker == Marker::kArrow);
    drawingStyle.patch.enabled = true;
    assert(f.appearanceCommand(drawingStyle).applied);
    runtime::ConnectorDecorationRequest markerOverride;
    markerOverride.endMarker = Marker::kDiamond;
    assert(f.setConnectorDecoration(markerOverride).state == runtime::ConnectorCommandState::kApplied);
    assert(f.readConnectorDefaults().endMarker == Marker::kDiamond);
    assert(settled(c, f, sketchWire.objectId).endMarker == Marker::kOpenArrow);

    assert(c.close());
    assert(f.setConnectorRouting(preset).reason==runtime::ConnectorFailureReason::kNotReady);
    std::cout<<"PASS FC05 public routing, invalidation, derived History, failure and lifecycle\n";
}
