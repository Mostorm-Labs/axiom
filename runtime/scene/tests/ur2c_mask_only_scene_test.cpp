#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/scene/testing/fake_render_scene.hpp"
#include "canvas/scene/testing/fake_spatial_index.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/runtime/resource_provider.hpp"
#include "incremental_runtime_test_access.hpp"
#include "object_store_mutator.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <string_view>
using namespace canvas;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
SceneRecord sceneRecord(const auto& r,semantic::SemanticGeneration generation){
 SceneRecord out;out.objectId=r.objectId;out.orderKey=SceneOrderKey(r.placement.order_key.bytes());
 out.kind=SceneObjectKind::kShape;
 if(r.kind==semantic::ObjectKind::kVectorStroke)out.kind=SceneObjectKind::kVectorStroke;
 if(r.kind==semantic::ObjectKind::kConnector)out.kind=SceneObjectKind::kConnector;
 if(r.kind==semantic::ObjectKind::kRichText)out.kind=SceneObjectKind::kRichText;
 out.flags=SceneRecordFlags::kVisible;out.worldBounds=r.worldBounds;out.localTransform=r.transform;out.derivedGeometry=r.derivedGeometry;out.properties=r.properties;
 out.contentRevision=ContentRevision(generation.value());out.renderPayload={unsigned(r.objectId.bytes.back()),unsigned(generation.value())};out.hitGeometry={out.renderPayload.slot,out.renderPayload.generation};return out;
}
class Compiler:public ISemanticSceneCompiler {
 public:
 bool reversePrepared = false;
 foundation::Result<CompiledSceneSnapshot> compileFull(const semantic::SemanticReadView& view)const override{
  auto full=scene::FullSceneCompiler::compile(view);if(!full)return foundation::Result<CompiledSceneSnapshot>::failure(full.error());
  CompiledSceneSnapshot result{SceneRevision(view.generation().value()),{}};const auto& records = full.value().records;
  const bool hierarchical = std::any_of(records.begin(), records.end(), [](const auto& r){ return r.kind == semantic::ObjectKind::kGroup; });
  for(const auto& r:records) {
   auto record = sceneRecord(r, view.generation());
   if (hierarchical) {
    record.hierarchyOrder = result.records.size() + 1;
    record.orderKey = SceneOrderKey(record.hierarchyOrder);
   }
   result.records.push_back(std::move(record));
  }
  return foundation::Result<CompiledSceneSnapshot>::success(std::move(result));
 }
 foundation::Result<CompiledSceneDelta> compileDelta(const semantic::SemanticReadView&,const semantic::ChangeSet&)const override{
  return foundation::Result<CompiledSceneDelta>::failure({foundation::ErrorCode::kRequiresFullRebuild,"test full fallback"});
 }
 foundation::Result<CompiledSceneDelta> compilePreparedDelta(const semantic::SemanticReadView& view,const semantic::ChangeSet& changes,std::span<const RuntimeSceneRecord> affected,const SceneReadView& before)const override{
  CompiledSceneDelta delta{before.revision(),SceneRevision(view.generation().value()),{},std::nullopt};
  for(const auto& change:changes.objects()){
   const auto* old=before.find(change.object_id);auto found=std::find_if(affected.begin(),affected.end(),[&](const auto& r){return r.objectId==change.object_id;});
   if (found != affected.end()) {
    auto record = sceneRecord(*found, view.generation());
    if (old) delta.mutations.push_back({SceneMutationKind::kUpdate,change.object_id,*old,std::move(record)});
    else delta.mutations.push_back({SceneMutationKind::kInsert,change.object_id,std::nullopt,std::move(record)});
   } else if (old && change.flags == semantic::SemanticChangeFlags::kDeleted) {
    delta.mutations.push_back({SceneMutationKind::kRemove,change.object_id,*old,std::nullopt});
   }
  }
  if (reversePrepared) std::reverse(delta.mutations.begin(), delta.mutations.end());
  return foundation::Result<CompiledSceneDelta>::success(std::move(delta));
 }
};
semantic::EraseMaskRecord mask(unsigned id){semantic::SweptCircleMask sweep;sweep.segments.push_back({{{double(id*2),30},5},{{double(id*2),90},5},{double(id*2),40},{double(id*2),80}});return {ObjectId::fromUint64(1000+id),sweep};}
struct Fixture {
 semantic::ReferenceObjectStore store;Scene scene{std::make_unique<testing::FakeRenderScene>(),std::make_unique<testing::FakeSpatialIndex>()};SceneBinding binding{scene};IncrementalRuntimeCoordinator coordinator{binding};Compiler compiler;std::uint64_t generation=1;
 Fixture(bool mixed,unsigned algorithm=4){
  semantic::ObjectRecord ink;ink.id=ObjectId::fromUint64(1);ink.kind=semantic::ObjectKind::kVectorStroke;ink.kind_version=3;ink.placement.order_key=semantic::OrderKey({1});
  semantic::CompactStrokeContent content;content.stroke.config.version=2;content.stroke.config.algorithmVersion=4;content.stroke.config.signalVersion=3;content.stroke.seed=42;
  if (algorithm==5 || algorithm==6) {
   auto& config=content.stroke.config;
   config.algorithmVersion=algorithm;
   config.family=algorithm==5 ? foundation::InkFamily::kCrayon : foundation::InkFamily::kChalk;
   config.materialVersion=algorithm==5 ? 3 : 4;
   config.materialSamplingVersion=1;
   config.materialResourceId=algorithm==5 ? foundation::kInkCrayonV3ResourceId : foundation::kInkDryWetV3ResourceId;
   config.materialResourceSha256=algorithm==5 ? foundation::kInkCrayonV3ResourceSha256 : foundation::kInkDryWetV3ResourceSha256;
  }
  for(unsigned i=0;i<7199;++i)content.stroke.knots.push_back({i*.2,64+25*std::sin(i*.023),32768});ink.content=content;
  require(semantic::internal::ObjectStoreMutator::insertFresh(store,ink),"seed ink");
  if(mixed)for(unsigned i=2;i<=5;++i){auto r=ink;r.id=ObjectId::fromUint64(i);r.kind_version=1;r.placement.order_key=semantic::OrderKey({std::uint8_t(i)});r.transform.tx=1800+i*100;
   if(i==2){r.kind=semantic::ObjectKind::kShape;r.content=semantic::ShapeContent{1,20,40};}
   if(i==3){r.kind=semantic::ObjectKind::kImage;r.content=semantic::ImageContent{.width=20,.height=30};}
   if(i==4){r.kind=semantic::ObjectKind::kSticky;r.content=semantic::StickyContent{20,30};}
   if(i==5){r.kind=semantic::ObjectKind::kTable;r.content=semantic::TableContent{};}
   require(semantic::internal::ObjectStoreMutator::insertFresh(store,r),"mixed seed");
  }
  auto view=semantic::SemanticReadView(store,semantic::SemanticGeneration{generation});require(bool(coordinator.recover(compiler,SceneCommitInput(view.generation(),view))),"seed recovery");parity();
 }
 void parity(){
  const auto expected=scene::FullSceneCompiler::compile(semantic::SemanticReadView(store,semantic::SemanticGeneration{generation}));require(bool(expected),"independent full compiler");
  const auto& actual=coordinator.runtimeScene();require(actual.generation().value()==generation&&actual.records().size()==expected.value().records.size(),"full generation/count parity");
  for(const auto& e:expected.value().records){const auto* a=actual.find(e.objectId);require(a&&a->kind==e.kind&&a->kindVersion==e.kindVersion&&a->placement==e.placement&&a->transform==e.transform&&a->properties==e.properties&&a->content==e.content&&a->eraseMasks==e.eraseMasks&&a->derivedGeometry==e.derivedGeometry&&a->geometryBounds==e.geometryBounds&&a->visualBounds==e.visualBounds&&a->worldBounds==e.worldBounds&&a->referenceGeometryDigest==e.referenceGeometryDigest&&a->directDependencies==e.directDependencies&&a->geometryChunks==e.geometryChunks&&a->textLayout==e.textLayout&&a->hierarchyOrder==e.hierarchyOrder,"all projection fields/full authority mismatch");}
 }
 auto update(semantic::ObjectRecord object,semantic::SemanticChangeFlags flags=semantic::SemanticChangeFlags::kEraseMasks){
  const auto id=object.id;const auto before=semantic::SemanticGeneration(generation),after=semantic::SemanticGeneration(++generation);require(semantic::internal::ObjectStoreMutator::replaceExisting(store,std::move(object)),"replace canonical test bootstrap");
  const auto change=semantic::ChangeSet::fromChanges(before,after,{{id,flags,{}}});const auto view=semantic::SemanticReadView(store,after);return coordinator.apply(compiler,SceneCommitInput(before,after,view,&change));
 }
};
void reuse(bool mixed,unsigned algorithm=4){
 Fixture f(mixed,algorithm);const auto old=f.coordinator.runtimeScene().records();const auto* first=f.coordinator.runtimeScene().find(ObjectId::fromUint64(1));const auto content=first->content.shared();const auto chunks=first->geometryChunks.storage();const auto index=first->geometryIndex;
 const auto initial=f.coordinator.runtimeScene().publicationWork();
 const auto previousBounds=f.scene.publishedBounds();
 const auto reused=f.scene.commitDiagnostics().boundsReuseCount;
 for(unsigned i=0;i<24;++i){auto object=*f.store.find(ObjectId::fromUint64(1));if(i%3==2)object.erase_masks.pop_back();else object.erase_masks.push_back(mask(i+1));
  auto result=f.update(std::move(object));require(bool(result)&&result.value().disposition==SceneSyncDisposition::kAppliedIncremental,"mask-only edit used broad mixed recovery");f.parity();
  const auto* now=f.coordinator.runtimeScene().find(ObjectId::fromUint64(1));require(now->content.shared()==content&&now->geometryChunks.storage()==chunks&&now->geometryIndex==index,"body/chunks/index identity replaced on masks");require(old[0].eraseMasks.empty(),"published old mask snapshot mutated");
 }
 const auto work=f.coordinator.runtimeScene().publicationWork();require(work.materializationCalls==initial.materializationCalls&&work.bodyCloneBytes==initial.bodyCloneBytes&&work.maskOnlyHits-initial.maskOnlyHits==24,"mask-only rematerialized body");
 std::cout<<"{\"mixed\":"<<mixed<<",\"mask_only_prepares\":24,\"materialization_delta\":0,\"body_clone_bytes_delta\":0,\"full_projection_parity\":24,\"body_comparison_knots\":"<<work.bodyComparisonKnots-initial.bodyComparisonKnots<<"}\n";
 require(work.lookupReuses-initial.lookupReuses==24,"mask-only rebuilt lookup");
 require(f.scene.commitDiagnostics().boundsReuseCount-reused==24 && f.scene.publishedBounds()==previousBounds,
         "mask-only did not retain the published union");
 // A false flags hint never proves changed config/geometry/placement/properties.
 for(unsigned kind=0;kind<5;++kind){auto object=*f.store.find(ObjectId::fromUint64(1));if(kind==0)std::get<semantic::CompactStrokeContent>(object.content).stroke.knots[12].y+=1;if(kind==1)std::get<semantic::CompactStrokeContent>(object.content).stroke.seed++;if(kind==2)object.transform.tx+=1;if(kind==3)object.properties.entries.push_back({3U,.6F});if(kind==4)object.placement.order_key=semantic::OrderKey({27});const auto before=f.coordinator.runtimeScene().publicationWork();require(bool(f.update(std::move(object))),"conservative changed-body fallback failed");f.parity();require(f.coordinator.runtimeScene().publicationWork().maskOnlyHits==before.maskOnlyHits,"forged mask-only flags trusted body");}
}
void denseMasks(bool aligned, unsigned count = 11) {
 Fixture f(true);
 const auto stroke = *f.store.find(ObjectId::fromUint64(1));
 // Full IDs share their low byte. Exercise both matching and scrambled
 // paint order, with unrelated non-ink records in the same publication.
 std::vector<ObjectId> ids;
 for (unsigned i = 0; i < count; ++i) {
  auto r = stroke;
  if (count > 11) std::get<semantic::CompactStrokeContent>(r.content).stroke.knots.resize(9);
  r.id = ObjectId::fromUint64(1 + 256 * (i + 1));
  r.placement.order_key = semantic::OrderKey({std::uint8_t(10 + (aligned ? i : (7 * i) % count))});
  r.transform.tx = 3 * i;
  ids.push_back(r.id);
  require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, r), "dense ink fixture");
 }
 const auto seed = semantic::SemanticReadView(f.store, semantic::SemanticGeneration{++f.generation});
 require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(seed.generation(), seed))), "dense recovery");
 f.parity();
 const auto initial = f.scene.read();
 const auto original = std::vector<SceneRecord>(initial.records().begin(), initial.records().end());
 const auto bounds = f.scene.publishedBounds();
 for (unsigned pass = 0; pass < 4; ++pass) {
  const semantic::SemanticGeneration before{f.generation};
  const semantic::SemanticGeneration after{++f.generation};
  std::vector<semantic::ObjectSemanticChange> edits;
  for (unsigned i = 0; i < ids.size(); ++i) {
   auto r = *f.store.find(ids[i]);
   if (pass % 2 == 0) r.erase_masks.push_back(mask(i + 1));
   else r.erase_masks.clear();
   require(semantic::internal::ObjectStoreMutator::replaceExisting(f.store, std::move(r)), "dense mask edit");
   edits.push_back({ids[i], semantic::SemanticChangeFlags::kEraseMasks, {}});
  }
  std::reverse(edits.begin(), edits.end());
  const auto changes = semantic::ChangeSet::fromChanges(before, after, std::move(edits));
  const auto view = semantic::SemanticReadView(f.store, after);
  // A compiler may return mutations in a different order from the projection.
  f.compiler.reversePrepared = pass >= 2;
  const auto result = f.coordinator.apply(f.compiler, SceneCommitInput(before, after, view, &changes));
  require(bool(result) && result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
          result.value().maskOnlyVerified, "dense masks bypassed verified incremental publication");
  f.parity();
  const auto published = f.scene.read();
  require(published.records().size() == original.size() && bounds == f.scene.publishedBounds(),
          "dense masks changed count or bounds");
  for (std::size_t i = 0; i < original.size(); ++i) {
   const auto& old = original[i];
   require(initial.records()[i] == old, "retained publication mutated");
   auto expected = old;
   if (std::find(ids.begin(), ids.end(), old.objectId) != ids.end()) {
    const auto* row = f.coordinator.runtimeScene().find(old.objectId);
    require(row && row->eraseMasks.size() == 1 - pass % 2, "dense masks missing");
    expected = sceneRecord(*row, after);
   }
   require(published.records()[i] == expected, "dense mutation changed paint order or wrong row");
  }
 }
}

