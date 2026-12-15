// Actual SkiaInkLayers owns the draw-preparation pins in this regression.
#define main ownerExistingFixtureMain
#include "ur2d_selection_up_test.cpp"
#undef main
#include "canvas/semantic/snapshot.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include "../src/skia_mask_history.hpp"
namespace {
std::vector<RuntimeSceneRecord> captured(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);std::vector<std::uint8_t>b{std::istreambuf_iterator<char>(f),{}};auto d=semantic::SnapshotCodec::decode(b,semantic::SnapshotCapability::kAllWithCompactStrokeV1);require(d.ok(),"captured actual source");std::vector<RuntimeSceneRecord>out;for(const auto&o:d.snapshot->objects){RuntimeSceneRecord r;r.objectId=o.id;r.kind=o.kind;r.kindVersion=o.kind_version;r.content=o.content;r.transform=o.transform;r.eraseMasks=o.erase_masks;r.properties=o.properties;out.push_back(r);}return out;}
semantic::EraseMaskGeometry queryFor(const RuntimeSceneRecord&r,unsigned n,unsigned round){std::vector<foundation::WorldPoint> trace{{float(420-round*18),160}};for(unsigned i=1;i<=n;++i)trace.push_back({float(420-round*18+7*std::sin(i*.17)),float(160+170.*i/n)});return *interaction::partialEraseGeometry(trace,r.transform,16);}
json workDelta(const EraseMaskPathCache::Work&a,const EraseMaskPathCache::Work&b){return{{"memo_hits",b.equivalentQueryHits-a.equivalentQueryHits},{"history_denied",b.history.denied-a.history.denied},{"path_builds",b.builds-a.builds},{"query_unions",b.history.queryUnionOps-a.history.queryUnionOps},{"history_unions",b.history.historyUnionOps-a.history.historyUnionOps},{"local_bytes",b.bytes}};}
}
#include "../src/skia_ink_layers.hpp"
#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "../src/mask_residency_policy.hpp"

namespace {
constexpr std::size_t MiB = 1024U*1024U;

json exerciseOwners(const std::vector<RuntimeSceneRecord>& records, std::size_t entryLimit, bool expectPressure) {
    auto budget = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{256*MiB,512*MiB});
    auto pool = std::make_shared<SourceRetentionPool>();
    auto geometry = std::make_shared<PreparedGeometryCache>();
    geometry->setRetentionPool(pool);
    auto histories = std::make_shared<EraseMaskPathCache>();
    histories->setRetentionPool(pool);
    RenderCacheOptions options;
    options.maxBytes=256*MiB;
    options.sharedMaxBytes=512*MiB;
    options.maxEntryBytes=entryLimit;
    const auto capacity = maskResidencyPolicy(options).drawing;
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(256,128));
    require(bool(surface),"owner raster target");
    SkiaInkLayers layers;
    CompactCoverageTargets targets;
    targets.budget=budget;
    RenderCacheWork work;
    // An empty clip still pins real drawing histories, without rasterizing
    // forty full objects just to set up the exact-query working set.
    surface->getCanvas()->save();
    surface->getCanvas()->clipRect(SkRect::MakeEmpty());
    unsigned admitted=0;
    for(const auto& record : records) {
        ReferenceTraversalEntry e;
        e.record=record;
        e.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)};
        bool painted=false,pending=false;
        const auto body=geometry->get(e,options,budget,true);
        require(body && body->ready(),"actual body warm");
        if(layers.draw(*surface->getCanvas(),*surface,e,SkMatrix::I(),SkIRect::MakeWH(256,128),nullptr,
                       options,budget,pool,targets,work,painted,pending,geometry,body,histories)) ++admitted;
    }
    surface->getCanvas()->restore();
    require(admitted>=16,"real consumer did not retain history pressure");
    const auto before=histories->work();
    std::size_t retired=0,callbacks=0;
    histories->beginCohort([&]{
        ++callbacks;
        retired+=layers.retireIdleHistoryPreparation();
    });
    json decisions=json::array();
    const auto start=std::chrono::steady_clock::now();
    for(const auto& record : records) {
        const auto query=queryFor(record,160,5);
        decisions.push_back(unsigned(histories->query(record,query,budget,8*MiB,geometry.get(),&options)));
    }
    histories->endCohort();
    const auto after=histories->work();
    const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    require(before.bytes<=capacity && after.bytes<=capacity,"history exceeded its residency limit");
    require(callbacks==unsigned(expectPressure),"unexpected retirement count for exact-query cohort");
    require(expectPressure ? retired>0 && retired<=admitted : retired==0,"wrong history owners retired");
    require(after.equivalentQueryHits-before.equivalentQueryHits>=13,"lost repeated exact-query results");
    require(after.history.denied==before.history.denied,"exact query denied under owner pressure");
    json result{{"capacity",capacity},{"admitted_draw_owners",admitted},{"retired_owner_refs",retired},
        {"pressure_callbacks",callbacks},{"local_before",before.bytes},{"local_after",after.bytes},
        {"query_work",workDelta(before,after)},{"decisions",decisions},{"query_ms",elapsed}};
    layers.clear();
    histories->clear();
    geometry->clear();
    targets.clear();
    require(budget->used()==0,"real owner last lease leak");
    result["last_release_bytes"]=budget->used();
    return result;
}
}

int main(int argc,char** argv){try{
    require(argc==4,"usage initial history output");
    const auto records=captured(argv[2]);
    require(records.size()==40,"incomplete captured history");
    auto normal=exerciseOwners(records,64*MiB,false);
    // Admit the same drawing set but leave no spare space for exact paths.
    // The measured footprint follows platform and allocator layout changes.
    const auto pinned=normal.at("local_before").get<std::size_t>();
    require(pinned>=8*MiB && normal.at("local_after")>pinned,"capture did not grow beyond pinned histories");
    auto pressure=exerciseOwners(records,pinned,true);
    require(pressure.at("admitted_draw_owners")==normal.at("admitted_draw_owners"),"pressure changed the draw set");
    require(pressure.at("decisions")==normal.at("decisions"),"pressure changed exact decisions");
    for(std::size_t i=0;i<records.size();++i) {
        const auto hit=intersectEraseGeometryComponentOracle(records[i],queryFor(records[i],160,5));
        require((hit==SelectionGeometryHit::kHit||hit==SelectionGeometryHit::kMiss) &&
                pressure.at("decisions").at(i)==unsigned(hit),"exact owner decision differs from component oracle");
    }
    // Keep the existing pressure result fields for qualification consumers.
    pressure["unpressured"]=std::move(normal);
    std::ofstream(argv[3])<<pressure.dump(2)<<'\n';
    std::cout<<pressure.dump()<<'\n';
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
