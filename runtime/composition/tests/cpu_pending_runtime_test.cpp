// Actual Runtime input/OperationEngine oracle, no Worker stub or fake owner.
#define main cpuPendingPriorFixtureMain
#include "../../render/tests/canonical_prepared_body_test.cpp"
#undef main
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/visibility_resolver.hpp"
#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <cstdlib>
#include <new>
namespace {bool cpuFailNextAllocation=false;canvas::interaction::CanvasEditingRuntime* cpuFaultRuntime=nullptr;std::uint64_t cpuFaultGeneration=UINT64_MAX;}
void* operator new(std::size_t n){if(cpuFailNextAllocation){cpuFailNextAllocation=false;if(cpuFaultRuntime)cpuFaultGeneration=cpuFaultRuntime->semanticGeneration().value();throw std::bad_alloc();}if(auto p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
#include "host_font_resources.hpp"
using json=nlohmann::json;
#include "../../interaction/src/cpu_pending_erase_state.hpp"
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {public:
 static bool presentedView(const interaction::CanvasEditingRuntime& r) {
  const auto& frame = r.lastPresentedCanonicalFrameState_;
  return frame && frame->camera.generation.value() == r.cameraGeneration();
 }
 static bool hasLocalQuery(const interaction::CanvasEditingRuntime& r) {
  const auto* head = r.cpuPending_->head();
  return head && head->localHits.has_value();
 }
 static void setProfile(interaction::CanvasEditingRuntime& r,const render::RenderCacheOptions& o){r.skiaRenderer_.setRenderCacheOptions(o);}
 static void profile(interaction::CanvasEditingRuntime& r){render::RenderCacheOptions o;o.maxBytes=256U*1024U*1024U;o.sharedMaxBytes=512U*1024U*1024U;o.maxEntryBytes=64U*1024U*1024U;r.skiaRenderer_.setRenderCacheOptions(o);}
 static std::size_t displays(const interaction::CanvasEditingRuntime& r){return std::count_if(r.displayRecords_.begin(),r.displayRecords_.end(),[](const auto& d){return d.serial!=0;});}
 static void dependency(interaction::CanvasEditingRuntime& r,std::uint64_t child,std::uint64_t parent){for(auto& p:r.cpuPending_->slots)if(p&&p->serial==child)p->dependencies.push_back(parent);}
 static auto reuse(const interaction::CanvasEditingRuntime& r){std::pair<std::uint64_t,std::uint64_t> out{};for(const auto& p:r.cpuPending_->slots)if(p){out.first+=p->presentationBuilds;out.second+=p->presentationHits;}return out;}
 static auto renderSources(const interaction::CanvasEditingRuntime& r,const render::FrameState& frame){auto v=render::VisibilityResolver::resolve(frame,*r.runtimeSceneHost_,r.sceneCoordinator_->runtimeScene());require(bool(v),"test actual visibility");auto source=render::DirectReferenceSource::buildTransient(frame,v.value(),r.sceneCoordinator_->runtimeScene());require(bool(source),"test actual sources");return source.value();}
 static auto frozenTrace(const interaction::CanvasEditingRuntime& r){require(r.cpuPending_&&r.cpuPending_->head(),"test actual frozen trace");return r.cpuPending_->head()->trace;}
 static semantic::OperationId provisionalBrushId(const interaction::CanvasEditingRuntime& r, bool oversized) {
  for (const auto& intent : r.cpuPending_->slots) {
   if (!intent || !intent->brush) continue;
   const auto bytes = intent->verifiedBrushBytes();
   if (oversized) {
    require(bytes.empty(), "large queued packet must use normal publication without a second lease");
    return intent->brush->id;
   }
   const auto decoded = semantic::SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()});
   require(decoded.ok() && decoded.operation.id == intent->brush->id, "missing verified queued brush envelope");
   return decoded.operation.id;
  }
  return {};
 }
 static auto pendingDisplay(const interaction::CanvasEditingRuntime& r){return r.eraseDisplayIdentity();}
 static auto cameraChangedAt(const interaction::CanvasEditingRuntime& r){return r.navigationChangedAt_;}
 static auto* sink(interaction::CanvasEditingRuntime& r){return r.localOperationSink_;}
 static auto* head(interaction::CanvasEditingRuntime& r){return r.cpuPending_->head();}
 static void step(interaction::CanvasEditingRuntime& r,std::chrono::steady_clock::time_point began=std::chrono::steady_clock::now()){r.serviceCpuPendingEraseStep(began,std::chrono::microseconds(8000),false);}
 static bool publishReady(interaction::CanvasEditingRuntime& r){const auto* p=r.cpuPending_->head();return p&&p->phase==interaction::CpuPendingEraseState::Phase::CommitPreparing&&p->publicationPrepared;}
 static auto& compiler(interaction::CanvasEditingRuntime& r){return *r.sceneCompiler_;}
 static auto full(interaction::CanvasEditingRuntime& r){return r.sceneCompiler_->compileFull(semantic::SemanticReadView(r.semanticObjects_,r.semanticGeneration_.current()));}
 static auto current(interaction::CanvasEditingRuntime& r){return r.runtimeSceneHost_->read();}
 static auto work(const interaction::CanvasEditingRuntime& r){return r.skiaRenderer_.renderCacheWork();}
 static bool feedback(const interaction::CanvasEditingRuntime& r,render::ReferenceDrawList& l){return r.applyPendingPresentation(l)&&r.applyPartialErasePreview(l);}
 static bool table(interaction::CanvasEditingRuntime& r,const runtime::TableRequest& q){return r.createTableObject(q).applied;}
};}
#include "../../interaction/src/pending_scene_preparation.hpp"
#include "../../render/src/cpu_worker_protocol.hpp"
#include "../../interaction/src/erase_sweep_projection.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include "../../render/src/cpu_exact_path_kernel.hpp"
class PostPublicationFaultSink final:public interaction::LocalOperationSink {
 public:
 interaction::LocalOperationSink* inner;bool armed=false;
 explicit PostPublicationFaultSink(interaction::LocalOperationSink* sink):inner(sink){}
 bool preparePublication(std::span<const semantic::Operation> ops) noexcept override{return !inner||inner->preparePublication(ops);}
 bool prepareEncodedPublication(const semantic::Operation& op,std::span<const std::uint8_t> bytes)noexcept override{const bool ok=!inner||inner->prepareEncodedPublication(op,bytes);if(ok&&!armed){armed=true;cpuFailNextAllocation=true;}return ok;}
 void abortPreparedPublication()noexcept override{if(inner)inner->abortPreparedPublication();}
 void applied(const semantic::Operation& op,const semantic::CanonicalCommitRecord& record)noexcept override{if(inner)inner->applied(op,record);}
 interaction::AxisOperationStatus status(const semantic::OperationId& op,const semantic::CanonicalCommitStamp& stamp)const noexcept override{return inner?inner->status(op,stamp):interaction::AxisOperationStatus{};}
};
class BrushPublicationProbe final : public interaction::LocalOperationSink {
public:
 semantic::OperationId provisional{}, prepared{}, appliedId{};
 bool reencoded = false;
 bool preparePublication(std::span<const semantic::Operation> operations) noexcept override {
  for (const auto& op : operations) {
   if (op.kind() != semantic::OperationKind::kAddStroke) continue;
   const auto packet = semantic::SemanticCodec::encodeProtobufOperation(op);
   if (!packet.ok()) return false;
   prepared = op.id;
   reencoded = true;
  }
  return true;
 }
 bool prepareEncodedPublication(const semantic::Operation& op, std::span<const std::uint8_t> bytes) noexcept override {
  if (op.kind() != semantic::OperationKind::kAddStroke) return true;
  const auto decoded = semantic::SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()});
  if (!decoded.ok() || decoded.operation.id != op.id) return false;
  prepared = op.id;
  return true;
 }
 void applied(const semantic::Operation& op, const semantic::CanonicalCommitRecord& receipt) noexcept override {
  if (op.kind() == semantic::OperationKind::kAddStroke) appliedId = receipt.operation_id;
 }
 interaction::AxisOperationStatus status(const semantic::OperationId&, const semantic::CanonicalCommitStamp&) const noexcept override { return {}; }
};
// Exercise real budget tokens without allocating backing pixel buffers.
static void verifyDefaultGrants(const canvas::render::RenderCacheOptions& profile) {
 using namespace canvas::render;
 constexpr std::size_t mib = 1024U * 1024U;
 RenderCacheOptions low;
 require(low.pendingLimit()==8 &&
         low.workerGrantLimit()==16 && !low.underPressure(1024*mib), "low-resource policy changed");
 require(profile.maxBytes==512*mib && profile.sharedMaxBytes==1536*mib &&
         profile.maxEntryBytes==64*mib && profile.pendingLimit()==32 &&
         profile.workerGrantLimit()==48 && !profile.underPressure(1024*mib-1) &&
         profile.underPressure(1024*mib), "default resource limits");
 SkiaRenderer renderer;
 require(renderer.setRenderCacheOptions(profile) && !renderer.managedResourceBytes(), "eager allocation");
 require(!renderer.reserveCpuWorkerGrant(1,80*mib+1), "oversized grant");
 std::vector<std::uint64_t> grants;
 for (int i=0;i<48;++i) {
  const auto id=renderer.reserveCpuWorkerGrant(1,i==0?80*mib:1);
  require(id!=0,"capacity denied early");
  grants.push_back(id);
 }
 require(!renderer.reserveCpuWorkerGrant(1,1) &&
         !renderer.releaseCpuWorkerGrant(2,grants.front()),"grant overflow or wrong owner");
 auto held=renderer.reserveCpuPendingMetadata(1536*mib-renderer.managedResourceBytes());
 require(held.has_value() && !renderer.reserveCpuPendingMetadata(1),"shared cap");
 renderer.serviceResourceRetirements();
 require(renderer.managedResourceBytes()==1536*mib,"pressure released active owner");
 held.reset();
 for (auto id:grants) require(renderer.releaseCpuWorkerGrant(1,id),"lost grant on retirement");
 require(!renderer.managedResourceBytes(),"leaked capacity");
 const auto first=renderer.reserveCpuWorkerGrant(1,1);
 require(first && first!=grants.front() && renderer.releaseCpuWorkerGrant(1,first),"capacity cannot be reused");
}
// Projection needs a real scene record. Keep the leaf interaction tests
// independent of Scene and exercise it alongside the long pending sweep.
static void verifyOversizedSweepProjection() {
 std::vector<foundation::WorldPoint> trace;
 for (unsigned i = 0; i < 600; ++i)
  trace.push_back({float(i % 2), float(10 * (i % 20))});
 const auto full = interaction::partialEraseGeometry(trace, {}, 3);
 require(full.has_value(), "long sweep geometry");
 RuntimeSceneRecord record;
 record.objectId = foundation::ObjectId::fromUint64(7);
 record.kind = semantic::ObjectKind::kVectorStroke;
 semantic::CompactStrokeContent stroke;
 stroke.stroke.config.algorithmVersion = 6;
 record.content = stroke;
 record.worldBounds = {-3, 48, 4, 52};
 const interaction::EraseSweepProjection projection(trace, 3, 2000);
 const auto item = projection.hit(record, *full);
 require(item.object_id == record.objectId && item.masks.size() == 1, "projection identity");
 const auto& retained = std::get<semantic::SweptCircleMask>(item.masks.front().geometry).segments;
 const auto& all = std::get<semantic::SweptCircleMask>(*full).segments;
 require(all.size() == 599 && retained.size() == 2 * 30 + 29 &&
         retained.size() == projection.count(record), "projected sweep accounting");
 // Keep both sides of each shared cap and each separate return sweep.
 for (unsigned i = 0; i < 30; ++i) {
  require(retained[3 * i] == all[20 * i + 4] &&
          retained[3 * i + 1] == all[20 * i + 5], "projected sweep cap");
  if (i < 29) require(retained[3 * i + 2] == all[20 * i + 19], "projected return sweep");
 }
 require(interaction::EraseSweepProjection(trace, 3, 1).hit(record, *full).masks.front().geometry == *full,
         "small sweep must remain whole");
 record.transform.tx = 9;
 require(projection.hit(record, *full).masks.front().geometry == *full, "transformed target");
 record.transform = {};
 record.worldBounds = {100, 10, 110, 15};
 require(projection.count(record) == 599, "conservative no-overlap fallback");
}
#ifndef AXIOM_CPU_PENDING_FIXTURE_MAIN
#define AXIOM_CPU_PENDING_FIXTURE_MAIN main
#endif
int AXIOM_CPU_PENDING_FIXTURE_MAIN(int argc,char**argv){try{
 require(argc>=3,"fixed40 output [mode]");const bool oversizedBrush = argc > 3 && std::string_view(argv[3]) == "mixedbrushlarge";
 const std::string mode=oversizedBrush?"mixedbrush":argc>3?argv[3]:"twocommit";const unsigned length=(mode=="long"||mode=="continuation")?7200:((mode.starts_with("postcommit")||mode.starts_with("progress")||mode.starts_with("mixedmaterial")||mode=="mixedcommit"||mode=="mixedframe"||mode=="activecancel"||mode=="mixedsticky"||mode=="mixedtable"||mode=="mixedbrush"||mode=="historybarrier"||mode=="mixedimage"||mode=="timeline"||mode=="failedcreate"||mode=="dependencychain"||mode=="failuremixed"||mode=="quota8"||mode=="metadatapressure"||mode=="postpublishfault"||mode=="activebasis")?24:1600);std::ifstream file(argv[1],std::ios::binary);std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),{}};
 if (mode == "long") verifyOversizedSweepProjection();
 auto decoded=semantic::SnapshotCodec::decode(bytes,semantic::SnapshotCapability::kAllWithCompactStrokeV1);require(decoded.ok(),"fixture");auto s=*decoded.snapshot;
 if (mode.starts_with("mixedmaterial")) {
  const auto baseline = std::find_if(s.objects.begin(), s.objects.end(), [](const auto& object) {
   return std::holds_alternative<semantic::CompactStrokeContent>(object.content);
  });
  require(baseline != s.objects.end(), "mixed material base stroke");
  auto stroke = *baseline;
  s.objects.clear();
  stroke.transform = {1,0,0,1,0,0};
  stroke.erase_masks.clear();
  auto& compact = std::get<semantic::CompactStrokeContent>(stroke.content).stroke;
  stroke.id = foundation::ObjectId::fromUint64(970001);
  compact.knots = {{320,215,32768},{500,215,32768}};
  s.objects.push_back(stroke);
  const auto chalk = ink::BrushPackageCatalog{}.loadDefault("chalk-compact-v1",3);
  require(bool(chalk), "mixed material chalk profile");
  compact.config = *chalk.package.compactConfig;
  stroke.id = foundation::ObjectId::fromUint64(970002);
  compact.knots = {{348,246,32768},{370,246,32768}};
  s.objects.push_back(stroke);
  stroke.id = foundation::ObjectId::fromUint64(970003);
  stroke.transform.ty = 350;
  s.objects.push_back(stroke);
  if (mode == "mixedmaterialcapacity" || mode == "mixedmaterialoverlap" || mode == "mixedmaterialpan") {
   // These rectangles overlap the first gesture's query. Its only stroke
   // target is still the round stroke, even above the 4096 candidate limit.
   semantic::ObjectRecord shape;
   shape.kind = semantic::ObjectKind::kShape;
   shape.kind_version = 1;
   shape.placement.order_key = semantic::OrderKey{{128}};
   shape.content = semantic::ShapeContent{1,10,10};
   shape.transform = {1,0,0,1,416,210};
   for (unsigned n = 0; n < 4096; ++n) {
    shape.id = foundation::ObjectId::fromUint64(980000 + n);
    s.objects.push_back(shape);
   }
  }
  require(semantic::SnapshotCodec::populateRequirements(s) &&
          semantic::SnapshotCodec::bindDigests(s,semantic::SnapshotCapability::kAllWithCompactStrokeV1),
          "bind mixed material fixture");
 }
 if(mode.starts_with("progress")||mode.starts_with("postcommit")){
  const auto first=std::find_if(s.objects.begin(),s.objects.end(),[](const auto& o){return std::holds_alternative<semantic::CompactStrokeContent>(o.content);});require(first!=s.objects.end(),"progress actualstroke");auto base=*first;s.objects.clear();
  for(unsigned n=0;n<3;++n){auto o=base;o.id=foundation::ObjectId::fromUint64(970000+n);o.transform={1,0,0,1,0,0};o.erase_masks.clear();auto& c=std::get<semantic::CompactStrokeContent>(o.content);c.stroke.knots.clear();for(unsigned i=0;i<256;++i)c.stroke.knots.push_back({350.+i*.6,240.+n*3+20*std::sin(i*.05),32768});s.objects.push_back(std::move(o));}
  require(semantic::SnapshotCodec::populateRequirements(s)&&semantic::SnapshotCodec::bindDigests(s,semantic::SnapshotCapability::kAllWithCompactStrokeV1),"progress realfixturebind");
  if(mode=="progressfixture"){
   auto encoded=semantic::SnapshotCodec::encode(s,semantic::SnapshotCapability::kAllWithCompactStrokeV1);require(encoded.ok(),"fixture encode");std::ofstream stream(std::string(argv[2])+".axsnap",std::ios::binary);stream.write(reinterpret_cast<const char*>(encoded.bytes.data()),encoded.bytes.size());std::ofstream(argv[2])<<json{{"documentId",s.document_id.value().bytes},{"metadata",{{"documentRevision",std::to_string(s.document_revision)},{"recoveryFrontier",s.recovery_frontier},{"checkpointDigest",s.checkpoint_digest},{"resourceBinding","1"}}},{"objects",s.objects.size()},{"knots",256},{"fixture_source","Fixed40 bound config,3strokes same nativeB work"}}.dump(2)<<'\n';return 0;
  }

 }

 BrushPublicationProbe brushPublication;
 runtime::RuntimeCompositionCore core;require(core.openDocument(s.document_id),"open");require(core.restoreSnapshotBeforeSurface(s,{s.document_id,s.document_revision,s.recovery_frontier,s.checkpoint_digest},1)==runtime::DocumentRestoreStatus::kRestored,"restore");
 auto& editor=core.qualificationRuntime();
 if (mode == "quota32") {
  verifyDefaultGrants(editor.renderCacheOptions());
 } else {
  // The original fixtures exercise a deliberately constrained 256/512 MiB budget.
  ink_playground::InkPlaygroundHistoryTestAccess::profile(editor);
 }
 if (mode == "ienreuse")
  require(editor.selectBrushProfile("round-handdrawn", 7), "select V7 for the erase handoff");
 if (mode == "mixedbrush") {
  editor.setLocalOperationSink(&brushPublication);
  require(editor.selectBrushProfile("round-handdrawn", 4), "select compact v4 input");
 }
 PostPublicationFaultSink faultSink(ink_playground::InkPlaygroundHistoryTestAccess::sink(editor));if(mode=="postpublishfault"){cpuFaultRuntime=&editor;editor.setLocalOperationSink(&faultSink);}
 require(core.bindSurface(1431,1010)&&core.registerSource(71)&&core.setPlatformPresentationDeferred(true),"bind");
 const auto frame=[&]{runtime::RuntimeFrameOpportunity work;require(core.serviceFrameOpportunity(false,work),"actualframeopportunity");if(work.previewWork)require(core.finishFrameOpportunity({work.previewWork,true}),"previewack");if(work.canonicalWork)require(core.receivePlatformPresented({*work.canonicalWork,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}),"canonicalack");};
 if(mode=="stampabort"||mode=="stampfilled"){
  auto& compiler=ink_playground::InkPlaygroundHistoryTestAccess::compiler(editor);
  const auto found=std::find_if(s.objects.begin(),s.objects.end(),[](const auto& o){return std::holds_alternative<semantic::CompactStrokeContent>(o.content);});require(found!=s.objects.end(),"stamp stroke");
  const auto before=editor.pendingSceneRecord(found->id);require(bool(before),"stamp proof");std::vector<RuntimeSceneRecord> proofs{*before};
  semantic::SweptCircleMask sweep;for(unsigned i=0;i<128;++i)sweep.segments.push_back({{{float(i),3},2},{{float(i+1),4},2},{float(i),3},{float(i+1),4}});
  semantic::FilledPathMask path;path.path.commands={semantic::MoveTo{{1,1}},semantic::LineTo{{20,1}},semantic::QuadTo{{30,4},{20,15}},semantic::CubicTo{{10,20},{3,18},{1,1}},semantic::ClosePath{}};
  semantic::EraseMaskGeometry firstGeometry=mode=="stampfilled"?semantic::EraseMaskGeometry{path}:semantic::EraseMaskGeometry{sweep};
  semantic::Operation first{semantic::OperationId{foundation::ObjectId::fromUint64(930001)},s.document_id,1,1,semantic::AddEraseMasksOp{{{found->id,{{foundation::ObjectId::fromUint64(930002),firstGeometry}}}}}};
  interaction::PendingSceneStampPreparation cursor;auto firstOwner=std::make_shared<const semantic::Operation>(first);
  if(mode=="stampabort")require(!interaction::preparePendingMaskStamps(compiler,proofs,firstOwner,cursor,1,8000),"must suspend stamp");
  else while(!interaction::preparePendingMaskStamps(compiler,proofs,firstOwner,cursor,1,8000)){}
  const auto beforeFull=ink_playground::InkPlaygroundHistoryTestAccess::full(editor);
  auto second=first;second.id=semantic::OperationId{foundation::ObjectId::fromUint64(930003)};auto& mask=std::get<semantic::AddEraseMasksOp>(second.payload).items[0].masks[0];mask.id=foundation::ObjectId::fromUint64(930004);
  if(auto* geometry=std::get_if<semantic::SweptCircleMask>(&mask.geometry)){geometry->segments[0].p0.radius=7;geometry->segments.resize(8192,geometry->segments.back());}else std::get<semantic::LineTo>(std::get<semantic::FilledPathMask>(mask.geometry).path.commands[1]).end.x=50;
  auto secondOwner=std::make_shared<const semantic::Operation>(second);unsigned turns=1;while(!interaction::preparePendingMaskStamps(compiler,proofs,secondOwner,cursor,1,8000))++turns;if(mode=="stampabort")require(turns>=256,"retry reused aborted operation progress");
  const auto applied=editor.applyExternalOperation(second,semantic::ApplySource::kRemoteSync);require(applied.disposition==semantic::ApplyDisposition::kApplied,"stamp second apply");
  const auto expected=ink_playground::InkPlaygroundHistoryTestAccess::full(editor);require(bool(expected),"independent full scene");const auto current=ink_playground::InkPlaygroundHistoryTestAccess::current(editor);
  for(const auto& record:expected.value().records){const auto* actual=current.find(record.objectId);require(actual&&actual->contentRevision==record.contentRevision,"prepared stamp disagrees with independent full scene");}
  if(mode=="stampfilled"){
   auto third=second;third.id=semantic::OperationId{foundation::ObjectId::fromUint64(930005)};auto& value=std::get<semantic::AddEraseMasksOp>(third.payload).items[0].masks[0];std::get<semantic::LineTo>(std::get<semantic::FilledPathMask>(value.geometry).path.commands[1]).end.x=90;
   // Same ID and command count, new path values after Undo/reapply.
   semantic::Operation remove{semantic::OperationId{foundation::ObjectId::fromUint64(930006)},s.document_id,1,1,semantic::RemoveEraseMasksOp{{{found->id,{value.id}}}}};require(editor.applyExternalOperation(remove,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"remove");
   require(editor.applyExternalOperation(third,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"third");const auto other=ink_playground::InkPlaygroundHistoryTestAccess::full(editor);require(bool(other),"third full");
   auto expectedRecord=std::find_if(expected.value().records.begin(),expected.value().records.end(),[&](const auto& r){return r.objectId==found->id;});auto otherRecord=std::find_if(other.value().records.begin(),other.value().records.end(),[&](const auto& r){return r.objectId==found->id;});require(expectedRecord!=expected.value().records.end()&&otherRecord!=other.value().records.end()&&expectedRecord->contentRevision!=otherRecord->contentRevision,"FilledPath scene identity ignored command values");
  }return 0;
 }
 if(mode=="focus"||mode=="focuschanged"){
  require(platform::bindHostTextFonts(core,std::string(AXIOM_SOURCE_ROOT)+"/assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf",std::string(AXIOM_SOURCE_ROOT)+"/assets/fonts/imported"),"focus fonts");
 }
 const auto workerFloor=editor.reserveCpuWorkerGrant(1,64U*1024U*1024U);require(workerFloor&&core.bindCpuPendingExecutor(1),"bind actual pendingexecutor");
 if(mode=="hierarchy"){
  semantic::ObjectRecord parent;parent.id=foundation::ObjectId::fromUint64(940001);parent.kind=semantic::ObjectKind::kGroup;parent.kind_version=1;parent.placement.order_key=semantic::OrderKey{{240}};parent.transform.tx=100;parent.content=semantic::GroupContent{};
  semantic::ObjectRecord child;child.id=foundation::ObjectId::fromUint64(940002);child.kind=semantic::ObjectKind::kShape;child.kind_version=1;child.placement.parent_id=parent.id;child.placement.order_key=semantic::OrderKey{{10}};child.transform.tx=30;child.content=semantic::ShapeContent{1,120,80};
  semantic::ObjectRecord top=child;top.id=foundation::ObjectId::fromUint64(940003);top.placement.parent_id.reset();top.placement.order_key=semantic::OrderKey{{250}};
  semantic::Operation add{semantic::OperationId{foundation::ObjectId::fromUint64(940004)},s.document_id,1,1,semantic::InsertObjectsOp{{parent,child,top}}};require(editor.applyExternalOperation(add,semantic::ApplySource::kRemoteSync).disposition==semantic::ApplyDisposition::kApplied,"hierarchy fixture");
  require(editor.enqueuePendingTransform({{{parent.id,{1,0,0,1,170,0}}}}),"parent drag admit");const auto projected=editor.pendingSceneRecord(child.id);require(projected&&projected->transform.tx==200,"pending parent did not move canonical child");
  render::ReferenceDrawList list;for(const auto id:{parent.id,child.id,top.id}){auto record=editor.pendingSceneRecord(id);auto command=render::DirectReferenceSource::presentationCommand(*record);require(bool(command),"hierarchy command");render::ReferenceTraversalEntry e;e.record=*record;e.command=std::move(command.value());list.entries.push_back(std::move(e));}require(ink_playground::InkPlaygroundHistoryTestAccess::feedback(editor,list),"hierarchy feedback");require(list.entries[0].record.objectId==parent.id&&list.entries[1].record.objectId==child.id&&list.entries[2].record.objectId==top.id,"pending suffix flattened hierarchy zorder");return 0;
 }
 auto& f=core.controlFacade();std::uint64_t req=0,sequence=0;
 if(mode=="focus"||mode=="focuschanged"){
  semantic::ObjectRecord object;object.id=foundation::ObjectId::fromUint64(950001);object.kind=semantic::ObjectKind::kSticky;object.kind_version=1;object.content=semantic::StickyContent{200,200};require(editor.enqueuePendingCreate({object},true),"focus create");
  if(mode=="focuschanged")require(editor.setSelectionMode(false)&&editor.selectTool(interaction::CanvasEditingRuntime::ToolMode::kBrush),"focus changed tool");
  editor.serviceCpuPendingErases();require(core.cpuPendingFacts().pending==0,"focus commit");const auto text=f.readTextEditor();require(text.phase==(mode=="focus"?runtime::TextPhase::kEditing:runtime::TextPhase::kClosed),"late pending creation focus stolen or missing");return 0;
 }

 auto control=[&](runtime::CanvasControlPayload p){runtime::CanvasControlRequest q{};q.clientId=72;q.requestId=++req;q.target=f.mountedCanvasTargets().front();q.payload=p;require(f.submitCanvasControl(q).state==runtime::ProductControlState::kQueued&&core.ownerPump(),"control");};
 runtime::CanvasControlPayload c{};c.kind=runtime::CanvasControlPayloadKind::kSelectTool;c.tool=runtime::CanvasToolKind::kEraser;control(c);c={};c.kind=runtime::CanvasControlPayloadKind::kEraserOptions;c.eraser.mode=runtime::OptionPatch<std::uint32_t>::set(2);c.eraser.diameterLogicalPx=runtime::OptionPatch<float>::set(32);control(c);
 auto pointer=[&](input::PointerPhase phase,float x,float y){input::PlatformPointerSample p{};p.source=71;p.pointer=1;p.sequence=++sequence;p.timestampNs=90000000000+sequence*8000000;p.x=x;p.y=y;p.pressure=.5;p.phase=phase;require(core.submit({{p}}),"input");};
 if(mode=="quota32"){
  using Access=ink_playground::InkPlaygroundHistoryTestAccess;
  for(unsigned n=1;n<=32;++n){
   pointer(input::PointerPhase::kDown,420+n,160);
   pointer(input::PointerPhase::kMove,420+n,230);
   pointer(input::PointerPhase::kUp,420+n,230);
   const auto id=Access::pendingDisplay(editor);
   require(core.cpuPendingFacts().pending==n && id.contributionCount==n, "truncated pending display");
   for(unsigned k=1;k<n;++k)
    require(id.contributions[k-1].session<id.contributions[k].session,"display order");
  }
  const auto all=Access::pendingDisplay(editor);
  input::PlatformPointerSample extra{};
  extra.source=71;extra.pointer=1;extra.sequence=++sequence;
  extra.timestampNs=90000000000+sequence*8000000;extra.x=450;extra.y=160;
  extra.phase=input::PointerPhase::kDown;
  require(!core.submit({{extra}}) && !core.platformKey(71,1) && core.cpuPendingFacts().reserved==32 &&
          Access::pendingDisplay(editor).matches(all),"overflow displaced an accepted contact");
  editor.failCpuPendingExecutor();
  for(unsigned i=0;i<64 && editor.cpuPendingStatus().pending;++i) editor.serviceCpuPendingErases();
  require(!editor.cpuPendingStatus().reserved && editor.cpuWorkerGrantBytes()==64U*1024U*1024U &&
          editor.releaseCpuWorkerGrant(1,workerFloor) && !editor.cpuWorkerGrantBytes(),"pending leases leaked");
  return 0;
 }
 if (mode == "mixedmaterialoverlap" || mode == "mixedmaterialpan") {
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  for (unsigned n = 0; n < 128 && !Access::presentedView(editor); ++n) frame();
  require(Access::presentedView(editor), "missing initial mixed board");
  const bool moved = mode == "mixedmaterialpan";
  if (moved) {
   require(editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan,1,0}),
           "initial mixed board pan");
   require(!Access::presentedView(editor), "pan should precede canonical replacement");
  }
  // More than 4096 broad-phase candidates, a single editable hit, and
  // another live contact. Never expose a partial operation or consume
  // that contact while servicing the previous erase.
  const auto generation = editor.semanticGeneration().value();
  const auto masks = [&](unsigned id) {
   const auto* object = editor.pendingObject(foundation::ObjectId::fromUint64(id));
   require(object != nullptr, "overlap lost an object");
   return object->erase_masks.size();
  };
  pointer(input::PointerPhase::kDown,420,195);
  pointer(input::PointerPhase::kMove,420,230);
  pointer(input::PointerPhase::kUp,420,230);
  pointer(input::PointerPhase::kDown,350,195);
  require(core.cpuPendingFacts().pending == 1 && core.platformKey(71,1), "missing overlapping eraser");
  for (unsigned turn = 0; turn < 1000 && core.cpuPendingFacts().pending; ++turn) {
   require(editor.semanticGeneration().value() == generation && !masks(970001), "premature mask publication");
   require(core.headlessOwnerPump(), "cannot service mixed erase");
   if (moved) require(!Access::hasLocalQuery(editor), "query spilled into a new view");
  }
  const auto facts = core.cpuPendingFacts();
  require(facts.committed == 1 && !facts.pending && !facts.failed && core.platformKey(71,1) &&
          editor.semanticGeneration().value() == generation + 1, "oversized erase did not commit once");
  const auto* masked = editor.pendingObject(foundation::ObjectId::fromUint64(970001));
  require(masks(970001) == 1 && !masks(970002) && !masks(980000) &&
          !masked->erase_masks.front().id.isZero(), "invalid oversized mixed targets");
  const auto id = masked->erase_masks.front().id;
  pointer(input::PointerPhase::kCancel,350,195);
  require(!core.platformKey(71,1) && !core.cpuPendingFacts().reserved &&
          editor.cpuWorkerGrantBytes() == 64U*1024U*1024U, "cancel retained grants");
  require(editor.undo() && !masks(970001), "cannot undo oversized erase");
  require(editor.redo() && masks(970001) == 1 &&
          editor.pendingObject(foundation::ObjectId::fromUint64(970001))->erase_masks.front().id == id,
          "redo changed the erase identity");
  return 0;
 }
 if (mode == "mixedmaterialbudget") {
  // Occupy every grant with small leases so the original on-owner erase can
  // still allocate its normal geometry. No timing or allocation mocks.
  std::vector<std::uint64_t> pressure;
  while (auto grant = editor.reserveCpuWorkerGrant(9, 1024)) pressure.push_back(grant);
  require(!pressure.empty(), "occupy worker grants");
  auto eraseAt = [&](float x) {
   pointer(input::PointerPhase::kDown,x,195);
   pointer(input::PointerPhase::kMove,x,230);
   pointer(input::PointerPhase::kUp,x,230);
  };
  eraseAt(420);
  const auto* round = editor.pendingObject(foundation::ObjectId::fromUint64(970001));
  require(round && round->erase_masks.size() == 1, "mixed board must still erase under Down grant pressure");
  require(editor.releaseCpuWorkerGrant(9,pressure.back()), "free just the contact grant");
  pressure.pop_back();
  eraseAt(350);
  require(core.cpuPendingFacts().pending == 1, "freeze erase before payload grant pressure");
  require(editor.setEraserOptions(2,64), "change radius after Up");
  editor.serviceCpuPendingErases();
  const auto* chalk = editor.pendingObject(foundation::ObjectId::fromUint64(970002));
  require(core.cpuPendingFacts().pending == 0 && chalk && chalk->erase_masks.size() == 1,
          "mixed board must still commit when the frozen payload cannot get a grant");
  require(std::get<semantic::SweptCircleMask>(chalk->erase_masks.back().geometry).segments.front().p0.radius == 16,
          "capacity fallback must retain the radius at contact");
  for (auto grant : pressure) require(editor.releaseCpuWorkerGrant(9,grant), "release pressure");
  require(editor.undo() && editor.undo() &&
          editor.pendingObject(foundation::ObjectId::fromUint64(970001))->erase_masks.empty(),
          "capacity fallback preserves gesture history");
  return 0;
 }
 if(mode=="overflow"){
  pointer(input::PointerPhase::kDown,420,160);for(unsigned i=1;i<8193;++i)pointer(input::PointerPhase::kMove,420,160);
  input::PlatformPointerSample over{};over.source=71;over.pointer=1;over.sequence=++sequence;over.timestampNs=90000000000+sequence*8000000;over.x=420;over.y=160;over.phase=input::PointerPhase::kMove;
  require(!core.submit({{over}}),"oversize silentlyaccepted");require(!core.platformKey(71,1)&&core.cpuPendingFacts().pending==0,"oversizepointerorintentleak");
  pointer(input::PointerPhase::kDown,420,160);pointer(input::PointerPhase::kCancel,420,160);require(editor.semanticGeneration().value()==0,"overflowprefixcommitted");require(editor.releaseCpuWorkerGrant(1,workerFloor)&&editor.cpuWorkerGrantBytes()==0,"overflowlease");require(core.close(),"overflowclose");return 0;
 }
 if(mode.starts_with("camera")||mode.starts_with("postcommit")){for(unsigned i=0;i<512;++i){frame();if(!core.canonicalPresentationDirty())break;require(i<511,"camera initialcanonical");}}
 pointer(input::PointerPhase::kDown,420,160);for(unsigned i=1;i<=length;++i)pointer(input::PointerPhase::kMove,float(420+7*std::sin(i*.17)),float(160+170.*i/length));
 if(mode=="activepaced"){
  // Active input no longer eagerly unions sixteen whole masks. Cancellation
  // must release the admitted trace and preserve the canonical generation.
  const auto activeJobs=core.cpuPendingFacts().jobs;
  for(unsigned round=0;round<18;++round){editor.serviceCpuPendingErases();require(core.takeCpuPendingRequest().empty(),"active input eagerly prepared full union");for(unsigned i=0;i<8;++i)pointer(input::PointerPhase::kMove,420+float(i),331+float(i));}
  pointer(input::PointerPhase::kCancel,0,0);editor.serviceCpuPendingErases();
  require(core.cpuPendingFacts().reserved==0&&core.cpuPendingFacts().jobs==activeJobs,"paced cancellation retained trace or eager job");return 0;
 }
 if(mode=="activecancel"){
  editor.serviceCpuPendingErases();require(core.takeCpuPendingRequest().empty(),"active eager full job");pointer(input::PointerPhase::kCancel,0,0);editor.serviceCpuPendingErases();require(core.cpuPendingFacts().reserved==0&&editor.semanticGeneration().value()==0,"cancel slot retained or canonical changed");require(editor.releaseCpuWorkerGrant(1,workerFloor)&&editor.cpuWorkerGrantBytes()==0,"cancel lease leaked");require(core.close(),"cancel close");return 0;
 }
 if(mode=="activeprefix"){
  for(unsigned n=0;n<32;++n){editor.serviceCpuPendingErases();auto request=core.takeCpuPendingRequest();if(!request.empty()){std::cout<<"actual_active_request_bytes="<<request.size()<<std::endl;return 0;}}
  require(false,"active confirmed Move never produced a Worker request before Up");
 }
 const auto before=ink_playground::InkPlaygroundHistoryTestAccess::work(editor);const auto generation=editor.semanticGeneration().value();const auto start=std::chrono::steady_clock::now();pointer(input::PointerPhase::kUp,999,999);const auto upMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
 require(editor.semanticGeneration().value()==generation&&core.cpuPendingFacts().pending==1&&!core.platformKey(71,1),"Up pending/contact independently retired");
 require(ink_playground::InkPlaygroundHistoryTestAccess::work(editor).maskHistory.queryUnionOps==before.maskHistory.queryUnionOps,"new query union inUp");
 require(!core.close()&&!editor.canUndo(),"pending close/Undo must Busy");
 if(mode.starts_with("postcommit")){
  // Same production input/real C++ Worker kernel and OperationEngine. Only the
  // existing navigation opportunity clock is advanced deterministically.
  const auto changedAt=std::chrono::steady_clock::now();
  require(mode=="postcommitpan"?editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan,70,-30}):editor.setViewportZoomAt(.7F,600,400),"postcommit camera input");
  const auto camera=editor.viewportGesture();const auto cameraGeneration=editor.cameraGeneration();unsigned requests=0;
  for(unsigned i=0;core.cpuPendingFacts().pending&&i<512;++i){
   editor.serviceCpuPendingErases();auto request=core.takeCpuPendingRequest();if(request.empty())continue;++requests;
   const auto value=render::internal::cpuDecodeRequest(request);require(bool(value),"postcommit actualrequest");render::internal::CpuExactPathJob kernel(value->geometry,value->prefixCount,value->prefixPath);while(!kernel.ready())require(kernel.advance(8,2000),"postcommit kernel");const auto n=kernel.path().writeToMemory(nullptr);std::vector<std::uint8_t> result(128+n);std::copy_n(request.begin(),128,result.begin());const auto word=[&](unsigned p,std::uint32_t v){for(unsigned i=0;i<4;++i)result[p+i]=v>>(i*8);};word(0,0x31525043);word(4,1);word(96,n);word(100,value->piece?3:2);if(!value->piece)for(unsigned k=104;k<128;++k)result[k]=0;kernel.path().writeToMemory(result.data()+128);require(core.queueCpuPendingCompletion(value->identity.words,result,true),"postcommit realcompletion");
  }
  require(requests>0&&!core.cpuPendingFacts().pending&&core.cpuPendingFacts().committed==1&&editor.semanticGeneration().value()==generation+1,"postcommit actualatomiccommit");
  require(editor.cameraGeneration()==cameraGeneration,"commit changed camera");
  bool presented=false;const bool navigationHeld=editor.serviceNavigationPresentation(changedAt+std::chrono::milliseconds(101),presented);
  json result{{"mode",mode},{"real_kernel_requests",requests},{"committed",1},{"camera_generation",cameraGeneration},{"generation",editor.semanticGeneration().value()},{"navigation_held_after_original_quiet",navigationHeld},{"navigation_presented",presented}};
  std::ofstream(argv[2])<<result.dump(2)<<'\n';std::cout<<result.dump()<<std::endl;
  require(!navigationHeld&&!presented,"NO_NEW_QUIET_WINDOW_AFTER_PENDING_COMMIT");
  const auto snapshot=editor.snapshotObjects();
  const auto decodePixels=[&]{std::vector<std::uint8_t> pixels(1431U*1010U*4U);require(editor.activeSurfaceProvider()->readbackRgba(pixels).code==render::BackendSubmissionCode::kAccepted,"postcommit pixels");return pixels;};
  const auto priorPixels=decodePixels();const auto beforePresents=editor.activeSurfaceProvider()->presentCount();
  runtime::RuntimeFrameOpportunity submitted;
  for(unsigned i=0;i<128;++i){require(core.serviceFrameOpportunity(false,submitted),"postcommit canonicalopportunity");if(submitted.canonicalWork)break;require(decodePixels()==priorPixels,"retrychangedlastsuccessfuldisplay");require(i<127,"postcommit canonicalnotcomplete");}
  require(submitted.canonicalWork&&editor.activeSurfaceProvider()->presentCount()>beforePresents,"postcommit completedproviderframe");
  require(ink_playground::InkPlaygroundHistoryTestAccess::displays(editor)>0,"commit prematurelyretireddisplay");
  auto wrong=*submitted.canonicalWork;wrong.frame.surfaceGeneration=render::SurfaceGeneration{wrong.frame.surfaceGeneration.value()+1};
  require(!core.receivePlatformPresented({wrong,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}),"foreignsurfacequalifieddisplay");
  const auto actual=decodePixels();
  const auto projected=projectRuntimeScene(snapshot,editor.semanticGeneration());
  render::FrameState f{render::ViewId{1},render::CameraState{{(715.5F-camera.translationX)/camera.scale,(505.F-camera.translationY)/camera.scale},camera.scale,0,render::CameraGeneration{cameraGeneration}},
      {-camera.translationX/camera.scale,-camera.translationY/camera.scale,(1431-camera.translationX)/camera.scale,(1010-camera.translationY)/camera.scale},
      {1431,1010,1431,1010,1,1},editor.semanticGeneration(),SceneRevision{editor.sceneRevision()},render::SurfaceGeneration{editor.surface().generation},render::MetricsGeneration{editor.surface().metricsGeneration},render::FrameId{1},{0,0,1431,1010}};
  render::ReferenceDrawList draw{f};draw.viewportClip={0,0,1431,1010};draw.worldToView={camera.scale,0,0,camera.scale,camera.translationX,camera.translationY};
  for(const auto& record:projected.records){auto command=render::DirectReferenceSource::presentationCommand(record);require(bool(command),"independentreferencecommand");draw.entries.push_back({record,true,std::move(command.value())});}
  render::FramePlan plan{f,std::move(draw),s.background,false,true};
  auto oracle=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1431,1010));require(render::internal::drawReferencePlanToSkCanvas(*oracle->getCanvas(),plan).code==render::BackendSubmissionCode::kAccepted,"independentfullreference");std::vector<std::uint8_t> expected(actual.size());require(oracle->readPixels(SkImageInfo::Make(1431,1010,kRGBA_8888_SkColorType,kPremul_SkAlphaType),expected.data(),1431*4,0,0),"oracle readback");
  std::size_t diff=0;unsigned maxDelta=0;for(std::size_t i=0;i<actual.size();++i){diff+=actual[i]!=expected[i];maxDelta=std::max(maxDelta,unsigned(std::abs(int(actual[i])-int(expected[i]))));}result["native_fullframe_diff_channels"]=diff;result["native_fullframe_max_delta"]=maxDelta;
  std::cerr<<"fullframe compare channels="<<diff<<" max="<<maxDelta<<std::endl;
  // Fractional device transforms may quantize only AA edge channels. Derive
  // the fixed one-device-pixel contour band from source geometry alone.
  auto edge=SkSurfaces::Raster(SkImageInfo::MakeA8(1431,1010));edge->getCanvas()->clear(SK_ColorTRANSPARENT);SkPaint boundary;boundary.setColor(SK_ColorWHITE);boundary.setAntiAlias(true);boundary.setStyle(SkPaint::kStroke_Style);boundary.setStrokeWidth(2);
  for(const auto& record:projected.records){const auto& c=std::get<semantic::CompactStrokeContent>(record.content.get()).stroke;const auto contour=ink::compileCompactContour(c.config,c.knots);const auto& t=record.transform;const float z=camera.scale;SkMatrix matrix;matrix.setAll(z*t.a,z*t.c,z*t.tx+camera.translationX,z*t.b,z*t.d,z*t.ty+camera.translationY,0,0,1);
   for(std::size_t i=0;i+1<contour.patches.size();++i)edge->getCanvas()->drawPath(render::internal::compactContourRibbon(std::span(contour.patches).subspan(i,2)).makeTransform(matrix),boundary);
   for(const auto cap:contour.caps){SkPathBuilder circle;circle.addCircle(cap.x,cap.y,cap.radius);edge->getCanvas()->drawPath(circle.detach().makeTransform(matrix),boundary);}
  }
  std::vector<std::uint8_t> edges(1431U*1010U);require(edge->readPixels(edge->imageInfo(),edges.data(),1431,0,0),"independentedge readback");
  std::size_t outside=0;for(std::size_t i=0;i<actual.size();++i)outside+=actual[i]!=expected[i]&&!edges[i/4];result["nonedge_changed_channels"]=outside;
  require(!outside,"postcommit finalpixels differ independentDirect outside source contour AA");
  require(core.receivePlatformPresented({*submitted.canonicalWork,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}),"qualifiedcurrentcanonicalfeedback");
  require(ink_playground::InkPlaygroundHistoryTestAccess::displays(editor)==0,"matchingvisible didnotretiredisplay");
  require(editor.snapshotObjects()==snapshot,"presentationchangedcanonical");
  // New input must restart the existing100ms quiet period; same-camera
  // no-op zoom must not reset it and foreign/inactive work cannot qualify.
  require(editor.setViewportZoomAt(.8F,600,400),"postcommit freshaction");const auto fresh=ink_playground::InkPlaygroundHistoryTestAccess::cameraChangedAt(editor);
  require(editor.setViewportZoomAt(.8F,0,0)&&ink_playground::InkPlaygroundHistoryTestAccess::cameraChangedAt(editor)==fresh,"no-op reset quiet time");
  require(editor.serviceNavigationPresentation(fresh+std::chrono::milliseconds(99),presented),"freshcamera releasedbeforeoriginalquiet");
  require(!editor.serviceNavigationPresentation(fresh+std::chrono::milliseconds(100),presented),"freshcamera stayedpastquiet");
  require(editor.cameraGeneration()!=cameraGeneration,"freshcamera generation");std::ofstream(argv[2])<<result.dump(2)<<'\n';return 0;
 }
 if(mode.starts_with("progress")){
  using P=interaction::CpuPendingEraseState::Phase;auto head=[&]{return ink_playground::InkPlaygroundHistoryTestAccess::head(editor);};
  unsigned stages=0,requests=0;bool reached=false;
  for(;stages<4096;++stages){
   auto* h=head();if(h&&h->phase==P::CommitPreparing){reached=true;break;}
   ink_playground::InkPlaygroundHistoryTestAccess::step(editor);
   auto request=core.takeCpuPendingRequest();if(request.empty())continue;
   if(mode=="progresswait"){
    const auto before=core.cpuPendingFacts();for(unsigned i=0;i<4;++i){const auto old=head()->preparationProgress();const auto count=core.cpuPendingFacts().opportunities;editor.serviceCpuPendingErases();require(core.cpuPendingFacts().opportunities==count+1&&head()->preparationProgress()==old&&head()->phase==P::Waiting&&!head()->completion,"Worker wait busyloop or fake progress");}
    require(core.cpuPendingFacts().jobs==before.jobs&&editor.semanticGeneration().value()==generation,"Worker wait changed jobs/canonical");std::ofstream(argv[2])<<json{{"mode",mode},{"actual_request",request.size()},{"turns",4},{"steps_per_turn",1},{"canonical_unchanged",true}}.dump(2)<<'\n';return 0;
   }
   if(mode=="progressunavailable"){
    require(core.loseSurface(),"progress surface loss");const auto old=head()->preparationProgress();const auto count=core.cpuPendingFacts().opportunities;editor.serviceCpuPendingErases();require(head()->preparationProgress()==old&&core.cpuPendingFacts().opportunities==count&&editor.semanticGeneration().value()==generation,"unavailable owner spinned/published");std::ofstream(argv[2])<<json{{"mode",mode},{"no_preparation_steps",true},{"canonical_unchanged",true}}.dump(2)<<'\n';return 0;
   }
   ++requests;const auto decoded=render::internal::cpuDecodeRequest(request);require(bool(decoded),"progress actualrequest");render::internal::CpuExactPathJob kernel(decoded->geometry,decoded->prefixCount,decoded->prefixPath);while(!kernel.ready())require(kernel.advance(8,2000),"progress actualkernel");const auto size=kernel.path().writeToMemory(nullptr);std::vector<std::uint8_t> result(128+size);std::copy_n(request.begin(),128,result.begin());const auto word=[&](unsigned p,std::uint32_t v){for(unsigned i=0;i<4;++i)result[p+i]=v>>(i*8);};word(0,0x31525043);word(4,1);word(96,size);word(100,decoded->piece?3:2);if(!decoded->piece)for(unsigned k=104;k<128;++k)result[k]=0;kernel.path().writeToMemory(result.data()+128);require(core.queueCpuPendingCompletion(decoded->identity.words,result,true),"progress completion");
  }
  std::cerr<<"progressreached="<<reached<<" requests="<<requests<<" proofs="<<(head()?head()->proofs.size():0)<<" phase="<<(head()?int(head()->phase):-1)<<" stages="<<stages<<" error="<<core.cpuPendingFacts().error<<std::endl;
  require(reached&&requests>0&&head()->proofs.size()==3,"progress actual3targetcommitprecondition");
  if(mode=="progressstamp"||mode=="progresshistory"||mode=="progresspublication")while(!head()->preparedErase->ready())ink_playground::InkPlaygroundHistoryTestAccess::step(editor);
  if(mode=="progressstamp"){
   // A real partially consumed stamp cursor must continue without a new frame.
   while(head()->sceneStamp.target==0)ink_playground::InkPlaygroundHistoryTestAccess::step(editor);
   require(head()->sceneStamp.target<3,"stamp precondition");
  }
  if(mode=="progresshistory"||mode=="progresspublication")while(head()->sceneStamp.target<3)ink_playground::InkPlaygroundHistoryTestAccess::step(editor);
  if(mode=="progresspublication")ink_playground::InkPlaygroundHistoryTestAccess::step(editor);
  const auto beforeTargets=head()->sceneStamp.target;const auto beforeReady=head()->preparedErase->ready();const auto committed=core.cpuPendingFacts().committed;
  if(mode=="progressbudget"){
   const auto prior=head()->preparationProgress();ink_playground::InkPlaygroundHistoryTestAccess::step(editor,std::chrono::steady_clock::now()-std::chrono::microseconds(8000));require(head()->preparationProgress()==prior&&!head()->preparedErase->ready()&&editor.semanticGeneration().value()==generation,"expired turn published");
  }else{
   const auto at=std::chrono::steady_clock::now();editor.serviceCpuPendingErases();const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-at).count();
   auto* after=head();const bool complete=core.cpuPendingFacts().committed==committed+1;
   const bool useful=complete||(after&&(after->preparedErase->ready()!=beforeReady||after->sceneStamp.target>beforeTargets+1));
   json r{{"mode",mode},{"actual_requests",requests},{"prior_stages",stages},{"owner_ns",ns},{"ready_before",beforeReady},{"stamp_before",beforeTargets},{"complete",complete},{"useful_multiple_internal_stages",useful},{"pending",core.cpuPendingFacts().pending}};std::ofstream(argv[2])<<r.dump(2)<<'\n';std::cout<<r.dump()<<std::endl;
   require(useful,"INTERNAL_PREPARATION_PROGRESS_FORCED_TO_NEXT_OWNER_TURN");
  }
  return 0;
 }
 if(mode=="ienreuse"){
  // Real admitted/frozen Intent; repeated camera-only reference adaptation.
  render::ReferenceDrawList list;for(const auto& object:s.objects){auto record=editor.pendingSceneRecord(object.id);auto command=render::DirectReferenceSource::presentationCommand(*record);require(bool(command),"reuse command");list.entries.push_back({*record,true,std::move(command.value())});}
  require(ink_playground::InkPlaygroundHistoryTestAccess::feedback(editor,list),"reuse first feedback");const auto first=ink_playground::InkPlaygroundHistoryTestAccess::reuse(editor);require(first.first>0,"nonvacuous frozen build");const auto expected=list.entries;
  for(unsigned n=0;n<8;++n){auto next=list;for(auto& entry:next.entries){entry.presentationEraseActive=false;entry.presentationEraseMasks.clear();}require(editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan,1,0}),"reuse camera");require(ink_playground::InkPlaygroundHistoryTestAccess::feedback(editor,next),"reuse repeated feedback");require(next.entries==expected,"frozen mask value/order changed");}
  const auto last=ink_playground::InkPlaygroundHistoryTestAccess::reuse(editor);require(last.first==first.first&&last.second>first.second,"FROZEN_TRACE_RECONVERTED_ON_CAMERA_ONLY");
  // A second erase must share the complete ordered prefix, including
  // while it is still live. Make equivalent sources explicit in this fixture.
  const auto checkPair=[&](std::size_t brushCount=0){
   auto pair=list;
   const auto source=std::find_if(expected.begin(),expected.end(),[](const auto& e){
    return e.presentationEraseMasks.size()==1;
   });
   require(source!=expected.end(),"missing preview source");
   pair.entries.clear();
   pair.entries.push_back(*source);
   auto& entry=pair.entries.front();
   entry.presentationEraseActive=false;
   entry.presentationEraseMasks.clear();
   auto duplicate=entry;
   pair.entries.push_back(std::move(duplicate));
   require(ink_playground::InkPlaygroundHistoryTestAccess::feedback(editor,pair),"two-contact feedback");
   require(pair.entries.size()==2U+brushCount,"pending brush missing or duplicated");
   const auto& a=pair.entries[0].presentationEraseMasks;
   const auto& b=pair.entries[1].presentationEraseMasks;
   require(a.size()==2 && a.identity()==b.identity(),"repeated per-object ordered mask copy");
   require(a.front()==source->presentationEraseMasks.front(),"earlier erase changed");
   for(std::size_t i=2;i<pair.entries.size();++i) {
    const auto& tail=pair.entries[i];
    require(tail.record.objectId!=source->record.objectId && tail.presentationEraseMasks.empty(),
            "older erase incorrectly applied to the trailing brush");
    for(std::size_t j=2;j<i;++j)
     require(tail.record.objectId!=pair.entries[j].record.objectId,"duplicate trailing stroke");
   }
  };
  pointer(input::PointerPhase::kDown,450,160);
  checkPair();
  pointer(input::PointerPhase::kUp,450,330);
  checkPair();
  c={};c.kind=runtime::CanvasControlPayloadKind::kSelectTool;c.tool=runtime::CanvasToolKind::kInk;control(c);
  pointer(input::PointerPhase::kDown,400,220);
  pointer(input::PointerPhase::kMove,450,220);
  pointer(input::PointerPhase::kUp,500,220);
  require(core.cpuPendingFacts().pending==3 && editor.semanticGeneration().value()==generation,
          "continuation overtook the two frozen erases");
  checkPair(1);
  for(int i=2;i<=4;++i) {
   const auto y=(i%2 ? 220 : 50)+10*i;
   pointer(input::PointerPhase::kDown,400,y);
   pointer(input::PointerPhase::kMove,450,y);
   pointer(input::PointerPhase::kUp,500,y);
   require(core.cpuPendingFacts().pending==2U+i && editor.semanticGeneration().value()==generation,
           "a trailing stroke was lost or passed a sealed erase");
   checkPair(i);
  }
  std::ofstream(argv[2])<<json{{"builds",last.first},{"hits",last.second},{"camera_changes",8},{"exact_values",true}}.dump(2)<<'\n';return 0;
 }
 if(mode.starts_with("camera")){
  // Hold the actual encoded kernel job, never synthesize a pending flag. The
  // existing Composition must keep rendering transient feedback while waiting.
  std::vector<std::uint8_t> held;
  for(unsigned i=0;i<512;++i){frame();if(held.empty())held=core.takeCpuPendingRequest();if(!held.empty()&&!editor.transientOverlayDirty())break;require(i<511,"camera waitingclean");}
  require(!held.empty()&&core.cpuPendingFacts().state=="WaitingWorker"&&core.cpuPendingFacts().pending==1,"camera actual Worker wait");
  const auto read=[&]{std::vector<std::uint8_t> result(1431U*1010U*4U);require(editor.activeSurfaceProvider()->readbackRgba(result).code==render::BackendSubmissionCode::kAccepted,"camera readback");return result;};
  const auto old=read();const auto oldCamera=editor.viewportGesture();const auto oldCameraGeneration=editor.cameraGeneration();
  const auto previewRevision=editor.previewDisplayRevision();
  require(editor.setViewportZoomAt(oldCamera.scale,400,300)&&editor.cameraGeneration()==oldCameraGeneration&&!editor.transientOverlayDirty()&&editor.previewDisplayRevision()==previewRevision,"camera no-op invalidateddisplay");
  require(!editor.setViewportZoomAt(NAN,400,300)&&!editor.fitViewportToContent(foundation::WorldRect{0,0,NAN,5})&&editor.cameraGeneration()==oldCameraGeneration&&!editor.transientOverlayDirty(),"invalid camera damaged state");
  if(mode=="camerapantool"){
   require(editor.setPanTool(true),"camera pantool select");pointer(input::PointerPhase::kDown,700,500);const auto rev=editor.previewDisplayRevision();pointer(input::PointerPhase::kMove,770,530);require(editor.previewDisplayRevision()==rev+1,"one paninput invalidated samecamera twice");pointer(input::PointerPhase::kUp,770,530);
  }else if(mode=="camerafit")require(editor.fitViewportToContent(foundation::WorldRect{0,0,2800,1600}),"camera fit");
  else if(mode=="camerapan")require(editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan,70,-30}),"camera pan");
  else if(mode=="cameratouch"||mode=="cameraselectiontouch"){
   if(mode=="cameraselectiontouch")require(editor.setSelectionMode(true),"camera selectwhilepending");
   const auto touch=[&](unsigned id,input::PointerPhase phase,float x,float y){input::PlatformPointerSample p{};p.source=71;p.pointer=id;p.sequence=++sequence;p.timestampNs=90000000000+sequence*8000000;p.x=x;p.y=y;p.pressure=.5;p.phase=phase;p.capabilities.tool=input::PointerTool::kFinger;require(core.submit({{p}}),"camera touchinput");};
   touch(2,input::PointerPhase::kDown,500,400);touch(3,input::PointerPhase::kDown,700,400);
   for(unsigned i=0;i<64&&editor.transientOverlayDirty();++i)frame();
   touch(3,input::PointerPhase::kMove,850,450);
  }else require(editor.setViewportZoomAt(mode=="camerazoomin"?1.5F:.7F,700,500),"camera zoom");
  require(editor.cameraGeneration()!=oldCameraGeneration,"camera unchanged fixture");
  const bool dirtyAtChange=editor.transientOverlayDirty();
  for(unsigned i=0;i<256;++i){frame();if(!editor.transientOverlayDirty())break;require(i<255,"camera transientconverge");}
  const auto actual=read();
  // Existing pan admission increments its generation even for zero delta.
  // This is an independent redraw control at the exact same transform.
  require(editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan,0,0}),"camera panoracle");
  for(unsigned i=0;i<256;++i){frame();if(!editor.transientOverlayDirty())break;require(i<255,"camera oracleconverge");}
  const auto expected=read();std::size_t changed=0,mismatch=0;for(std::size_t i=0;i<actual.size();++i){changed+=expected[i]!=old[i];mismatch+=actual[i]!=expected[i];}
  json result{{"mode",mode},{"pending",core.cpuPendingFacts().pending},{"state",core.cpuPendingFacts().state},{"dirty_at_camera",dirtyAtChange},{"camera",editor.cameraGeneration()},{"canonical_generation",editor.semanticGeneration().value()},{"changed_channels",changed},{"mismatched_channels",mismatch},{"held_actual_request_bytes",held.size()}};std::ofstream(argv[2])<<result.dump(2)<<'\n';std::cout<<result.dump()<<std::endl;
  require(editor.semanticGeneration().value()==generation&&core.cpuPendingFacts().pending==1,"camera prematurelycommitted");require(changed>0,"camera oracle unchanged");require(actual==expected,"PENDING_CAMERA_FRAME_STALE_UNTIL_ZERO_PAN");require(dirtyAtChange,"camera forgot transientinvalidation");return 0;
 }
 const auto unchanged=editor.semanticGeneration().value();
 semantic::Operation forbidden{semantic::OperationId{foundation::ObjectId::fromUint64(880001)},s.document_id,1,1,semantic::SetDocumentBackgroundOp{foundation::DocumentBackground{}}};
 require(editor.applyExternalOperation(forbidden,semantic::ApplySource::kRemoteSync).disposition!=semantic::ApplyDisposition::kApplied&&editor.semanticGeneration().value()==unchanged,"remote overtookpending");

 foundation::ObjectId mixedId{};
 if(mode=="mixedred"||mode=="mixedcommit"||mode=="mixedframe"||mode=="mixedsticky"||mode=="mixedtable"||mode=="historybarrier"||mode=="failedcreate"||mode=="dependencychain"||mode=="failuremixed"||mode=="activebasis"){
  require(editor.selectCreationPreset(mode=="mixedsticky"?interaction::CreationPreset::kSticky:mode=="mixedtable"?interaction::CreationPreset::kTable:interaction::CreationPreset::kRectangle),"select creation tool");
  pointer(input::PointerPhase::kDown,800,500);pointer(input::PointerPhase::kUp,800,500);
  require(editor.semanticGeneration().value()==generation,"create overtook pending erase");
  require(editor.selectionSummary().count==0,"pending create falsely canonical selected");
  const auto pending=editor.pendingLocalValue();std::cerr<<"intents="<<pending.intents.size()<<" selected="<<pending.selected.size()<<" mode="<<editor.selectionMode()<<std::endl;require(pending.intents.size()==2&&pending.selected.size()==1,"pending HUD identity missing");const auto id=pending.selected.front();
  pointer(input::PointerPhase::kDown,1300,900);pointer(input::PointerPhase::kUp,1300,900);require(editor.selectedObjectCount()==0,"empty click retained pending selection");
  pointer(input::PointerPhase::kDown,850,540);pointer(input::PointerPhase::kUp,850,540);require(editor.pendingLocalValue().selected.size()==1&&editor.pendingLocalValue().selected.front()==id,"pending created object cannot reselect");
  pointer(input::PointerPhase::kDown,850,540);pointer(input::PointerPhase::kMove,920,580);
  const auto moving=editor.pendingLocalValue();require(moving.bounds&&(*moving.bounds)[0]>850&&moving.intents.back().token[2]!=0,"active pending bounds/token stale");
  if(mode!="activebasis")pointer(input::PointerPhase::kUp,920,580);
  require(editor.semanticGeneration().value()==generation&&editor.pendingLocalValue().intents.size()==3,"pending created drag unavailable");
  std::cout<<"pending creation and drag accepted without canonical apply"<<std::endl;if(mode=="mixedred")return 0;mixedId=id;
 }
 if(mode=="rejectcleanup"){
  const auto beforeSlots=core.cpuPendingFacts().reserved;semantic::ObjectRecord invalid;invalid.id=foundation::ObjectId::fromUint64(999001);invalid.kind=semantic::ObjectKind::kShape;invalid.kind_version=1;invalid.content=semantic::ShapeContent{1,NAN,80};
  require(!editor.enqueuePendingCreate({invalid})&&core.cpuPendingFacts().reserved==beforeSlots,"rejected creation leaked admission slot");return 0;
 }
 if(mode=="quota8"){
  for(unsigned i=0;i<7;++i){semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(910000+i);shape.kind=semantic::ObjectKind::kShape;shape.kind_version=1;shape.content=semantic::ShapeContent{1,120,80};shape.placement.order_key=semantic::OrderKey{{128}};require(editor.enqueuePendingCreate({shape}),"within8slots rejected");}
  const auto selected=editor.selectedPrimaryObject();semantic::ObjectRecord shape;shape.id=foundation::ObjectId::fromUint64(920000);shape.kind=semantic::ObjectKind::kShape;shape.kind_version=1;shape.content=semantic::ShapeContent{1,120,80};shape.placement.order_key=semantic::OrderKey{{128}};require(!editor.enqueuePendingCreate({shape})&&editor.selectedPrimaryObject()==selected&&core.cpuPendingFacts().reserved==8,"overflow lost accepted/selection");return 0;
 }
 if(mode=="timeline"){
  const auto stroke=std::find_if(s.objects.begin(),s.objects.end(),[](const auto& object){return std::holds_alternative<semantic::CompactStrokeContent>(object.content);});require(stroke!=s.objects.end(),"stroke");mixedId=stroke->id;
  require(editor.setSelectionMode(true),"timeline select tool");const auto prior=editor.pendingSceneRecord(mixedId);require(bool(prior),"timeline initial pose");auto next=prior->transform;next.tx+=60;next.ty+=30;require(editor.enqueuePendingTransform({{{mixedId,next}}}),"timeline B");
  require(editor.setSelectionMode(false)&&editor.selectTool(interaction::CanvasEditingRuntime::ToolMode::kPartialEraser),"timeline eraser");pointer(input::PointerPhase::kDown,480,210);pointer(input::PointerPhase::kMove,480,260);pointer(input::PointerPhase::kUp,999,999);
  render::ReferenceDrawList list;render::ReferenceTraversalEntry entry;entry.record=*prior;entry.command=render::CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};list.entries.push_back(entry);require(ink_playground::InkPlaygroundHistoryTestAccess::feedback(editor,list),"timeline actual feedback");const auto& shown=list.entries.front();std::cerr<<"timeline masks="<<shown.presentationEraseMasks.size()<<" pose="<<shown.record.transform.tx<<","<<shown.record.transform.ty<<" expected="<<next.tx<<","<<next.ty<<" pending="<<core.cpuPendingFacts().pending<<" count="<<list.entries.size()<<std::endl;require(shown.record.transform==next&&shown.presentationEraseMasks.size()==2,"timeline pose/mask count");std::vector<foundation::WorldPoint> trace{{420,160}};for(unsigned i=1;i<=length;++i)trace.push_back({float(420+7*std::sin(i*.17)),float(160+170.*i/length)});const auto a=interaction::partialEraseGeometry(trace,prior->transform,16);require(a&&shown.presentationEraseMasks[0].geometry==*a,"A mask became pinned world instead of local");return 0;
 }
 if(mode=="mixedimage"){
  const auto file=std::string(AXIOM_SOURCE_ROOT)+"/.aegis/results/G5-object-interaction-r2-image-move-diagnostic/image-2_3mb.png";std::ifstream imageFile(file,std::ios::binary);runtime::ImageImportRequest image;image.bytes={std::istreambuf_iterator<char>(imageFile),{}};image.mimeType="image/png";image.width=120;image.height=80;image.transform.tx=800;image.transform.ty=500;
  const auto receipt=f.importImage(image);require(receipt.state==runtime::ImageCommandState::kPending,"image queue failed");mixedId=receipt.objectId;require(editor.semanticGeneration().value()==generation&&!f.readSelectedImage().available,"image falsely canonical");
  frame();std::vector<std::uint8_t> beforeImage(1431U*1010U*4U);require(editor.activeSurfaceProvider()->readbackRgba(beforeImage).code==render::BackendSubmissionCode::kAccepted,"pending image readback");
  bool visibleImage=false;for(unsigned yy=510;yy<570;++yy)for(unsigned xx=810;xx<910;++xx){const auto at=(yy*1431+xx)*4;if(beforeImage[at]<240||beforeImage[at+1]<240||beforeImage[at+2]<240)visibleImage=true;}require(visibleImage,"pending imported image did not produce pixels");
  pointer(input::PointerPhase::kDown,850,540);pointer(input::PointerPhase::kMove,920,580);pointer(input::PointerPhase::kUp,920,580);require(editor.pendingLocalValue().intents.size()==3,"pendingimage drag");
 }
 if(mode=="failedcreate"||mode=="dependencychain"){
  auto invalid=*editor.pendingObject(mixedId);invalid.id=foundation::ObjectId::fromUint64(900001);std::get<semantic::ShapeContent>(invalid.content).width=-1;
  require(editor.enqueuePendingCreate({invalid}),"failedcreate admission");require(editor.enqueuePendingTransform({{{invalid.id,{1,0,0,1,70,70}}}}),"dependent transform admission");
  if(mode=="dependencychain"){const auto dependent=editor.lastPendingLocalSerial();auto child=invalid;child.id=foundation::ObjectId::fromUint64(900003);std::get<semantic::ShapeContent>(child.content).width=120;require(editor.enqueuePendingCreate({child}),"second level dependency admission");ink_playground::InkPlaygroundHistoryTestAccess::dependency(editor,editor.lastPendingLocalSerial(),dependent);}
  auto unrelated=invalid;unrelated.id=foundation::ObjectId::fromUint64(900002);std::get<semantic::ShapeContent>(unrelated.content).width=120;require(editor.enqueuePendingCreate({unrelated}),"independent suffix admission");
 }
 if(mode=="mixedbrush"){
  c={};c.kind=runtime::CanvasControlPayloadKind::kSelectTool;c.tool=runtime::CanvasToolKind::kInk;control(c);pointer(input::PointerPhase::kDown,800,500);
  if (oversizedBrush) for (int i=0; i<96; ++i) pointer(input::PointerPhase::kMove,800+i,500+(i%7)*8);
  pointer(input::PointerPhase::kMove,900,550);pointer(input::PointerPhase::kUp,950,580);require(core.cpuPendingFacts().pending==2&&editor.semanticGeneration().value()==generation,"Brush overtook A");
  brushPublication.provisional = ink_playground::InkPlaygroundHistoryTestAccess::provisionalBrushId(editor, oversizedBrush);
 }
 if(mode=="historybarrier"){
  c={};c.kind=runtime::CanvasControlPayloadKind::kUndo;control(c);require(editor.pendingHistoryBarrier(),"History barrier missing");
  c={};c.kind=runtime::CanvasControlPayloadKind::kPanBy;c.x=2;c.y=3;control(c);
 }
 if(mode=="radius")require(editor.setEraserOptions(2,64),"change toolafterfrozenA");
 if(mode=="guards"){
  runtime::TableRequest t{};t.rows=1;t.columns=1;t.generation=generation;t.x=10;t.y=10;
  require(!ink_playground::InkPlaygroundHistoryTestAccess::table(editor,t)&&editor.semanticGeneration().value()==generation,"pendingtableovertake");
  require(!editor.setDocumentBackground(foundation::DocumentBackground{})&&editor.semanticGeneration().value()==generation,"pendingbackgroundovertake");
 }
 if(mode!="mixedcommit"&&mode!="mixedframe"&&mode!="mixedsticky"&&mode!="mixedtable"&&mode!="mixedbrush"&&mode!="historybarrier"&&mode!="mixedimage"&&mode!="failedcreate"&&mode!="dependencychain"&&mode!="failuremixed"&&mode!="activebasis"){pointer(input::PointerPhase::kDown,mode=="noop"?430:350,mode=="noop"?240:210);pointer(input::PointerPhase::kMove,mode=="noop"?435:360,mode=="noop"?250:230);pointer(input::PointerPhase::kUp,900,900);
 require(core.cpuPendingFacts().pending==2&&editor.semanticGeneration().value()==generation,"B cannot overtakeA");}
 if(mode=="sourcecancel"){
  pointer(input::PointerPhase::kDown,10,10);pointer(input::PointerPhase::kMove,11,11);
  ++sequence;require(core.unregisterSource(71,sequence,90000000000+sequence*8000000),"sourcecancel");
  require(core.cpuPendingFacts().pending==2,"sourcelostdiscardedsealedUp");
 }
 std::vector<std::uint64_t> pressure;
 if(mode=="metadatapressure"){const auto desired=511U*1024U*1024U;while(editor.cpuWorkerGrantBytes()<desired){const auto bytes=std::min<std::size_t>(80U*1024U*1024U,desired-editor.cpuWorkerGrantBytes());const auto grant=editor.reserveCpuWorkerGrant(9,bytes);require(grant,"native deterministic quota pressure");pressure.push_back(grant);}}
 bool issuedBetweenFrames=false;
 json jobs=json::array();unsigned opportunities=0;bool postFault=false;bool faulted=false,contextTested=false,rebound=false;
 while(core.cpuPendingFacts().pending&&opportunities++<1024){
  if(mode=="postpublishfault")postFault=faultSink.armed;
  if(mode=="frame"||mode=="edgeframe"||mode=="mixedframe"||mode=="mixedimage")frame();else editor.serviceCpuPendingErases();
  if(mode=="fatal"&&faulted&&!rebound&&core.cpuPendingFacts().state!="WaitingWorker"){
   editor.suspendCpuPendingExecutor();const auto issued=core.cpuPendingFacts().jobs;for(unsigned i=0;i<4;++i)editor.serviceCpuPendingErases();require(core.cpuPendingFacts().jobs==issued,"suspendedissuedoldexecutorjob");
   require(core.bindCpuPendingExecutor(2),"rebindnextreadyexecutor");rebound=true;
  }
  if(mode=="metadatapressure"&&opportunities==1){require(core.cpuPendingFacts().failed==0,"accepted short erase lost to worst-case4096 metadata reservation");for(auto grant:pressure)require(editor.releaseCpuWorkerGrant(9,grant),"release native pressure");pressure.clear();}
  auto request=core.takeCpuPendingRequest();if(request.empty())continue;
  auto value=render::internal::cpuDecodeRequest(request);require(bool(value),"ownerencoded exactrequest");
  if((mode=="failure"||mode=="fatal"||mode=="failuremixed")&&!faulted){faulted=true;auto wrong=value->identity.words;++wrong[4];require(!core.queueCpuPendingCompletion(wrong,{},false),"foreignfailedbasis accepted");require(core.queueCpuPendingCompletion(value->identity.words,{},false),"failedterminal");jobs.push_back(value->identity.words);continue;}
render::internal::CpuExactPathJob job(value->geometry,value->prefixCount,value->prefixPath);while(!job.ready())require(job.advance(8,2000),"kernel bounded progress");
  const auto n=job.path().writeToMemory(nullptr);std::vector<std::uint8_t> result(128+n);std::copy_n(request.begin(),128,result.begin());
  const auto word=[&](unsigned p,std::uint32_t v){for(unsigned i=0;i<4;++i)result[p+i]=v>>(i*8);};word(0,0x31525043);word(4,1);word(96,n);word(100,value->piece?3:2);if(!value->piece)for(unsigned k=104;k<128;++k)result[k]=0;job.path().writeToMemory(result.data()+128);
  const auto continuationUs=mode=="continuation"?2000U:0U;
  const auto beforeCompletion=editor.semanticGeneration();
  auto wrong=value->identity.words;++wrong[1];require(!core.queueCpuPendingCompletion(wrong,result,true,continuationUs),"foreignbasis accepted");
  if(mode=="context"&&!contextTested){contextTested=true;const auto gen=editor.semanticGeneration();require(core.loseSurface(),"contextlost");require(core.queueCpuPendingCompletion(value->identity.words,result,true),"holdresultwhilelost");editor.serviceCpuPendingErases();require(editor.semanticGeneration()==gen&&core.cpuPendingFacts().pending==2,"lost intent mutatedorvanished");require(core.rebindSurface({1431,1010,1431,1010,1,1}),"rebind");}
  else require(core.queueCpuPendingCompletion(value->identity.words,result,true,continuationUs),"matchingcompletion");
  require(!core.queueCpuPendingCompletion(value->identity.words,result,true,continuationUs),"duplicatecompletion");
  if(continuationUs){
   require(editor.semanticGeneration()==beforeCompletion,"Worker callback published a canonical change");
   issuedBetweenFrames|=core.cpuPendingStatus().requestReady;
  }
  jobs.push_back(value->identity.words);
 }
 if(mode=="frame"||mode=="edgeframe"||mode=="mixedframe"||mode=="mixedimage")for(unsigned n=0;n<4096&&core.canonicalPresentationDirty();++n)frame();
 if(mode=="continuation")require(issuedBetweenFrames,"Worker completion never issued another piece before the frame pump");
 if(mode=="activebasis"){
  require(editor.selectionTransformActive(),"A mask commit cancelled active transform");pointer(input::PointerPhase::kMove,930,590);pointer(input::PointerPhase::kUp,930,590);editor.serviceCpuPendingErases();require(core.cpuPendingFacts().pending==0&&editor.pendingObject(mixedId)->transform.tx==880,"active transform did not rebase after generation");return 0;
 }
 if(mode=="postpublishfault"){require(faultSink.armed&&cpuFaultGeneration>generation&&cpuFaultGeneration!=UINT64_MAX,"postpublish fault not exercised after atomic mutation");require(ink_playground::InkPlaygroundHistoryTestAccess::full(editor).hasValue(),"postpublish recovery failed");cpuFaultRuntime=nullptr;editor.setLocalOperationSink(faultSink.inner);}
 const auto facts=core.cpuPendingFacts();json result{{"Up_ms",upMs},{"pending",facts.pending},{"committed",facts.committed},{"failed",facts.failed},{"noops",facts.noops},{"error",facts.error},{"jobs",jobs},{"opportunities",opportunities},{"generation",editor.semanticGeneration().value()},{"geometry_reuses",facts.geometryReuse},{"max_owner_ns",facts.maxOwnerNs},{"max_exact_ns",facts.maxExactNs},{"newquery_unions_main",ink_playground::InkPlaygroundHistoryTestAccess::work(editor).maskHistory.queryUnionOps-before.maskHistory.queryUnionOps}};
 std::ofstream(argv[2])<<result.dump(2)<<'\n';std::cout<<result.dump()<<std::endl;
 if(mode=="failuremixed"){require(!facts.pending&&facts.failed==1&&facts.committed==2&&editor.pendingObject(mixedId)&&editor.pendingObject(mixedId)->transform.tx==870,"failed A lost unrelated create/drag");return 0;}
 if(mode=="dependencychain"){require(!facts.pending&&facts.failed==3&&!editor.pendingObject(foundation::ObjectId::fromUint64(900003)),"transitive dependency survived failed predecessor");return 0;}
 if(mode=="failedcreate"){require(!facts.pending&&facts.failed==2&&facts.committed==4&&editor.pendingObject(foundation::ObjectId::fromUint64(900002)),"failed create lost unrelated suffix or dependent remained");return 0;}
 if (mode == "radius") {
  // Exact decisions can request pieces of earlier masks too. Check the
  // two actual OperationEngine results after both gestures have committed.
  bool first = false, second = false;
  for (const auto& beforeStroke : s.objects) {
   const auto* after = editor.pendingObject(beforeStroke.id);
   require(after != nullptr, "erase must preserve the object");
   for (const auto& mask : after->erase_masks) {
    if (std::any_of(beforeStroke.erase_masks.begin(),beforeStroke.erase_masks.end(),
                    [&](const auto& old) { return old.id == mask.id; })) continue;
    const auto& sweep = std::get<semantic::SweptCircleMask>(mask.geometry);
    const bool firstGesture = sweep.segments.size() == length;
    require(firstGesture || sweep.segments.size() == 1, "unexpected new erase trajectory");
    const double radius = (firstGesture ? 16.0 : 32.0) / std::hypot(after->transform.a,after->transform.b);
    for (const auto& segment : sweep.segments)
     require(segment.p0.radius == radius && segment.p1.radius == radius, "captured radius changed");
    if (firstGesture) first = true;
    else second = true;
   }
  }
  require(first && second, "both captured radii were applied");
 }
 if (mode.starts_with("mixedmaterial")) {
  const auto maskCount = [&](unsigned id) {
   const auto* object = editor.pendingObject(foundation::ObjectId::fromUint64(id));
   require(object != nullptr, "missing mixed material stroke");
   return object->erase_masks.size();
  };
  require(facts.committed == 2 && !facts.failed && !facts.pending, "both erase gestures must commit");
  require(maskCount(970001) == 2 && maskCount(970002) == 1 && maskCount(970003) == 0,
          "both erase targets must use the complete trajectory");
  require(editor.undo() && maskCount(970001) == 1 && maskCount(970002) == 0,
          "one undo must restore both touched materials in the second gesture");
  require(editor.undo() && maskCount(970001) == 0, "first round-only erase undone independently");
  require(editor.redo() && editor.redo() && maskCount(970001) == 2 && maskCount(970002) == 1,
          "both mixed-board erases redo in order");
  return 0;
 }
 if(mode=="mixedimage"){require(!facts.pending&&!facts.failed&&facts.committed==3&&editor.pendingObject(mixedId)&&editor.pendingObject(mixedId)->transform.tx==870,"image final ordered transform");require(editor.undo()&&editor.undo(),"image undo");require(!editor.pendingObject(mixedId),"image deleted by Undo");return 0;}
 if(mode=="mixedbrush"){
  require(!brushPublication.provisional.isZero() && brushPublication.reencoded &&
          brushPublication.provisional != brushPublication.appliedId &&
          brushPublication.prepared == brushPublication.appliedId, "queued Brush published an obsolete operation identity");
  require(editor.pendingCanonicalHandoffCount()==1,"queued Brush skipped canonical handoff identity");require(facts.pending==0&&facts.failed==0&&facts.committed==2&&editor.semanticObjectCount()==41,"queued brush commit failed");return 0;}
 if(mode=="historybarrier"){require(!facts.pending&&!facts.failed&&facts.committed==4&&editor.pendingObject(mixedId)->transform.tx==800,"ordered undo target");require(!editor.pendingHistoryBarrier(),"history barrier never retired");return 0;}
 if(mode=="mixedcommit"||mode=="mixedframe"||mode=="mixedsticky"||mode=="mixedtable"){
  require(!facts.pending&&facts.failed==0&&facts.committed==3,"actual mixed head commits");const auto* actual=editor.pendingObject(mixedId);require(actual&&actual->transform.tx==870&&actual->transform.ty==540,"final transform from latest preimage");require(editor.undo(),"undo transform");require(editor.pendingObject(mixedId)->transform.tx==800,"undo preimage");require(editor.undo()&&!editor.pendingObject(mixedId),"undo create");require(editor.redo()&&editor.redo(),"redo create transform");require(editor.pendingObject(mixedId)->transform.tx==870,"redo final");return 0;
 }
 require(!facts.pending&&(((mode=="failure"||mode=="fatal")&&facts.failed==1&&facts.committed==1)||(mode!="failure"&&mode!="fatal"&&facts.failed==0&&((mode=="noop"&&facts.committed==1&&facts.noops==1)||(mode!="noop"&&facts.committed==2&&facts.noops==0)))),"ordered pending A/B didnotcommit");require(result["newquery_unions_main"]==0,"import consumer rebuiltnewquery");require(editor.releaseCpuWorkerGrant(1,workerFloor)&&editor.cpuWorkerGrantBytes()==0,"leaseclosed");require(core.close(),"finalclose");return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
