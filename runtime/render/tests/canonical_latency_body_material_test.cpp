#include "shared_body_fixture.hpp"
#include <iostream>
using nlohmann::json;
namespace {
#if defined(__APPLE__)
FramePlan maskPlan(unsigned copies,unsigned variant){
 auto base=reusePlan(copies,0);auto draw=base.referenceDrawList;
 for(std::size_t i=1;i<draw.entries.size();++i){auto& e=draw.entries[i];
  auto mask=std::as_const(e.record.eraseMasks).front();auto& segment=std::get<semantic::SweptCircleMask>(mask.geometry).segments.front();
  segment.p0.position.x+=i*8;segment.p1.position.x+=i*8;segment.control1.x+=i*8;segment.control2.x+=i*8;
  mask.id=ObjectId::fromUint64(1000+i);e.record.eraseMasks={mask};
  if(variant==1){auto added=mask;added.id=ObjectId::fromUint64(2000+i);auto& s=std::get<semantic::SweptCircleMask>(added.geometry).segments.front();s.p0.position.x+=30;s.p1.position.x+=30;s.control1.x+=30;s.control2.x+=30;e.record.eraseMasks.push_back(added);}
  if(variant==2)e.record.eraseMasks.clear();
  if(variant==3){auto changed=mask;std::get<semantic::SweptCircleMask>(changed.geometry).segments.front().p0.radius=10;auto second=mask;second.id=ObjectId::fromUint64(3000+i);std::get<semantic::SweptCircleMask>(second.geometry).segments.front().p0.radius=9;e.record.eraseMasks={changed,second};}
  if(variant==4){auto changed=mask;std::get<semantic::SweptCircleMask>(changed.geometry).segments.front().p0.radius=10;auto second=mask;second.id=ObjectId::fromUint64(3000+i);std::get<semantic::SweptCircleMask>(second.geometry).segments.front().p0.radius=9;e.record.eraseMasks={second,changed};}
 }
 return {base.frame,std::move(draw),{},false,true};
}
void bodyLeaseIdentity(bool checkPixels){
    const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");
    auto completion=std::make_shared<NativeMetalCompletion>();
    GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};
    completion->context=GrDirectContexts::MakeMetal(backend);
    NativeMetalTarget target(completion), reference(completion);
    require(target.resize(256,128).code==BackendSubmissionCode::kAccepted &&
            reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"body lease targets");
    auto acquired=target.acquire();
    auto budget=std::make_shared<resources::ResourceBudgetManager>();
    auto prepared=std::make_shared<PreparedGeometryCache>();
    auto pool=std::make_shared<SourceRetentionPool>();
    prepared->setRetentionPool(pool);
    SkiaRenderCache cache;
    cache.budget=budget;
    cache.sourcePool=pool;
    cache.preparedGeometry=prepared;
    cache.options.maxEntries=16;
    const auto finish=[&](const FramePlan& plan,std::uint64_t resource=0){
        prepareMaterial(cache,target,*acquired.frame.surface,plan,resource);
    };
    const auto bodies=[&]{return cache.navigationBodies()->navigationBodyWork();};
    SkiaRenderer oracle;
    RenderCacheOptions direct;
    direct.enabled=false;
    oracle.setRenderCacheOptions(direct);
    const auto compare=[&](const FramePlan& plan){
        require(drawReferencePlanToSkCanvas(*acquired.frame.surface->getCanvas(),plan,nullptr,nullptr,true,&cache).code==
                BackendSubmissionCode::kAccepted,"cached body composition");
        if(!checkPixels)return;
        require(oracle.renderFrame(reference,plan).code==BackendSubmissionCode::kAccepted,"uncached body composition");
        require(reusePixels(target)==reusePixels(reference),"translated or cropped material differs from Direct");
    };
    const auto first=maskPlan(8,0);
    finish(first);
    const auto cold=bodies();
    require(cold.bytes>0 && cold.builds==1 && cold.entries==1,"copies did not share a resident body");
    const auto masked=maskPlan(8,1);
    const auto coldSteps=cache.work.preparationCoverageSteps;
    finish(masked);
    require(cache.work.preparationCoverageSteps==coldSteps && bodies().builds==cold.builds &&
            bodies().hits>cold.hits,"mask change did not reuse the shared body");