void reuseMasksAfterNodeCreation() {
 Fixture f(true);
 const auto ink = ObjectId::fromUint64(1);
 auto masked = *f.store.find(ink);
 masked.erase_masks = {mask(1), mask(2)};
 require(bool(f.update(masked)), "add erase masks before node creation");
 const auto& runtime = f.coordinator.runtimeScene();
 const auto originalMasks = runtime.find(ink)->eraseMasks.storage();

 const auto hub = ObjectId::fromUint64(2);
 auto node = *f.store.find(hub);
 node.id = ObjectId::fromUint64(6);
 node.transform.tx -= 160;
 node.placement.order_key = semantic::OrderKey({6});
 semantic::ObjectRecord connector;
 connector.id = ObjectId::fromUint64(7);
 connector.kind = semantic::ObjectKind::kConnector;
 connector.kind_version = 1;
 connector.placement.order_key = semantic::OrderKey({7});
 semantic::ConnectorContent route;
 route.routing = semantic::ConnectorRouting::kOrthogonal;
 route.start.value = semantic::AttachedEndpoint{hub, semantic::StablePortAnchor{4}};
 route.end.value = semantic::AttachedEndpoint{node.id, semantic::StablePortAnchor{2}};
 connector.content = route;
 require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, node), "insert next node");
 require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, connector), "insert connecting line");
 semantic::ObjectRecord group;
 group.id = ObjectId::fromUint64(8);
 group.kind = semantic::ObjectKind::kGroup;
 group.kind_version = 1;
 group.content = semantic::GroupContent{};
 group.placement.order_key = semantic::OrderKey({8});
 require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, group), "unrelated group");
 const auto recover = [&] {
  const auto view = semantic::SemanticReadView(f.store, semantic::SemanticGeneration{++f.generation});
  require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(view.generation(), view))), "full recovery");
  f.parity();
 };
 recover();
 require(runtime.find(ink)->eraseMasks.storage() == originalMasks,
         "full node creation discarded unchanged erase mask storage");

 std::get<semantic::SweptCircleMask>(masked.erase_masks.front().geometry).segments.front().p0.radius += 1;
 require(semantic::internal::ObjectStoreMutator::replaceExisting(f.store, masked), "modify mask geometry");
 recover();
 require(runtime.find(ink)->eraseMasks.storage() != originalMasks, "changed masks reused old storage");
 require(originalMasks->front() == mask(1), "old mask storage was mutated");
 f.coordinator.setDeferredConnectorRouting(true);
 const auto routed = [&] { return std::get<scene::ConnectorGeometry>(runtime.find(connector.id)->derivedGeometry); };
 const auto sameRoute = [](const auto& a, const auto& b) {
  return std::equal(a.route.begin(), a.route.end(), b.route.begin(), b.route.end(),
                    [](const auto& p, const auto& q) { return p.x == q.x && p.y == q.y; });
 };
 const auto geometry = routed();
 const std::pair<ObjectId, scene::ConnectorGeometry> completed{connector.id, geometry};
 const auto publish = [&](auto g) { return f.coordinator.publishConnectorRoutes({&completed, 1}, g); };
 require(bool(publish(runtime.generation())), "initial completed route");
 const auto oldInk = *f.scene.read().find(ink);
 require(oldInk.hierarchyOrder != 0, "fixture has a hierarchical scene order");
 const auto generation = runtime.generation();
 const auto stats = runtime.publicationWork();
 masked.erase_masks.push_back(mask(3));
 const auto applied = f.update(masked);
 require(applied && applied.value().maskOnlyVerified && applied.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
         runtime.publicationWork().maskOnlyHits == stats.maskOnlyHits + 1,
         "unrelated connector triggered full projection on a verified ink mask change");
 require(routed() == geometry && stats.materializationCalls == runtime.publicationWork().materializationCalls,
         "mask-only projection replaced the completed route");
 const auto* newInk = f.scene.read().find(ink);
 require(newInk && newInk->orderKey == oldInk.orderKey && newInk->hierarchyOrder == oldInk.hierarchyOrder,
         "mask-only delta lost published hierarchical drawing order");
 require(!publish(generation), "old route solve accepted after a mask commit");
 require(bool(publish(runtime.generation())), "completed route publication");
 const auto revision = f.scene.revision();
 require(publish(runtime.generation()) && f.scene.revision() == revision,
         "publishing the same route twice advanced the scene revision");

 auto obstacle = *f.store.find(ObjectId::fromUint64(4));
 obstacle.transform.tx = (node.transform.tx + f.store.find(hub)->transform.tx) * .5;
 const auto moved = f.update(obstacle, semantic::SemanticChangeFlags::kTransform);
 require(moved && !moved.value().maskOnlyVerified, "obstacle transform should publish a new projection");
 require(!sameRoute(routed(), geometry), "moving obstacle failed to invalidate the connector route");
 const auto beforeMove = routed();
 node.transform.ty += 150;
 require(f.update(node, semantic::SemanticChangeFlags::kTransform) && !sameRoute(routed(), beforeMove),
         "moving attached shape failed to invalidate the connector route");
}
void independentInkInsert() {
 using Routing = semantic::ConnectorRouting;
 for (const auto [routing, withRichText] : {std::pair{Routing::kStraight, false},
      std::pair{Routing::kOrthogonal, false}, std::pair{Routing::kStraight, true}}) {
  Fixture f(true);
  if (withRichText) {
   semantic::ObjectRecord text;
   text.id = ObjectId::fromUint64(73);
   text.kind = semantic::ObjectKind::kRichText;
   text.kind_version = 1;
   text.placement.order_key = semantic::OrderKey({1});
   text.transform = f.store.find(ObjectId::fromUint64(4))->transform;
   text.content = semantic::RichTextContent{.document = {.paragraphs = {
       {.id = ObjectId::fromUint64(101), .runs = {{.text = "overlap"}}}}}};
   require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, text), "seed text over sticky");
  }
  semantic::ObjectRecord link;
  link.id = ObjectId::fromUint64(71);
  link.kind = semantic::ObjectKind::kConnector;
  link.kind_version = 1;
  link.placement.order_key = semantic::OrderKey({7});
  link.content = semantic::ConnectorContent{{semantic::FreePointEndpoint{{0,0}}},
      {semantic::FreePointEndpoint{{100,0}}},routing};
  require(semantic::internal::ObjectStoreMutator::insertFresh(f.store,link), "seed unrelated connector");
  auto before = semantic::SemanticGeneration(++f.generation);
  const semantic::SemanticReadView seed(f.store, before);
  require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(before,seed))), "recover mixed scene");
  const auto& runtime = f.coordinator.runtimeScene();
  auto stroke = *f.store.find(ObjectId::fromUint64(1));
  stroke.id = ObjectId::fromUint64(72);
  stroke.placement.order_key = semantic::OrderKey({2});
  const auto old = runtime.records();
  const auto work = runtime.publicationWork();
  require(semantic::internal::ObjectStoreMutator::insertFresh(f.store, stroke), "insert independent root ink");
  const auto after = semantic::SemanticGeneration(++f.generation);
  const auto changes = semantic::ChangeSet::fromChanges(before, after, {{stroke.id,semantic::SemanticChangeFlags::kCreated,{}}});
  const semantic::SemanticReadView view(f.store,after);
  const auto result = f.coordinator.apply(f.compiler,SceneCommitInput(before,after,view,&changes));
  require(bool(result), "mixed ink Scene publication failed");
  if (routing == Routing::kStraight && !withRichText) {
   require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
           runtime.publicationWork().materializationRecords == work.materializationRecords + 1,
           "single ink rematerialized mixed scene");
   const auto* added = f.scene.read().find(stroke.id);
   require(added && result.value().independentInkInsert == added->worldBounds,
           "insert proof should cover exactly the added ink bounds");
   require(result.value().apply.recordsTouched == 1 && old.size() + 1 == runtime.records().size(),
           "mixed insert touched an unrelated scene record");
  } else if (withRichText) {
   require(result.value().disposition == SceneSyncDisposition::kRebuiltFull &&
           !result.value().independentInkInsert, "ambiguous sticky/text order was reused");
  } else {
   require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
           runtime.publicationWork().materializationRecords == work.materializationRecords + 2 &&
           !result.value().independentInkInsert, "orthogonal observer was skipped or rebuilt the board");
  }
  f.parity();
 }
}
void backgroundReuse() {
 Fixture f(true);
 const auto& runtime = f.coordinator.runtimeScene();
 const auto old = runtime.records();
 const auto work = runtime.publicationWork();
 const auto before = runtime.generation();
 const auto after = semantic::SemanticGeneration(++f.generation);
 auto background = f.store.documentBackground();
 background.mode = foundation::BackgroundMode::kGrid;
 semantic::internal::ObjectStoreMutator::setDocumentBackground(f.store, background);
 const auto changes = semantic::ChangeSet::fromChanges(before, after, {}, {}, true);
 const semantic::SemanticReadView view(f.store, after);
 auto result = f.coordinator.apply(f.compiler, SceneCommitInput(before, after, view, &changes));
 require(result && result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
         result.value().apply.recordsTouched == 0 && runtime.records().data() == old.data() &&
         runtime.publicationWork().materializationRecords == work.materializationRecords,
         "background-only commit rematerialized objects");
 f.parity();
}

