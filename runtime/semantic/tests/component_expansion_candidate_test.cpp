#include "canvas/semantic/component_expansion_candidate.hpp"
#include <cassert>
using namespace canvas::semantic;
int main() {
  const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
  ObjectRecord root; root.id=id(11); root.kind=ObjectKind::kGroup; root.content=GroupContent{};
  ObjectRecord nested; nested.id=id(12); nested.kind=ObjectKind::kComponentInstance;
  nested.placement.parent_id=id(11); nested.placement.order_key=OrderKey({1});
  ComponentInstanceContentV1 inner; inner.definition_id=id(2);
  inner.mappings={{{{id(2),id(21)}},id(31)}}; nested.content=inner;
  ObjectRecord leaf; leaf.id=id(21); leaf.kind=ObjectKind::kShape; leaf.content=ShapeContent{1,10,10,{}};
  auto second=nested; second.id=id(13); second.placement.order_key=OrderKey({2});
  auto secondInner=inner; secondInner.mappings[0].materialized_id=id(32); second.content=secondInner;
  DesignStateV1 state; state.definitions={{id(1),1,id(11),{second,root,nested}}, {id(2),1,id(21),{leaf}}};
  ObjectRecord instance; instance.id=id(100); instance.kind=ObjectKind::kComponentInstance;
  ComponentInstanceContentV1 content; content.definition_id=id(1);
  content.mappings={{{{id(1),id(11)}},id(101)}, {{{id(1),id(12)}},id(102)},
    {{{id(1),id(12)},{id(2),id(21)}},id(103)}, {{{id(1),id(13)}},id(104)},
    {{{id(1),id(13)},{id(2),id(21)}},id(105)}};
  instance.content=content; std::vector<ObjectRecord> live{instance};
  const auto oldState=state; const auto oldLive=live;
  auto result=expandComponentCandidate(state,live,id(100));
  assert(result.issue==ComponentExpansionIssue::kNeedsResolution && result.nodes.size()==5);
  assert(result.nodes[0].materialized_id==id(101) && result.nodes[0].parent_id==id(100));
  assert(result.nodes[1].materialized_id==id(102) && result.nodes[2].materialized_id==id(103));
  assert(result.nodes[2].parent_id==id(102) && result.nodes[3].materialized_id==id(104));
  assert(result.nodes[4].parent_id==id(104) && result.nodes[2].source_path!=result.nodes[4].source_path);
  assert(state==oldState && live==oldLive);
  InstanceOverride mask; mask.override_id=id(200); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=SourcePath{{id(1),id(12)}};
  auto masked=live; std::get<ComponentInstanceContentV1>(masked[0].content).overrides.push_back(mask);
  result=expandComponentCandidate(state,masked,id(100));
  assert(result.issue==ComponentExpansionIssue::kNeedsResolution && result.nodes.size()==3);
  assert(result.nodes[1].materialized_id==id(104) && result.nodes[2].materialized_id==id(105));
  assert(result.maskedChildren.size()==1 && result.maskedChildren[0].instanceRoot==id(100));
  assert(result.maskedChildren[0].parentMaterialized==id(101));
  assert(result.maskedChildren[0].sourcePath==*mask.masked_child);
  // A mask on a nested source instance applies only under its own prefix.
  auto nestedState=state;
  auto& definition=nestedState.definitions[1];
  definition.source_objects[0].kind=ObjectKind::kGroup;
  definition.source_objects[0].content=GroupContent{};
  auto nestedLeaf=leaf; nestedLeaf.id=id(22); nestedLeaf.placement.parent_id=id(21);
  nestedLeaf.placement.order_key=OrderKey({1}); definition.source_objects.push_back(nestedLeaf);
  auto& sourceOne=nestedState.definitions[0].source_objects[2];
  auto& nestedOne=std::get<ComponentInstanceContentV1>(sourceOne.content);
  nestedOne.mappings.push_back({{{id(2),id(22)}},id(33)});
  InstanceOverride innerMask; innerMask.override_id=id(201); innerMask.action=InstanceOverrideAction::kMaskChild;
  innerMask.masked_child=SourcePath{{id(2),id(22)}}; nestedOne.overrides.push_back(innerMask);
  auto& nestedTwo=std::get<ComponentInstanceContentV1>(nestedState.definitions[0].source_objects[0].content);
  nestedTwo.mappings.push_back({{{id(2),id(22)}},id(34)});
  auto outerLive=live; auto& outer=std::get<ComponentInstanceContentV1>(outerLive[0].content);
  outer.mappings.push_back({{{id(1),id(12)},{id(2),id(22)}},id(106)});
  outer.mappings.push_back({{{id(1),id(13)},{id(2),id(22)}},id(107)});
  result=expandComponentCandidate(nestedState,outerLive,id(100));
  assert(result.issue==ComponentExpansionIssue::kNeedsResolution && result.nodes.size()==6);
  assert(result.nodes.back().materialized_id==id(107));
  assert(result.maskedChildren.size()==1 && result.maskedChildren[0].parentMaterialized==id(103));
  assert(result.maskedChildren[0].sourcePath==SourcePath({{id(1),id(12)},{id(2),id(22)}}));
  auto twoMasks=outerLive;
  std::get<ComponentInstanceContentV1>(twoMasks[0].content).overrides.push_back(mask);
  result=expandComponentCandidate(nestedState,twoMasks,id(100));
  assert(result.issue==ComponentExpansionIssue::kNeedsResolution && result.nodes.size()==4);
  assert(result.maskedChildren.size()==1 && result.maskedChildren[0].parentMaterialized==id(101));
  auto invalid=state; invalid.definitions[0].source_objects[0].placement.order_key=OrderKey({1});
  result=expandComponentCandidate(invalid,live,id(100));
  assert(result.issue==ComponentExpansionIssue::kInvalidOrder && result.nodes.empty() && result.maskedChildren.empty());
  auto missing=live; std::get<ComponentInstanceContentV1>(missing[0].content).mappings.pop_back();
  result=expandComponentCandidate(state,missing,id(100));
  assert(result.issue==ComponentExpansionIssue::kInvalidGraph && result.nodes.empty() && result.maskedChildren.empty());
  result=expandComponentCandidate(state,live,id(999));
  assert(result.issue==ComponentExpansionIssue::kInvalidRoot && result.nodes.empty());

  // Two individually bounded definitions expand to over 4096 occurrences.
  DesignStateV1 big; ObjectRecord bigRoot=root; bigRoot.id=id(1000);
  ObjectRecord x=nested; x.id=id(1001); x.placement.parent_id=id(1000); x.placement.order_key=OrderKey({1});
  ObjectRecord y=x; y.id=id(1002); y.placement.order_key=OrderKey({2});
  ObjectRecord base=root; base.id=id(2000);
  ComponentDefinitionV1 many{id(200),1,id(2000),{base}};
  ComponentInstanceContentV1 sx; sx.definition_id=id(200);
  ComponentInstanceContentV1 sy=sx;
  sx.mappings.push_back({{{id(200),id(2000)}},id(10000)});
  sy.mappings.push_back({{{id(200),id(2000)}},id(15000)});
  ComponentInstanceContentV1 largeOuter; largeOuter.definition_id=id(100);
  largeOuter.mappings={{{{id(100),id(1000)}},id(20000)}, {{{id(100),id(1001)}},id(20001)},
    {{{id(100),id(1002)}},id(20002)}, {{{id(100),id(1001)},{id(200),id(2000)}},id(20003)},
    {{{id(100),id(1002)},{id(200),id(2000)}},id(20004)}};
  for(unsigned n=0;n<2050;++n) {
    auto item=leaf; item.id=id(3000+n); item.placement.parent_id=id(2000);
    item.placement.order_key=OrderKey({static_cast<std::uint8_t>(n/255+1),static_cast<std::uint8_t>(n%255+1)});
    many.source_objects.push_back(item);
    sx.mappings.push_back({{{id(200),item.id}},id(10001+n)});
    sy.mappings.push_back({{{id(200),item.id}},id(15001+n)});
    largeOuter.mappings.push_back({{{id(100),id(1001)},{id(200),item.id}},id(20005+n)});
    largeOuter.mappings.push_back({{{id(100),id(1002)},{id(200),item.id}},id(23000+n)});
  }
  x.content=sx; y.content=sy; big.definitions={{id(100),1,id(1000),{bigRoot,x,y}},many};
  auto largeInstance=instance; largeInstance.id=id(30000); largeInstance.content=largeOuter;
  result=expandComponentCandidate(big,std::vector<ObjectRecord>{largeInstance},id(30000));
  assert(result.issue==ComponentExpansionIssue::kLimit && result.nodes.empty() && result.maskedChildren.empty());
}
