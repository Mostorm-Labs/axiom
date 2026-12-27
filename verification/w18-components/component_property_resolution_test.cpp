#include "../../runtime/semantic/src/component_property_resolution.hpp"
#include "detach_fixture.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;

namespace {
void require(bool ok, std::string_view why) {
  if (!ok) { std::cerr << "FAILED: " << why << '\n'; std::exit(1); }
}
SourcePath path(unsigned nested) { return {{detachId(1),detachId(nested)},{detachId(2),detachId(21)}}; }
InstanceOverride setOpacity(unsigned identity, unsigned owner, SourcePath source, float opacity) {
  DesignTarget target; target.object_id=detachId(owner); target.instance_source=std::move(source);
  target.kind=DesignTargetKind::kProperty; target.property_field_id=3;
  InstanceOverride value; value.override_id=detachId(identity); value.target=std::move(target);
  value.action=InstanceOverrideAction::kSetValue; value.value=PropertyValue{opacity}; return value;
}
struct Fixture { DesignStateV1 state; std::vector<ObjectRecord> live; };
Fixture fixture() {
  auto original=nestedDetachFixture(); Fixture f{original.before,original.beforeLive};
  auto& sources=f.state.definitions[0].source_objects;
  auto second=sources[1]; second.id=detachId(13); second.placement.order_key=OrderKey({2});
  auto& secondBody=std::get<ComponentInstanceContentV1>(second.content);
  secondBody.mappings[0].materialized_id=detachId(32);
  secondBody.overrides.push_back(setOpacity(151,13,{{detachId(2),detachId(21)}},0.7F));
  sources.push_back(second);
  f.state.definitions[1].source_objects[0].properties.entries.push_back({3,PropertyValue{0.2F}});
  auto& outer=std::get<ComponentInstanceContentV1>(f.live[0].content);
  outer.mappings.push_back({{{detachId(1),detachId(13)}},detachId(104)});
  outer.mappings.push_back({path(13),detachId(105)});
  outer.overrides.push_back(setOpacity(150,100,path(12),0.2F));
  outer.overrides.push_back(setOpacity(152,100,path(13),0.6F));
  auto& sibling=std::get<ComponentInstanceContentV1>(f.live[1].content);
  sibling.mappings.push_back({{{detachId(1),detachId(13)}},detachId(114)});
  sibling.mappings.push_back({path(13),detachId(115)});
  auto& ids=f.state.document_identities;
  ids.push_back(detachIdentity(detachId(13),IdentityRole::kSourceObject));
  ids.push_back(detachIdentity(detachId(32),IdentityRole::kMaterialized,detachId(13),SourcePath{{detachId(2),detachId(21)}}));
  ids.push_back(detachIdentity(detachId(104),IdentityRole::kMaterialized,detachId(100),SourcePath{{detachId(1),detachId(13)}}));
  ids.push_back(detachIdentity(detachId(105),IdentityRole::kMaterialized,detachId(100),path(13)));
  ids.push_back(detachIdentity(detachId(114),IdentityRole::kMaterialized,detachId(110),SourcePath{{detachId(1),detachId(13)}}));
  ids.push_back(detachIdentity(detachId(115),IdentityRole::kMaterialized,detachId(110),path(13)));
  for (unsigned n : {150U,151U,152U}) ids.push_back(detachIdentity(detachId(n),IdentityRole::kInstanceOverride));
  std::sort(ids.begin(),ids.end(),[](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);});
  return f;
}
float opacity(const ComponentPropertyResult& result, const SourcePath& wanted, unsigned expectedId) {
  const auto node=std::find_if(result.nodes.begin(),result.nodes.end(),[&](const auto& n){return n.source_path==wanted;});
  require(node!=result.nodes.end(),"complete occurrence path exists");
  require(node->materialized_id==detachId(expectedId),"stable mapped id");
  const auto& entries=node->source.properties.entries;
  const auto value=std::find_if(entries.begin(),entries.end(),[](const auto& e){return e.field_id==3;});
  require(value!=entries.end(),"opacity exists"); return std::get<float>(value->value);
}
void reject(const Fixture& f, ComponentPropertyIssue expected, std::string_view why) {
  const auto state=f.state; const auto live=f.live;
  const auto result=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(100));
  require(result.issue==expected,why); require(result.nodes.empty() && result.maskedChildren.empty(),"failure has no partial tree");
  require(f.state==state && f.live==live,"failure leaves graph unchanged");
}
}
int main() {
  auto f=fixture(); const auto before=f;
  auto first=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(100));
  auto sibling=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(110));
  require(first.issue==ComponentPropertyIssue::kNeedsFinalValidation && sibling.issue==first.issue,"valid graph remains non-admitted");
  require(opacity(first,path(12),103)==0.2F && opacity(first,path(13),105)==0.7F,"explicit equal and deepest nested override");
  require(opacity(sibling,path(12),113)==0.2F && opacity(sibling,path(13),115)==0.7F,"sibling occurrences distinct");
  require(f.state==before.state && f.live==before.live,"resolution is read only");
  f.state.definitions[1].source_objects[0].properties.entries[0].value=PropertyValue{0.4F};
  first=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(100));
  sibling=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(110));
  require(first.issue==ComponentPropertyIssue::kNeedsFinalValidation && sibling.issue==first.issue,"updated graphs valid");
  require(opacity(first,path(12),103)==0.2F && opacity(sibling,path(12),113)==0.4F,"equal explicit override persists while sibling inherits new value");
  require(opacity(first,path(13),105)==0.7F && opacity(sibling,path(13),115)==0.7F,"nested override remains independent");
  auto& overrides=std::get<ComponentInstanceContentV1>(f.live[0].content).overrides;
  overrides.erase(overrides.begin());
  auto retired=std::find_if(f.state.document_identities.begin(),f.state.document_identities.end(),[](const auto& r){return r.key.id==detachId(150);});
  require(retired!=f.state.document_identities.end(),"override identity exists"); retired->retired_by=OperationId{detachId(241)};
  first=resolveComponentProperties(f.state,f.live,ResourceManifest{},detachId(100));
  require(first.issue==ComponentPropertyIssue::kNeedsFinalValidation && opacity(first,path(12),103)==0.4F,"clear resumes inheritance");
  require(opacity(first,path(13),105)==0.7F,"clearing one occurrence preserves another");

  auto missing=fixture(); std::get<ComponentInstanceContentV1>(missing.live[0].content).mappings.erase(
      std::get<ComponentInstanceContentV1>(missing.live[0].content).mappings.begin()+2);
  reject(missing,ComponentPropertyIssue::kMapping,"missing mapping rejected");
  auto cycle=fixture(); std::get<ComponentInstanceContentV1>(cycle.state.definitions[0].source_objects[1].content).definition_id=detachId(1);
  reject(cycle,ComponentPropertyIssue::kCycle,"cycle rejected");
  auto dangling=fixture(); std::get<ComponentInstanceContentV1>(dangling.state.definitions[0].source_objects[1].content).definition_id=detachId(99);
  reject(dangling,ComponentPropertyIssue::kReference,"missing definition rejected");
  auto invalid=fixture(); std::get<ComponentInstanceContentV1>(invalid.live[0].content).overrides[0].target->instance_source=path(99);
  reject(invalid,ComponentPropertyIssue::kMapping,"wrong occurrence path rejected");
  auto unsupported=fixture(); unsupported.state.variables.push_back(VariableV1{});
  reject(unsupported,ComponentPropertyIssue::kUnsupported,"variables explicitly rejected");
  auto malformed=fixture(); std::get<ComponentInstanceContentV1>(malformed.live[0].content).overrides[0].value=PropertyValue{true};
  reject(malformed,ComponentPropertyIssue::kGraph,"wrong property type rejected by shared audit");
  auto masked=fixture(); InstanceOverride mask; mask.override_id=detachId(153); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=SourcePath{{detachId(1),detachId(12)}};
  std::get<ComponentInstanceContentV1>(masked.live[0].content).overrides.push_back(mask);
  masked.state.document_identities.push_back(detachIdentity(detachId(153),IdentityRole::kInstanceOverride));
  std::sort(masked.state.document_identities.begin(),masked.state.document_identities.end(),[](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);});
  const auto hidden=resolveComponentProperties(masked.state,masked.live,ResourceManifest{},detachId(100));
  require(hidden.issue==ComponentPropertyIssue::kNeedsFinalValidation && hidden.maskedChildren.size()==1 &&
      hidden.maskedChildren[0].sourcePath==*mask.masked_child,"explicit mask reported");
  require(std::none_of(hidden.nodes.begin(),hidden.nodes.end(),[](const auto& n){return n.source_path==path(12);}),"masked descendant excluded");
  std::cout << "W18 component property candidate passed; admission remains closed\n";
}
