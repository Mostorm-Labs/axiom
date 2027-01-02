#define main oldMaskReuseMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "../src/selection_region_geometry_internal.hpp"
#include "../src/navigation_mask_plan.hpp"
#include "../src/navigation_mask_observation.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
using nlohmann::json;
#include "../src/mask_primitive_observation.hpp"
#include "../src/mask_residency_policy.hpp"
#include "../src/cpu_worker_protocol.hpp"
namespace {
constexpr std::size_t MiB=1048576;
void configure(EraseMaskPathCache& c,std::size_t cap=32*MiB){c.setDrawingResidency(cap);c.setResidentUpperBound(64*MiB);}
scene::SharedVector<semantic::EraseMaskRecord> smallHistory(unsigned n=1){semantic::SweptCircleMask m;for(unsigned i=0;i<32;++i)m.segments.push_back({{{20+i*4.,50},3},{{24+i*4.,70},3},{21+i*4.,55},{23+i*4.,65}});return{{ObjectId::fromUint64(n),std::move(m)}};}
std::shared_ptr<NavigationMaskPlan> ready(EraseMaskPathCache&c,const scene::SharedVector<semantic::EraseMaskRecord>&h,const std::shared_ptr<resources::ResourceBudgetManager>&b,std::size_t cap=32*MiB){auto p=c.requestNavigationHistory(h,b,cap);require(bool(p),"nav request");for(unsigned i=0;;++i){auto s=c.advanceNavigationHistory(p);require(i<10000&&s!=EraseMaskPathCache::NavigationMaskStatus::kInvalid,"bounded prepare");if(s==EraseMaskPathCache::NavigationMaskStatus::kReady)return p;}}
void replay(EraseMaskPathCache&c,const std::shared_ptr<NavigationMaskPlan>&p,SkSurface&s){NavigationMaskReplay cursor;for(unsigned i=0;;++i){auto status=c.replayNavigationHistory(p,*s.getCanvas(),cursor,4);require(i<10000&&status!=EraseMaskPathCache::NavigationMaskStatus::kInvalid,"replay");if(status==EraseMaskPathCache::NavigationMaskStatus::kReady)break;}}
void comparePixels(EraseMaskPathCache& c,const std::shared_ptr<NavigationMaskPlan>& p,
                   sk_sp<SkSurface> a,sk_sp<SkSurface> b,bool checkPixels=true){
 const auto image=SkImageInfo::MakeN32Premul(256,128);
 require(a&&b,"mask comparison surfaces");
 for(auto*s:{a.get(),b.get()}){s->getCanvas()->clear(0x9a98bade);s->getCanvas()->concat(SkMatrix::MakeAll(.8,.2,9,.15,1.1,-3,0,0,1));}
 // Replay creates the shared primitive and its charge even in lifetime-only mode.
 replay(c,p,*a);
 if(!checkPixels)return;
 ReferenceTraversalEntry e;e.record.eraseMasks=p->records;drawEraseMasksToSkCanvas(*b->getCanvas(),e);std::vector<std::uint8_t>x(256*128*4),y(x.size());require(a->readPixels(image,x.data(),1024,0,0)&&b->readPixels(image,y.data(),1024,0,0)&&x==y,"independentlegacysharedpixels");
}
void pixelOracle(EraseMaskPathCache& c,const std::shared_ptr<NavigationMaskPlan>& p){
 const auto image=SkImageInfo::MakeN32Premul(256,128);
 comparePixels(c,p,SkSurfaces::Raster(image),SkSurfaces::Raster(image));
}
void identities(){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);auto h=smallHistory();auto canonical=c.history(h,b,32*MiB);require(bool(canonical),"canonicalready");auto p=ready(c,h,b);auto before=mps::state.counts;const auto builds=nm::counts.pathBuilds;pixelOracle(c,p);require(nm::counts.pathBuilds==builds&&mps::state.counts[mps::Reused]>before[mps::Reused],"readygeometrynotborrowed");
 // Equal values in a new owner are not a verified alias until canonical
 // history prepares its own complete provenance.
 auto unknown=scene::SharedVector<semantic::EraseMaskRecord>{std::vector<semantic::EraseMaskRecord>(h.begin(),h.end())};auto u=ready(c,unknown,b);const auto misses=nm::counts.pathBuilds;pixelOracle(c,u);require(nm::counts.pathBuilds>misses,"unknownownersharedunverified");
 auto fork=h;std::get<semantic::SweptCircleMask>(fork[0].geometry).segments[0].control1.x+=1;auto f=ready(c,fork,b);pixelOracle(c,f);pixelOracle(c,p);
 auto appended=h;appended.push_back(smallHistory(2)[0]);auto ac=c.history(appended,b,32*MiB,canonical);auto ap=ready(c,appended,b);pixelOracle(c,ap);auto reordered=appended;std::swap(reordered[0],reordered[1]);auto rc=c.history(reordered,b,32*MiB,ac);auto rp=ready(c,reordered,b);pixelOracle(c,rp);auto truncated=appended;truncated.pop_back();auto tc=c.history(truncated,b,32*MiB,ac);auto tp=ready(c,truncated,b);pixelOracle(c,tp);
 c.clear();pixelOracle(c,p);require(b->used()>0,"clearreleasedheldpins");auto foreign=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});auto fp=ready(c,h,foreign);const auto fbuild=nm::counts.pathBuilds;pixelOracle(c,fp);require(nm::counts.pathBuilds>fbuild,"foreignbudgetborrowedoldprimitive");
 canonical.reset();ac.reset();rc.reset();tc.reset();p.reset();u.reset();f.reset();ap.reset();rp.reset();tp.reset();fp.reset();c.clear();require(b->used()==0&&foreign->used()==0,"lastrelease");std::cout<<"{\"identity\":true,\"COWappendReorderTruncate\":true,\"foreign\":true,\"clearHeld\":true,\"lease0\":true}\n";
}
void policy(){
 RenderCacheOptions a;require(maskResidencyPolicy(a).drawing==8*MiB,"conservativepolicy");a.maxBytes=256*MiB;a.sharedMaxBytes=512*MiB;a.maxEntryBytes=64*MiB;require(maskResidencyPolicy(a).drawing==32*MiB&&maskResidencyPolicy(a).exact==64*MiB,"desktop/exactpolicy");a.maxBytes=512*MiB;a.maxEntryBytes=128*MiB;require(maskResidencyPolicy(a).drawing==32*MiB&&maskResidencyPolicy(a).exact==128*MiB,"experimentpolicy");
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);std::vector<std::shared_ptr<MaskHistoryPlan>>held;
 for(unsigned n=0;n<120;++n){auto h=smallHistory(n+1);auto m=std::get<semantic::SweptCircleMask>(h[0].geometry);m.segments.resize(256,m.segments.back());for(auto&v:m.segments){v.p0.position.y+=n*.01;v.p1.position.y+=n*.01;v.control1.y+=n*.01;v.control2.y+=n*.01;}h[0].geometry=m;auto p=c.history(h,b,32*MiB);require(bool(p),"aggregatefalse8ceiling");held.push_back(p);}
 require(c.work().bytes>8*MiB&&c.work().bytes<32*MiB,"workingSetdoesnotexercisegrowth");const auto bytes=c.work().bytes;auto old=held.front();require(c.history(old->records,b,8*MiB)==old&&c.work().bytes==bytes,"entrycapacityoscillation");held.clear();old.reset();c.clear();require(b->used()==0,"growthlastrelease");
 semantic::SweptCircleMask large;large.segments.resize(60000,{{{1,1},1},{{2,2},1},{1.3,1.3},{1.7,1.7}});scene::SharedVector<semantic::EraseMaskRecord>r{{ObjectId::fromUint64(999),std::move(large)}};auto before=c.work().history.primitiveBuilds;require(!c.history(r,b,32*MiB)&&c.work().history.primitiveBuilds==before,"singleplan8guardlost");c.clear();require(b->used()==0,"largeguardlease");
 std::cout<<json{{"policy",true},{"workingSetBytes",bytes},{"singleplan8",true},{"exact128",true},{"preallocation",false}}.dump()<<'\n';
}
void superseded(){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);semantic::FilledPathMask f;f.path.commands.push_back(semantic::MoveTo{{10,10}});for(unsigned i=0;i<300;++i)f.path.commands.push_back(semantic::LineTo{{10.+i%40,10.+i/40}});f.path.commands.push_back(semantic::ClosePath{});auto h=smallHistory();auto tail=h[0];h={semantic::EraseMaskRecord{ObjectId::fromUint64(99),f},tail};auto p=ready(c,h,b);auto s=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,128));NavigationMaskReplay cursor;require(c.replayNavigationHistory(p,*s->getCanvas(),cursor)==EraseMaskPathCache::NavigationMaskStatus::kPending&&cursor.filledCommand==256,"pausedbuilderfixture");auto canonical=c.history(h,b,32*MiB);require(bool(canonical),"canonicalovertake");const auto build=nm::counts.pathBuilds;for(unsigned i=0;;++i){auto st=c.replayNavigationHistory(p,*s->getCanvas(),cursor);require(i<10,"canonicalsupersessionprogress");if(st==EraseMaskPathCache::NavigationMaskStatus::kReady)break;}require(!cursor.filled&&!cursor.staging.markGpuUse()&&cursor.filledCommand==0&&nm::counts.pathBuilds==build,"stalescratchonsupersession");canonical.reset();p.reset();c.clear();require(b->used()==0,"supersededlease");std::cout<<"{\"pausedFilledCanonicalReady\":true,\"scratch0\":true}\n";
}
void reverse(bool checkPixels){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);auto h=smallHistory();auto p=ready(c,h,b);const auto usage=p->usage;
 const auto image=SkImageInfo::MakeN32Premul(256,128);
 comparePixels(c,p,SkSurfaces::Raster(image),SkSurfaces::Raster(image),checkPixels);
 auto* partition=mps::part(usage.get());
 require(partition&&partition->bytes[0]&&partition->bytes[1]&&partition->bytes[2],"missing navigation charges");
 auto original=p->paths.begin()->second.primitive;auto before=c.work().history.primitiveBuilds;auto canonical=c.history(h,b,32*MiB);require(canonical&&canonical->primitives.front()==original&&c.work().history.primitiveBuilds==before,"canonicalrebuiltnavready");c.clear();p.reset();require(b->used()>0,"borrowedchargereleasedbeforeprimitive");canonical.reset();require(b->used()>0,"heldlocalprimitivefixture");original.reset();require(b->used()==0&&c.work().bytes==0,"reverseLastPinChargeLeak");(void)before;
 require(usage->bytes==0&&usage->owner->bytes==0&&usage->owner->sources.empty(),"last navigation owner still charged");
 for(auto bytes:usage->owner->categories)require(bytes==0,"mask history category leak");
 for(auto bytes:partition->bytes)require(bytes==0,"navigation partition leak");
 require(mps::state.overflow==0,"incomplete mask observation");
 for(const auto& charge:mps::state.charges)require(!charge.key,"mask charge outlived owner");
 std::cout<<"{\"reversePhysicalPrimitive\":true,\"chargePinned\":true}\n";
}
#if defined(__APPLE__)
void rendererPolicy(){
 auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"GPU");NativeMetalTarget target(completion);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"target");
 SkiaRenderer renderer;RenderCacheOptions options;options.maxBytes=512*MiB;options.sharedMaxBytes=1024*MiB;options.maxEntryBytes=128*MiB;renderer.setRenderCacheOptions(options);renderer.setCpuPendingPreparation(true);const auto grant=renderer.reserveCpuWorkerGrant(1,64*MiB);require(grant!=0,"renderer budget initialization");
 semantic::SweptCircleMask sweep;for(unsigned i=0;i<7200;++i)sweep.segments.push_back({{{20,20},3},{{25,30},3},{21,24},{24,28}});CpuExactPathJob job(sweep);while(!job.ready())require(job.advance(64,2000),"exact path progress");
 std::vector<SkiaRenderer::CpuPathPin> pins;std::vector<semantic::EraseMaskGeometry> values;std::array<std::uint64_t,8> id{1,2,0,3,4,5,6,7};
 for(unsigned n=0;n<64;++n){auto g=sweep;g.segments[0].control1.x+=n*.00001; // Complete input identity is distinct; use a matching independent worker result.
  CpuExactPathJob actual(g);while(!actual.ready())require(actual.advance(64,2000),"exact worker result");auto request=renderer.encodeCpuPendingRequest(g,id);const auto size=actual.path().writeToMemory(nullptr);std::vector<std::uint8_t> out(128+size);std::copy_n(request.begin(),128,out.begin());const auto word=[&](unsigned pos,std::uint32_t value){for(unsigned k=0;k<4;++k)out[pos+k]=value>>(k*8);};word(0,0x31525043);word(96,size);word(100,2);actual.path().writeToMemory(out.data()+128);auto pin=renderer.importCpuPendingPath(g,out,id);require(bool(pin),"actual renderer exact entitlement clamped");pins.push_back(pin);values.push_back(std::move(g));}
 auto e=source();e.record.eraseMasks=smallHistory();auto plan=renderPlan(e,1,1);unsigned turns=0;for(;;){auto result=renderer.renderFrame(target,plan);require(++turns<2000&&result.code!=BackendSubmissionCode::kRejected,"canonical renderer policy");if(result.code==BackendSubmissionCode::kAccepted)break;}
 for(unsigned n=0;n<64;++n)require(renderer.lookupCpuPendingPath(values[n])==pins[n],"canonical entry cleared exact paths");
 renderer.setCpuPendingPreparation(false);auto p2=renderPlan(e,2,1);require(renderer.renderFrame(target,p2).code==BackendSubmissionCode::kAccepted,"normal renderer after exact");renderer.setCpuPendingPreparation(true);for(unsigned n=0;n<64;++n)require(renderer.lookupCpuPendingPath(values[n])==pins[n],"normal-pending policy oscillation");
 pins.clear();require(renderer.releaseCpuWorkerGrant(1,grant),"grant release");renderer.clearRenderCache();std::cout<<"{\"actualRendererExactImports\":64,\"sourceBytesOver32MiB\":true,\"canonicalPendingNormalPendingPinsPreserved\":true}\n";
}

