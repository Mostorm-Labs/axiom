#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "object_store_mutator.hpp"
#include <type_traits>
#include "canvas/semantic/validator.hpp"
#include "canvas/semantic/normalizer.hpp"
#include <gtest/gtest.h>

namespace canvas::semantic {
namespace {
ObjectId sid(std::uint64_t n) { return ObjectId::fromUint64(n); }
Operation op(std::uint64_t n, OperationPayload payload) {
    return {OperationId{sid(n)},DocumentId{sid(900)},1,1,std::move(payload)};
}
ResourceManifest fontManifest() {
    ResourceManifest m;m.schema_version=1;m.manifest_revision=1;
    ResourceManifestEntry e;e.resource_id=ResourceId{sid(30)};e.resource_kind=ResourceKind::kFont;
    e.resource_revision=1;e.content_hash="sha256:"+std::string(64,'a');e.byte_length=1;e.decode_version=1;e.layout_version=1;e.metadata={8,1,16,0,24,1};m.entries={e};return m;
}
ObjectRecord shape(std::uint32_t kind) {
    ObjectRecord r;r.id=sid(1);r.kind=ObjectKind::kShape;r.kind_version=kind>=4?4:3;
    r.placement.order_key=OrderKey({1});r.transform={0.0,1.0,-1.0,0.0,70.0,80.0};
    RichTextContent label;label.document.paragraphs={Paragraph{sid(20),ParagraphStyle{ParagraphAlignment::kLeft,1,0,0},{{"中 English",TextStyle{ResourceId{sid(30)},18,400,false,false,ColorValue{0,0,0,1}}}}}};
    label.layout=RichTextLayout{120};r.content=ShapeContent{kind,240,160,label};
    r.properties.entries={{0x102U,SketchStyleV1{1,42,1,true}}};
    if(kind==1||kind==3)r.properties.entries.push_back({0x103U,CornerStyleV1{1,8}});
    return r;
}
template<class Store> void roundTrips() {
    for(std::uint32_t from=1;from<=5;++from)for(std::uint32_t to=1;to<=5;++to) {
        if(from==to)continue;
        SCOPED_TRACE(::testing::Message()<<from<<" -> "<<to);
        Store store;auto manifest=fontManifest();AppliedOperationLedger ledger;SemanticGenerationState generation;CanonicalCommitClock clock(RuntimeEpoch(7));OperationEngine engine;
        const auto before=shape(from);
        const auto seed=op(100,InsertObjectsOp{{before}});
        const auto structural=validatePayloadStructure(seed); ASSERT_TRUE(structural.ok()) << static_cast<int>(structural.issue);
        const auto normalized=normalizeOperation(seed);ASSERT_TRUE(normalized.ok()) << static_cast<int>(normalized.error);
        const auto seeded=engine.apply(seed,ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock);ASSERT_EQ(seeded.disposition,ApplyDisposition::kApplied) << static_cast<int>(seeded.error.issue);
        const auto change=op(101,SetShapeKindOp{before.id,from,to});
        const auto encoded=SemanticCodec::encodeProtobufOperation(change);ASSERT_TRUE(encoded.ok());
        const auto decoded=SemanticCodec::decodeProtobufOperation(encoded.bytes);ASSERT_TRUE(decoded.ok());EXPECT_EQ(decoded.operation.payload,change.payload);
        const auto result=engine.apply(decoded.operation,ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock);
        ASSERT_EQ(result.disposition,ApplyDisposition::kApplied);
        ASSERT_TRUE(result.commit_record);ASSERT_EQ(result.commit_record->change_set.objects().size(),1U);
        EXPECT_EQ(result.commit_record->change_set.objects().front().object_id,before.id);
        EXPECT_EQ(result.commit_record->change_set.objects().front().flags,SemanticChangeFlags::kContent);
        const auto* after=store.find(before.id);ASSERT_NE(after,nullptr);
        EXPECT_EQ(after->id,before.id);EXPECT_EQ(after->placement,before.placement);EXPECT_EQ(after->transform,before.transform);EXPECT_EQ(after->properties,before.properties);
        const auto& oldShape=std::get<ShapeContent>(before.content);const auto& newShape=std::get<ShapeContent>(after->content);
        EXPECT_EQ(newShape.shape_kind,to);EXPECT_EQ(newShape.width,oldShape.width);EXPECT_EQ(newShape.height,oldShape.height);EXPECT_EQ(newShape.label,oldShape.label);
        ASSERT_EQ(engine.apply(op(102,SetShapeKindOp{before.id,to,from}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
        EXPECT_EQ(*store.find(before.id),before);
        if constexpr(std::is_same_v<Store,IndexedObjectStore>) {
            EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));
        }
    }
}
}
TEST(ShapeKindOperation, TwentyDirectedPairsAndInverse) {roundTrips<ReferenceObjectStore>();roundTrips<IndexedObjectStore>();}
TEST(ShapeKindOperation, RejectsStaleSameUnknownAndWrongKindWithoutMutation) {
    ReferenceObjectStore store;auto manifest=fontManifest();AppliedOperationLedger ledger;SemanticGenerationState generation;CanonicalCommitClock clock(RuntimeEpoch(7));OperationEngine engine;const auto before=shape(1);
    ASSERT_EQ(engine.apply(op(200,InsertObjectsOp{{before}}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
    ObjectRecord sticky;sticky.id=sid(2);sticky.kind=ObjectKind::kSticky;sticky.kind_version=1;
    sticky.placement.order_key=OrderKey({2});sticky.content=StickyContent{100,100};
    ASSERT_EQ(engine.apply(op(202,InsertObjectsOp{{sticky}}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
    for(auto p:{SetShapeKindOp{sticky.id,1,2},SetShapeKindOp{before.id,2,3},SetShapeKindOp{before.id,1,1},SetShapeKindOp{before.id,1,6},SetShapeKindOp{sid(9),1,2}}) {
        auto r=engine.apply(op(201,p),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock);EXPECT_EQ(r.disposition,ApplyDisposition::kRejected);EXPECT_EQ(*store.find(before.id),before);EXPECT_EQ(generation.current().value(),2U);
    }
}
}

namespace canvas::semantic {
TEST(ShapeKindOperation, AttachedConnectorsAndDormantCornersSurviveSnapshotAndInverse) {
    IndexedObjectStore store;auto manifest=fontManifest();AppliedOperationLedger ledger;SemanticGenerationState generation;CanonicalCommitClock clock(RuntimeEpoch(9));OperationEngine engine;
    const auto before=shape(1);std::vector<ObjectRecord> records{before};
    for(std::uint32_t port=1;port<=4;++port) {
        ObjectRecord wire;wire.id=sid(100+port);wire.kind=ObjectKind::kConnector;wire.kind_version=1;
        wire.placement.order_key=OrderKey({static_cast<std::uint8_t>(port+1)});
        wire.content=ConnectorContent{{AttachedEndpoint{before.id,StablePortAnchor{port}}}, {FreePointEndpoint{{400.0+port,200}}},ConnectorRouting::kStraight};
        records.push_back(wire);
    }
    ASSERT_EQ(engine.apply(op(300,InsertObjectsOp{records}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
    ASSERT_EQ(engine.apply(op(301,SetShapeKindOp{before.id,1,2}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
    for(std::uint32_t port=1;port<=4;++port)EXPECT_EQ(*store.find(sid(100+port)),records[port]);
    const auto converted=*store.find(before.id);EXPECT_EQ(converted.properties,before.properties);
    SemanticSnapshot snapshot;snapshot.document_id=DocumentId{sid(900)};snapshot.schema_version=3;
    snapshot.document_revision=1;snapshot.digest_algorithm=1;snapshot.recovery_frontier={8,1,16,1,24,1};
    snapshot.manifest_present=true;snapshot.manifest=manifest;snapshot.objects=store.allObjects();
    ASSERT_TRUE(SnapshotCodec::populateRequirements(snapshot));
    ASSERT_TRUE(SnapshotCodec::bindDigests(snapshot,SnapshotCapability::kCurrent));
    const auto bytes=SnapshotCodec::encode(snapshot,SnapshotCapability::kCurrent);ASSERT_TRUE(bytes.ok());
    const auto restored=SnapshotCodec::decode(bytes.bytes,SnapshotCapability::kCurrent);ASSERT_TRUE(restored.ok());
    EXPECT_EQ(restored.snapshot->objects,snapshot.objects);
    EXPECT_FALSE(SnapshotCodec::decode(bytes.bytes,SnapshotCapability::kAllWithFlowchartV1).ok());
    ASSERT_EQ(engine.apply(op(302,SetShapeKindOp{before.id,2,1}),ApplySource::kRestoreReplay,store,manifest,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
    EXPECT_EQ(*store.find(before.id),before);
}
TEST(ShapeKindOperation, RejectsUnsupportedEnvelopeVersion) {
    auto input=op(400,SetShapeKindOp{sid(1),1,2});input.payload_version=2;
    EXPECT_FALSE(validateEnvelope(input,{true,true}).ok());
    EXPECT_FALSE(SemanticCodec::encodeProtobufOperation(input).ok());
}
}
