#define main hdPreparedReferenceMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/ink/brush_session.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
namespace canvas::render {
struct HidpiPreviewQualification {
    static auto budget(SkiaRenderer& r){return r.resourceBudget_;}
};
}

// Exercises the production BrushSession -> controller -> renderer with a real
// Metal target. Generated work is measured at the draw seam, not source text.
#if defined(__APPLE__)
namespace {
std::vector<std::uint8_t> pixels(SkiaSurfaceProvider& p,unsigned width,unsigned height){
    std::vector<std::uint8_t> out(width*height*4);require(p.readbackRgba(out).code==BackendSubmissionCode::kAccepted,"HD pixels");return out;
}
void correctness(const char* output,bool observeOnly=false,const char* baseline=nullptr){
    auto pool=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");
    nlohmann::json rows=nlohmann::json::array();
    {
        auto completion=std::make_shared<NativeMetalCompletion>();auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");
        GrMtlBackendContext context{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(context);require(bool(completion->context),"HD pixel GPU");
        for(const auto profile:{"crayon-wax-v1","chalk-compact-v1","watercolor-lite-v1"})for(unsigned dpr:{1U,2U,4U}){
            NativeMetalTarget target(completion),reference(completion);const unsigned width=320*dpr,height=200*dpr;
            require(target.resize(width,height).code==BackendSubmissionCode::kAccepted&&reference.resize(width,height).code==BackendSubmissionCode::kAccepted,"HD pixel surfaces");
            auto package=ink::BrushPackageCatalog{}.loadDefault(profile,3).package;package.compactConfig->size=24;package.compactConfig->opacity=.65;
            package.compactConfig->color={.12,.27,.61,1};package.compactConfig->startTaper=20;package.compactConfig->endTaper=30;
            ink::BrushSession session(1,ink::resolveBrushState(package,0x13579bdf));require(bool(session.begin()),"HD pixel session");
            SkiaRenderer renderer;PreviewSurfaceController controller(renderer,target);require(controller.begin(1,1,1,target.generation()),"HD pixel controller");
            controller.setSurfaceMetrics({320,200,width,height,float(dpr),1});controller.setPresentationDeferred(true);PreviewStyleOverride style;style.preferCapturedPaint=true;controller.setPresentationStyle(style);
            ink::BrushPreviewDelta delta;
            for(unsigned i=0;i<=240;++i){
                ink::BrushSample sample{160+120*std::sin(i*.033),100+68*std::sin(i*.071),.5,false,i+1,std::uint64_t(i)*16666667,false};
                require(session.append({&sample,1},{},delta)==ink::BrushSessionError::kNone&&controller.update(delta)&&controller.renderIfDirty(style),"HD pixel append");
            }
            const auto verify=[&](const char* scenario){
                const auto& geometry=controller.geometry();auto acquired=reference.acquire();auto* canvas=acquired.frame.surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
                canvas->scale(float(dpr),float(dpr));canvas->translate(geometry.viewport.translationX,geometry.viewport.translationY);canvas->scale(geometry.viewport.scale,geometry.viewport.scale);
                for(const auto& contour:geometry.contours)if(contour.compactChunks){
                    std::vector<const ink::BrushPreviewDelta::Chunk*> chain;for(auto c=contour.compactChunks;c;c=c->previous)chain.push_back(c.get());
                    std::vector<foundation::InkKnot> full;for(auto i=chain.rbegin();i!=chain.rend();++i){
                        const auto& knots=(*i)->knots;const auto first=std::uint64_t(width)*height*4<=16U*1024U*1024U&&!full.empty()&&!knots.empty()&&full.back()==knots.front()?1U:0U;
                        full.insert(full.end(),knots.begin()+first,knots.end());}
                    // Independent full-history coverage, no retained prefix or
                    // candidate cache. Small-view B uses a full device surface;
                    // preserve that grid rather than introduce a tiled oracle.
                    auto coverage=acquired.frame.surface->makeSurface(acquired.frame.surface->imageInfo());
                    auto* mask=coverage->getCanvas();mask->clear(SK_ColorBLACK);mask->setMatrix(canvas->getTotalMatrix());
                    internal::drawCompactCoverageToSkCanvas(*mask,*contour.compactConfig,full,0,-1,contour.compactSeed);
                    internal::compositeCompactCoverageToSkCanvas(*canvas,*coverage->makeImageSnapshot(),*contour.compactConfig,contour.compactSeed);
                }
                canvas->resetMatrix();reference.release();reference.present();
                const auto a=pixels(target,width,height),b=pixels(reference,width,height);unsigned max=0;std::size_t changed=0,over2=0,nonzero=0;
                for(std::size_t i=0;i<a.size();++i){const auto error=unsigned(std::abs(int(a[i])-int(b[i])));max=std::max(max,error);changed+=error>0;over2+=error>2;nonzero+=b[i]>0;}
                rows.push_back({{"profile",profile},{"dpr",dpr},{"scenario",scenario},{"maximum",max},{"changed",changed},{"over2",over2},{"nonemptyChannels",nonzero}});
                std::ofstream(output)<<nlohmann::json{{"rows",rows}}.dump(2)<<'\n';
                if(over2){std::ofstream(std::string(output)+"-actual.rgba",std::ios::binary).write(reinterpret_cast<const char*>(a.data()),a.size());
                    std::ofstream(std::string(output)+"-reference.rgba",std::ios::binary).write(reinterpret_cast<const char*>(b.data()),b.size());}
                const auto witness=std::string(output)+"-"+profile+"-"+std::to_string(dpr)+"-"+scenario+".rgba";
                if(observeOnly)std::ofstream(witness,std::ios::binary).write(reinterpret_cast<const char*>(a.data()),a.size());
                if(baseline){
                    const auto original=std::string(baseline)+"-"+profile+"-"+std::to_string(dpr)+"-"+scenario+".rgba";
                    std::ifstream file(original,std::ios::binary);std::vector<std::uint8_t> old{std::istreambuf_iterator<char>(file),{}};
                    require(old.size()==a.size(),"HD baseline witness missing");unsigned maxB=0;
                    for(std::size_t i=0;i<a.size();++i)maxB=std::max(maxB,unsigned(std::abs(int(a[i])-int(old[i]))));
                    rows.back()["sameGPUbaselineMaximum"]=maxB;
                    std::ofstream(output)<<nlohmann::json{{"rows",rows}}.dump(2)<<'\n';
                    require(maxB<=2,"HD preview differs real baseline GPU");
                }
                if(!observeOnly)require(nonzero>0&&over2==0,"HD preview differs independent full material");
            };
            verify("self-overlap-taper-opacity-texture");
            const auto before=renderer.compactWork().generatedKnots;require(controller.updateViewport(1.1F,-8,3)&&controller.renderIfDirty(style),"HD camera");verify("pose-rebuild");
            require(renderer.compactWork().generatedKnots>before,"HD cold rebuild hidden");
            auto predicted=ink::BrushSample{290,180,.5,false,242,241*16666667ULL,false};
            require(session.append({}, {&predicted,1},delta)==ink::BrushSessionError::kNone&&controller.update(delta)&&controller.renderIfDirty(style),"HD predicted");verify("predicted-replace");
            require(session.append({}, {},delta)==ink::BrushSessionError::kNone&&controller.update(delta)&&controller.renderIfDirty(style),"HD retract");verify("predicted-retract");
            const auto work=renderer.compactWork().generatedKnots;require(controller.begin(1,2,1,target.generation()),"HD secondcontact");
            auto second=delta;second.revision=1;second.compactSeed+=7;require(controller.updateForSession(2,second)&&controller.renderIfDirty(style),"HD second draw");
            const auto both=renderer.compactWork().generatedKnots;require(both>work,"HD second session missing");verify("ordered-two-sessions");
            require(controller.retireSession(2,target.generation())&&controller.renderIfDirty(style),"HD retiresecond");
            const auto after=renderer.compactWork().generatedKnots;if(!observeOnly)require(after-both<=delta.compactChunks->knots.size()+1,"HD second retirement rebuilt unrelated prefix");verify("retire-only-owned-entry");
            auto budget=HidpiPreviewQualification::budget(renderer);require(bool(budget),"HD budgetowner");
            const auto pending=budget->snapshot(resources::ResourceClass::kRaster);if(!observeOnly)require(pending.used>=width*height*4,"HD stable uncharged");
            require(controller.cancelSession(1)&&controller.renderIfDirty(style),"HD cancel");
            renderer.serviceResourceRetirements();if(!observeOnly)require(renderer.compactWork().retainedBytes==0,"HD retired resident counter");
        }
    }
    message(pool,"drain");std::cout<<nlohmann::json{{"rows",rows}}.dump()<<'\n';
}
void mixedPreview() {
    auto pool = message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")), "alloc"), "init");
    {
        auto completion = std::make_shared<NativeMetalCompletion>();
        auto device = MTLCreateSystemDefaultDevice();
        auto queue = message(device, "newCommandQueue");
        GrMtlBackendContext metal{sk_cfp<GrMTLHandle>(device), sk_cfp<GrMTLHandle>(queue)};
        completion->context = GrDirectContexts::MakeMetal(metal);
        require(bool(completion->context), "mixed preview Metal context");

        constexpr unsigned width = 704, height = 447;
        const auto delta = [](const char* profile, unsigned revision, unsigned session) {
            auto brush = ink::BrushPackageCatalog{}.loadDefault(profile, revision).package;
            brush.compactConfig->size = 24;
            brush.compactConfig->opacity = .63;
            brush.compactConfig->color = session == 1 ? std::array<double,4>{.9,.25,.1,1} :
                                                       std::array<double,4>{.1,.3,.7,1};
            ink::BrushSession stroke(session, ink::resolveBrushState(brush, 42+session));
            require(bool(stroke.begin()), "mixed stroke begin");
            ink::BrushPreviewDelta update;
            for (unsigned i=0; i<180; ++i) {
                ink::BrushSample sample{20+i*3.6,210+70*std::sin(i*.073+session*.25),
                                        .5,false,i+1,i*16666667ULL,false};
                require(stroke.append({&sample,1},{},update)==ink::BrushSessionError::kNone, "mixed append");
            }
            return update;
        };
        const auto vector = delta("round-handdrawn",4,1), material = delta("crayon-wax-v1",3,2);
        PreviewStyleOverride style; style.preferCapturedPaint = true;
        const auto show = [&](PreviewSurfaceController& controller, SkiaSurfaceProvider& target,
                              unsigned session, const ink::BrushPreviewDelta& update) {
            require(controller.begin(1,session,1,target.generation()) && controller.updateForSession(session,update) &&
                    controller.renderIfDirty(style), "mixed contact render");
        };
        const auto single = [&](unsigned session, const ink::BrushPreviewDelta& update, bool tiled,
                                unsigned w, unsigned h, unsigned dpr) {
            NativeMetalTarget target(completion);
            require(target.resize(w,h).code==BackendSubmissionCode::kAccepted,"single surface");
            SkiaRenderer renderer;
            if (tiled) {
                RenderCacheOptions limits;
                limits.maxEntryBytes = 256*256*4;
                renderer.setRenderCacheOptions(limits);
            }
            PreviewSurfaceController controller(renderer,target);
            controller.setPresentationStyle(style);
            controller.setSurfaceMetrics({float(w)/dpr,float(h)/dpr,w,h,float(dpr),1});
            show(controller,target,session,update);
            if (tiled) {
                const auto work = renderer.compactWork();
                const auto budget = HidpiPreviewQualification::budget(renderer);
                require(work.retainedBytes==0 && work.temporaryBytes>0 && work.temporaryBytes<w*h*4 &&
                        budget->used(resources::ResourceClass::kScratch)==work.temporaryBytes,
                        "oversized preview did not use bounded leased tiles");
            }
            return pixels(target,w,h);
        };
        const auto round = single(1,vector,false,width,height,1), wax = single(2,material,false,width,height,1);
        const auto tiled = single(2,material,true,width,height,1);
        unsigned tiledError = 0;
        for (std::size_t i=0; i<wax.size(); ++i)
            tiledError=std::max(tiledError,unsigned(std::abs(int(wax[i])-int(tiled[i]))));
        if(tiledError>2) std::cerr<<"tiled/retained maximum channel difference "<<tiledError<<'\n';
        require(tiledError<=2, "bounded material tiles differ from retained pixels");

        // This stroke crosses the right edge of a 528 x 504 CSS viewport
        // at DPR4. Compare both admission profiles to the original Direct
        // implementation using its own scratch targets and full knot history.
        const auto large = single(2,material,false,2112,2016,4);
        const auto largeTiles = single(2,material,true,2112,2016,4);
        NativeMetalTarget reference(completion);
        require(reference.resize(2112,2016).code==BackendSubmissionCode::kAccepted,"DPR4 reference");
        const auto acquired=reference.acquire();
        auto* canvas=acquired.frame.surface->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        canvas->scale(4,4);
        std::vector<const ink::BrushPreviewDelta::Chunk*> chain;
        for (auto chunk=material.compactChunks;chunk;chunk=chunk->previous) chain.push_back(chunk.get());
        std::vector<foundation::InkKnot> knots;
        for (auto it=chain.rbegin();it!=chain.rend();++it)
            knots.insert(knots.end(),(*it)->knots.begin(),(*it)->knots.end());
        internal::drawCompactStrokeToSkCanvas(*canvas,*material.compactConfig,knots,material.compactSeed);
        reference.release();
        require(reference.present().code==BackendSubmissionCode::kAccepted,"DPR4 reference present");
        const auto original=pixels(reference,2112,2016);
        unsigned largeError=0;
        for(std::size_t i=0;i<original.size();++i)
            largeError=std::max({largeError,unsigned(std::abs(int(large[i])-int(original[i]))),
                                           unsigned(std::abs(int(largeTiles[i])-int(original[i])))});
        require(largeError<=2,"DPR4 material preview differs from the original clipped device grid");

        NativeMetalTarget target(completion);
        require(target.resize(width,height).code==BackendSubmissionCode::kAccepted,"mixed surface");
        SkiaRenderer renderer;
        PreviewSurfaceController controller(renderer,target);
        controller.setPresentationStyle(style);
        show(controller,target,1,vector);
        show(controller,target,2,material);
        const auto mixed = pixels(target,width,height);
        unsigned overlap = 0, maxError = 0;
        for (std::size_t i=0; i<mixed.size(); i+=4) {
            if (round[i+3] && wax[i+3]) ++overlap;
            for (unsigned c=0;c<4;++c) {
                const auto expected = wax[i+c] + (round[i+c]*(255-wax[i+3])+127)/255;
                maxError=std::max(maxError,unsigned(std::abs(int(mixed[i+c])-expected)));
            }
        }
        require(overlap>100 && maxError<=2, "mixed premultiplied opacity or order");
        require(controller.retireSession(2,target.generation()) && controller.renderIfDirty(style),
                "retire material contact");
        require(pixels(target,width,height)==round, "retirement changed the remaining round stroke");
        std::cout<<"mixed overlap="<<overlap<<" max="<<maxError<<" dpr4Max="<<largeError<<" tiledMax="<<tiledError<<'\n';
    }
    message(pool,"drain");
}

void lifecycle(const char* output){
    auto pool=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");
    {
        auto completion=std::make_shared<NativeMetalCompletion>();auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");
        GrMtlBackendContext context{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(context);require(bool(completion->context),"HD lifecycle GPU");
        NativeMetalTarget target(completion);require(target.resize(1024,768).code==BackendSubmissionCode::kAccepted,"HD lifecycle target");
        auto package=ink::BrushPackageCatalog{}.loadDefault("crayon-wax-v1",3).package;
        ink::BrushSession session(1,ink::resolveBrushState(package,42));require(session.begin(),"HD lifecycle session");
        ink::BrushPreviewDelta delta;for(unsigned i=0;i<120;++i){ink::BrushSample s{20.+i*4,100.+30*std::sin(i*.1),.5,false,i+1,i*16666667ULL,false};require(session.append({&s,1},{},delta)==ink::BrushSessionError::kNone,"HD lifecycle append");}
        SkiaRenderer renderer;RenderCacheOptions options;options.maxBytes=16U*1048576;options.sharedMaxBytes=24U*1048576;options.maxEntryBytes=8U*1048576;renderer.setRenderCacheOptions(options);
        PreviewSurfaceController controller(renderer,target);PreviewStyleOverride style;style.preferCapturedPaint=true;controller.setPresentationStyle(style);
        require(controller.begin(1,1,1,target.generation())&&controller.update(delta)&&controller.renderIfDirty(style),"HD lifecycle first");
        auto budget=HidpiPreviewQualification::budget(renderer);const auto bytes=1024U*768U*4;
        require(budget->used(resources::ResourceClass::kRaster)==bytes&&budget->used(resources::ResourceClass::kScratch)==bytes,"HD actual pixel leases");
        const auto epoch=budget->beginGpuEpoch(resources::kPixelResourceClasses,resources::resourceClassMask(resources::ResourceClass::kRaster)|resources::resourceClassMask(resources::ResourceClass::kScratch));require(bool(epoch),"HD held real epoch");
        auto acquired=target.acquire();auto sampled=acquired.frame.surface->makeSurface(16,16);sampled->getCanvas()->drawImage(acquired.frame.surface->makeTemporaryImage(),0,0);target.release();
        require(budget->endGpuEpoch(*epoch),"HD held epoch end");struct Gate{bool done=false;} gate;GrFlushInfo flush;
        flush.fFinishedContext=&gate;flush.fFinishedProc=[](void* p){static_cast<Gate*>(p)->done=true;};completion->context->flush(flush);require(completion->context->submit(GrSyncCpu::kNo),"HD real read submit");sampled.reset();
        require(controller.cancelSession(1)&&controller.renderIfDirty(style),"HD cancel clear");
        require(budget->snapshot(resources::ResourceClass::kRaster).pendingRelease>=bytes&&budget->snapshot(resources::ResourceClass::kScratch).pendingRelease>=bytes,"HD cancel freed in-flight leases");
        // A real outstanding epoch still owns both planes even after cancellation.
        renderer.setRenderCacheOptions(options);
        require(HidpiPreviewQualification::budget(renderer)==budget,"budget replaced before last GPU use completed");
        const auto quota=budget->reserve(resources::ResourceClass::kRecorded,options.maxBytes-budget->used()-bytes,true);require(bool(quota),"HD quota pressure");resources::ResourceLease pressure(budget,*quota);
        require(controller.begin(1,2,2,target.generation())&&controller.update(delta),"HD restart");
        const auto before=pixels(target,1024,768);const auto presents=target.presentCount();
        const auto result=renderer.renderPreview(target,controller.geometry(),style);
        require(result.code==BackendSubmissionCode::kRetry&&pixels(target,1024,768)==before&&target.presentCount()==presents,"HD pending quota published or destroyed feedback");
        completion->context->flushAndSubmit(GrSyncCpu::kYes);completion->service();require(gate.done,"HD real completion not observed");
        require(budget->completeGpuEpoch(*epoch),"HD acknowledge real held epoch");pressure.reset();renderer.serviceResourceRetirements();
        require(controller.renderIfDirty(style),"HD quota release failed progress");
        require(!controller.retireSession(99,target.generation()),"HD wrong retire accepted");
        require(controller.retireSession(2,target.generation()),"HD final retirement");
        completion->context->flushAndSubmit(GrSyncCpu::kYes);completion->service();renderer.serviceResourceRetirements();
        require(budget->used(resources::ResourceClass::kRaster)==0&&budget->used(resources::ResourceClass::kScratch)==0,"HD inactive final owner retains pixels without next stroke");
        SkiaRenderer tiny;options.maxEntryBytes=1024;tiny.setRenderCacheOptions(options);
        const auto prior=pixels(target,1024,768);auto geometry=controller.geometry();geometry.revision=1;geometry.surfaceGeneration=SurfaceGeneration{target.generation()};
        geometry.contours.push_back({});geometry.contours.back().session=1;geometry.contours.back().compactConfig=delta.compactConfig;geometry.contours.back().compactChunks=delta.compactChunks;
        require(tiny.renderPreview(target,geometry,style).code==BackendSubmissionCode::kRejected&&pixels(target,1024,768)==prior,"HD permanently impossible quota retries or writes");
        nlohmann::json row{{"actualStableLeaseBytes",bytes},{"actualScratchLeaseBytes",bytes},{"heldGPUCompletionObserved",gate.done},{"pendingQuotaPreservesPixels",true},{"recoveryAccepted",true},{"finalInactivePixelBytes",budget->used(resources::ResourceClass::kRaster)+budget->used(resources::ResourceClass::kScratch)},{"permanentQuotaRejected",true}};
        std::ofstream(output)<<row.dump(2)<<'\n';std::cout<<row.dump()<<'\n';
    }
    message(pool,"drain");
}
}
#endif
int main(int argc,char** argv)try{
#if defined(__APPLE__)
    if(argc==2&&std::string_view(argv[1])=="--mixed"){mixedPreview();return 0;}
    if(argc>=3&&std::string_view(argv[1])=="--pixels"){correctness(argv[2],false,argc>3?argv[3]:nullptr);return 0;}
    if(argc==3&&std::string_view(argv[1])=="--baseline-pixels"){correctness(argv[2],true);return 0;}
    if(argc==3&&std::string_view(argv[1])=="--lifecycle"){lifecycle(argv[2]);return 0;}
    throw std::runtime_error("expected --pixels, --baseline-pixels, --mixed or --lifecycle");
#else
    throw std::runtime_error("HD real GPU fixture requires Metal");
#endif
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
