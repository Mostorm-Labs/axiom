// Actual renderer work regression. The independent null-cache renderer retains
// the original primitive/mask/alpha/order evaluation as pixel oracle.
#include "shared_body_fixture.hpp"
#include <iostream>
#include <filesystem>
namespace {
#if defined(__APPLE__)
void materialLifetimes(const std::filesystem::path& output,bool core){
    const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();
    GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);
    NativeMetalTarget target(completion);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"lease target");auto acquired=target.acquire();
    auto budget=std::make_shared<resources::ResourceBudgetManager>();auto prepared=std::make_shared<PreparedGeometryCache>();auto pool=std::make_shared<SourceRetentionPool>();prepared->setRetentionPool(pool);
    SkiaRenderCache cache;cache.budget=budget;cache.sourcePool=pool;cache.preparedGeometry=prepared;cache.options.maxEntries=8;
    // Keep the last of eight copies visible even over seven identical strokes.
    const auto plan=reusePlan(8,0,1,target.generation(),false,.2);
    auto* canvas=acquired.frame.surface->getCanvas();
    const auto complete=[&](const FramePlan& p){prepareMaterial(cache,target,*acquired.frame.surface,p);};
    complete(plan);const auto pixels=cache.work.retainedBytes;require(pixels>0&&cache.work.entries==8,"alias material fixture");
    const auto coverage=cache.work.preparationCoverageSteps;
    auto oneDraw=plan.referenceDrawList;oneDraw.entries.erase(oneDraw.entries.begin()+1,oneDraw.entries.end()-1);
    FramePlan one{plan.frame,std::move(oneDraw),{},false,true};complete(one);
    require(cache.hasPixels(one.referenceDrawList.entries.back())&&cache.work.retainedBytes==pixels&&cache.work.preparationCoverageSteps==coverage,"deleting source aliases retired still-live pixels");
    const auto epoch=budget->beginGpuEpoch();require(bool(epoch),"lease epoch");cache.clear();prepared->clear();
    require(budget->used(resources::ResourceClass::kRaster)>0&&budget->snapshot(resources::ResourceClass::kRaster).pendingRelease>0,"last alias released active GPU pixels early");
    finishPixelEpoch(*budget,*epoch,*completion);
    // Real semantic IDs remain distinct. Start from a warm aliased material
    // for every existing variant, then assert both invalidation work and pixels.
    nlohmann::json rows=nlohmann::json::array();
    NativeMetalTarget reference(completion);require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"invalidation reference");
    SkiaRenderer oracle;RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
    for(unsigned variant=0;variant<7;++variant){
        auto originalDraw=plan.referenceDrawList;
        if(variant==5)for(auto& e:originalDraw.entries)if(std::holds_alternative<CompactStrokeReferenceCommand>(e.command)){
            auto second=std::as_const(e.record.eraseMasks).front();second.id=ObjectId::fromUint64(902);
            auto& segment=std::get<semantic::SweptCircleMask>(second.geometry).segments.front();segment.p0.radius=7;segment.p1.radius=7;e.record.eraseMasks.push_back(second);
        }
        const FramePlan original{plan.frame,std::move(originalDraw),{},false,true};complete(original);
        require(drawReferencePlanToSkCanvas(*canvas,original,nullptr,nullptr,true,&cache).code==
                BackendSubmissionCode::kAccepted,"original material draw");
        const auto originalPixels=core?std::vector<std::uint8_t>{}:reusePixels(target);
        const auto before=cache.work;
        const auto bodies=cache.navigationBodies()->navigationBodyWork();
        auto draw=original.referenceDrawList;
        auto& e=draw.entries.back();
        if(variant==0){
            semantic::SweptCircleMask additional;
            additional.segments={{{{110,25},6},{{110,105},6},{110,45},{110,85}}};
            e.record.eraseMasks.push_back({ObjectId::fromUint64(900),additional});
        }
        if(variant==1)e.record.eraseMasks.clear();
        if(variant==2){auto mask=std::as_const(e.record.eraseMasks).front();std::get<semantic::SweptCircleMask>(mask.geometry).segments.front().p0.radius=8;e.record.eraseMasks={mask};}
        if(variant==3)e.record.transform.tx+=.125;
        if(variant==4){e.record.content.update([](auto& c){++std::get<semantic::CompactStrokeContent>(c).stroke.seed;});e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(e.record.content)};}
        if(variant==5)std::swap(e.record.eraseMasks[0],e.record.eraseMasks[1]);
        if(variant==6){e.record.content=semantic::ObjectContent{e.record.content.get()};e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(e.record.content)};}
        FramePlan changed{plan.frame,std::move(draw),{},false,true};complete(changed);
        const auto delta=cache.work.preparationCoverageSteps-before.preparationCoverageSteps;
        const auto groups=cache.work.rasterizedGroups-before.rasterizedGroups;
        const auto after=cache.navigationBodies()->navigationBodyWork();
        const bool changedBody=variant==3 || variant==4;
        const bool changedMasks=variant<=2 || variant==5;
        if(changedBody){
            require(delta>0 && after.builds>bodies.builds,"fractional transform or seed reused a stale body");
        }else{
            require(delta==0 && after.builds==bodies.builds,"unchanged coverage was rerasterized");
        }
        if(changedMasks)require(after.hits>bodies.hits && groups>0,"changed masks did not recomposite the shared body");
        if(variant==6)require(groups==0,"equal immutable allocation rebuilt material");
        require(drawReferencePlanToSkCanvas(*canvas,changed,nullptr,nullptr,true,&cache).code==BackendSubmissionCode::kAccepted,"cache material draw");
        if(core){
            rows.push_back({{"variant",variant},{"coverage_steps_delta",delta},{"material_groups_delta",groups},
                            {"body_hits_delta",after.hits-bodies.hits}});
        }else{
            require(oracle.renderFrame(reference,changed).code==BackendSubmissionCode::kAccepted,"independent changed material");
            const auto actual=reusePixels(target),expected=reusePixels(reference);std::vector<bool> edge(256*128,false);
            for(const auto& entry:changed.referenceDrawList.entries)if(std::holds_alternative<CompactStrokeReferenceCommand>(entry.command)){
                const auto local=workingSetEdges(entry,1);for(std::size_t i=0;i<edge.size();++i)edge[i]=edge[i]||local[i];}
            std::size_t errors=0,exact=0;for(std::size_t i=0;i<actual.size();++i){exact+=actual[i]!=expected[i];if(!edge[i/4]&&std::abs(int(actual[i])-int(expected[i]))>2)++errors;}
            require(errors==0 && exact==0,"material invalidation changed independent pixels");
            if(variant<=2)require(actual!=originalPixels,"visible erase edit did not change the material");
            rows.push_back({{"variant",variant},{"coverage_steps_delta",delta},{"material_groups_delta",groups},
                {"body_hits_delta",after.hits-bodies.hits},{"pixels_changed",actual!=originalPixels},
                {"exact_channel_differences",exact},{"non_AA_failures",errors}});
        }
        cache.clear();
        prepared->clear();
        require(budget->used()==0,"material variant leaked a lease");
    }
    target.release();std::ofstream(output)<<nlohmann::json{{"single_pixel_lease",true},{"last_alias_survived_source_removal",true},{"GPU_release_after_completion",true},{"variants",rows}}.dump(2)<<'\n';
}
void mechanism(const std::string& mode,const std::filesystem::path& output,bool core){
    auto pool=message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")),"alloc"),"init");
    nlohmann::json result;bool pass=true;
    {
        const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);require(bool(completion->context),"Metal");
        if (mode=="v1-erase") {
            const auto strip = SkIRect::MakeWH(2048,256);
            const auto full = SkIRect::MakeWH(3840,2160);
            V1LayerBatch batch;
            require(!batch.startLayer(full) && !batch.startLayer(full),"disabled V1 batching");
            batch = V1LayerBatch{true};
            for (int i=0; i<4; ++i)
                require(!batch.startLayer(strip),"V1 bounded layers flushed early");
            require(!batch.startLayer(SkIRect::MakeEmpty()) && batch.startLayer(strip),
                    "V1 layer area did not bound queued work");
            require(!batch.startLayer(strip),"V1 flushed layers counted twice");
            batch = V1LayerBatch{true};
            require(!batch.startLayer(full) && batch.startLayer(strip),"oversized V1 layer did not progress");
            NativeMetalTarget target(completion),reference(completion);
            require(target.resize(768,384).code==BackendSubmissionCode::kAccepted,"V1 target");
            require(reference.resize(768,384).code==BackendSubmissionCode::kAccepted,"V1 oracle");
            SkiaRenderer candidate, oracle;
            RenderCacheOptions disabled;disabled.enabled=false;
            oracle.setRenderCacheOptions(disabled);
            std::uint64_t version=0;
            const auto draw=[&](int cut,double shift=0,double dy=0,bool overlap=false,bool wide=false) {
                ++version;
                semantic::CompactStrokeContent content;
                content.stroke.seed=1;
                content.stroke.config.opacity=.61;
                content.stroke.knots={{14,19,9800},{99,57+dy,26000},{198,44,42000},{239,116,33000}};
                if(wide)content.stroke.knots={{4,62,35000},{110,70,41000},{249,62,38000}};
                semantic::ObjectRecord stroke;
                stroke.id=ObjectId::fromUint64(75);
                stroke.kind=semantic::ObjectKind::kVectorStroke;
                stroke.kind_version=3;
                stroke.content=content;
                stroke.transform.tx=shift;
                if (cut) {
                    const double x=cut;
                    semantic::SweptCircleMask history;
                    history.segments={{{{x,4},7},{{x,124},7},{x,44},{x,84}}};
                    stroke.erase_masks={{ObjectId::fromUint64(500),history}};
                }
                const semantic::SemanticGeneration generation{version};
                auto projected=projectRuntimeScene({&stroke,1},generation);
                auto& record=projected.records.front();
                ReferenceTraversalEntry entry{record,true,CompactStrokeReferenceCommand{
                    scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)}};
                FrameState frame{ViewId{1},CameraState{{128,64},1,0,CameraGeneration{1}},{0,0,256,128},
                    {256,128,768,384,3,1},generation,SceneRevision{version},
                    SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{version},{0,0,256,128}};
                ReferenceDrawList list{frame};list.viewportClip={0,0,256,128};list.entries.push_back(std::move(entry));
                if(overlap){
                    stroke.id=ObjectId::fromUint64(76);
                    content.stroke.config.color={.65,.23,.17,.8};
                    stroke.transform.ty=3;
                    stroke.content=content;
                    auto other=projectRuntimeScene({&stroke,1},generation);
                    auto& next=other.records.front();
                    list.entries.push_back(ReferenceTraversalEntry{next,true,CompactStrokeReferenceCommand{
                        scene::ImmutableValue<semantic::CompactStrokeContent>::alias(next.content)}});
                }
                foundation::DocumentBackground background;
                if(overlap||wide)background.color={.84F,.81F,.73F,1};
                FramePlan plan{frame,std::move(list),background,false,true};
                if(overlap){
                    require(candidate.renderFrame(target,plan).code==BackendSubmissionCode::kAccepted,"V1 repair");
                    // A fresh renderer follows the same individual object
                    // isolation and rounding, but has no prior frame to repair.
                    SkiaRenderer fresh;
                    require(fresh.renderFrame(reference,plan).code==BackendSubmissionCode::kAccepted,"V1 repair oracle");
                    auto pixels=reusePixels(target);
                    auto raw=reusePixels(reference);
                    require(pixels==raw,"V1 repaired overlap differs");
                    return pixels;
                }
                RenderPreparationBudget slice;slice.maxCoverageSteps=1;
                drainCanonical(candidate,target,plan,slice);
                // A cold masked stroke uses Direct, while clean ink normally
                // passes through a premultiplied crop. Keep that rounding
                // step in the undo oracle, with no prior coverage available.
                if (cut) {
                    require(oracle.renderFrame(reference,plan).code==BackendSubmissionCode::kAccepted,"V1 direct");
                } else {
                    SkiaRenderer fresh;
                    drainCanonical(fresh,reference,plan,slice);
                }
                auto pixels=reusePixels(target);
                require(pixels==reusePixels(reference),"V1 coverage changed cold pixels");
                return pixels;
            };
            const auto erased=draw(82);
            const auto cold=candidate.renderCacheWork();
            require(cold.roundCoverageBuilds>1,"masked V1 did not retain coverage");
            require(draw(0)!=erased,"undo did not restore ink");
            const auto undo=candidate.renderCacheWork();
            require(undo.roundCoverageHits>cold.roundCoverageHits,"undo rebuilt V1 coverage");
            require(draw(82)==erased,"redo changed mask pixels");
            require(draw(185)!=erased,"changed mask reused erased pixels");
            const auto warm=candidate.renderCacheWork();
            require(warm.roundCoverageBuilds==cold.roundCoverageBuilds &&
                    warm.roundCoverageHits>undo.roundCoverageHits,"redo rebuilt the unchanged body");
            draw(82,.25);
            const auto moved=candidate.renderCacheWork();
            require(moved.roundCoverageBuilds>warm.roundCoverageBuilds,"stale V1 grid");
            draw(82,.25,17);
            require(candidate.renderCacheWork().roundCoverageBuilds>moved.roundCoverageBuilds,"stale V1 geometry");
            candidate.clearRenderCache();
            const auto empty=candidate.renderCacheWork();
            require(draw(82)==erased && candidate.renderCacheWork().roundCoverageBuilds>empty.roundCoverageBuilds,
                    "cleared V1 coverage survived");
            RenderCacheOptions tiny;tiny.maxEntryBytes=16;
            candidate.setRenderCacheOptions(tiny);
            const auto limited=candidate.renderCacheWork();
            require(draw(82)==erased && candidate.renderCacheWork().roundCoverageBuilds==limited.roundCoverageBuilds,
                    "V1 budget fallback changed output");
            candidate.setRenderCacheOptions(RenderCacheOptions{});
            const auto original=draw(0,0,0,true);
            const auto seam=draw(85,0,0,true);
            require(seam!=original && draw(94,0,0,true)!=seam,"V1 mask replacement");
            require(draw(0,0,0,true)==original,"V1 undo pixels");
            require(draw(85,0,0,true)==seam,"V1 redo pixels");
            // V1 and V2 round coverage use the same box shader. Compare
            // the clipped V1 raster against the unclipped rectangle for
            // both diagonals, mirrored axes and a partially visible tile.
            for (const float scale : {.25F, 1.F, 2.625F, 3.F, 8.F, -2.F}) {
                const auto raster = [&](std::uint32_t algorithm) {
                    auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,256));
                    auto* canvas=surface->getCanvas();
                    canvas->clear(SK_ColorBLACK);
                    canvas->translate(127.3F,120.2F);
                    canvas->scale(scale,2.5F);
                    foundation::InkBrushConfig brush;
                    brush.algorithmVersion=algorithm;
                    const foundation::InkKnot points[]={{-150,-60,100},{15,32,50000},{27,-29,32768},
                        {-36,26,19000},{-97,-9,32123},{180,25,12000}};
                    drawCompactCoverageToSkCanvas(*canvas,brush,points);
                    SkPixmap map;
                    require(surface->peekPixels(&map),"CPU coverage read");
                    return std::vector<std::uint32_t>(map.addr32(),map.addr32()+256*256);
                };
                require(raster(1)==raster(2),"V1 clip changed coverage");
            }
            // A repeated preview join is a real disk for preview compositing,
            // but is absent from the committed sequence. Cross both tile seams.
            {
                auto previewBudget=std::make_shared<resources::ResourceBudgetManager>();
                auto canonicalBudget=std::make_shared<resources::ResourceBudgetManager>();
                RenderCacheOptions limits;
                RenderCacheWork stats;
                V1CoverageCache staging, committed;
                semantic::CompactStrokeContent ink;
                auto& line=ink.stroke;
                line.seed=92;
                line.config.opacity=.43;
                line.knots={{12,5,2000},{83,78,62000},{135,92,12000},{203,17,33000}};
                auto repeated=line.knots;
                repeated.insert(repeated.begin()+2,line.knots[1]);
                const auto matrix=SkMatrix::Scale(3,3);
                auto* stage=staging.stage(line.seed,line.config,repeated,matrix,limits,previewBudget);
                require(stage && stage->knots()==line.knots,"preview did not collapse joins");
                const auto render=[&](const auto& points,V1Coverage* cache){
                    auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(639,303));
                    auto& canvas=*surface->getCanvas();
                    canvas.clear(0xff7284a1);
                    canvas.setMatrix(matrix);
                    for(int n=0;n<2;++n)
                        drawCompactStrokeToSkCanvas(canvas,line.config,points,line.seed,nullptr,nullptr,nullptr,
                            false,nullptr,nullptr,nullptr,false,foundation::BoardColorMode::kLight,cache);
                    SkPixmap map;
                    require(surface->peekPixels(&map),"V1 staging pixels");
                    return std::vector<std::uint32_t>(map.addr32(),map.addr32()+639*303);
                };
                require(render(repeated,stage)==render(repeated,nullptr),"preview changed under staging");
                semantic::ObjectRecord source;
                source.id=ObjectId::fromUint64(71);
                source.kind=semantic::ObjectKind::kVectorStroke;
                source.kind_version=3;
                source.content=ink;
                const auto projected=projectRuntimeScene({&source,1},semantic::SemanticGeneration{1});
                const auto& record=projected.records.front();
                ReferenceTraversalEntry entry{record,true,CompactStrokeReferenceCommand{
                    scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)}};
                auto shifted=matrix;
                shifted.postTranslate(.25F,0);
                auto* stale=committed.get(entry,shifted,limits,canonicalBudget,stats,true);
                require(stale,"V1 metadata");
                committed.importPreview(*stale,staging,line.seed);
                require(!staging.empty() && !stale->lookup(0,0,256,256),"stale transform accepted");
                auto* body=committed.get(entry,matrix,limits,canonicalBudget,stats,true);
                require(body,"V1 import metadata");
                committed.importPreview(*body,staging,line.seed);
                require(staging.empty() && !previewBudget->used(),"preview leases survived transfer");
                require(!body->lookup(0,0,255,256),"wrong edge extent");
                require(render(line.knots,body)==render(line.knots,nullptr),"V1 committed overlap changed");
                require(stats.roundCoverageHits>=6 && !stats.roundCoverageBuilds,"V1 handoff rerasterized");
                committed.clear();
                require(!canonicalBudget->used(),"V1 transfer leaked quota");
                limits.roundTextureBytes=128*1024;
                auto* exact=committed.get(entry,matrix,limits,canonicalBudget,stats,true);
                auto tile=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,256));
                require(exact && tile,"pack fixture");
                for(int i=0;i<4;++i){
                    tile->getCanvas()->clear(0xff222222U+i*0x111111U);
                    require(bool(exact->remember(i*256,0,*tile)),"pack input");
                }
                auto epoch=canonicalBudget->beginGpuEpoch();
                require(bool(epoch),"pack epoch");
                int lane=-1;
                auto* ctx=completion->context.get();
                require(!exact->packed(ctx,0,0,256,256,lane),"pack ignored low quota");
                limits.roundTextureBytes=512*1024;
                exact=committed.get(entry,matrix,limits,canonicalBudget,stats,true);
                for(int i=0;i<4;++i){
                    require(exact && exact->packed(ctx,i*256,0,256,256,lane) && lane==i,"pack lane");
                }
                require(stats.roundTextureUploads==1 && stats.roundTextureHits==3 &&
                        stats.roundTextureUploadBytes==256*256*4,"pack accounting");
                require(canonicalBudget->endGpuEpoch(*epoch),"end pack epoch");
                require(!exact->packed(ctx,0,0,256,256,lane),"retention without epoch");
                committed.clear();
                require(canonicalBudget->used()>0,"in-flight pack lost charge");
                ctx->flushAndSubmit(GrSyncCpu::kYes);
                require(canonicalBudget->completeGpuEpoch(*epoch) && !canonicalBudget->used(),"pack retirement");
                // An over-budget stroke must not switch a resident masked
                // crop to Direct merely because its first tile fitted.
                limits.roundTextureBytes=0;
                limits.maxBytes=400*1024;
                auto* partial=committed.get(entry,matrix,limits,canonicalBudget,stats,true);
                require(partial && partial->remember(0,0,*tile),"partial prefix missing");
                require(!partial->remember(256,0,*tile),"partial fixture did not exhaust quota");
                require(!committed.get(entry,matrix,limits,canonicalBudget,stats,false),
                        "partial coverage changed mask rounding");
                require(partial->lookup(0,0,256,256)!=nullptr,"prefix reuse lost");
                committed.clear();
                require(!canonicalBudget->used(),"partial prefix leaked quota");
            }
            // First contact must keep the same clip, premultiplication and
            // coverage interpolation after a mask replacement across a seam.
            RenderCacheOptions packed;
            packed.roundTextureBytes=2*1024*1024;
            require(candidate.setRenderCacheOptions(packed),"packed V1 limits");
            const auto across=draw(82,0,0,false,true);
            const auto beforePack=candidate.renderCacheWork();
            const auto nextCut=draw(90,0,0,false,true);
            require(nextCut!=across,"V1 seam was not cut");
            require(draw(82,0,0,false,true)==across,"V1 seam repair did not restore prior mask");
            const auto afterPack=candidate.renderCacheWork();
            require(afterPack.roundTextureUploads>beforePack.roundTextureUploads &&
                    afterPack.roundTextureHits>beforePack.roundTextureHits,"V1 texture not shared");
            require(afterPack.roundRepairFrames>beforePack.roundRepairFrames,"V1 repair was bypassed");
            require(afterPack.roundRepairPixels-beforePack.roundRepairPixels<2*768*384,"full frame repair");
            // A streamed prefix is disposable while scratch still contains a
            // partial body. Compare both handoffs with an independent rebuild.
            const auto layers=[&](bool masked){
                const semantic::SemanticGeneration generation{++version};
                FrameState frame{ViewId{1},CameraState{{128,64},1,0,CameraGeneration{1}},{0,0,256,128},
                    {256,128,768,384,3,1},generation,SceneRevision{version},
                    SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{version},{0,0,256,128}};
                ReferenceDrawList list{frame};
                list.viewportClip={0,0,256,128};
                for(int i=0;i<12;++i){
                    semantic::CompactStrokeContent content;
                    content.stroke.seed=i+1;
                    content.stroke.config.opacity=.61;
                    const double y=10+9*i;
                    content.stroke.knots={{4,y,35000},{110,y+7,41000},{249,y,38000}};
                    semantic::ObjectRecord stroke;
                    stroke.id=ObjectId::fromUint64(500+i);
                    stroke.kind=semantic::ObjectKind::kVectorStroke;
                    stroke.kind_version=3;
                    stroke.content=content;
                    if(masked&&i==2){
                        semantic::SweptCircleMask cut;
                        cut.segments={{{{85,22},6},{{85,39},6},{85,30},{85,35}}};
                        stroke.erase_masks={{ObjectId::fromUint64(825),cut}};
                    }
                    auto projected=projectRuntimeScene({&stroke,1},generation);
                    auto& rec=projected.records.front();
                    list.entries.push_back(ReferenceTraversalEntry{rec,true,CompactStrokeReferenceCommand{
                        scene::ImmutableValue<semantic::CompactStrokeContent>::alias(rec.content)}});
                }
                foundation::DocumentBackground paper;
                paper.color={.84F,.81F,.73F,1};
                return FramePlan{frame,std::move(list),paper,false,true};
            };
            for(bool interrupted:{false,true}){
                SkiaRenderer stream,rebuild;
                auto cap=packed;
                cap.maxBytes=384*1024;
                cap.maxEntryBytes=128*1024;
                require(stream.setRenderCacheOptions(cap),"streaming budget");
                cap.roundTextureBytes=0;
                require(rebuild.setRenderCacheOptions(cap),"rebuild budget");
                const auto clean=layers(false);
                RenderPreparationBudget slice;
                slice.maxGroups=1;
                if(interrupted){
                    for(int i=0;i<6;++i){
                        require(stream.renderFrame(target,clean,nullptr,&slice).code==BackendSubmissionCode::kRetry,
                                "prefix already completed");
                        stream.serviceResourceRetirements();
                    }
                }else drainCanonical(stream,target,clean,slice);
                const auto cut=layers(true);
                drainCanonical(stream,target,cut,slice);
                drainCanonical(rebuild,reference,cut,slice);
                const auto stats=stream.renderCacheWork();
                require(stats.roundRepairFrames==1 && stats.roundRepairPixels>0 &&
                        stats.roundRepairPixels<768*192,"missed first isolated V1 repair");
                require(reusePixels(target)==reusePixels(reference),"first V1 repair changed pixels");
                const auto undone=layers(false);
                drainCanonical(stream,target,undone,slice);
                drainCanonical(rebuild,reference,undone,slice);
                require(reusePixels(target)==reusePixels(reference),"V1 streamed undo changed pixels");
            }
            result["failure"]="V1 erase coverage";
            result["cold_tiles"]=cold.roundCoverageBuilds;
            result["warm_hits"]=warm.roundCoverageHits;
        } else if(mode=="preview-prefix" || mode=="preview-gles"){
            // Exercise both preview policies with the real Metal test context.
            struct PreviewTarget final : NativeMetalTarget {
                using NativeMetalTarget::NativeMetalTarget;
                bool android=false, preserving=true;
                RenderTargetInfo describe() const noexcept override {
                    auto info=NativeMetalTarget::describe();
                    info.backend=android?RenderTargetBackend::kOpenGL:RenderTargetBackend::kD3D12;
                    if(android){
                        info.profileId="native-gles-preview";
                        info.capabilities.supportsPartialUpdate=preserving;
                    }
                    return info;
                }
            } target(completion);
            NativeMetalTarget reference(completion);
            target.android=mode=="preview-gles";
            const int width=target.android?3840:256, height=target.android?2160:128;
            require(target.resize(width,height).code==BackendSubmissionCode::kAccepted &&
                    reference.resize(width,height).code==BackendSubmissionCode::kAccepted,"preview targets");
            SkiaRenderer candidate,oracle;
            if(target.android) require(candidate.setRenderCacheOptions(RenderCacheOptions{}),"mobile budget");
            PreviewSurfaceController controller(candidate,target);
            PreviewGeometry g;
            PreviewStyleOverride style;
            auto compare=[&]{
                ++g.revision;
                const auto start=candidate.compactWork().generatedKnots;
                require(candidate.renderPreview(target,g,style).code==BackendSubmissionCode::kAccepted &&
                        oracle.renderPreview(reference,g,style).code==BackendSubmissionCode::kAccepted,"preview draw");
                require(reusePixels(target)==reusePixels(reference),"prefix differs from full preview");
                return candidate.compactWork().generatedKnots-start;
            };
            for(unsigned i=0;i<12;++i){
                require(controller.begin(1,i+1,1,target.generation()),"preview begin");
                ink::BrushPreviewDelta c;
                c.revision=i+1;c.compactConfig.emplace();
                auto tail=std::make_shared<ink::BrushPreviewDelta::Chunk>();
                const double offset=target.android?(i/3)*243.:0.;
                tail->knots={{12,offset+12.+i*7,30000},{210,offset+110.-i*7,35000}};
                c.compactChunks=tail;
                require(controller.update(c),"preview update");
                g=controller.geometry();
                require(compare()<=4,"unchanged preview prefix replayed");
            }
            if(target.android){
                // The changing tail crosses tile boundaries and old ink.
                auto replacement=std::make_shared<ink::BrushPreviewDelta::Chunk>();
                replacement->knots={{10,50,30000},{700,500,35000}};
                g.contours.back().compactChunks=replacement;
                require(compare()==2,"tail replacement replayed stable ink");
                auto frame=target.acquire();
                frame.frame.surface->getCanvas()->clear(SK_ColorRED);
                target.release();
                require(compare()==24,"changed destination reused");
                style.overrideOpacity=true;
                style.opacityMultiplier=.37F;
                require(compare()==24,"opacity change reused");
                require(compare()==0,"translucent preview replayed");
                ++g.documentEpoch;
                require(compare()==24,"document boundary reused");
                auto other=std::make_shared<NativeMetalCompletion>();
                // Copy the owning handles. Adopting the same raw device and queue
                // twice releases them while the original context still uses them.
                GrMtlBackendContext otherBackend = backend;
                other->context=GrDirectContexts::MakeMetal(otherBackend);
                require(bool(other->context),"alternate Metal context");
                PreviewTarget alternate(other);
                alternate.android=true;
                require(alternate.resize(width,height).code==BackendSubmissionCode::kAccepted,"alternate target");
                require(candidate.renderPreview(alternate,g,style).code==BackendSubmissionCode::kAccepted &&
                        reusePixels(alternate)==reusePixels(reference),"context switch pixels");
                require(compare()==24,"returned context reused stale ink");
            }
            std::swap(g.contours[1],g.contours[3]);
            require(compare()==24,"reordered prefix reused");
            style.green=.1F;
            require(compare()==24,"tint change reused");
            g.viewport.translationX=3;
            require(compare()==24,"pan reused");
            g.contours.erase(g.contours.begin());
            require(compare()==22,"retired stroke survived");
            candidate.clearCompactCache();
            require(compare()==22,"evicted preview reused");
            if(target.android){
                target.preserving=false;
                require(compare()==22,"nonpreserving target reused");
                target.preserving=true;
                auto& last=g.contours.back();
                last.compactConfig->algorithmVersion=4;
                auto vectorTail=[&](double y){
                    auto chunk=std::make_shared<ink::BrushPreviewDelta::Chunk>();
                    chunk->knots={{11,y,30000},{402,y+60,35000},{810,y,31000}};
                    chunk->contour=ink::compileCompactContour(*last.compactConfig,chunk->knots);
                    last.compactChunks=chunk;
                    ++last.revision;
                };
                vectorTail(75);
                compare();
                vectorTail(600);
                require(compare()<=3,"mixed V4 tail replayed V1 strokes");
                require(candidate.compactWork().retainedBytes<=32U*1024*1024,"preview budget");
                // Oversize damage must fall back without dropping ink.
                auto diagonal=std::make_shared<ink::BrushPreviewDelta::Chunk>();
                diagonal->knots={{0,0,30000},{3800,2100,35000}};
                last.compactConfig->algorithmVersion=1;
                last.compactChunks=diagonal;
                require(compare()==22,"oversize tail retained");
            }
            result["failure"]="preview prefix";
        }else if(mode=="rotation"){
            NativeMetalTarget target(completion),alternate(completion);
            require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
                    alternate.resize(256,128).code==BackendSubmissionCode::kAccepted,"drawable pair");
            SkiaRenderer renderer;
            RenderCacheOptions options;
            options.maxEntries=8;
            renderer.setRenderCacheOptions(options);
            RenderPreparationBudget slice;
            const auto original=reusePlan(8,0);
            auto draw=original.referenceDrawList;
            draw.entries.erase(draw.entries.begin()); // Exclude the shape backdrop.
            const FramePlan plan{original.frame,std::move(draw),{},false,true};
            drainCanonical(renderer,target,plan,slice);
            const auto expected=reusePixels(target);
            const auto before=renderer.renderCacheWork();
            require(before.rasterizedGroups>0,"missing cold rasterization");

            // Keep the provider address and generation stable while rotating
            // between unrelated drawables in the same GPU context.
            alternate.acquire().frame.surface->getCanvas()->clear(SK_ColorMAGENTA);
            alternate.release();
            std::swap(target,alternate);
            drainCanonical(renderer,target,plan,slice);
            const auto after=renderer.renderCacheWork();
            require(reusePixels(target)==expected,"rotated drawable lost pixels");
            require(after.rasterizedGroups==before.rasterizedGroups &&
                    after.preparationCoverageSteps==before.preparationCoverageSteps,
                    "drawable rotation rerasterized unchanged ink");
            require(target.advanceGeneration().code==BackendSubmissionCode::kAccepted,"surface generation");
            const auto renewed=reusePlan(8,0,1,target.generation());
            auto updated=renewed.referenceDrawList;
            updated.entries.erase(updated.entries.begin());
            drainCanonical(renderer,target,{renewed.frame,std::move(updated),{},false,true},slice);
            require(renderer.renderCacheWork().rasterizedGroups>after.rasterizedGroups,
                    "new surface generation reused old crops");
            result["failure"]="drawable rotation";
            result["cold_groups"]=before.rasterizedGroups;
            result["rotation_groups"]=after.rasterizedGroups-before.rasterizedGroups;
        }else if(mode=="canonical"){
            std::uint64_t one=0;for(unsigned copies:{1U,8U}){
                NativeMetalTarget target(completion),reference(completion);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"targets");
                SkiaRenderer renderer,oracle;RenderCacheOptions options;options.maxEntries=copies; // Force original whole-body job rather than per-object tile layers.
                renderer.setRenderCacheOptions(options);RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
                const auto plan=reusePlan(copies,0);RenderPreparationBudget slice;slice.maxCoverageSteps=1;drainCanonical(renderer,target,plan,slice);
                require(oracle.renderFrame(reference,plan).code==BackendSubmissionCode::kAccepted,"independent original reference");auto actual=reusePixels(target),expected=reusePixels(reference);auto edges=workingSetEdges(plan.referenceDrawList.entries[1],1);std::size_t errors=0;for(std::size_t j=0;j<actual.size();++j)if(!edges[j/4]&&std::abs(int(actual[j])-int(expected[j]))>2)++errors;const bool equal=errors==0;const auto w=renderer.renderCacheWork();
                if(copies==1)one=w.preparationCoverageSteps;
                result["rows"].push_back({{"copies",copies},{"coverage_steps",w.preparationCoverageSteps},{"body_builds",w.preparedBodyBuilds},{"pixels_equal",equal},{"CPU_tiles",w.cpuCoverageTiles}});
                require(equal,"canonical original pixels changed");if(copies==8)pass=w.preparationCoverageSteps<=one+8;
            }
            result["failure"]="IDENTICAL_CANONICAL_MATERIAL_REPLAYED_PER_OBJECT";
        }else if(mode=="warm"){
            NativeMetalTarget target(completion),reference(completion);require(target.resize(256,128).code==BackendSubmissionCode::kAccepted&&reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"targets");
            SkiaRenderer renderer,oracle;RenderCacheOptions limited;limited.maxEntries=2;renderer.setRenderCacheOptions(limited);RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);
            const auto plan=reusePlan(2,0);RenderPreparationBudget slice;drainCanonical(renderer,target,plan,slice);const auto before=renderer.renderCacheWork();const auto erase=reusePlan(2,1);EditingOverlay overlay(erase.frame);
            for(unsigned i=0;i<12000;++i){auto r=renderer.renderTransientOverlay(target,erase,&overlay);if(r.code==BackendSubmissionCode::kAccepted)break;require(r.code==BackendSubmissionCode::kRetry&&i<11999,"warm transient no progress");renderer.serviceResourceRetirements();}
            const auto after=renderer.renderCacheWork();
            result={{"coverage_tiles",after.gpuCoverageTiles-before.gpuCoverageTiles},{"body_builds",after.preparedBodyBuilds-before.preparedBodyBuilds},{"failure","LIVE_ERASE_DISCARDED_QUALIFIED_CANONICAL_PIXELS"}};
            if(core){
                require(after.hits>before.hits&&after.preparedBodyBuilds==before.preparedBodyBuilds,"warm source not reused");
            }else{
                require(oracle.renderTransientOverlay(reference,erase,&overlay).code==BackendSubmissionCode::kAccepted,"transient oracle");
                require(reusePixels(target)==reusePixels(reference),"warm erase original pixels changed");
                result["pixels_equal"]=true;
            }
            pass=after.gpuCoverageTiles==before.gpuCoverageTiles;
        }else if(mode=="cold"){
            NativeMetalTarget target(completion);SkiaRenderer renderer;require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"warm body target");RenderPreparationBudget slice;drainCanonical(renderer,target,reusePlan(1,0),slice);const auto presents=target.presentCount();require(target.resize(1024,512).code==BackendSubmissionCode::kAccepted,"target");const auto plan=reusePlan(32,1,4,target.generation(),true);EditingOverlay overlay(plan.frame);
            const auto initial=reusePixels(target);const auto before=renderer.renderCacheWork();const auto r=renderer.renderTransientOverlay(target,plan,&overlay);const auto w=renderer.renderCacheWork();
            result={{"status",unsigned(r.code)},{"coverage_tiles",w.gpuCoverageTiles},{"coverage_steps",w.preparationCoverageSteps},{"provider_unchanged",reusePixels(target)==initial},{"failure","COLD_TRANSIENT_BYPASSED_AGGREGATE_ALLOWANCE"}};
            pass=r.code==BackendSubmissionCode::kRetry&&target.presentCount()==presents&&reusePixels(target)==initial&&w.preparationCoverageSteps-before.preparationCoverageSteps<=4096;
            unsigned attempts=1;for(;attempts<12000;++attempts){renderer.serviceResourceRetirements();const auto next=renderer.renderTransientOverlay(target,plan,&overlay);if(next.code==BackendSubmissionCode::kAccepted)break;require(next.code==BackendSubmissionCode::kRetry,"cold retry rejected");}
            result["completed_attempts"]=attempts;result["completed_present_count"]=target.presentCount();require(attempts<12000&&target.presentCount()==presents+1,"cold transient never converged");
        }else require(false,"mode");
    }
    message(pool,"drain");result["work_regression_pass"]=pass;std::ofstream(output)<<result.dump(2)<<'\n';std::cout<<result.dump()<<'\n';require(pass,result["failure"].get<std::string>().c_str());
}
#endif
}
int main(int argc,char** argv){try{
require(argc==3||(argc==4&&std::string_view(argv[3])=="--core"&&
        (std::string_view(argv[1])=="leases"||std::string_view(argv[1])=="warm")),"mode output [--core]");
#if defined(__APPLE__)
if(std::string_view(argv[1])=="leases")materialLifetimes(argv[2],argc==4);else mechanism(argv[1],argv[2],argc==4);
#endif
return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
