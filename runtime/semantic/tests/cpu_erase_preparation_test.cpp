#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include "protobuf_codec_internal.hpp"
#include "object_store_mutator.hpp"
using namespace canvas::semantic;
TEST(CpuErasePreparation, SingleSweepAndMixedItemsPreserveCanonicalBytes) {
    for (unsigned count : {1U, 7U, 128U, 599U}) {
        SweptCircleMask sweep;
        for (unsigned i = 0; i < count; ++i) {
            const double x = i % 2 ? 42.125 : -0.0;
            const double y = -3.125 * i;
            sweep.segments.push_back({{{x, y}, 2.5}, {{42.125 - x, y - 3.125}, 2.5},
                                      {x, y - 1}, {42.125 - x, y - 2}});
        }
        AddEraseMasksOp add;
        add.items.push_back({ObjectId::fromUint64(7), {{ObjectId::fromUint64(31), sweep}}});
        add.items.push_back({ObjectId::fromUint64(8), {{ObjectId::fromUint64(32), sweep},
                                                      {ObjectId::fromUint64(33), sweep}}});
        Operation op{OperationId{ObjectId::fromUint64(9)}, DocumentId{ObjectId::fromUint64(1)}, 1, 1, add};
        std::vector<std::vector<std::uint8_t>> pieces;
        for (std::size_t i = 0; i < add.items.size(); ++i) {
            auto piece = internal::encodePreparedEraseItem(op, i);
            ASSERT_TRUE(piece.ok());
            pieces.push_back(std::move(piece.bytes));
        }
        const auto canonical = SemanticCodec::encodeProtobufOperation(op);
        const auto framed = internal::framePreparedEraseOperation(op, pieces);
        ASSERT_TRUE(canonical.ok());
        ASSERT_TRUE(framed.ok());
        EXPECT_EQ(framed.bytes, canonical.bytes);
    }
}

TEST(CpuErasePreparation, ReservationTakesOnlyThePrivateValidatedReplacement) {
    IndexedObjectStore store;
    AppliedOperationLedger ledger;
    SemanticGenerationState generation;
    CanonicalCommitClock clock{RuntimeEpoch{1}};
    OperationEngine engine;
    ObjectRecord object;
    object.id = ObjectId::fromUint64(8);
    object.kind = ObjectKind::kVectorStroke;
    object.kind_version = 3;
    object.placement.order_key = OrderKey{{128}};
    CompactStrokeContent compact;
    compact.stroke.knots = {{1,1,32768}, {4,4,32768}};
    object.content = compact;
    Operation insert{OperationId{ObjectId::fromUint64(9)}, DocumentId{ObjectId::fromUint64(1)},
                     1, 3, AddStrokeOp{object}};
    ASSERT_EQ(engine.apply(insert, ApplySource::kLocalInteraction, store, ledger, generation, clock).disposition,
              ApplyDisposition::kApplied);
    SweptCircleMask sweep;
    sweep.segments = {{{{1,1},2},{{4,4},2},{2,2},{3,3}}};
    Operation erase{OperationId{ObjectId::fromUint64(10)}, insert.document_id, 1, 1,
                    AddEraseMasksOp{{{object.id, {{ObjectId::fromUint64(11), sweep}}}}}};
    auto prepared = engine.prepare(erase, {store, ledger});
    ASSERT_TRUE(prepared.plan);
    auto& plan = *prepared.plan;
    ASSERT_EQ(plan.replacements.size(), 1U);
    plan.replacements.front().placement.order_key = OrderKey{{129}};
    EXPECT_FALSE(internal::ObjectStoreMutator::takeEraseReplacement(store, plan));
    plan.replacements.front().placement = object.placement;
    auto* storage = plan.replacements.front().erase_masks.data();
    auto reserved = internal::ObjectStoreMutator::takeEraseReplacement(store, plan);
    ASSERT_TRUE(reserved);
    EXPECT_FALSE(internal::ObjectStoreMutator::takeEraseReplacement(store, plan));
    EXPECT_TRUE(store.find(object.id)->erase_masks.empty());
    const auto expected = SemanticCodec::encodeProtobufOperation(erase);
    ASSERT_TRUE(expected.ok());
    EXPECT_EQ(SemanticCodec::encodeProtobufOperation(plan.operation).bytes, expected.bytes);
    reserved->publish();
    EXPECT_EQ(store.find(object.id)->erase_masks.data(), storage);
    EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));
}

