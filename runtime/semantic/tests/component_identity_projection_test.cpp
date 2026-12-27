#include "../src/component_identity_projection.hpp"
#include <algorithm>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <vector>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(unsigned n) {return ObjectId::fromUint64(n);}
SourcePath path(unsigned n,unsigned s) {return {{id(1),id(n)},{id(2),id(s)}};}
IdentityRecord record(unsigned n,IdentityRole role,std::optional<ObjectId> owner={},std::optional<SourcePath> p={}) {
  IdentityRecord r; r.key.id=id(n); r.role=role; r.current_owner=owner; r.current_path=std::move(p); return r;
}
ObjectRecord group(unsigned n) {ObjectRecord r; r.id=id(n); r.kind=ObjectKind::kGroup; r.content=GroupContent{}; return r;}
IdentityMigration move(unsigned n,IdentityRole a,IdentityRole b,std::optional<ObjectId> ao={},std::optional<ObjectId> bo={},
                       std::optional<SourcePath> ap={},std::optional<SourcePath> bp={}) {
  IdentityMigration m; m.key.id=id(n); m.before_role=a; m.after_role=b; m.before_owner=ao; m.after_owner=bo;
  m.before_path=std::move(ap); m.after_path=std::move(bp); return m;
}
}
int main() {
  auto root=group(11), n1=group(12), n2=group(13), leaf=group(21);
  n1.kind=n2.kind=ObjectKind::kComponentInstance; n1.placement.parent_id=id(11); n2.placement.parent_id=id(11);
  ComponentInstanceContentV1 c1; c1.definition_id=id(2); c1.mappings={{{{id(2),id(21)}},id(31)}};
  auto c2=c1; c2.mappings[0].materialized_id=id(32); n1.content=c1; n2.content=c2;
  DesignStateV1 state; state.definitions={{id(1),1,id(11),{root,n1,n2}},{id(2),1,id(21),{leaf}}};
  auto outer=group(100); outer.kind=ObjectKind::kComponentInstance;
  ComponentInstanceContentV1 a; a.definition_id=id(1);
  a.mappings={{{{id(1),id(11)}},id(101)},{{{id(1),id(12)}},id(102)},{path(12,21),id(103)},
              {{{id(1),id(13)}},id(104)},{path(13,21),id(105)}};
  InstanceOverride mask; mask.override_id=id(200); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=SourcePath{{id(1),id(12)}}; a.overrides.push_back(mask); outer.content=a;
  auto sibling=outer; sibling.id=id(110); auto b=a; b.overrides.clear();
  for (auto& m:b.mappings) m.materialized_id.bytes[0]+=10; sibling.content=b;
  std::vector<ObjectRecord> live{outer,sibling};
  std::vector<IdentityRecord> ids={record(1,IdentityRole::kDefinition),record(2,IdentityRole::kDefinition),
    record(11,IdentityRole::kSourceObject),record(12,IdentityRole::kSourceObject),record(13,IdentityRole::kSourceObject),
    record(21,IdentityRole::kSourceObject),record(31,IdentityRole::kMaterialized,id(12),SourcePath{{id(2),id(21)}}),
    record(32,IdentityRole::kMaterialized,id(13),SourcePath{{id(2),id(21)}}),record(100,IdentityRole::kInstance),
    record(101,IdentityRole::kMaterialized,id(100),SourcePath{{id(1),id(11)}}),
    record(102,IdentityRole::kMaterialized,id(100),SourcePath{{id(1),id(12)}}),
    record(103,IdentityRole::kMaterialized,id(100),path(12,21)),
    record(104,IdentityRole::kMaterialized,id(100),SourcePath{{id(1),id(13)}}),
    record(105,IdentityRole::kMaterialized,id(100),path(13,21)),record(110,IdentityRole::kInstance),
    record(111,IdentityRole::kMaterialized,id(110),SourcePath{{id(1),id(11)}}),
    record(112,IdentityRole::kMaterialized,id(110),SourcePath{{id(1),id(12)}}),
    record(113,IdentityRole::kMaterialized,id(110),path(12,21)),
    record(114,IdentityRole::kMaterialized,id(110),SourcePath{{id(1),id(13)}}),
    record(115,IdentityRole::kMaterialized,id(110),path(13,21)),record(201,IdentityRole::kVariable)};
  const auto original=state; const auto originalLive=live; const auto originalIds=ids;
  const std::vector<IdentityMigration> none;
  using I=ComponentIdentityIssue;
  assert(preflightComponentIdentityProjection(state,live,ids,state,live,ids,none).issue==I::kNeedsFinalValidation);
  auto missing=ids; missing.erase(missing.begin()+11);
  assert(preflightComponentIdentityProjection(state,live,ids,state,live,missing,none).issue==I::kMissing);
  auto duplicate=ids; duplicate.push_back(ids[11]);
  assert(preflightComponentIdentityProjection(state,live,ids,state,live,duplicate,none).issue==I::kDuplicate);
  auto wrong=ids; wrong[11].current_owner=id(110);
  assert(preflightComponentIdentityProjection(state,live,ids,state,live,wrong,none).issue==I::kLocation);
  wrong=ids; wrong[11].current_path=path(13,21);
  assert(preflightComponentIdentityProjection(state,live,ids,state,live,wrong,none).issue==I::kLocation);
  auto badGraph=live; std::get<ComponentInstanceContentV1>(badGraph[0].content).mappings[2].source[0].source_object_id=id(11);
  assert(preflightComponentIdentityProjection(state,live,ids,state,badGraph,ids,none).issue==I::kGraph);
  auto after=live; after[0]=group(100); auto materialRoot=group(101);
  auto liveNested1=n1; liveNested1.id=id(102); auto moved1=c1; moved1.mappings[0].materialized_id=id(103); liveNested1.content=moved1;
  auto liveNested2=n2; liveNested2.id=id(104); auto moved2=c2; moved2.mappings[0].materialized_id=id(105); liveNested2.content=moved2;
  after.push_back(materialRoot); after.push_back(liveNested1); after.push_back(liveNested2);
  auto next=ids;
  const auto set=[&](unsigned n,IdentityRole r,std::optional<ObjectId> owner={},std::optional<SourcePath> p={}) {
    auto it=std::find_if(next.begin(),next.end(),[&](const auto& x){return x.key.id==id(n);});
    assert(it!=next.end()); it->role=r; it->current_owner=owner; it->current_path=std::move(p);
  };
  set(100,IdentityRole::kObject); set(101,IdentityRole::kObject); set(102,IdentityRole::kInstance);
  set(103,IdentityRole::kMaterialized,id(102),SourcePath{{id(2),id(21)}});
  set(104,IdentityRole::kInstance); set(105,IdentityRole::kMaterialized,id(104),SourcePath{{id(2),id(21)}});
  std::vector<IdentityMigration> witnesses={
    move(100,IdentityRole::kInstance,IdentityRole::kObject),
    move(101,IdentityRole::kMaterialized,IdentityRole::kObject,id(100),{},SourcePath{{id(1),id(11)}},{}),
    move(102,IdentityRole::kMaterialized,IdentityRole::kInstance,id(100),{},SourcePath{{id(1),id(12)}},{}),
    move(103,IdentityRole::kMaterialized,IdentityRole::kMaterialized,id(100),id(102),path(12,21),SourcePath{{id(2),id(21)}}),
    move(104,IdentityRole::kMaterialized,IdentityRole::kInstance,id(100),{},SourcePath{{id(1),id(13)}},{}),
    move(105,IdentityRole::kMaterialized,IdentityRole::kMaterialized,id(100),id(104),path(13,21),SourcePath{{id(2),id(21)}})};
  const std::vector<ObjectId> cleared{id(200)};
  assert(preflightComponentIdentityProjection(state,live,ids,state,after,next,witnesses).issue==I::kWitness);
  assert(preflightComponentIdentityProjection(state,live,ids,state,after,next,witnesses,cleared).issue==I::kNeedsFinalValidation);
  auto badWitness=witnesses; badWitness[3].after_owner=id(104);
  assert(preflightComponentIdentityProjection(state,live,ids,state,after,next,badWitness,cleared).issue==I::kWitness);
  auto partial=after; partial.erase(partial.begin()+2);
  assert(preflightComponentIdentityProjection(state,live,ids,state,partial,next,witnesses,cleared).issue!=I::kNeedsFinalValidation);
  auto swapped=after;
  std::get<ComponentInstanceContentV1>(swapped[3].content).mappings[0].materialized_id=id(105);
  std::get<ComponentInstanceContentV1>(swapped[4].content).mappings[0].materialized_id=id(103);
  auto stolen=next;
  for (auto& r:stolen) {
    if (r.key.id==id(103)) r.current_owner=id(104);
    if (r.key.id==id(105)) r.current_owner=id(102);
  }
  auto falseClaims=witnesses; falseClaims[3].after_owner=id(104); falseClaims[5].after_owner=id(102);
  assert(preflightComponentIdentityProjection(state,live,ids,state,swapped,stolen,falseClaims,cleared).issue==I::kLocation);
  auto inverse=witnesses;
  for (auto& w:inverse) {std::swap(w.before_role,w.after_role);std::swap(w.before_owner,w.after_owner);std::swap(w.before_path,w.after_path);}
  assert(preflightComponentIdentityProjection(state,after,next,state,live,ids,inverse,cleared).issue==I::kNeedsFinalValidation);
  inverse[3].after_path=path(13,21);
  assert(preflightComponentIdentityProjection(state,after,next,state,live,ids,inverse,cleared).issue==I::kWitness);
  assert(state==original && live==originalLive && ids==originalIds);
}
