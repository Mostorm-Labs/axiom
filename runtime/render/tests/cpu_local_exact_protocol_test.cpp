#define main cpuw6bPriorFixtureMain
#include "canonical_prepared_body_test.cpp"
#undef main
#include "../src/cpu_local_exact.hpp"
#include "../src/verified_erase_cuts.hpp"
#include "../src/selection_region_geometry_internal.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
using json=nlohmann::json;
semantic::EraseMaskGeometry sweep(double x,double y,double endX,double endY,unsigned n,double radius){
 std::vector<foundation::WorldPoint> trace;for(unsigned i=0;i<=n;++i)trace.push_back({float(x+(endX-x)*i/n),float(y+(endY-y)*i/n)});
 return *interaction::partialEraseGeometry(trace,{},radius);
}
int main(int argc,char** argv){try{
    require(argc==2,"output");json rows=json::array();
    auto budget=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{8U*1024U*1024U,16U*1024U*1024U});
    {
        const auto before = budget->used();
        {
            VerifiedEraseCuts projection;
            auto owner = std::make_shared<int>(17);
            projection.owner = owner;
            projection.generation = 10;
            projection.scene = 50;
            semantic::AddEraseMasksOp op;
            op.items.resize(2);
            for (auto& item : op.items) item.masks.push_back({{}, sweep(2,3,31,4,8,6)});
            const auto first = std::get<semantic::SweptCircleMask>(op.items.front().masks.front().geometry);
            require(projection.advance(owner,10,50,11,52,op,budget), "verified sweep lost on mask-only commit");
            require(projection.count == 1 && projection[0] == first, "shared projection duplicated");
            op.items.front().masks.front().geometry = sweep(5,5,63,11,8,6);
            require(!projection.advance(owner,11,52,12,53,op,budget), "per-object sweep accepted");
            op.items.back().masks = op.items.front().masks;
            require(!projection.advance(owner,11,51,12,53,op,budget), "stale scene");
            require(!projection.advance(owner,11,52,13,53,op,budget), "skipped generation");
            require(!projection.advance({},11,52,12,53,op,budget), "missing display owner");
            require(!projection.advance(std::make_shared<int>(17),11,52,12,53,op,budget), "other owner");
            require(!projection.advance(owner,11,52,12,53,op,{}), "unbudgeted sweep");
            require(projection.count == 1 && projection[0] == first, "failed projection mutated");
            require(projection.advance(owner,11,52,12,53,op,budget), "second sweep lost");
            require(projection.advance(owner,12,53,13,54,op,budget), "repeat sweep lost");
            op.items.clear();
            require(projection.count == 2 && projection[0] == first && projection[1] != first,
                    "projection borrowed expired history or repeated a cut");
            require(budget->used() > before, "projection storage not charged");
        }
        require(budget->used() == before, "projection lease leaked");
    }
    LocalExactCache cache;PreparedGeometryCache bodies;RenderCacheOptions limits;
    limits.maxBytes=8U*1024U*1024U;limits.sharedMaxBytes=16U*1024U*1024U;limits.maxEntryBytes=8U*1024U*1024U;
    auto entry=source();auto record=entry.record;record.kind=semantic::ObjectKind::kVectorStroke;record.kindVersion=3;
    {
        // A material-only stroke cannot be hit-tested as a contour. The
        // conservative caller needs its status, not pinned path history.
        auto target = record;
        target.content.update([](auto& content) {
            auto& c = std::get<semantic::CompactStrokeContent>(content).stroke.config;
            c.family = foundation::InkFamily::kChalk;
            c.algorithmVersion = 6;
            c.materialVersion = 7;
            c.materialResourceId = foundation::kInkChalkGrainEdgeResourceId;
            c.materialResourceSha256 = foundation::kInkChalkGrainEdgeResourceSha256;
        });
        target.eraseMasks.push_back({ObjectId::fromUint64(89), sweep(100,64,120,64,7,3)});
        EraseMaskPathCache queries;
        const auto probe = sweep(140,64,160,64,7,3);
        require(queries.query(target,probe,budget,limits.maxBytes)==SelectionGeometryHit::kUnsupported,
                "material contour fallback changed");
        require(!budget->used(),"material query retained unused mask history");
        target.content.update([](auto& content) {
            std::get<semantic::CompactStrokeContent>(content).stroke.knots.clear();
        });
        require(queries.query(target,probe,budget,limits.maxBytes)==SelectionGeometryHit::kInvalid,
                "invalid material bypassed validation");
    }
    auto query=sweep(100,64,120,64,64,3);auto index=cache.request(query,budget,limits.maxEntryBytes);require(bool(index),"query index");
    const auto remaining=16U*1024U*1024U-budget->used();const auto pressure=budget->reserve(resources::ResourceClass::kRecorded,remaining,true);require(bool(pressure),"pressure floor");
    auto job=std::make_unique<LocalExactJob>(record,index,cache,bodies,limits,budget);
    PreparationAllowance one;require(job->advance(one)==LocalExactStatus::kPending,"construction pressure must remain pending");
    budget->release(*pressure);bool recovered=false,imported=false;std::uint64_t serial=0;
    for(unsigned turn=0;turn<10000;++turn){PreparationAllowance allowance;allowance.limits.maxCoverageSteps=1;
        const auto status=job->advance(allowance);
        if(status==LocalExactStatus::kHit||status==LocalExactStatus::kMiss){recovered=true;break;}
        require(status!=LocalExactStatus::kInvalid,"resource retry became invalid");
        if(status!=LocalExactStatus::kNeedPiece)continue;
        const std::array<std::uint64_t,8> token{1,2,3,4,5,++serial,1,7};const auto request=job->encode(token);
        const auto decoded=cpuDecodeRequest(request);require(decoded&&decoded->piece&&decoded->fullCount==64,"piece full/range type");
        CpuExactPathJob worker(decoded->geometry);while(!worker.ready())require(worker.advance(8,2000),"worker progress");
        std::vector<std::uint8_t> output(128+worker.path().writeToMemory(nullptr));std::copy_n(request.begin(),128,output.begin());
        const auto word=[&](unsigned p,std::uint32_t n){for(unsigned i=0;i<4;++i)output[p+i]=n>>(8*i);};
        word(0,0x31525043);word(4,1);word(96,output.size()-128);word(100,3);worker.path().writeToMemory(output.data()+128);
        bool pending=false;auto wrong=token;++wrong[5];require(!job->import(output,wrong,&pending),"foreign token");
        auto fork=output;fork[108]^=1;require(!job->import(fork,token,&pending),"foreign range");
        fork=output;fork[116]^=1;require(!job->import(fork,token,&pending),"foreign full witness");
        fork=output;fork[12]^=1;require(!job->import(fork,token,&pending),"foreign primitive count");
        fork=output;fork[100]=2;require(!job->import(fork,token,&pending),"full result masquerading as piece");
        require(job->import(output,token,&pending)&&!pending,"valid piece import");
        require(!job->import(output,token,&pending),"duplicate piece import");imported=true;
        EraseMaskPathCache full;require(!full.lookup(query),"piece falsely published full path");
    }
    require(recovered&&imported,"same job did not recover constructor pressure");
    rows.push_back({{"constructor_pressure_same_job_recovered",true},{"typed_range_negatives",5},{"piece_not_full",true}});
    job.reset();index.reset();cache.clear();bodies.clear();require(budget->used()==0,"cancel/release resource leak");
    // A long negative query validates in bounded pieces and proves Miss without
    // ever requesting a whole path. A completely covered repeat is likewise a
    // complete-value no-op proof after validation, rather than budget exhaustion.
    auto generous=std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{256U*1024U*1024U,512U*1024U*1024U});
    LocalExactCache negativeCache;PreparedGeometryCache negativeBodies;
    limits.maxBytes=256U*1024U*1024U;limits.sharedMaxBytes=512U*1024U*1024U;limits.maxEntryBytes=64U*1024U*1024U;
    for(bool covered:{false,true}){
        auto longQuery=sweep(covered?100:50000,64,covered?120:51000,64,7200,3);
        auto target=record;if(covered)target.eraseMasks.push_back({ObjectId::fromUint64(99),longQuery});
        auto input=negativeCache.request(longQuery,generous,limits.maxEntryBytes);require(bool(input),"long negative index");
        LocalExactJob negative(target,input,negativeCache,negativeBodies,limits,generous);bool done=false;unsigned turns=0;
        for(;turns<20000;++turns){PreparationAllowance allowance;allowance.limits.maxCoverageSteps=1;
            const auto before=negative.statistics().validated;const auto status=negative.advance(allowance);
            require(negative.statistics().validated-before<=32,"validation drained complete history in one step");
            require(status!=LocalExactStatus::kNeedPiece&&status!=LocalExactStatus::kNeedFull,"negative eagerly requested union");
            if(status==LocalExactStatus::kMiss){done=true;break;}
            require(status==LocalExactStatus::kPending,"negative query incorrectly hit/invalid");
        }
        require(done&&turns>=225,"long negative progress or result");
        rows.push_back({{"case",covered?"complete-covered-noop":"long-disjoint-miss"},{"turns",turns},{"union_steps",negative.statistics().pieceUnions}});
    }
    negativeCache.clear();negativeBodies.clear();require(generous->used()==0,"negative cleanup");
    // An identical contour can occur on many distinct objects. Only the raw
    // intersection is reusable. The next object's masks can change the answer.
    {
        const auto cut=sweep(88,24,88,104,7,3);
        const auto input=negativeCache.request(cut,generous,limits.maxEntryBytes);
        auto run=[&](const RuntimeSceneRecord& r,LocalExactStatus expected,bool reused){
            LocalExactJob test(r,input,negativeCache,negativeBodies,limits,generous);
            for(unsigned i=0;i<10000;++i){
                PreparationAllowance allowance;
                auto status=test.advance(allowance);
                if(status==LocalExactStatus::kNeedPiece){
                    (void)test.advanceLocalPiece(allowance);
                    continue;
                }
                if(status==LocalExactStatus::kPending)continue;
                require(status==expected,"wrong result after contour reuse");
                if(reused)require(test.statistics().pieceHits>0,"repeated contour re-intersected");
                return;
            }
            require(false,"repeated contour did not finish");
        };
        auto target=record;
        run(target,LocalExactStatus::kHit,false);
        target.objectId=ObjectId::fromUint64(2);
        run(target,LocalExactStatus::kHit,true);
        target.eraseMasks.push_back({ObjectId::fromUint64(100),sweep(88,22,88,106,7,9)});
        run(target,LocalExactStatus::kMiss,true);
        run(record,LocalExactStatus::kHit,true);

        auto shortStroke=record;
        shortStroke.content.update([](auto& c){
            auto& knots=std::get<semantic::CompactStrokeContent>(c).stroke.knots;
            knots.resize(24);
            for(auto& k:knots)k.x+=86;
        });
        run(shortStroke,LocalExactStatus::kHit,false);
        auto marker=shortStroke;
        marker.content.update([](auto& c){
            std::get<semantic::CompactStrokeContent>(c).stroke.config.family=foundation::InkFamily::kMarker;
        });
        run(marker,LocalExactStatus::kHit,false);
        const auto builds=negativeBodies.statistics().builds;
        shortStroke.content.update([](auto& c){++std::get<semantic::CompactStrokeContent>(c).stroke.seed;});
        run(shortStroke,LocalExactStatus::kHit,false);
        require(negativeBodies.statistics().builds==builds,"identical deterministic contour rebuilt for seed");
        shortStroke.content.update([](auto& c){
            for(auto& k:std::get<semantic::CompactStrokeContent>(c).stroke.knots)k.y+=150;
        });
        run(shortStroke,LocalExactStatus::kMiss,false);
    }
    negativeCache.clear();negativeBodies.clear();require(generous->used()==0,"intersection cache lease");
    std::ofstream(argv[1])<<json{{"rows",rows},{"used_after_cleanup",budget->used()}}.dump(2)<<'\n';
    std::cout<<"local identity, constructor retry, cleanup verified\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