TEST(CpuErasePreparation, ProgressWitnessIsBoundedAndStagedBytesMatchSequentialApply){
 IndexedObjectStore stagedStore,referenceStore;AppliedOperationLedger stagedLedger,referenceLedger;
 SemanticGenerationState generation,referenceGeneration;CanonicalCommitClock clock{RuntimeEpoch{1}},referenceClock{RuntimeEpoch{1}};OperationEngine engine;
 const auto document=DocumentId{ObjectId::fromUint64(1)};
 SweptCircleMask sweep;sweep.segments={{{{1,1},2},{{4,4},2},{2,2},{3,3}}};AddEraseMasksOp payload;
 for(unsigned i=0;i<3;++i){
  ObjectRecord object;object.id=ObjectId::fromUint64(7+i);object.kind=ObjectKind::kVectorStroke;object.kind_version=3;object.placement.order_key=OrderKey{{static_cast<std::uint8_t>(128+i)}};
  CompactStrokeContent compact;compact.stroke.config=canvas::foundation::InkBrushConfig{};compact.stroke.knots={{1,1,32768},{4,4,32768}};object.content=compact;
  Operation insert{OperationId{ObjectId::fromUint64(20+i)},document,1,3,AddStrokeOp{object}};
  ASSERT_EQ(engine.apply(insert,ApplySource::kLocalInteraction,stagedStore,stagedLedger,generation,clock).disposition,ApplyDisposition::kApplied);
  ASSERT_EQ(engine.apply(insert,ApplySource::kLocalInteraction,referenceStore,referenceLedger,referenceGeneration,referenceClock).disposition,ApplyDisposition::kApplied);
  payload.items.push_back({object.id,{{ObjectId::fromUint64(30+i),sweep}}});
 }
 const Operation erase{OperationId{ObjectId::fromUint64(40)},document,1,1,payload};
 for(std::size_t i=0;i<payload.items.size();++i){
  Operation one{erase.id,document,1,1,AddEraseMasksOp{{payload.items[i]}}};
  auto single=internal::encodePreparedEraseItem(one,0);
  auto aggregate=internal::encodePreparedEraseItem(erase,i);
  ASSERT_TRUE(single.ok());ASSERT_TRUE(aggregate.ok());
  EXPECT_EQ(single.bytes,aggregate.bytes);
  EXPECT_FALSE(internal::encodePreparedEraseItem(one,1).ok());
 }
 // A target batch is still a single uncommitted operation. Dropping it
 // must leave every item eligible for the independent one-at-a-time run.
 {
  auto batch=engine.prepareErase(erase,stagedStore,stagedLedger,generation,clock);ASSERT_TRUE(batch);
  ASSERT_TRUE(batch->advance(2,1000000));
  EXPECT_EQ(batch->progress().target,2U);
  EXPECT_FALSE(batch->ready());
  for(const auto& item:payload.items)EXPECT_TRUE(stagedStore.find(item.object_id)->erase_masks.empty());
  EXPECT_EQ(generation.current().value(),3U);
 }
 auto prepared=engine.prepareErase(erase,stagedStore,stagedLedger,generation,clock);ASSERT_TRUE(prepared);
 const auto initial=prepared->progress();ASSERT_TRUE(prepared->advance(1,0));EXPECT_EQ(prepared->progress(),initial);
 ASSERT_TRUE(prepared->advance(0,8000));EXPECT_EQ(prepared->progress(),initial);
 unsigned targetProgress=0,finalProgress=0;
 while(!prepared->ready()){
  const auto before=prepared->progress();ASSERT_TRUE(prepared->advance(1,8000));const auto after=prepared->progress();
  EXPECT_NE(before,after);EXPECT_LE(after.target-before.target,1U);targetProgress+=after.target>before.target;finalProgress+=after.finalPhase>before.finalPhase;
  for(const auto& item:payload.items)EXPECT_TRUE(stagedStore.find(item.object_id)->erase_masks.empty());
  EXPECT_EQ(generation.current().value(),3U);
 }
 EXPECT_EQ(targetProgress,3U);EXPECT_GE(finalProgress,2U);EXPECT_TRUE(prepared->progress().complete);
 EXPECT_EQ(std::vector<std::uint8_t>(prepared->encoded().begin(),prepared->encoded().end()),SemanticCodec::encodeProtobufOperation(erase).bytes);
 ASSERT_EQ(engine.apply(erase,ApplySource::kLocalInteraction,referenceStore,referenceLedger,referenceGeneration,referenceClock).disposition,ApplyDisposition::kApplied);
 ASSERT_EQ(engine.commitErase(*prepared,ApplySource::kLocalInteraction,generation,clock).disposition,ApplyDisposition::kApplied);
 for(const auto& item:payload.items)EXPECT_EQ(*stagedStore.find(item.object_id),*referenceStore.find(item.object_id));
 EXPECT_EQ(generation.current(),referenceGeneration.current());EXPECT_EQ(clock.lastCommittedOrdinal(),referenceClock.lastCommittedOrdinal());
 EXPECT_EQ(engine.commitErase(*prepared,ApplySource::kLocalInteraction,generation,clock).disposition,ApplyDisposition::kRejected);
}
TEST(CpuErasePreparation, StagesTargetsWithoutPublishingAndRejectsChangedBasis){
 IndexedObjectStore objects;AppliedOperationLedger ledger;SemanticGenerationState generation;CanonicalCommitClock clock{RuntimeEpoch{1}};OperationEngine engine;
 ObjectRecord object;object.id=ObjectId::fromUint64(7);object.kind=ObjectKind::kVectorStroke;object.kind_version=3;object.placement.order_key=OrderKey{{128}};CompactStrokeContent compact;compact.stroke.config=canvas::foundation::InkBrushConfig{};compact.stroke.knots={{1,1,32768},{4,4,32768}};object.content=compact;
 Operation insert{OperationId{ObjectId::fromUint64(8)},DocumentId{ObjectId::fromUint64(1)},1,3,AddStrokeOp{object}};
 ASSERT_EQ(engine.apply(insert,ApplySource::kLocalInteraction,objects,ledger,generation,clock).disposition,ApplyDisposition::kApplied);
 SweptCircleMask sweep;sweep.segments={{{{1,1},2},{{4,4},2},{2,2},{3,3}}};
 Operation erase{OperationId{ObjectId::fromUint64(9)},insert.document_id,1,1,AddEraseMasksOp{{{object.id,{{ObjectId::fromUint64(11),sweep}}}}}};
 auto prepared=engine.prepareErase(erase,objects,ledger,generation,clock);ASSERT_TRUE(prepared);
 while(!prepared->ready())ASSERT_TRUE(prepared->advance(1,8000));EXPECT_EQ(std::vector<std::uint8_t>(prepared->encoded().begin(),prepared->encoded().end()),SemanticCodec::encodeProtobufOperation(erase).bytes);EXPECT_TRUE(objects.find(object.id)->erase_masks.empty());
 auto applied=engine.commitErase(*prepared,ApplySource::kLocalInteraction,generation,clock);ASSERT_EQ(applied.disposition,ApplyDisposition::kApplied);EXPECT_EQ(objects.find(object.id)->erase_masks.size(),1);EXPECT_EQ(engine.commitErase(*prepared,ApplySource::kLocalInteraction,generation,clock).disposition,ApplyDisposition::kRejected);
 auto next=erase;next.id=OperationId{ObjectId::fromUint64(12)};std::get<AddEraseMasksOp>(next.payload).items[0].masks[0].id=ObjectId::fromUint64(13);auto stale=engine.prepareErase(next,objects,ledger,generation,clock);ASSERT_TRUE(stale);while(!stale->ready())ASSERT_TRUE(stale->advance(1,8000));
 Operation transform{OperationId{ObjectId::fromUint64(14)},insert.document_id,1,1,SetTransformsOp{{{object.id,{1,0,0,1,9,9}}}}};ASSERT_EQ(engine.apply(transform,ApplySource::kLocalInteraction,objects,ledger,generation,clock).disposition,ApplyDisposition::kApplied);EXPECT_EQ(engine.commitErase(*stale,ApplySource::kLocalInteraction,generation,clock).disposition,ApplyDisposition::kRejected);EXPECT_EQ(objects.find(object.id)->erase_masks.size(),1);
}

