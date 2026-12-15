#pragma once

// Share the existing private Metal renderer fixture and no-cache oracle.
#define main sharedBodyPriorFixtureMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include <nlohmann/json.hpp>

#if defined(__APPLE__)
namespace {
FramePlan reusePlan(unsigned copies, unsigned tails, unsigned dpr=1,
                    std::uint64_t generation=1, bool unique=false, double opacity=.55) {
    auto e=source();
    auto content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    content.stroke.config.opacity=opacity;
    for(std::size_t i=0;i<content.stroke.knots.size();++i){
        auto& knot=content.stroke.knots[i];
        knot.x=20.+200.*i/(content.stroke.knots.size()-1);
        knot.y=64+30*std::sin(i*.023);
    }
    semantic::ObjectRecord object;
    object.id=ObjectId::fromUint64(1);
    object.kind=semantic::ObjectKind::kVectorStroke;
    object.kind_version=3;
    object.content=content;
    semantic::SweptCircleMask history;
    history.segments={{{{70,25},4},{{70,105},4},{70,45},{70,85}}};
    object.erase_masks={{ObjectId::fromUint64(500),history}};
    e.record=projectRuntimeScene({&object,1},semantic::SemanticGeneration{1}).records.front();
    e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(e.record.content)};
    auto base=renderPlan(e,1,dpr,generation);
    auto draw=base.referenceDrawList;
    for(unsigned i=0;i<copies;++i){
        auto next=e;
        next.record.objectId=ObjectId::fromUint64(i+1);
        if(unique){next.record.transform.tx=i*.03125;next.record.transform.ty=i*.015625;}
        if(tails){
            semantic::SweptCircleMask active;
            for(unsigned j=0;j<tails;++j)
                active.segments.push_back({{{110.+j*4,25},5},{{110.+j*4,105},5},{110.+j*4,45},{110.+j*4,85}});
            next.presentationEraseActive=true;
            next.presentationEraseMasks={{ObjectId::fromUint64(800+i),active}};
        }
        if(i==0)draw.entries[1]=next;
        else draw.entries.push_back(std::move(next));
    }
    return {base.frame,std::move(draw),{},false,true};
}

std::vector<std::uint8_t> reusePixels(NativeMetalTarget& target) {
    const auto acquired=target.acquire();
    auto* s=acquired.frame.surface;
    std::vector<std::uint8_t> pixels(s->width()*s->height()*4);
    target.release();
    require(target.readbackRgba(pixels).code==BackendSubmissionCode::kAccepted,"read pixels");
    return pixels;
}

void drainCanonical(SkiaRenderer& renderer,NativeMetalTarget& target,const FramePlan& plan,const RenderPreparationBudget& budget){
    for(unsigned i=0;i<12000;++i){
        const auto r=renderer.renderFrame(target,plan,nullptr,&budget);
        if(r.code==BackendSubmissionCode::kAccepted)return;
        require(r.code==BackendSubmissionCode::kRetry,"canonical rejected");
        renderer.serviceResourceRetirements();
    }
    require(false,"canonical no progress");
}

void prepareMaterial(SkiaRenderCache& cache,NativeMetalTarget& target,SkSurface& surface,
                     const FramePlan& plan,std::uint64_t resource=0) {
    RenderPreparationBudget slice;
    for(unsigned n=0;n<10000;++n) {
        cache.begin(plan,&target,surface,resource);
        PreparationAllowance allowance(slice);
        const auto status=cache.prepare(*surface.getCanvas(),plan,slice,nullptr,nullptr,&allowance);
        if(status==SkiaRenderCache::Preparation::kReady)return;
        require(status==SkiaRenderCache::Preparation::kPending ||
                status==SkiaRenderCache::Preparation::kResourcePending,"cache refused material");
    }
    require(false,"cache material stalled");
}

void finishPixelEpoch(resources::ResourceBudgetManager& budget, std::uint64_t epoch,
                      NativeMetalCompletion& completion) {
    require(budget.endGpuEpoch(epoch),"close pixel epoch");
    completion.context->flushAndSubmit(GrSyncCpu::kYes);
    require(budget.completeGpuEpoch(epoch) && budget.used()==0,"last GPU or source lease leaked");
}
} // namespace
#endif