void rootInkEdits(bool grouped) {
 using Mutator = semantic::internal::ObjectStoreMutator;
 using Flags = semantic::SemanticChangeFlags;
 Fixture f(true);
 const auto& runtime = f.coordinator.runtimeScene();
 const auto groupId = ObjectId::fromUint64(80);
 if (grouped) {
  semantic::ObjectRecord group;
  group.id = groupId;
  group.kind = semantic::ObjectKind::kGroup;
  group.kind_version = 1;
  group.content = semantic::GroupContent{};
  group.placement.order_key = semantic::OrderKey({6});
  require(Mutator::insertFresh(f.store, group), "group");
  auto child = *f.store.find(ObjectId::fromUint64(2));
  child.placement.parent_id = groupId;
  // A flat sort would move this child behind the appended root.
  child.placement.order_key = semantic::OrderKey({90});
  require(Mutator::replaceExisting(f.store, child), "group child");
  const auto view = semantic::SemanticReadView(f.store, semantic::SemanticGeneration{++f.generation});
  require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(view.generation(),view))), "group recovery");
 }
 const auto original = runtime.records();
 const auto child = *f.scene.read().find(ObjectId::fromUint64(2));
 auto stroke = *f.store.find(ObjectId::fromUint64(1));
 stroke.id = ObjectId::fromUint64(81);
 stroke.placement.order_key = semantic::OrderKey({7});
 const auto edit = [&](bool insert, bool local) {
  const auto before = runtime.generation();
  const auto after = semantic::SemanticGeneration(++f.generation);
  const auto work = runtime.publicationWork();
  require(insert ? Mutator::insertFresh(f.store, stroke) : Mutator::eraseExisting(f.store, stroke.id), "ink change");
  const auto changes = semantic::ChangeSet::fromChanges(before,after,
      {{stroke.id,insert ? Flags::kCreated : Flags::kDeleted,{}}});
  const semantic::SemanticReadView view(f.store,after);
  auto result = f.coordinator.apply(f.compiler, SceneCommitInput(before,after,view,&changes));
  require(bool(result), "ink publication");
  if (local) {
   require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
           runtime.publicationWork().materializationRecords == work.materializationRecords + (insert?1:0) &&
           result.value().apply.recordsTouched == 1,
           insert ? "root append rebuilt siblings" : "undo ink rebuilt siblings");
   require(*f.scene.read().find(child.objectId) == child, "unrelated scene record changed");
   require(bool(result.value().independentInkInsert) == insert, "incorrect insert damage proof");
   if (grouped && insert) {
    const auto* last = f.scene.read().find(stroke.id);
    require(last && last->hierarchyOrder == view.size() && last->orderKey == SceneOrderKey(view.size()),
            "root append lost traversal order");
   }
  } else if (stroke.placement.parent_id) {
   require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
           !result.value().independentInkInsert &&
           runtime.publicationWork().materializationRecords == work.materializationRecords + (insert?1:0),
           "group ink must update its dependencies without independent root damage");
   const auto* sibling = f.scene.read().find(child.objectId);
   const auto* group = f.scene.read().find(groupId);
   require(sibling && sibling->hierarchyOrder == child.hierarchyOrder + (insert?1:0) &&
           sibling->orderKey == SceneOrderKey(sibling->hierarchyOrder) &&
           group && group->worldBounds == runtime.find(groupId)->worldBounds,
           "group ink lost sibling order or ancestor bounds");
  } else {
   require(result.value().disposition == SceneSyncDisposition::kRebuiltFull &&
           !result.value().independentInkInsert, "unsafe hierarchy shortcut");
  }
  require(bool(f.scene.read().find(stroke.id)) == insert, "ink membership");
  f.parity();
 };
 edit(true,true);
 const auto held = runtime.records();
 edit(false,true);
 require(held.size() == original.size()+1 && held[held.size()-1].objectId == stroke.id,
         "undo mutated the previous projection");
 edit(true,true);
 edit(false,true);
 if (grouped) {
  stroke.placement.order_key = semantic::OrderKey({3});
  edit(true,false);
  edit(false,false);
  stroke.placement.parent_id = groupId;
  edit(true,false);
  edit(false,false);
 }
}
void groupedShapeEdits(bool fallback) {
 using Mutator = semantic::internal::ObjectStoreMutator;
 using Flags = semantic::SemanticChangeFlags;
 Fixture f(true);
 const auto& runtime = f.coordinator.runtimeScene();
 const auto make = [&](unsigned id, std::uint8_t key, unsigned parent = 0, bool group = false) {
  auto object = *f.store.find(ObjectId::fromUint64(2));
  object.id = ObjectId::fromUint64(id);
  object.placement.order_key = semantic::OrderKey({key});
  if (parent) object.placement.parent_id = ObjectId::fromUint64(parent);
  object.transform.tx = double(id);
  if (group) {
   object.kind = semantic::ObjectKind::kGroup;
   object.content = semantic::GroupContent{};
  }
  return object;
 };
 const auto edit = [&](const std::vector<semantic::ObjectRecord>& batch, bool insert, bool local,
                       std::size_t affectedLinks = 0) {
  const auto previous = runtime.records();
  const auto prior = runtime.publicationWork().materializationRecords;
  const auto before = runtime.generation();
  const auto after = semantic::SemanticGeneration(++f.generation);
  const auto untouched = *f.scene.read().find(ObjectId::fromUint64(2));
  std::vector<semantic::ObjectSemanticChange> changes;
  for (const auto& o : batch) {
   require(insert ? Mutator::insertFresh(f.store, o) : Mutator::eraseExisting(f.store, o.id), "shape edit");
   changes.push_back({o.id, insert ? Flags::kCreated : Flags::kDeleted, {}});
  }
  const auto set = semantic::ChangeSet::fromChanges(before, after, std::move(changes));
  const semantic::SemanticReadView view(f.store, after);
  const auto result = f.coordinator.apply(f.compiler, SceneCommitInput(before, after, view, &set));
  require(bool(result) && !result.value().independentInkInsert, "shape edit reported as ink");
  f.parity();
  if (!local) {
   require(result.value().disposition == SceneSyncDisposition::kRebuiltFull, "unsafe localized edit");
   return;
  }
  require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
          runtime.publicationWork().materializationRecords - prior == (insert ? batch.size() : 0) + affectedLinks,
          insert ? "shape append rebuilt existing records" : "shape undo rebuilt existing records");
  require(*f.scene.read().find(untouched.objectId) == untouched, "unrelated shape was republished");
  const auto current = runtime.records();
  require(previous.size() == (insert ? current.size()-batch.size() : current.size()+batch.size()),
          "prior snapshot changed");
  if (!current.front().hierarchyOrder) return;
  for (std::size_t i = 0; i < current.size(); ++i) {
   const auto& r = current[i];
   require(r.hierarchyOrder == i+1, "runtime order differs from forest traversal");
   const auto* drawn = f.scene.read().find(r.objectId);
   require(drawn && drawn->hierarchyOrder == i+1 && drawn->orderKey == SceneOrderKey(i+1),
           "scene order differs from forest traversal");
  }
 };
 const std::vector<semantic::ObjectRecord> first{make(80, 6, 0, true), make(81, 99, 80)};
 const auto cycle = [&](const std::vector<semantic::ObjectRecord>& objects, bool local) {
  edit(objects, true, local);
  edit(objects, false, local);
 };
 cycle({make(90, 7)}, true); // unrelated table, still flat
 edit(first, true, false); // The first group changes the order basis for every record.
 if (!fallback) {
  cycle({make(90, 7)}, true);
  std::vector<semantic::ObjectRecord> shapes;
  for (unsigned i = 0; i < 25; ++i) shapes.push_back(make(100+i, std::uint8_t(35-i)));
  cycle(shapes, true);
  auto outer = make(90, 7, 0, true);
  outer.transform.a = 2;
  outer.properties.entries.push_back({2U, true});
  const std::vector<semantic::ObjectRecord> subtree{
      outer, make(91, 9, 90, true), make(92, 4, 91), make(93, 2, 90), make(94, 8)};
  cycle(subtree, true);
  cycle(subtree, true); // redo and remove once more
  auto nested=make(98,8,80,true);
  cycle({nested,make(99,3,98)},true);
  // The drawing tools order ordinary shapes before brush strokes. The
  // projection must still match a full compile after inserting in this gap.
  for (unsigned i = 0; i < 3; ++i) {
   auto ink = *f.store.find(ObjectId::fromUint64(1));
   ink.id = ObjectId::fromUint64(150 + i);
   ink.placement.order_key = semantic::OrderKey({255, std::uint8_t(i + 1)});
   ink.erase_masks.push_back(mask(40 + i));
   require(Mutator::insertFresh(f.store, ink), "seed trailing ink");
  }
  const auto view = semantic::SemanticReadView(f.store, semantic::SemanticGeneration{++f.generation});
  require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(view.generation(), view))), "ink recovery");
  const auto id = ObjectId::fromUint64(151);
  const auto held = *runtime.find(id);
  const auto published = *f.scene.read().find(id);
  const auto rectangle = make(95, 254);
  edit({rectangle}, true, true);
  auto shifted = published;
  ++shifted.hierarchyOrder;
  shifted.orderKey = SceneOrderKey(shifted.hierarchyOrder);
  require(*f.scene.read().find(id) == shifted, "renumbering changed ink beyond its ordinal");
  require(runtime.find(id)->content.shared() == held.content.shared() &&
          runtime.find(id)->eraseMasks.storage() == held.eraseMasks.storage() &&
          runtime.find(id)->geometryIndex == held.geometryIndex, "renumbering rebuilt ink payloads");
  edit({rectangle}, false, true);
  require(*f.scene.read().find(id) == published, "undo changed existing ink");
  cycle(subtree, true);
 } else {
  cycle({make(91, 3)}, false); // insertion before an existing root
  edit(first, false, false); // removing the last group returns to flat ordering
  auto text = make(96, 7);
  text.kind = semantic::ObjectKind::kRichText;
  text.content = semantic::RichTextContent{};
  edit({text}, true, false);
  cycle({make(97, 8)}, false); // flat sticky and text have a special ordering rule
  edit(first, true, false);
  auto link = make(94, 7);
  link.kind = semantic::ObjectKind::kConnector;
  link.content = semantic::ConnectorContent{{semantic::FreePointEndpoint{{0,0}}},
      {semantic::FreePointEndpoint{{100,120}}}, semantic::ConnectorRouting::kOrthogonal};
  edit({link}, true, true);
  edit({make(95, 8)}, true, true, 1);
  edit({make(95, 8)}, false, true, 1);
 }
}
void dependentEdits(std::string_view mode) {
 using Mutator = semantic::internal::ObjectStoreMutator;
 using Flags = semantic::SemanticChangeFlags;
 using Kind = semantic::ObjectKind;
 Fixture f(true);
 const auto& runtime = f.coordinator.runtimeScene();
 const auto make = [&](unsigned id, std::uint8_t key) {
  auto r = *f.store.find(ObjectId::fromUint64(2));
  r.id = ObjectId::fromUint64(id);
  r.placement.order_key = semantic::OrderKey({key});
  r.transform.tx = 80;
  return r;
 };
 auto outer = make(30, 6);
 outer.kind = Kind::kGroup;
 outer.content = semantic::GroupContent{};
 outer.properties.entries.push_back({2U, true});
 outer.transform.a = 2;
 auto inner = outer;
 inner.id = ObjectId::fromUint64(31);
 inner.placement.parent_id = outer.id;
 inner.transform.ty = 40;
 auto sibling = make(32, 9);
 sibling.placement.parent_id = inner.id;
 const auto later = make(33, 7);
 for (const auto& item : {outer, inner, sibling, later})
  require(Mutator::insertFresh(f.store, item), "seed hierarchy");
 const auto view = semantic::SemanticReadView(f.store, semantic::SemanticGeneration{++f.generation});
 require(bool(f.coordinator.recover(f.compiler, SceneCommitInput(view.generation(),view))), "recover hierarchy");
 const auto ink = *f.scene.read().find(ObjectId::fromUint64(1));
 const auto apply = [&](const semantic::ObjectRecord& object, Flags flags) {
  const auto prior = runtime.publicationWork().materializationRecords;
  const auto before = runtime.generation();
  const auto after = semantic::SemanticGeneration(++f.generation);
  if (flags==Flags::kCreated) require(Mutator::insertFresh(f.store,object), "insert");
  else if (flags==Flags::kDeleted) require(Mutator::eraseExisting(f.store,object.id), "delete");
  else require(Mutator::replaceExisting(f.store,object), "replace");
  const auto changes = semantic::ChangeSet::fromChanges(before,after,{{object.id,flags,{}}});
  const auto post = semantic::SemanticReadView(f.store,after);
  const auto result = f.coordinator.apply(f.compiler,SceneCommitInput(before,after,post,&changes));
  require(bool(result), "dependent publication failed");
  f.parity();
  require(result.value().disposition == SceneSyncDisposition::kAppliedIncremental &&
          runtime.publicationWork().materializationRecords-prior <= 3 &&
          !result.value().independentInkInsert, "local dependency edit rebuilt the board");
  require(*f.scene.read().find(ink.objectId)==ink, "unrelated record changed");
  const auto records=runtime.records();
  for(std::size_t i=0;i<records.size();++i){
   const auto& r=records[i];
   const auto* drawn=f.scene.read().find(r.objectId);
   require(r.hierarchyOrder==i+1 && drawn && drawn->hierarchyOrder==i+1 &&
           drawn->orderKey==SceneOrderKey(i+1) && drawn->worldBounds==r.worldBounds &&
           drawn->derivedGeometry==r.derivedGeometry && drawn->localTransform==r.transform,
           "published scene lost traversal, transform, route or bounds");
  }
 };
 auto shape = make(34, 8);
 if (mode=="--group-child") {
  shape.placement.parent_id=inner.id;
  shape.transform.tx=230;
  const auto held=runtime.records();
  const auto oldBounds=runtime.find(outer.id)->worldBounds;
  apply(shape,Flags::kCreated);
  require(runtime.find(outer.id)->worldBounds!=oldBounds, "group bounds did not expand");
  require(held.back().objectId==later.id && held.back().hierarchyOrder==held.size(),"held snapshot changed");
  shape.transform.tx=-150;
  apply(shape,Flags::kTransform);
  apply(shape,Flags::kDeleted);
  require(runtime.find(outer.id)->worldBounds==oldBounds, "group bounds did not shrink");
  shape.placement.order_key=semantic::OrderKey({18});
  apply(shape,Flags::kCreated);
  apply(shape,Flags::kDeleted);
  apply(sibling,Flags::kDeleted);
  require(runtime.find(outer.id)->worldBounds==foundation::WorldRect{}, "empty ancestor retains stale bounds");
  apply(sibling,Flags::kCreated);
  require(runtime.find(outer.id)->worldBounds==oldBounds, "group did not recover its only child");
 } else if (mode=="--shape-label" || mode=="--group-label-links") {
  shape.kind_version=3;
  auto& label=std::get<semantic::ShapeContent>(shape.content).label.emplace();
  label.document.paragraphs={{ObjectId::fromUint64(66),{semantic::ParagraphAlignment::kCenter,1,0,0},
                             {{"Label",{semantic::ResourceId{ObjectId::fromUint64(67)},16,400,false,false,{0,0,0,1}}}}}};
  if (mode=="--group-label-links") shape.placement.parent_id=inner.id;
  apply(shape,Flags::kCreated);
  if (mode=="--group-label-links") {
   const auto connect = [&](unsigned id, semantic::ConnectorRouting routing) {
    auto wire=make(id,static_cast<std::uint8_t>(id));
    wire.kind=Kind::kConnector;
    wire.kind_version=semantic::connectorKindVersion(routing);
    wire.content=semantic::ConnectorContent{{semantic::AttachedEndpoint{shape.id,semantic::StablePortAnchor{2}}},
        {semantic::FreePointEndpoint{{840,120}}},routing};
    apply(wire,Flags::kCreated);
    return wire;
   };
   const auto curve=connect(37,semantic::ConnectorRouting::kCurved);
   const auto elbow=connect(38,semantic::ConnectorRouting::kOrthogonal);
   const auto curveBefore=runtime.find(curve.id)->derivedGeometry;
   const auto elbowBefore=runtime.find(elbow.id)->derivedGeometry;
   const auto prior=runtime.publicationWork().materializationRecords;
   shape.transform.tx+=80;
   apply(shape,Flags::kTransform);
   require(runtime.publicationWork().materializationRecords-prior==3 &&
           runtime.find(curve.id)->derivedGeometry!=curveBefore &&
           runtime.find(elbow.id)->derivedGeometry!=elbowBefore, "group label left a route behind");
   label.document.paragraphs.front().runs.front().text="Updated with both links attached";
   apply(shape,Flags::kContent);
   apply(elbow,Flags::kDeleted);
   apply(curve,Flags::kDeleted);
  }
  label.document.paragraphs.front().runs.front().text="Updated";
  apply(shape,Flags::kContent);
  apply(shape,Flags::kDeleted);
 } else {
  apply(shape,Flags::kCreated);
  auto link=make(35,9);
  link.kind=Kind::kConnector;
  link.content=semantic::ConnectorContent{{semantic::AttachedEndpoint{shape.id,semantic::StablePortAnchor{2}}},
     {semantic::FreePointEndpoint{{420,90}}},semantic::ConnectorRouting::kStraight};
  apply(link,Flags::kCreated);
  const auto start=runtime.find(link.id)->derivedGeometry;
  shape.transform.tx+=50;
  apply(shape,Flags::kTransform);
  require(runtime.find(link.id)->derivedGeometry!=start, "attached endpoint stayed behind");
  std::get<semantic::ConnectorContent>(link.content).routing=semantic::ConnectorRouting::kOrthogonal;
  apply(link,Flags::kContent);
  auto obstacle=make(36,10);obstacle.transform.tx=230;
  apply(obstacle,Flags::kCreated);
  apply(obstacle,Flags::kDeleted);
  apply(link,Flags::kDeleted);

  // Completion is a second, same-generation publication. The ancestor
  // bounds must move with the new route even though no group was edited.
  link.placement.parent_id=inner.id;
  apply(link,Flags::kCreated);
  const auto original=std::get<scene::ConnectorGeometry>(runtime.find(link.id)->derivedGeometry);
  const auto initial=runtime.find(outer.id)->worldBounds;
  auto detour=original;
  detour.route={{40,40},{40,1300},{440,1300},{440,40}};
  const auto publish=[&](const scene::ConnectorGeometry& geometry) {
   const std::pair<ObjectId,scene::ConnectorGeometry> route{link.id,geometry};
   return f.coordinator.publishConnectorRoutes({&route,1},runtime.generation());
  };
  require(bool(publish(detour)) && runtime.find(outer.id)->worldBounds!=initial,
          "completed route did not grow ancestor bounds");
  for (auto id : {outer.id,inner.id,link.id})
   require(f.scene.read().find(id)->worldBounds==runtime.find(id)->worldBounds, "published route bounds");
  require(bool(publish(original)) && runtime.find(outer.id)->worldBounds==initial,
          "restored route did not shrink ancestor bounds");
 }
}
void rootRichTextCreate(){
 using Kind=semantic::ObjectKind;using Flags=semantic::SemanticChangeFlags;
 using Mutator=semantic::internal::ObjectStoreMutator;
 for (unsigned routeIndex=0;routeIndex<4;++routeIndex) for (const bool hierarchical : {false,true}) for (const bool deferred : {false,true}) for (const std::uint8_t textOrder : {std::uint8_t{2},std::uint8_t{22},std::uint8_t{255}}) {
  const auto routing=routeIndex==0?semantic::ConnectorRouting::kStraight:routeIndex==1?semantic::ConnectorRouting::kCurved:semantic::ConnectorRouting::kOrthogonal;
  Fixture f(false); runtime::MemoryResourceProvider resources; text::RichTextLayoutService layout(resources,{300.0F,1U});
  f.coordinator.setTextLayoutService(&layout);
  f.coordinator.setDeferredConnectorRouting(deferred);
  semantic::ObjectRecord shape;shape.id=ObjectId::fromUint64(20);shape.kind=Kind::kShape;shape.kind_version=1;
  shape.placement.order_key=semantic::OrderKey({20});shape.content=semantic::ShapeContent{1,30,40};
  if(hierarchical){semantic::ObjectRecord group;group.id=ObjectId::fromUint64(19);group.kind=Kind::kGroup;group.kind_version=1;group.placement.order_key=semantic::OrderKey({19});group.content=semantic::GroupContent{};require(Mutator::insertFresh(f.store,group),"seed text hierarchy");shape.placement.parent_id=group.id;}
  semantic::ObjectRecord sticky;sticky.id=ObjectId::fromUint64(18);sticky.kind=Kind::kSticky;sticky.kind_version=1;sticky.placement.order_key=semantic::OrderKey({18});sticky.content=semantic::StickyContent{80,80};
  require(Mutator::insertFresh(f.store,sticky),"seed root sticky");
  semantic::ObjectRecord link;link.id=ObjectId::fromUint64(21);link.kind=Kind::kConnector;link.kind_version=semantic::connectorKindVersion(routing);
  link.placement.order_key=semantic::OrderKey({21});
  link.content=semantic::ConnectorContent{{semantic::AttachedEndpoint{shape.id,semantic::StablePortAnchor{2}}},{semantic::FreePointEndpoint{{300,80}}},routing};
  require(Mutator::insertFresh(f.store,shape),"seed root text shape");
  if(routeIndex<3)require(Mutator::insertFresh(f.store,link),"seed root text route");
  auto before=semantic::SemanticGeneration(++f.generation);auto initial=semantic::SemanticReadView(f.store,before);
  require(bool(f.coordinator.recover(f.compiler,SceneCommitInput(before,initial))),"seed root text recovery");
  const auto held=f.coordinator.runtimeScene().records();const auto oldCount=held.size();
  semantic::ObjectRecord rich;rich.id=ObjectId::fromUint64(22);rich.kind=Kind::kRichText;rich.kind_version=1;
  rich.placement.order_key=semantic::OrderKey({textOrder});rich.transform.tx=100;
  semantic::TextStyle style;style.font_resource_id=semantic::ResourceId{ObjectId::fromUint64(77)};style.font_size=16;style.weight=400;style.color={0,0,0,1};
  semantic::Paragraph paragraph;paragraph.id=ObjectId::fromUint64(23);paragraph.style={semantic::ParagraphAlignment::kLeft,1,0,0,false};paragraph.runs={{"Example",style}};
  semantic::RichTextContent content;content.document.paragraphs={paragraph};content.layout=semantic::RichTextLayout{120};rich.content=content;
  require(Mutator::insertFresh(f.store,rich),"insert root text");const auto after=semantic::SemanticGeneration(++f.generation);
  const auto changes=semantic::ChangeSet::fromChanges(before,after,{{rich.id,Flags::kCreated,{}}});const auto post=semantic::SemanticReadView(f.store,after);
  const auto result=f.coordinator.apply(f.compiler,SceneCommitInput(before,after,post,&changes));
  require(bool(result),"root text publication failed");
  require(result.value().disposition==SceneSyncDisposition::kAppliedIncremental,"root text creation rebuilt entire scene");
  require(held.size()==oldCount && std::none_of(held.begin(),held.end(),[&](const auto& record){return record.objectId==rich.id;}),"held snapshot changed");
  const auto expected=scene::FullSceneCompiler::compile(post,&layout,deferred);require(bool(expected),"root text full projection");
  const auto& actual=f.coordinator.runtimeScene();require(actual.records().size()==expected.value().records.size(),"root text count mismatch");
  const auto drawn=f.scene.read();const auto* textRecord=drawn.find(rich.id);
  require(textRecord && textRecord->kind==SceneObjectKind::kRichText && textRecord->worldBounds==actual.find(rich.id)->worldBounds,"text scene publication differs");
  for(const auto& e:expected.value().records){const auto* a=actual.find(e.objectId);require(a && a->kind==e.kind && a->kindVersion==e.kindVersion && a->placement==e.placement && a->transform==e.transform && a->properties==e.properties && a->content==e.content && a->eraseMasks==e.eraseMasks && a->worldBounds==e.worldBounds && a->geometryBounds==e.geometryBounds && a->visualBounds==e.visualBounds && a->derivedGeometry==e.derivedGeometry && a->directDependencies==e.directDependencies && a->referenceGeometryDigest==e.referenceGeometryDigest && a->hierarchyOrder==e.hierarchyOrder,"root text or route differs from full projection");}
  if(hierarchical) {
   auto child=rich;child.id=ObjectId::fromUint64(24);child.placement.parent_id=ObjectId::fromUint64(19);
   std::get<semantic::RichTextContent>(child.content).document.paragraphs.front().id=ObjectId::fromUint64(25);
   require(Mutator::insertFresh(f.store,child),"insert grouped text");
   const auto childAfter=semantic::SemanticGeneration(++f.generation);
   const auto childChanges=semantic::ChangeSet::fromChanges(after,childAfter,{{child.id,Flags::kCreated,{}}});
   const auto childPost=semantic::SemanticReadView(f.store,childAfter);
   const auto childResult=f.coordinator.apply(f.compiler,SceneCommitInput(after,childAfter,childPost,&childChanges));
   require(bool(childResult)&&childResult.value().disposition==SceneSyncDisposition::kRebuiltFull,"grouped text must retain conservative fallback");
   const auto childExpected=scene::FullSceneCompiler::compile(childPost,&layout,deferred);require(bool(childExpected),"group text full projection");
   const auto* childActual=f.coordinator.runtimeScene().find(child.id);
   const auto* childFull=childExpected.value().find(child.id);
   require(childActual&&childFull&&childActual->worldBounds==childFull->worldBounds&&childActual->referenceGeometryDigest==childFull->referenceGeometryDigest,"group text fallback mismatch");
  }
 }
}
void atomic(){
 for(unsigned cp=0;cp<9;++cp){Fixture f(true);const auto old=f.coordinator.runtimeScene().records();const auto before=f.scene.revision();auto object=*f.store.find(ObjectId::fromUint64(1));object.erase_masks.push_back(mask(1));
  IncrementalRuntimeTestAccess::failAt(f.coordinator,static_cast<RuntimeCheckpoint>(cp));auto result=f.update(object);IncrementalRuntimeTestAccess::clear(f.coordinator);
  if(result){require(false,"injected existing incremental checkpoint ignored");}
  else{require(f.coordinator.runtimeScene().generation().value()==1&&f.scene.revision()==before&&f.coordinator.runtimeScene().find(object.id)->eraseMasks.empty(),"partial Scene publication after failure");
   const auto view=semantic::SemanticReadView(f.store,semantic::SemanticGeneration{f.generation});require(bool(f.coordinator.recover(f.compiler,SceneCommitInput(view.generation(),view))),"recover latest canonical state");f.parity();}
  require(old[0].eraseMasks.empty(),"held snapshot mutated during recovery");require(f.store.find(object.id)->erase_masks.size()==1,"recovery reapplied/undid canonical mutation");
 }
 std::cout<<"{\"mask_only_checkpoint_sweep\":9,\"canonical_mutations_preserved\":true,\"old_snapshots_immutable\":true}\n";
}
}
int main(int argc,char** argv) {
 try {
  const auto mode = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
  if (mode=="--root-text-create") rootRichTextCreate();
  else if (mode=="--background") backgroundReuse();
  else if (mode=="--shapes" || mode=="--shape-fallback") groupedShapeEdits(mode=="--shape-fallback");
  else if (mode=="--group-child" || mode=="--shape-label" || mode=="--connector-closure" ||
           mode=="--group-label-links") dependentEdits(mode);
  else if (mode=="--remove" || mode=="--append") rootInkEdits(mode=="--append");
  else if (mode=="--insert") independentInkInsert();
  else if (mode=="--atomic") atomic();
  else if (mode=="--dense-masks") { denseMasks(true); denseMasks(false); denseMasks(true,67); denseMasks(false,67); }
  else if (mode=="--mixed") { reuseMasksAfterNodeCreation(); reuse(true); reuse(true,5); reuse(true,6); }
  else reuse(false);
  return 0;
 } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