TEST(CpuErasePreparation, StagedWireMatchesCanonicalForSavedLongOperation){
 const auto saved=std::string(AXIOM_SOURCE_ROOT)+"/.aegis/results/G5-CPUW2-history-custody-r1/local-web/G5CWH-PAIRS/candidate7200/operation-0.axsnap";
 if(!std::ifstream(saved).good())GTEST_SKIP()<<"Historical long-operation recording was pruned; regenerate it for evidence reverification.";
 const std::string file=std::string(AXIOM_SOURCE_ROOT)+"/.aegis/results/G5-CPUW2-history-custody-r1/local-web/G5CWH-PAIRS/candidate7200/operation-0.axsnap";std::ifstream stream(file,std::ios::binary);std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(stream),{}};auto decoded=SemanticCodec::decodeProtobufOperation(bytes);ASSERT_TRUE(decoded.ok());std::vector<std::vector<std::uint8_t>> items;const auto& payload=std::get<AddEraseMasksOp>(decoded.operation.payload);for(std::size_t i=0;i<payload.items.size();++i){auto item=internal::encodePreparedEraseItem(decoded.operation,i);ASSERT_TRUE(item.ok());items.push_back(std::move(item.bytes));}auto encoded=internal::framePreparedEraseOperation(decoded.operation,items);ASSERT_TRUE(encoded.ok());EXPECT_EQ(encoded.bytes,bytes);
}
