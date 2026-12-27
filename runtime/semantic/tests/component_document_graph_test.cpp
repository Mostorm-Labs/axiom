#include "canvas/semantic/component_document_graph.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <vector>
using namespace canvas::semantic;
int main() {
  const auto id = [](unsigned n){return ObjectId::fromUint64(n);};
  ObjectRecord root; root.id = id(11); root.kind = ObjectKind::kGroup; root.content = GroupContent{};
  ObjectRecord nested; nested.id = id(12); nested.kind = ObjectKind::kComponentInstance;
  nested.placement.parent_id = root.id;
  ComponentInstanceContentV1 inner; inner.definition_id = id(2);
  inner.mappings = {{{{id(2), id(21)}}, id(31)}}; nested.content = inner;
  ObjectRecord child; child.id = id(21); child.kind = ObjectKind::kGroup; child.content = GroupContent{};
  DesignStateV1 state; state.definitions = {{id(1), 1, id(11), {root, nested}}, {id(2), 1, id(21), {child}}};
  ObjectRecord outer; outer.id = id(100); outer.kind = ObjectKind::kComponentInstance;
  ComponentInstanceContentV1 body; body.definition_id = id(1);
  body.mappings = {{{{id(1), id(11)}}, id(101)}, {{{id(1), id(12)}}, id(102)},
                   {{{id(1), id(12)}, {id(2), id(21)}}, id(103)}};
  outer.content = body;
  std::vector<ObjectRecord> live{outer};
  const auto original = state; const auto oldLive = live;
  assert(validateComponentDocumentGraph(state, live).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  assert(state == original && live == oldLive);
  auto repeatedState = state;
  auto repeatedSource = nested; repeatedSource.id = id(13);
  auto repeatedContent = inner; repeatedContent.mappings[0].materialized_id = id(32);
  repeatedSource.content = repeatedContent;
  repeatedState.definitions[0].source_objects.push_back(repeatedSource);
  auto repeatedLive = live;
  auto& repeated = std::get<ComponentInstanceContentV1>(repeatedLive[0].content);
  repeated.mappings.push_back({{{id(1), id(13)}}, id(104)});
  repeated.mappings.push_back({{{id(1), id(13)}, {id(2), id(21)}}, id(105)});
  assert(validateComponentDocumentGraph(repeatedState, repeatedLive).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  repeated.mappings.back().source[0].source_object_id = id(12);
  assert(validateComponentDocumentGraph(repeatedState, repeatedLive).issue == ComponentDocumentIssue::kMapping);
  auto bound = state;
  auto& boundTarget = bound.definitions[1].source_objects[0];
  boundTarget.kind = ObjectKind::kShape;
  boundTarget.content = ShapeContent{1, 10, 10, std::nullopt};
  boundTarget.properties.entries.push_back({0x100U, FillStyleValue{SolidFill{{1, 0, 0, 1}}}});
  BindingV1 binding; binding.binding_id = id(601); binding.variable_id = id(602);
  binding.target.object_id = id(100); binding.target.instance_source = SourcePath{{id(1), id(12)}, {id(2), id(21)}};
  binding.target.kind = DesignTargetKind::kFillColor;
  bound.bindings.push_back(binding);
  // Binding references and types belong to cross-domain validation: both a
  // missing and a present variable remain pending, not accepted as valid.
  assert(validateComponentDocumentGraph(bound, live).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  VariableV1 variable; variable.variable_id = id(602); variable.type = VariableType::kColor;
  variable.default_value = ColorValue{1, 0, 0, 1}; bound.variables.push_back(variable);
  assert(validateComponentDocumentGraph(bound, live).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  auto broken = state; broken.definitions[1].source_objects[0].placement.parent_id = id(999);
  auto before = broken;
  assert(validateComponentDocumentGraph(broken, live).issue == ComponentDocumentIssue::kTree);
  assert(broken == before && live == oldLive);
  auto wrong = live; auto& content = std::get<ComponentInstanceContentV1>(wrong[0].content);
  content.mappings[2].source[0].source_object_id = id(11);
  assert(validateComponentDocumentGraph(state, wrong).issue == ComponentDocumentIssue::kMapping);
  wrong = live; std::get<ComponentInstanceContentV1>(wrong[0].content).mappings[2].materialized_id = id(11);
  assert(validateComponentDocumentGraph(state, wrong).issue == ComponentDocumentIssue::kIdentity);
  wrong = live; std::get<ComponentInstanceContentV1>(wrong[0].content).overrides.push_back({});
  assert(validateComponentDocumentGraph(state, wrong).issue == ComponentDocumentIssue::kIdentity);
  broken = state; broken.definitions.pop_back();
  assert(validateComponentDocumentGraph(broken, live).issue == ComponentDocumentIssue::kReference);
  broken = state; auto& innerRef = std::get<ComponentInstanceContentV1>(broken.definitions[0].source_objects[1].content);
  innerRef.definition_id = id(1);
  assert(validateComponentDocumentGraph(broken, live).issue == ComponentDocumentIssue::kCycle);
  DesignStateV1 large;
  ComponentDefinitionV1 definition{id(40000), 1, id(40001), {}};
  for (unsigned n = 0; n < 4096; ++n) {
    ObjectRecord o; o.id = id(40001 + n); o.kind = ObjectKind::kGroup; o.content = GroupContent{};
    if (n) o.placement.parent_id = id(40001);
    definition.source_objects.push_back(o);
  }
  large.definitions.push_back(definition);
  assert(validateComponentDocumentGraph(large, {}).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  auto extra = definition.source_objects.back(); extra.id = id(50000);
  large.definitions[0].source_objects.push_back(extra);
  assert(validateComponentDocumentGraph(large, {}).issue == ComponentDocumentIssue::kDefinition);
  DesignStateV1 chain;
  for (unsigned n = 0; n < 34; ++n) {
    ObjectRecord o; o.id = id(1000 + n); o.kind = ObjectKind::kGroup; o.content = GroupContent{};
    if (n < 33) { ComponentInstanceContentV1 c; c.definition_id = id(2000 + n + 1);
      o.kind = ObjectKind::kComponentInstance; o.content = c; }
    chain.definitions.push_back({id(2000 + n), 1, o.id, {o}});
  }
  assert(validateComponentDocumentGraph(chain, {}).issue == ComponentDocumentIssue::kDepth);
  chain.definitions.pop_back();
  chain.definitions.back().source_objects[0].kind = ObjectKind::kGroup;
  chain.definitions.back().source_objects[0].content = GroupContent{};
  assert(validateComponentDocumentGraph(chain, {}).issue == ComponentDocumentIssue::kMapping);

  // A valid mask remains a cross-domain candidate; a root or missing path
  // and malformed action are structural failures.
  InstanceOverride mask; mask.override_id = id(300); mask.action = InstanceOverrideAction::kMaskChild;
  mask.masked_child = SourcePath{{id(1), id(12)}};
  auto masked = live; std::get<ComponentInstanceContentV1>(masked[0].content).overrides.push_back(mask);
  assert(validateComponentDocumentGraph(state, masked).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  auto invalid = masked;
  std::get<ComponentInstanceContentV1>(invalid[0].content).overrides[0].masked_child = SourcePath{{id(1), id(11)}};
  assert(validateComponentDocumentGraph(state, invalid).issue == ComponentDocumentIssue::kMapping);
  invalid = masked;
  std::get<ComponentInstanceContentV1>(invalid[0].content).overrides[0].masked_child = SourcePath{{id(1), id(999)}};
  assert(validateComponentDocumentGraph(state, invalid).issue == ComponentDocumentIssue::kMapping);
  invalid = masked;
  std::get<ComponentInstanceContentV1>(invalid[0].content).overrides[0].value = PropertyValue{true};
  assert(validateComponentDocumentGraph(state, invalid).issue == ComponentDocumentIssue::kMapping);

  // Straight-line detach and inverse restore use exactly the linked mapping IDs.
  DesignStateV1 flat; ObjectRecord source = root; source.id = id(401);
  ObjectRecord leaf = child; leaf.id = id(402); leaf.placement.parent_id = source.id;
  flat.definitions = {{id(400), 1, source.id, {source, leaf}}};
  ObjectRecord link = outer; link.id = id(410);
  ComponentInstanceContentV1 single; single.definition_id = id(400);
  single.mappings = {{{{id(400), id(401)}}, id(411)}, {{{id(400), id(402)}}, id(412)}};
  link.content = single;
  std::vector<ObjectRecord> linked{link};
  ObjectRecord detachedRoot = link; detachedRoot.kind = ObjectKind::kGroup; detachedRoot.content = GroupContent{};
  ObjectRecord a = source; a.id = id(411); a.placement.parent_id = detachedRoot.id;
  ObjectRecord b = leaf; b.id = id(412); b.placement.parent_id = a.id;
  std::vector<ObjectRecord> detached{detachedRoot, a, b};
  const auto pre = flat; const auto oldLinked = linked; const auto oldDetached = detached;
  const auto detach = [&](const auto& from, const auto& to, ComponentDetachDirection direction, const auto& cleared) {
    return validateComponentDetachTransition(flat, from, flat, to, id(410), direction, cleared).issue;
  };
  const std::vector<ObjectId> none;
  assert(detach(linked, detached, ComponentDetachDirection::kDetach, none) == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  assert(detach(detached, linked, ComponentDetachDirection::kRestore, none) == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  assert(flat == pre && linked == oldLinked && detached == oldDetached);
  auto partial = detached; partial.pop_back();
  assert(detach(linked, partial, ComponentDetachDirection::kDetach, none) == ComponentDocumentIssue::kDetach);
  auto stolen = linked; stolen.push_back(a);
  assert(detach(stolen, detached, ComponentDetachDirection::kDetach, none) == ComponentDocumentIssue::kIdentity);
  auto maskedLink = linked;
  InstanceOverride flatMask; flatMask.override_id = id(420); flatMask.action = InstanceOverrideAction::kMaskChild;
  flatMask.masked_child = SourcePath{{id(400), id(402)}};
  std::get<ComponentInstanceContentV1>(maskedLink[0].content).overrides.push_back(flatMask);
  assert(detach(maskedLink, detached, ComponentDetachDirection::kDetach, none) == ComponentDocumentIssue::kDetach);
  const std::vector<ObjectId> cleared{id(420)};
  assert(detach(maskedLink, detached, ComponentDetachDirection::kDetach, cleared) == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  assert(detach(detached, maskedLink, ComponentDetachDirection::kRestore, cleared) == ComponentDocumentIssue::kCrossDomainNeedsValidation);

  auto detachedOuter = outer; detachedOuter.kind = ObjectKind::kGroup; detachedOuter.content = GroupContent{};
  auto mappedRoot = root; mappedRoot.id = id(101); mappedRoot.placement.parent_id = id(100);
  auto mappedNested = nested; mappedNested.id = id(102); mappedNested.placement.parent_id = id(101);
  auto relocated = inner; relocated.mappings[0].materialized_id = id(103); mappedNested.content = relocated;
  std::vector<ObjectRecord> nestedDetached{detachedOuter, mappedRoot, mappedNested};
  assert(validateComponentDetachTransition(state, live, state, nestedDetached, id(100),
      ComponentDetachDirection::kDetach, none).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  assert(validateComponentDetachTransition(state, nestedDetached, state, live, id(100),
      ComponentDetachDirection::kRestore, none).issue == ComponentDocumentIssue::kCrossDomainNeedsValidation);
  auto wrongNested = nestedDetached;
  std::get<ComponentInstanceContentV1>(wrongNested[2].content).mappings[0].materialized_id = id(104);
  assert(validateComponentDetachTransition(state, live, state, wrongNested, id(100),
      ComponentDetachDirection::kDetach, none).issue == ComponentDocumentIssue::kDetach);
}