#endif
void queryOwner(){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);auto h=smallHistory();auto canonical=c.history(h,b,32*MiB);require(bool(canonical),"canonical plan");auto nav=ready(c,h,b);auto s=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,128));auto r=source().record;r.kind=semantic::ObjectKind::kVectorStroke;r.kindVersion=3;r.eraseMasks=h;semantic::FilledPathMask q;q.path.commands={semantic::MoveTo{{2000,2000}},semantic::LineTo{{2010,2000}},semantic::LineTo{{2010,2010}},semantic::ClosePath{}};
 auto before=mps::state.counts;replay(c,nav,*s);const auto eligible=mps::state.counts[mps::Reused]-before[mps::Reused];require(eligible==32,"owner nonvacuous32");
 for(auto cap:{128*MiB,32*MiB,128*MiB}){c.setResidentUpperBound(cap);before=mps::state.counts;const auto hit=c.query(r,q,b,cap);const auto clears=mps::state.counts[mps::Clear]-before[mps::Clear];require(hit==canvas::render::intersectEraseGeometry(r,q),"query independent exact result");require(clears==0,"samebudgetqueryclear");before=mps::state.counts;pixelOracle(c,nav);require(mps::state.counts[mps::Reused]-before[mps::Reused]==32&&mps::state.counts[mps::NewBuild]==before[mps::NewBuild],"querylostcanonicalreuse");}
 auto foreign=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});auto beforeClear=mps::state.counts[mps::Clear];(void)c.query(r,q,foreign,32*MiB);require(mps::state.counts[mps::Clear]>beforeClear,"foreignbudgetdidnotinvalidate");pixelOracle(c,nav);canonical.reset();nav.reset();c.clear();require(b->used()==0&&foreign->used()==0,"queryownerlastrelease");std::cout<<"{\"queryBothDirections\":true,\"eligibleReuse\":32,\"newBuilds\":0,\"sameBudgetClears\":0,\"foreignBudgetInvalidates\":true,\"lastRelease\":0}\n";
}
#if defined(__APPLE__)
void strictConfirm(){
 auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"Metal");NativeMetalTarget target(completion);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"strict target");SkiaRenderer renderer;RenderCacheOptions options;options.maxBytes=512*MiB;options.sharedMaxBytes=1024*MiB;options.maxEntryBytes=128*MiB;renderer.setRenderCacheOptions(options);auto grant=renderer.reserveCpuWorkerGrant(1,64*MiB);require(grant!=0,"strict budget initialization");auto e=source();e.record.kind=semantic::ObjectKind::kVectorStroke;e.record.kindVersion=3;e.record.eraseMasks=smallHistory();auto plan=renderPlan(e,1,1);for(unsigned n=0;;++n){auto v=renderer.renderFrame(target,plan);require(n<2000&&v.code!=BackendSubmissionCode::kRejected,"canonical");if(v.code==BackendSubmissionCode::kAccepted)break;}
 const auto admissions=renderer.renderCacheWork().maskHistory.admissions;require(admissions>0,"canonicalsharedhistoryfixture");std::array<std::uint64_t,8> identity{1,2,0,3,4,5,6,7};
 const auto import=[&](const semantic::EraseMaskGeometry& g){CpuExactPathJob job(g);while(!job.ready())require(job.advance(8,2000),"strict workerprogress");auto request=renderer.encodeCpuPendingRequest(g,identity);const auto size=job.path().writeToMemory(nullptr);std::vector<std::uint8_t> bytes(128+size);std::copy_n(request.begin(),128,bytes.begin());const auto word=[&](unsigned p,std::uint32_t v){for(unsigned k=0;k<4;++k)bytes[p+k]=v>>(8*k);};word(0,0x31525043);word(96,size);word(100,2);job.path().writeToMemory(bytes.data()+128);auto pin=renderer.importCpuPendingPath(g,bytes,identity);require(bool(pin),"strict import");return pin;};
 semantic::SweptCircleMask query;query.segments={{{{36,40},6},{{40,95},6},{37,55},{39,80}}};renderer.setCpuPendingPreparation(true);auto current=import(query);std::vector<SkiaRenderer::CpuPathPin> history;for(const auto&m:e.record.eraseMasks)history.push_back(import(m.geometry));const auto expected=canvas::render::intersectEraseGeometry(e.record,query);require(expected!=SelectionGeometryHit::kInvalid,"independent strict exact oracle");unsigned confirmations=0;
 for(bool pending:{true,false,true,false}){renderer.setCpuPendingPreparation(pending);auto before=mps::state.counts;auto hit=renderer.confirmCpuPendingErase(e.record,query,current);require(hit==expected,"strictReadyprovenQuerydiffersoracle");require(mps::state.counts[mps::Clear]==before[mps::Clear],"strictqueryclearedsamebudget");auto plain=renderer.intersectEraseGeometry(e.record,query);require(plain==expected&&mps::state.counts[mps::Clear]==before[mps::Clear],"ordinaryqueryclearedstrictpins");for(std::size_t i=0;i<history.size();++i)require(renderer.lookupCpuPendingPath(std::as_const(e.record.eraseMasks)[i].geometry)==history[i],"historyreimportrequired");require(renderer.lookupCpuPendingPath(query)==current,"currentreimportrequired");++confirmations;}
 auto wrong=query;wrong.segments[0].control1.x+=1;require(renderer.confirmCpuPendingErase(e.record,wrong,current)==SelectionGeometryHit::kInvalid,"wrongcurrentpathaccepted");auto stale=e.record;auto altered=smallHistory(999);altered[0].geometry=wrong;stale.eraseMasks=altered;require(renderer.confirmCpuPendingErase(stale,query,current)==SelectionGeometryHit::kInvalid,"unknownhistorystaleproofaccepted");require(renderer.releaseCpuWorkerGrant(1,grant),"strictgrantrelease");history.clear();current.reset();renderer.clearRenderCache();std::cout<<json{{"actualCanonicalAdmissions",admissions},{"strictConfirmations",confirmations},{"provenQueryMatchesIndependentExact",true},{"sameBudgetClears",0},{"historyAndCurrentReimport",false},{"staleCurrentAndHistoryReject",true}}.dump()<<'\n';
}

