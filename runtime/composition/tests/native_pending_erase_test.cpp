#define main canonicalPreparedBodyMain
#include "../../render/tests/canonical_prepared_body_test.cpp"
#undef main
#include "../../semantic/src/g1_08_indexed_access_probe_internal.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include <iostream>
#include <thread>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
public:
 static auto& renderer(interaction::CanvasEditingRuntime& editor) { return editor.skiaRenderer_; }
};
}
namespace canvas::render {
struct HidpiPreviewQualification {
 static std::weak_ptr<const void> overview(SkiaRenderer& renderer) { return renderer.navigationFallback_; }
};
}

namespace {
class RetinaMetalTarget final:public NativeMetalTarget {
public:
 using NativeMetalTarget::NativeMetalTarget;
 RenderTargetInfo describe() const noexcept override {
  const auto info=NativeMetalTarget::describe();
  return {info.profileId,info.kind,info.backend,info.format,{256,128,512,256,2,1},info.capabilities};
 }
};

void run(const std::shared_ptr<NativeMetalCompletion>& metal, std::string_view mode) {
 const bool payloadPressure = mode == "payload-pressure";
 const bool cold = mode == "cold";
 const bool lowMemory = mode == "low-memory" || payloadPressure;
 runtime::RuntimeCompositionCore core;
 require(core.open(),"open erase fixture");
 if (lowMemory) {
  RenderCacheOptions options;
  options.sharedMaxBytes=12U<<20;
  options.maxBytes=8U<<20;
  options.maxEntryBytes=4U<<20;
  require(core.configureDiagnosticCache(options),"configure constrained Metal budget");
 }
 auto target=std::make_unique<RetinaMetalTarget>(metal);
 require(target->resize(512,256).code==BackendSubmissionCode::kAccepted &&
         core.registerSurfaceProvider("native-erase",std::move(target)) &&
         core.bindSurface({256,128,512,256,2,1}) &&
         core.registerSource(7) && core.setPlatformPresentationDeferred(true),"bind Retina Metal");
 auto& editor=core.qualificationRuntime();
 auto& renderer=ink_playground::InkPlaygroundHistoryTestAccess::renderer(editor);

 semantic::CompactStrokeContent ink;
 const auto brush=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4);
 require(bool(brush),"load round brush");
 ink.stroke.config=*brush.package.compactConfig;
 ink.stroke.config.size=16;
 ink.stroke.config.opacity=1;
 ink.stroke.config.color={0,0,0,1};
 ink.stroke.config.startTaper=ink.stroke.config.endTaper=0;
 ink.stroke.config.thinning=0;
 for(unsigned i=0;i<=100;++i) ink.stroke.knots.push_back({28+2.0*i,64,32768});
 semantic::ObjectRecord stroke;
 stroke.id=ObjectId::fromUint64(19);
 stroke.kind=semantic::ObjectKind::kVectorStroke;
 stroke.kind_version=3;
 stroke.content=ink;
 stroke.placement.order_key=semantic::OrderKey({1});
 std::vector<semantic::ObjectRecord> strokes;
 for(unsigned i=0;i<28;++i){
  auto copy=stroke;
  copy.id=ObjectId::fromUint64(100+i);
  copy.transform.ty=i*.1;
  copy.placement.order_key=semantic::OrderKey({static_cast<std::uint8_t>(1+i)});
  strokes.push_back(std::move(copy));
 }
 // The sweep crosses this stroke only where an older cut already removed ink.
 // The candidate query sees it, but the canonical operation must omit it.
 semantic::SweptCircleMask oldCut;
 oldCut.segments.push_back({{{128,44},22},{{128,84},22},{128,57},{128,71}});
 stroke.erase_masks={{ObjectId::fromUint64(21),std::move(oldCut)}};
 stroke.placement.order_key=semantic::OrderKey({29});
 strokes.push_back(stroke);
 const semantic::Operation insert{semantic::OperationId{ObjectId::fromUint64(20)},editor.documentId(),1,1,
                                  semantic::InsertObjectsOp{std::move(strokes)}};
 require(core.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync).disposition==
         semantic::ApplyDisposition::kApplied,"seed ink");
 const auto generation=editor.semanticGeneration().value();
 const auto frame=[&]{
  runtime::RuntimeFrameOpportunity work;
  require(core.serviceFrameOpportunity(false,work),"Metal opportunity");
  if(work.canonicalWork)
   require(core.receivePlatformPresented({*work.canonicalWork,PresentOutcome::kPresented,
           PresentEvidenceKind::kPlatformQualified,{}}),"qualify Metal frame");
  return work;
 };
 const auto settle=[&]{
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  do {
   frame();
   require(std::chrono::steady_clock::now()<deadline,"erase or exact Metal frame never settled");
   if(core.cpuPendingStatus().pending) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  } while(core.cpuPendingStatus().pending||core.canonicalPresentationDirty());
 };
 std::vector<std::uint8_t> pixels(512*256*4);
 const auto read=[&]{
  require(core.readCanonicalRgba(pixels),"read Retina Metal");
 };
 const auto red=[&](unsigned x,unsigned y){return pixels[(512*y+x)*4];};
 const auto transitionPixels=[&](unsigned x) {
  unsigned count=0;
  for (unsigned y=76;y<128;++y) {
   const auto value=red(x,y);
   if (value>16 && value<240) ++count;
  }
  return count;
 };
 const auto warm=[&]{
  settle();
  for(unsigned n=0;frame().restoredNavigationPending;++n)
   require(n<128,"warm Metal overview");
 };
 if (cold) settle();
 else warm();
 const auto overview=HidpiPreviewQualification::overview(renderer);
 require(overview.expired()==cold,"unexpected initial Metal overview state");
 read();
 require(red(256,128)<64 && red(180,128)<64,"initial stroke pixels");

 require(editor.setEraserOptions(2,16),"partial erase tool");
 std::uint64_t sequence=0;
 const auto submit=[&](input::PointerPhase phase,float x,float y){
  input::PlatformPointerSample p{};
  p.source=7;p.pointer=1;p.sequence=++sequence;p.timestampNs=sequence*8000000;
  p.phase=phase;p.x=x;p.y=y;p.pressure=.5F;
  return core.submit({{p}});
 };
 const auto send=[&](input::PointerPhase phase,float x,float y){
  require(submit(phase,x,y),"partial erase input");
 };
 send(input::PointerPhase::kDown,128,48);
 send(input::PointerPhase::kMove,128,80);
 frame();
 if (cold) {
  for (unsigned i=0; i<32 && HidpiPreviewQualification::overview(renderer).expired(); ++i) {
   send(input::PointerPhase::kMove,128,81+i);
   frame();
  }
  require(!HidpiPreviewQualification::overview(renderer).expired(),
          "active Metal erase starved the committed overview");
  require(editor.semanticGeneration().value()==generation,"preview committed an erase before Up");
 }
 read();
 require(red(256,128)>240,"active cut was not visible before cancellation");
 send(input::PointerPhase::kCancel,128,80);
 settle();
 read();
 require(red(256,128)<64 && editor.semanticGeneration().value()==generation &&
         core.cpuPendingStatus().reserved==0,"cancelled eraser left a cut or a pending intent");

 const auto warmed=HidpiPreviewQualification::overview(renderer);
 require(!warmed.expired(),"Metal overview missing after cancellation");
 if (!lowMemory) {
  require(editor.setViewportZoomAt(.35F,128,64),"leave the fitted view");
  settle();
  require(editor.setViewportZoomAt(1,128,64),"return to the fitted view");
  warm();
  require(!warmed.expired(),"round-trip zoom discarded the prepared erase layers");
 }
 send(input::PointerPhase::kDown,128,28);
 for(unsigned i=1;i<=72;++i) send(input::PointerPhase::kMove,128,28+i);
 send(input::PointerPhase::kUp,128,100);
 require(editor.semanticGeneration().value()==generation && core.cpuPendingStatus().pending==1,
         "Metal erase completed synchronously on input Up");
 std::optional<resources::ResourceLease> pressure;
 if (payloadPressure) {
  renderer.clearRenderCache();
  renderer.serviceResourceRetirements();
  pressure=renderer.reserveCpuPendingMetadata((12U<<20)-(512U<<10));
  require(pressure.has_value(),"could not reproduce constrained erase payload admission");
 }
 require(editor.setViewportZoomAt(.75F,128,64),"accept zoom during pending erase");
 require(editor.setViewportZoomAt(1,128,64),"accept reverse zoom during pending erase");
 if (!lowMemory) {
  frame();
  read();
  require(red(256,128)>240 && red(180,128)<64,"pending cut visible with surrounding ink");
  require(transitionPixels(180)<=2,"pending erase zoom softened the untouched stroke edge");
 }
 const auto commit=[&]{
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  while(core.cpuPendingStatus().pending){
   frame();
   require(std::chrono::steady_clock::now()<deadline,"erase did not commit");
   std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
 };
 semantic::internal::resetIndexedAccessProbe();
 semantic::internal::enableIndexedAccessProbe(true);
 commit();
 pressure.reset();
 const auto access=semantic::internal::snapshotIndexedAccessProbe();
 semantic::internal::enableIndexedAccessProbe(false);
 require(access.all_objects_calls==0,"allocating erase mask IDs copied the whole document");
 require(core.cpuPendingFacts().committed==1 && editor.semanticGeneration().value()==generation+1,
         "erase committed once, including when the worker cannot fit");
 const auto eraseFacts=core.cpuPendingFacts();
 if (!payloadPressure) {
  require(eraseFacts.exactCalls==29 &&
          eraseFacts.pthreadExactCandidates==(lowMemory?0U:29U) &&
          eraseFacts.pthreadExactHits==(lowMemory?0U:28U),
          "erase decisions did not cover each candidate with the expected executor");
 }
 if (lowMemory) {
  settle();
  read();
  require(red(256,128)>240 && red(180,128)<64,"budget fallback did not display the cut");
  require(editor.undo(),"undo the budget fallback");
  settle();
  read();
  require(red(256,128)<64,"undo did not restore the cut after budget fallback");
  require(core.close(),"close after budget fallback");
  return;
 }
 require(editor.setViewportZoomAt(.75F,128,64),"zoom immediately after commit");
 const auto projected=frame();
 require(projected.navigationPresented,"Metal erase committed before the next navigation image was ready");
 const auto committedOverview=HidpiPreviewQualification::overview(renderer);
 require(!warmed.owner_before(committedOverview) && !committedOverview.owner_before(warmed),
         "Metal committed erase rebuilt the overview instead of retaining the warm pixels");
 read();
 require(red(256,128)>240 && red(199,128)<64,"commit navigation lost the cut or ink");
 require(editor.setViewportZoomAt(2.4F,128,64),"zoom into committed cut");
 require(frame().navigationPresented,"zoom into committed cut did not present");
 read();
 require(red(256,128)>240 && red(180,128)<64,"zoom into committed cut lost the cut or ink");
 require(transitionPixels(180)<=3,"committed erase zoom ignored a sharper untouched stroke edge");
 require(editor.setViewportZoomAt(1,128,64),"return to the same pose for pixel comparison");
 frame();
 // Start another erase while the first cut still lives in the overview.
 // Its live mask must include the first cut, then preserve both at commit.
 send(input::PointerPhase::kDown,90,28);
 send(input::PointerPhase::kMove,90,100);
 send(input::PointerPhase::kUp,90,100);
 frame();
 read();
 require(red(256,128)>240 && red(180,128)>240 && red(340,128)<64,
         "second pending mask lost the first cut or surrounding ink");
 commit();
 require(core.cpuPendingFacts().committed==2 && editor.semanticGeneration().value()==generation+2,
         "second erase did not commit exactly once");
 require(editor.setViewportZoomAt(.75F,128,64),"zoom immediately after second commit");
 require(frame().navigationPresented,"second cut did not hand off to navigation");
 read();
 require(red(256,128)>240 && red(199,128)>240 && red(319,128)<64,
         "second committed mask lost the first cut or surrounding ink");
 require(editor.setViewportZoomAt(1,128,64),"restore pose before undo");
 require(editor.undo(),"undo the second erase");
 settle();
 read();
 require(red(256,128)>240 && red(180,128)<64,"undo of second erase changed first cut");
 require(editor.undo(),"one undo erases the mask addition");
 settle();
 read();
 require(red(256,128)<64 && red(180,128)<64,"undo restores the cut");
 // Saturate the native queue without a single frame opportunity. A rejected
 // begin must leave all accepted contacts intact and allow pointer reuse.
 const auto beforeBurst = core.cpuPendingFacts();
 const auto beforeGeneration = editor.semanticGeneration();
 const auto capacity = renderer.renderCacheOptions().pendingLimit();
 require(capacity == (lowMemory ? 8u : 32u), "unexpected native queue capacity");
 for (std::size_t i = 0; i < capacity; ++i) {
  send(input::PointerPhase::kDown,5,5);
  send(input::PointerPhase::kMove,6,6);
  send(input::PointerPhase::kUp,6,6);
 }
 require(core.cpuPendingStatus().pending == capacity && !submit(input::PointerPhase::kDown,128,48),
         "native queue must reject the first contact past capacity");
 // Mirror RuntimePlatformAccess::beginContact's generation-specific cleanup.
 if (const auto key = core.platformKey(7,1))
  (void)core.cancelPlatformPointer(*key,sequence,sequence*8000000);
 require(!core.platformKey(7,1) && core.cpuPendingStatus().reserved == capacity,
         "rejected begin stranded the pointer or displaced an accepted erase");
 settle();
 const auto burst = core.cpuPendingFacts();
 require(!burst.reserved && burst.noops == beforeBurst.noops + capacity &&
         burst.terminals.size() == beforeBurst.terminals.size() + capacity && !burst.failed,
         "accepted burst did not drain exactly once");
 send(input::PointerPhase::kDown,128,48);
 send(input::PointerPhase::kCancel,128,48);
 require(!core.cpuPendingStatus().reserved && editor.semanticGeneration() == beforeGeneration,
         "retry and cancel changed the document or leaked a slot");
 settle();
 read();
 require(red(256,128)<64,"rejected erase left a visible cut");
 require(core.close(),"close after native erase");
}
}

int main(int argc, char** argv) try {
 auto pool=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");
 auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");
 auto metal=std::make_shared<NativeMetalCompletion>();
 GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};
 metal->context=GrDirectContexts::MakeMetal(backend);
 require(bool(metal->context),"Metal context");
 run(metal, argc > 1 ? argv[1] : "");
 metal.reset();
 message(pool,"drain");
 return 0;
} catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 1; }
