#include "canvas/render/damage_tracker.hpp"
#include "canvas/render/render_group_manager.hpp"
#include "canvas/render/render_cache.hpp"
#include "../src/navigation_pixel_validity.hpp"
#include "../src/source_retention.hpp"
#include <iostream>
#include <stdexcept>
using namespace canvas;
namespace {
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void damage(){
    render::DamageTracker tracker;
    const render::VisualContribution old{{0,0,10,10},true,false},moved{{100,0,110,10},true,false};
    const std::vector<render::VisualContributionDelta> changes{{ObjectId::fromUint64(1),old,moved}};
    const auto result=tracker.collect(SceneRevision{1},SceneRevision{2},changes);
    require(!result.fullRedraw&&result.rects.size()==2&&result.exactUnionArea==200&&result.damageArea==200,"ordinary move promotes global damage or fills empty world");
    const auto collapsed=render::DamageTracker{1}.collect(SceneRevision{1},SceneRevision{2},changes);
    require(collapsed.rects.size()==1&&collapsed.exactUnionArea==200&&collapsed.damageArea==1100,"bounded merge shrank damage");
    for(const auto& delta:std::vector<render::VisualContributionDelta>{
        {ObjectId::fromUint64(1),std::nullopt,old},{ObjectId::fromUint64(1),old,std::nullopt},
        {ObjectId::fromUint64(1),old,render::VisualContribution{{0,0,10,10},false,false}}}){
        const auto d=tracker.collect(SceneRevision{1},SceneRevision{2},{&delta,1});
        require(d.damageArea==100&&!d.fullRedraw,"create/delete/hide loses old or new extent");
    }
    auto dependent=changes;dependent.front().after->requiresBackdrop=true;
    require(tracker.collect(SceneRevision{1},SceneRevision{2},dependent).fullRedraw,"unbounded backdrop accepted as local");
    std::vector<render::VisualContributionDelta> offscreen;
    for(unsigned i=0;i<10000;++i)offscreen.push_back({ObjectId::fromUint64(i+1),std::nullopt,render::VisualContribution{{10000.F+i*10,0,10005.F+i*10,10},true,false}});
    const auto d=tracker.collect(SceneRevision{1},SceneRevision{2},offscreen);
    require(d.rects.size()<=64&&!d.fullRedraw&&d.inputRectCount==10000&&d.exactUnionArea==-1,"offscreen batch lost bounded metadata");
    SceneRecord before;before.objectId=ObjectId::fromUint64(1);before.flags=SceneRecordFlags::kVisible;before.worldBounds={0,0,10,10};
    auto after=before;after.worldBounds={20,0,30,10};
    SceneDelta scene;scene.generationFrom=SceneRevision{1};scene.generationTo=SceneRevision{2};
    scene.mutations={{SceneMutationKind::kUpdate,before.objectId,before,after}};
    const auto fromScene=tracker.collect(scene);
    require(fromScene.before==SceneRevision{1}&&fromScene.after==SceneRevision{2}&&fromScene.exactUnionArea==200,"SceneDelta bridge changed generation or visual contributions");
}
render::ReferenceTraversalEntry source(){
    render::ReferenceTraversalEntry value;value.record.objectId=ObjectId::fromUint64(1);
    value.record.kindVersion=1;value.record.worldBounds={0,0,20,20};value.record.content=semantic::ShapeContent{1,20,20};
    value.command=render::ShapeReferenceCommand{std::get<semantic::ShapeContent>(value.record.content.get())};return value;
}
void regionCapacityAndSourceOwnership() {
    render::internal::NavigationRegions regions;
    for (std::size_t i = 0; i < regions.areas.size(); ++i) {
        const auto x = static_cast<float>(i * 2);
        require(regions.add({x,0,x+1,1}) && regions.count == i+1, "disjoint region not stored");
    }
    const auto full = regions.areas;
    require(!regions.add({100,0,101,1}) && regions.count == full.size() && regions.areas == full,
            "full region list accepted or overwrote disjoint damage");
    require(regions.add(full.front()) && regions.areas == full, "covered damage consumed a slot");

    render::internal::SourceRetentionPool pool;
    auto budget = std::make_shared<resources::ResourceBudgetManager>();
    auto foreign = std::make_shared<resources::ResourceBudgetManager>();
    auto entry = source();
    auto content = pool.getContent(entry.record.content, budget, true);
    require(content && !pool.getContent(entry.record.content, {}, true) && !pool.get(entry, {}, true),
            "content requires a budget");
    scene::SharedVector<semantic::EraseMaskRecord> masks;
    require(!pool.getMasks(masks, foreign, true) && !pool.lookupMasks(masks, foreign) &&
            !pool.getContent(scene::ImmutableValue<semantic::ShapeContent>{}, foreign, true) &&
            pool.getContent(entry.record.content, budget, true) == content, "empty source rebound the pool");
    masks.push_back({ObjectId::fromUint64(2), semantic::SweptCircleMask{}});
    auto mask = pool.getMasks(masks, budget, true);
    require(mask && !pool.getMasks(masks, {}, true) && !pool.lookupMasks(masks, {}) &&
            pool.lookupMasks(masks, budget) == mask, "mask lookup lost its owner");
    auto distinct = pool.get(entry, budget, true);
    require(distinct && distinct->size() == 2, "distinct command content lost its lease");
    entry.command = render::ShapeReferenceCommand{scene::ImmutableValue<semantic::ShapeContent>::alias(entry.record.content)};
    auto aliased = pool.get(entry, budget, true);
    require(aliased && aliased->size() == 1 && aliased->front() == content, "alias needs exactly one lease");
    require(!pool.lookupMasks(masks, foreign), "mask lease crossed budgets");
    const auto rebound = pool.getMasks(masks, foreign, true);
    require(rebound && rebound != mask, "mask not admitted under the new budget");
}
void imageDamage() {
    render::RenderGroupManager manager;
    const WorldRect clip{0, 0, 100, 100};
    auto image = source();
    semantic::ImageContent content;
    content.resource_id = semantic::ResourceId{ObjectId::fromUint64(7)};
    content.width = content.height = content.intrinsic_width = content.intrinsic_height = 20;
    image.record.kind = semantic::ObjectKind::kImage;
    image.record.content = content;
    image.record.visualBounds = image.record.geometryBounds = image.record.worldBounds;
    image.command = render::ImageReferenceCommand{content};
    image.contributesPixels = true;
    std::vector<render::ReferenceTraversalEntry> entries{image};
    auto unrelated = source();
    unrelated.record.objectId = ObjectId::fromUint64(2);
    entries.push_back(unrelated);
    (void)manager.update(entries, clip, 1, true);
    auto added = image;
    added.record.objectId = ObjectId::fromUint64(3);
    entries.insert(entries.begin() + 1, added);
    const auto insert = manager.update(entries, clip, 1, true);
    require(insert.local.bounded && insert.local.imageOnly && insert.local.imageCount == 1 &&
            insert.contributions.size() == 1 && insert.contributions.front().objectId == added.record.objectId,
            "image insertion damaged unchanged higher sources");
    const auto before = manager.find(unrelated.record.objectId)->revisions;
    const auto id = content.resource_id.value;
    require(manager.invalidateImages({&id, 1}), "image references were lost");
    const auto changed = manager.update(entries, clip, 1, true);
    require(changed.contributions.size() == 2 && changed.local.imageOnly && changed.local.imageCount == 4 &&
            manager.find(unrelated.record.objectId)->revisions == before,
            "publication must invalidate only the two image references");
    entries.erase(entries.begin() + 1);
    const auto remove = manager.update(entries, clip, 1, true);
    require(remove.contributions.size() == 1 && remove.local.imageOnly && remove.local.imageCount == 1,
            "removing a repeated image lost the underlying source");
    added.record.transform.tx = 10;
    added.record.worldBounds = {10, 0, 30, 20};
    entries.insert(entries.begin() + 1, added);
    const auto shifted = manager.update(entries, clip, 1, true);
    require(shifted.local.bounded && shifted.local.imageOnly && shifted.local.imageCount == 1 &&
            shifted.local.imageBounds[0] == added.record.worldBounds, "changed pose lost image damage");
    std::reverse(entries.begin(), entries.end());
    require(!manager.update(entries, clip, 1, true).local.bounded, "reorder was accepted as local");
}
void revisions(){
    render::RenderGroupManager manager;auto value=source();const WorldRect clip{0,0,100,100};
    require(manager.update({&value,1},clip,1).contributions.size()==1,"new source not damaged");
    const auto initial=manager.find(value.record.objectId)->revisions;
    require(manager.update({&value,1},clip,1).contributions.empty(),"unchanged source dirty");
    value.record.transform.tx=10;value.record.worldBounds={10,0,30,20};
    (void)manager.update({&value,1},clip,1);auto rev=manager.find(value.record.objectId)->revisions;
    require(rev.content==initial.content&&rev.transform==initial.transform+1,"transform rebuilt content identity");
    const auto afterTransform=rev;(void)manager.update({&value,1},{10,0,90,100},1);rev=manager.find(value.record.objectId)->revisions;
    require(rev.clip==afterTransform.clip+1&&rev.content==afterTransform.content,"clip conflated with content");
    (void)manager.update({&value,1},{10,0,90,100},2);rev=manager.find(value.record.objectId)->revisions;
    require(rev.resource==initial.resource+1&&rev.content==initial.content,"resource conflated with content");
    value.geometryChunked=true;value.geometryChunkIndices={1};
    (void)manager.update({&value,1},clip,2);rev=manager.find(value.record.objectId)->revisions;
    require(rev.geometry==initial.geometry+1&&rev.content==initial.content,
            "geometry selection conflated with content");
    value.geometryChunkIndices={2};
    const auto changedGeometry=manager.update({&value,1},clip,2);
    rev=manager.find(value.record.objectId)->revisions;
    require(rev.geometry==initial.geometry+2&&rev.content==initial.content&&
            !changedGeometry.contributions.empty(),"geometry-only selection reused stale raster");
    require(manager.update({&value,1},clip,2).contributions.empty(),
            "unchanged geometry selection repeatedly invalidated raster");
    value.record.properties.entries.push_back({3U,.5F});(void)manager.update({&value,1},clip,2);rev=manager.find(value.record.objectId)->revisions;
    require(rev.effect==initial.effect+1&&rev.content==initial.content,"effect revision not independent");
    auto other=value;other.record.objectId=ObjectId::fromUint64(2);
    std::vector<render::ReferenceTraversalEntry> list{value,other};(void)manager.update(list,clip,2);
    const auto beforeOrder=manager.find(value.record.objectId)->revisions;
    std::reverse(list.begin(),list.end());(void)manager.update(list,clip,2);rev=manager.find(value.record.objectId)->revisions;
    require(rev.order==beforeOrder.order+1&&rev.content==beforeOrder.content,"order invalidated content");
    render::RenderCacheValidity cached{beforeOrder,1,true},current{rev,1,true};
    current.revisions.transform+=1;
    require(render::RenderSourceResolver::resolve(cached,current)==render::RenderSourceKind::kRasterCache,"eligible transform-only source cannot be reused");
    current.revisions.resource+=1;
    require(render::RenderSourceResolver::resolve(cached,current)==render::RenderSourceKind::kDirect,"stale resource source reused");
    // RenderGroup cardinality does not require constructing a child-sized
    // raster or touching child content on an aggregate transform revision.
    std::vector<render::RenderGroup> children(100000);
    render::RenderGroup huge{{ObjectId::fromUint64(9),1},{}};
    const auto base=huge.revisions;huge.apply({.transform=true});
    for(const auto& child:children)require(child.revisions.content==1&&child.revisions.transform==1,"aggregate transform mutated child revisions");
    require(huge.revisions.content==base.content&&huge.revisions.transform==base.transform+1,"group transform rebuilt children");
}
}
int main(){try{damage();regionCapacityAndSourceOwnership();imageDamage();revisions();std::cout<<"Render-owned old/new damage and dependency revisions agree\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