#endif
void cardinality(){
 auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);std::vector<std::shared_ptr<MaskHistoryPlan>> held;
 for(unsigned i=0;i<512;++i){auto h=smallHistory(i+1);auto p=c.history(h,b,32*MiB);require(bool(p),"512 held draw admission");held.push_back(p);c.clear();}
 auto h=smallHistory(9999);require(!c.history(h,b,32*MiB),"clear bypassed shared drawing512 boundary");held.clear();c.clear();require(b->used()==0,"512 drawing lastrelease");auto p=c.history(h,b,32*MiB);require(bool(p),"512 refusal did not recover");p.reset();c.clear();require(b->used()==0,"512 recovery leak");std::cout<<"{\"shared512Held\":true,\"lastRelease\":0}\n";
}
#if defined(__APPLE__)
void gpu(){
 auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"GPU");
 for(unsigned variant=0;variant<4;++variant){auto b=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{512*MiB,1024*MiB});EraseMaskPathCache c;configure(c);auto h=smallHistory();semantic::FilledPathMask path;path.path.fill_rule=variant%2?semantic::FillRule::kEvenOdd:semantic::FillRule::kNonZero;path.path.commands={semantic::MoveTo{{10,5}},semantic::CubicTo{{240,200},{-80,60},{150,20}},semantic::LineTo{{40,100}},semantic::ClosePath{},semantic::MoveTo{{40,25}},semantic::LineTo{{120,60}},semantic::LineTo{{40,60}},semantic::ClosePath{}};h.push_back({ObjectId::fromUint64(98),path});auto canonical=c.history(h,b,32*MiB);auto p=ready(c,h,b);auto epoch=b->beginGpuEpoch();require(bool(epoch),"epoch");const auto makeSurface=[&]{return SkSurfaces::RenderTarget(completion->context.get(),skgpu::Budgeted::kNo,SkImageInfo::MakeN32Premul(256,128));};comparePixels(c,p,makeSurface(),makeSurface());canonical.reset();p.reset();c.clear();require(b->endGpuEpoch(*epoch),"endepoch");completion->context->flushAndSubmit(GrSyncCpu::kYes);require(b->completeGpuEpoch(*epoch)&&b->used()==0,"GPUlastrelease");}
 std::cout<<"{\"MetalIndependentLegacyPixels\":4,\"GPUlastrelease\":0}\n";
}
#endif
}
int main(int argc,char** argv) try {
 require(argc==2,"case");
 const std::string_view s=argv[1];
 if(s=="identity")identities();
 else if(s=="policy")policy();
 else if(s=="superseded")superseded();
 else if(s=="reverse"||s=="lifetime")reverse(s=="reverse");
 else if(s=="cardinality")cardinality();
 else if(s=="query")queryOwner();
#if defined(__APPLE__)
 else if(s=="GPU")gpu();
 else if(s=="renderer")rendererPolicy();
 else if(s=="strict-confirm")strictConfirm();
#endif
 else require(false,"unknown");
 return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