    enum class Change { Fractional, Seed, Integer, Zoom, Expose, Resource };
    for(auto change : {Change::Fractional,Change::Seed,Change::Integer,Change::Zoom,Change::Expose,Change::Resource}) {
        auto draw=masked.referenceDrawList;
        auto& entry=draw.entries.back();
        if(change==Change::Fractional)entry.record.transform.tx+=.125;
        if(change==Change::Seed){
            entry.record.content.update([](auto& c){++std::get<semantic::CompactStrokeContent>(c).stroke.seed;});
            entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
        }
        if(change==Change::Integer)draw.worldToView.tx+=1;
        // At double density only the demanded crop is built. An integer
        // translation beyond that crop must not qualify its unknown pixels.
        if(change==Change::Zoom || change==Change::Expose)
            draw.worldToView={2,0,0,2,change==Change::Zoom ? 0.F : -160.F,-64};
        FramePlan changed{masked.frame,std::move(draw),{},false,true};
        const auto before=bodies();
        const auto steps=cache.work.preparationCoverageSteps;
        finish(changed,change==Change::Resource ? 1 : 0);
        const auto after=bodies();
        const auto delta=cache.work.preparationCoverageSteps-steps;
        std::cout<<"body change="<<unsigned(change)<<" steps="<<delta<<" builds="<<after.builds
                 <<" hits="<<after.hits<<" bytes="<<after.bytes<<std::endl;
        if(change==Change::Integer){
            require(delta==0 && after.builds==before.builds && after.hits>before.hits,
                    "integer shift did not reuse complete coverage");
        }else{
            require(delta>0 && (change==Change::Resource ? after.builds==1 : after.builds>before.builds),
                    "body identity, crop or resource change reused stale coverage");
        }
        compare(changed);
    }
    auto emptyDraw=first.referenceDrawList;
    emptyDraw.entries.clear();
    FramePlan empty{first.frame,std::move(emptyDraw),{},false,true};
    finish(empty,1);
    const auto bytes=bodies().bytes;
    require(bytes>0 && bodies().entries==1 && cache.work.entries==0,"source removal lost or retained the wrong pixels");
    const auto epoch=budget->beginGpuEpoch();
    require(bool(epoch),"body epoch");
    cache.clear();
    prepared->clear();
    const auto pending=budget->snapshot(resources::ResourceClass::kRaster).pendingRelease;
    require(pending>=bytes && bodies().bytes==0,"shared GPU bytes retired before completion");
    finishPixelEpoch(*budget,*epoch,*completion);
    target.release();
}
void maskChangeWork(bool checkPixels, const std::string& output){
 const auto device=MTLCreateSystemDefaultDevice(),queue=message(device,"newCommandQueue");auto completion=std::make_shared<NativeMetalCompletion>();GrMtlBackendContext backend{sk_cfp<GrMTLHandle>(device),sk_cfp<GrMTLHandle>(queue)};completion->context=GrDirectContexts::MakeMetal(backend);
 NativeMetalTarget target(completion),reference(completion);
 require(target.resize(256,128).code==BackendSubmissionCode::kAccepted,"body target");
 if(checkPixels)require(reference.resize(256,128).code==BackendSubmissionCode::kAccepted,"body pixel reference");
 SkiaRenderer candidate,oracle;RenderCacheOptions limits;limits.maxEntries=16;candidate.setRenderCacheOptions(limits);RenderCacheOptions disabled;disabled.enabled=false;oracle.setRenderCacheOptions(disabled);RenderPreparationBudget slice;slice.maxCoverageSteps=1;
 const auto initial=maskPlan(8,0);
 drainCanonical(candidate,target,initial,slice);
 const auto cold=candidate.renderCacheWork();
 json report={{"cold8copies_steps",cold.preparationCoverageSteps},{"rows",json::array()}};
 require(cold.preparationCoverageSteps>0,"empty cold coverage workload");
 bool workPass=true;
 for(unsigned variant=1;variant<=4;++variant){
  const auto plan=maskPlan(8,variant);
  require(plan.referenceDrawList.entries.size()==9,"backdrop and eight ink copies required");
  const auto presents=target.presentCount();
  const auto before=candidate.renderCacheWork();
  drainCanonical(candidate,target,plan,slice);
  const auto after=candidate.renderCacheWork();
  require(target.presentCount()==presents+1,"mask-only demand was not presented once");
  const auto steps=after.preparationCoverageSteps-before.preparationCoverageSteps;
  json row={{"variant",variant},{"coverage_steps_delta",steps},{"GPU_tiles_delta",after.gpuCoverageTiles-before.gpuCoverageTiles}};
  if(checkPixels){
   require(oracle.renderFrame(reference,plan).code==BackendSubmissionCode::kAccepted,"original no cache body mask reference");
   auto a=reusePixels(target),b=reusePixels(reference);
   std::vector<bool> edges(256*128,false);
   for(const auto& e:plan.referenceDrawList.entries)if(std::holds_alternative<CompactStrokeReferenceCommand>(e.command)){
    auto edge=workingSetEdges(e,1);
    for(std::size_t i=0;i<edges.size();++i)edges[i]=edges[i]||edge[i];
   }
   std::size_t failures=0;
   for(std::size_t i=0;i<a.size();++i)if(!edges[i/4]&&std::abs(int(a[i])-int(b[i]))>2)++failures;
   row["nonAAfailures"]=failures;
   require(!failures,"body mask pixel order/opacity mismatch");
  }
  report["rows"].push_back(row);
  workPass&=steps==0;
 }
 require(report["rows"].size()==4,"incomplete mask-change sequence");
 report["mask_only_work_pass"]=workPass;
 if(checkPixels)std::ofstream(output)<<report.dump(2)<<'\n';
 std::cout<<report.dump()<<std::endl;
 require(workPass,"CANONICAL_MASK_CHANGE_REPLAYS_UNCHANGED_BODY_COVERAGE");
}
#endif
}
int main(int argc,char** argv){try{require(argc==2,"output");
#if defined(__APPLE__)
const bool core=std::string_view(argv[1])=="--core";
maskChangeWork(!core,argv[1]);
bodyLeaseIdentity(!core);
#endif
return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
