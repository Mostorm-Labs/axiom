// Work regression: small adjacent draw ranges must not repeatedly compile the
// same immutable checkpoint. Pixel oracle is the original full contour mapper.
#define main postworkerPriorFixtureMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include <nlohmann/json.hpp>
#include <iostream>
namespace {
struct UsefulCheckpoint {
    std::size_t knot=0,count=0,ribbonFirst=0,ribbonLast=0,capFirst=0,capLast=0;
};
struct UsefulPasses {
    std::vector<UsefulCheckpoint> blocks;
    std::size_t ribbons=0,caps=0,ribbonInputs=0,capInputs=0;
};
UsefulPasses usefulPasses(const semantic::CompactStrokeContent& content){
    UsefulPasses result;
    ink::CompactContourCompiler compiler(content.stroke.config);
    const auto total=ink::compactLength(content.stroke.knots);
    // Exercise the existing forced 256-knot checkpoint realization. These
    // counts are actual emitted components, not a permissive 2*N allowance.
    for(std::size_t at=0;at<content.stroke.knots.size();at+=256){
        const auto count=std::min(std::size_t(256),content.stroke.knots.size()-at);
        ink::CompactContour contour;
        compiler.append(std::span(content.stroke.knots).subspan(at,count),total,contour);
        if(at+count==content.stroke.knots.size())compiler.finish(total,contour);
        const auto ribbons=contour.patches.empty()?0:contour.patches.size()-1;
        const auto caps=contour.caps.size();
        result.blocks.push_back({at,count,result.ribbons,result.ribbons+ribbons,result.caps,result.caps+caps});
        result.ribbons+=ribbons;result.caps+=caps;
        if(ribbons)result.ribbonInputs+=count;
        if(caps)result.capInputs+=count;
    }
    return result;
}
void invalidateScratch(const std::shared_ptr<const PreparedNavigationGeometry>& prepared){
    ExactComponentWork work;
    prepared->visitExact(SkRect::MakeLTRB(5000,5000,5001,5001),[](const auto&){return true;},work);
    require(work.replayKnots==0,"disjoint exact invalidation compiled a source block");
}
}
int main(int argc,char** argv){try{
    require(argc==2,"output");auto e=source();
    // Force the existing256-knot checkpoint realization through its entry cap.
    RenderCacheOptions options;options.maxBytes=8U*1024U*1024U;options.sharedMaxBytes=16U*1024U*1024U;options.maxEntryBytes=1024U*1024U;
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{options.maxBytes,options.sharedMaxBytes});
    PreparedGeometryCache cache;auto prepared=cache.get(e,options,budget,true);require(prepared&&prepared->exactValidated(),"checkpoint body");
    const auto beforeBytes=budget->used();
    auto actual=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1800,180));
    auto full=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1800,180));
    for(auto* surface:{actual.get(),full.get()})surface->getCanvas()->clear(SK_ColorBLACK);
    const auto& stroke=std::get<CompactStrokeReferenceCommand>(e.command).content.get().stroke;
    drawCompactContourCoverageToSkCanvas(*full->getCanvas(),stroke.config,ink::compileCompactContour(stroke.config,stroke.knots));
    const auto& content=std::get<CompactStrokeReferenceCommand>(e.command).content.get();
    const auto useful=usefulPasses(content);
    require(useful.caps==2,"smooth fixture must have only its true two endpoint caps");
    require(useful.ribbonInputs==stroke.knots.size(),"smooth fixture has an unexpected empty ribbon block");
    // No caller primitive means no source work, even inside a visible block.
    const auto empty=prepared->drawContour(*actual->getCanvas(),useful.ribbons/2,0);
    require(empty.compiledKnots==0&&empty.primitivesTested==0&&empty.primitivesDrawn==0,
        "EMPTY_DRAW_RANGE_COMPILED_CHECKPOINT");
    PreparedGeometryDraw work;
    for(std::size_t first=0;first<prepared->primitiveCount();first+=32){
        const auto slice=prepared->drawContour(*actual->getCanvas(),first,32);
        work.compiledKnots+=slice.compiledKnots;work.primitivesDrawn+=slice.primitivesDrawn;
    }
    auto info=SkImageInfo::Make(1800,180,kRGBA_8888_SkColorType,kPremul_SkAlphaType);
    std::vector<std::uint8_t> a(1800*180*4),b(a.size());
    require(actual->readPixels(info,a.data(),7200,0,0)&&full->readPixels(info,b.data(),7200,0,0),"readback");
    const bool equal=a==b;
    nlohmann::json result{{"knots",stroke.knots.size()},{"primitives",prepared->primitiveCount()},
        {"compiled_knots",work.compiledKnots},{"useful_ribbon_inputs",useful.ribbonInputs},{"useful_cap_inputs",useful.capInputs},{"pixels_equal",equal},{"budget_before",beforeBytes},{"budget_after",budget->used()}};
    // Exact visits use the same scratch. They must invalidate any memoized draw
    // block; drawing afterward must compile the requested block again, exactly.
    (void)prepared->drawContour(*actual->getCanvas(),0,32);
    actual->getCanvas()->clear(SK_ColorBLACK);
    ExactComponentWork exact;prepared->visitExact(SkRect::MakeLTRB(1300,0,1420,150),[](const auto&){return true;},exact);
    const auto resumed=prepared->drawContour(*actual->getCanvas(),0,32);
    result["exact_visit_replay_knots"]=exact.replayKnots;result["draw_after_exact_compiled_knots"]=resumed.compiledKnots;
    require(equal,"checkpoint reuse changed pixels/order");
    require(work.compiledKnots>0,"fixture did not select checkpoint realization");
    require(work.compiledKnots<=useful.ribbonInputs+useful.capInputs,
        "ADJACENT_DRAW_RANGES_COMPILED_EMPTY_OR_REPEATED_PASS");
    require(exact.replayKnots>0&&resumed.compiledKnots>0,"exact/draw scratch invalidation");
    for(std::size_t first=32;first<prepared->primitiveCount();first+=32)prepared->drawContour(*actual->getCanvas(),first,32);
    require(actual->readPixels(info,a.data(),7200,0,0)&&a==b,"exact visit left wrong cached checkpoint output");
    // The only cap passes in this smooth stroke are its first/last blocks.
    // A one-cap request must compile exactly that block, never empty middle
    // checkpoints or all history. Reset the shared scratch without any draw.
    std::uint64_t capOnlyInputs=0;
    for(const auto& block:useful.blocks)for(auto cap=block.capFirst;cap<block.capLast;++cap){
        invalidateScratch(prepared);
        const auto slice=prepared->drawContour(*actual->getCanvas(),useful.ribbons+cap,1);
        require(slice.compiledKnots==block.count&&slice.primitivesTested==1&&slice.primitivesDrawn==1,
            "SINGLE_CAP_REQUEST_COMPILED_UNRELATED_CHECKPOINT");
        capOnlyInputs+=slice.compiledKnots;
    }
    require(capOnlyInputs==useful.capInputs,"cap-only input allowance is not based on nonempty cap blocks");
    actual->getCanvas()->save();actual->getCanvas()->clipRect(SkRect::MakeLTRB(650,0,750,180));
    require(prepared->nextVisiblePrimitive(*actual->getCanvas(),useful.ribbons)==prepared->primitiveCount(),
        "EMPTY_CAP_BLOCK_CLAIMED_VISIBLE_PRIMITIVE");
    actual->getCanvas()->restore();
    require(budget->used()==beforeBytes,"checkpoint scratch reuse increased resident bytes");
    invalidateScratch(prepared);
    actual->getCanvas()->clear(SK_ColorBLACK);
    std::uint64_t ribbonOnlyInputs=0;
    for(std::size_t first=0;first<useful.ribbons;first+=32){
        const auto slice=prepared->drawContour(*actual->getCanvas(),first,std::min(std::size_t(32),useful.ribbons-first));
        ribbonOnlyInputs+=slice.compiledKnots;
    }
    require(ribbonOnlyInputs==useful.ribbonInputs,"RIBBON_PASS_RECOMPILED_OR_SKIPPED_CHECKPOINT");
    // A complete exact enumeration must visit only blocks that actually have
    // a component in that pass; empty cap blocks authorize no compilation.
    ExactComponentWork complete;
    prepared->visitExact(SkRect::MakeLTRB(-100,-100,1800,180),[](const auto&){return true;},complete);
    require(complete.replayKnots==useful.ribbonInputs+useful.capInputs,
        "EXACT_ENUMERATION_COMPILED_EMPTY_PASS");
    // Local exact decisions can yield after each component. They must resume
    // in the same order, without replaying a checkpoint per intersection.
    const auto demand = SkRect::MakeLTRB(620, 0, 740, 150);
    std::vector<SkPath> reference;
    ExactComponentWork once, sliced;
    prepared->visitExact(demand, [&](const SkPath& path) {
        reference.push_back(path);
        return true;
    }, once);
    require(reference.size() > 32, "fixture needs a dense intersection");
    std::size_t cursor = 0;
    SkPath next;
    for (const auto& path : reference)
        require(prepared->nextExact(demand, cursor, next, sliced) && next == path,
                "sliced exact visit changed contour order");
    require(!prepared->nextExact(demand, cursor, next, sliced), "sliced exact visit duplicated a path");
    require(sliced.replayKnots <= once.replayKnots && sliced.materializedPaths <= once.materializedPaths,
            "sliced exact visit rebuilt a previous component");
    result["ribbon_only_compiled_knots"]=ribbonOnlyInputs;
    result["cap_only_compiled_knots"]=capOnlyInputs;
    result["cap_request_block_inputs"]=nlohmann::json::array();
    for(const auto& block:useful.blocks)if(block.capFirst!=block.capLast)
        result["cap_request_block_inputs"].push_back(block.count);
    result["complete_exact_replay_knots"]=complete.replayKnots;
    result["empty_draw_compiled_knots"]=empty.compiledKnots;
    result["cap_only_no_history_scan"]=true;
    result["empty_cap_blocks_skipped"]=true;
    result["budget_after_all_probes"]=budget->used();
    require(budget->used()==beforeBytes,"useful pass probes changed resident budget");
    std::ofstream(argv[1])<<result.dump(2)<<'\n';std::cout<<result.dump()<<'\n';
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
