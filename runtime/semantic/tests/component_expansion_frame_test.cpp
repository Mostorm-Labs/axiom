// Uses W17's actual proposal implementation, linked in the isolated test.
#include "canvas/semantic/component_expansion_candidate.hpp"
#include "canvas/interaction/internal/frame_component_constraints.hpp"
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::interaction::internal;
int main() {
  const auto id=[](unsigned x){return ObjectId::fromUint64(x);};
  ObjectRecord frame; frame.id=id(11); frame.kind=ObjectKind::kFrame; frame.kind_version=1;
  FrameContentV1 f; f.children={{id(12),DesignDimension{DesignSizing::kFixed,5},{}},
                               {id(13),DesignDimension{DesignSizing::kFill,{}},{}}};
  frame.content=f;
  ObjectRecord child; child.id=id(12); child.kind=ObjectKind::kShape; child.kind_version=1;
  child.content=ShapeContent{1,10,10,{}}; child.placement.parent_id=frame.id; child.placement.order_key=OrderKey({1});
  ObjectRecord nested; nested.id=id(13); nested.kind=ObjectKind::kComponentInstance; nested.kind_version=1;
  nested.placement.parent_id=frame.id; nested.placement.order_key=OrderKey({2});
  ComponentInstanceContentV1 sub; sub.definition_id=id(2); sub.mappings={{{{id(2),id(21)}},id(31)}}; nested.content=sub;
  ObjectRecord leaf=child; leaf.id=id(21); leaf.placement.parent_id.reset();
  DesignStateV1 state; state.definitions={{id(1),1,id(11),{frame,child,nested}}, {id(2),1,id(21),{leaf}}};
  ComponentInstanceContentV1 body; body.definition_id=id(1);
  body.mappings={{{{id(1),id(11)}},id(101)}, {{{id(1),id(12)}},id(102)},
                 {{{id(1),id(13)}},id(103)}, {{{id(1),id(13)},{id(2),id(21)}},id(104)}};
  InstanceOverride mask; mask.override_id=id(200); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=SourcePath{{id(1),id(12)}}; body.overrides.push_back(mask);
  ObjectRecord instance; instance.id=id(100); instance.kind=ObjectKind::kComponentInstance; instance.content=body;
  std::vector<ObjectRecord> live{instance};
  const auto candidate=expandComponentCandidate(state,live,id(100));
  assert(candidate.issue==ComponentExpansionIssue::kNeedsResolution && candidate.maskedChildren.size()==1);
  std::vector<FrameMaskedChildEvidence> evidence;
  for(const auto& m:candidate.maskedChildren) evidence.push_back({m.instanceRoot,m.parentMaterialized,m.sourcePath});
  auto result=proposeFrameComponentConstraints(candidate,id(101),evidence);
  assert(result.issue==FrameConstraintProposalIssue::kNeedsResolution && result.items.size()==2);
  assert(result.items[0].masked && result.items[0].sourcePath==*mask.masked_child);
  assert(!result.items[1].masked && result.items[1].materializedId==id(103));
  assert(proposeFrameComponentConstraints(candidate,id(101),{}).issue==FrameConstraintProposalIssue::kMissingChild);
  auto wrong=evidence; wrong[0].parentMaterialized=id(999);
  result=proposeFrameComponentConstraints(candidate,id(101),wrong);
  assert(result.issue==FrameConstraintProposalIssue::kAmbiguousChild && result.items.empty());
  wrong=evidence; wrong[0].instanceRoot=id(999);
  result=proposeFrameComponentConstraints(candidate,id(101),wrong);
  assert(result.issue==FrameConstraintProposalIssue::kAmbiguousChild && result.items.empty());
  auto conflict=candidate; auto visible=candidate.nodes[1];
  visible.source=child; visible.materialized_id=id(102); visible.parent_id=id(101);
  visible.source_path=*mask.masked_child; conflict.nodes.push_back(visible);
  result=proposeFrameComponentConstraints(conflict,id(101),evidence);
  assert(result.issue==FrameConstraintProposalIssue::kAmbiguousChild && result.items.empty());
}
