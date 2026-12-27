// Standalone regression for the real SemanticCodec from bea7b075. This is not
// an SDK test and must be linked to the matching locked Semantic build.
#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/reference_object_store.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

using namespace canvas::semantic;
namespace {
void require(bool condition, std::string_view message) {
  if (!condition) { std::cerr << "W18 component codec: " << message << '\n'; std::exit(1); }
}
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
SourcePath path(unsigned occurrence, unsigned source) { return {{id(1), id(occurrence)}, {id(2), id(source)}}; }
ObjectRecord group(unsigned n, unsigned key) {
  ObjectRecord r; r.id=id(n); r.kind=ObjectKind::kGroup; r.kind_version=1;
  r.placement.order_key=OrderKey({static_cast<std::uint8_t>(key)}); r.content=GroupContent{}; return r;
}
ObjectRecord nested(unsigned n, unsigned key, unsigned rootId, unsigned childId) {
  auto r=group(n,key); r.kind=ObjectKind::kComponentInstance; r.placement.parent_id=id(10);
  ComponentInstanceContentV1 c; c.definition_id=id(2);
  c.mappings={{{{id(2),id(20)}},id(rootId)}, {{{id(2),id(21)}},id(childId)}};
  r.content=std::move(c); return r;
}
struct Fixture { DesignStateV1 state; ObjectRecord live; };
Fixture fixture() {
  Fixture f;
  auto root=group(10,1);
  auto nestedA=nested(11,1,40,41), nestedB=nested(12,2,42,43);
  auto inner=group(20,1);
  auto shape=group(21,1); shape.kind=ObjectKind::kShape;
  shape.placement.parent_id=id(20); shape.content=ShapeContent{1,10,10,{}};
  shape.properties.entries.push_back({3,PropertyValue{0.5F}});
  // Reverse input order deliberately; encoding must canonicalize these sets.
  f.state.definitions={{id(2),1,id(20),{shape,inner}}, {id(1),1,id(10),{nestedB,root,nestedA}}};
  f.live=group(100,1); f.live.kind=ObjectKind::kComponentInstance;
  ComponentInstanceContentV1 instance; instance.definition_id=id(1);
  instance.mappings={{{{id(1),id(10)}},id(101)}, {{{id(1),id(11)}},id(102)},
      {path(11,20),id(103)}, {path(11,21),id(104)}, {{{id(1),id(12)}},id(105)},
      {path(12,20),id(106)}, {path(12,21),id(107)}};
  std::reverse(instance.mappings.begin(),instance.mappings.end());
  DesignTarget target; target.object_id=f.live.id; target.instance_source=path(11,21);
  target.kind=DesignTargetKind::kProperty; target.property_field_id=3;
  InstanceOverride equal; equal.override_id=id(200); equal.action=InstanceOverrideAction::kSetValue;
  equal.target=target; equal.value=PropertyValue{0.5F}; // equal to the source, explicitly set
  InstanceOverride mask; mask.override_id=id(201); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=path(12,21);
  instance.overrides={mask,equal}; // Also intentionally out of canonical order.
  f.live.content=std::move(instance); return f;
}
Operation operation(const Fixture& f) {
  EditDesignStateOpV1 edit; edit.after=f.state; edit.objects.push_back({f.live.id,std::nullopt,f.live});
  return {OperationId{id(230)},DocumentId{id(231)},1,1,std::move(edit)};
}
DecodedOperation roundTrip(const Operation& op) {
  const auto encoded=SemanticCodec::encodeProtobufOperation(op);
  require(encoded.ok() && !encoded.bytes.empty(),"real codec encode");
  const auto decoded=SemanticCodec::decodeProtobufOperation(encoded.bytes);
  require(decoded.ok(),"real codec decode");
  const auto again=SemanticCodec::encodeProtobufOperation(decoded.operation);
  require(again.ok() && again.bytes==encoded.bytes,"canonical encode/decode/encode");
  return decoded;
}
const EditDesignStateOpV1& change(const DecodedOperation& decoded) {
  require(decoded.operation.kind()==OperationKind::kEditDesignState,"decoded operation kind");
  return std::get<EditDesignStateOpV1>(decoded.operation.payload);
}
const ComponentInstanceContentV1& instance(const EditDesignStateOpV1& edit) {
  require(edit.after.has_value() && edit.objects.size()==1 && edit.objects[0].after.has_value(),"operation carrier");
  return std::get<ComponentInstanceContentV1>(edit.objects[0].after->content);
}
} // namespace

int main() {
  auto f=fixture();
  const auto decoded=roundTrip(operation(f));
  const auto& edit=change(decoded); const auto& item=instance(edit);
  require(edit.after->definitions.size()==2 && edit.after->definitions[0].definition_id==id(1),"normalized definitions");
  require(item.mappings.size()==7 && item.mappings[0].source==SourcePath{{id(1),id(10)}},"normalized mappings");
  const auto findMapping=[&](const SourcePath& p) {
    return std::find_if(item.mappings.begin(),item.mappings.end(),[&](const auto& m){return m.source==p;});
  };
  const auto left=findMapping(path(11,21)), right=findMapping(path(12,21));
  require(left!=item.mappings.end() && left->materialized_id==id(104),"first full nested path and identity");
  require(right!=item.mappings.end() && right->materialized_id==id(107),"second full nested path and identity");
  require(item.overrides.size()==2 && item.overrides[0].override_id==id(200),"normalized override presence");
  const auto& equal=item.overrides[0]; const auto& mask=item.overrides[1];
  require(equal.action==InstanceOverrideAction::kSetValue && equal.target &&
      equal.target->instance_source==path(11,21) && std::get<float>(std::get<PropertyValue>(equal.value))==0.5F,
      "explicit equal override survives");
  const auto& source=edit.after->definitions[1].source_objects[1];
  require(source.id==id(21) && std::get<float>(source.properties.entries[0].value)==0.5F,"source value retained");
  require(mask.action==InstanceOverrideAction::kMaskChild && mask.masked_child==path(12,21) &&
      std::holds_alternative<std::monostate>(mask.value),"explicit mask survives");
  const std::vector<ObjectRecord> live{*edit.objects[0].after};
  require(validateComponentDocumentGraph(*edit.after,live).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,
      "complete graph remains a candidate, not admission");

  auto cleared=fixture(); auto& clearContent=std::get<ComponentInstanceContentV1>(cleared.live.content);
  clearContent.overrides.erase(std::remove_if(clearContent.overrides.begin(),clearContent.overrides.end(),
      [](const auto& o){return o.override_id==id(200);}),clearContent.overrides.end());
  const auto clearedRead=roundTrip(operation(cleared));
  require(instance(change(clearedRead)).overrides.size()==1 &&
      instance(change(clearedRead)).overrides[0].action==InstanceOverrideAction::kMaskChild,"clear removes only SET");
  require(SemanticCodec::encodeProtobufOperation(decoded.operation).bytes!=
      SemanticCodec::encodeProtobufOperation(clearedRead.operation).bytes,"equal SET and absence have distinct bytes");

  auto missing=fixture(); auto& missingMappings=std::get<ComponentInstanceContentV1>(missing.live.content).mappings;
  missingMappings.erase(std::remove_if(missingMappings.begin(),missingMappings.end(),
      [](const auto& m){return m.source==path(11,21);}),missingMappings.end());
  const auto missingRead=roundTrip(operation(missing)); const auto& missingEdit=change(missingRead);
  const std::vector<ObjectRecord> missingLive{*missingEdit.objects[0].after};
  require(validateComponentDocumentGraph(*missingEdit.after,missingLive).issue==ComponentDocumentIssue::kMapping,
      "well-formed wire with missing mapping fails graph");

  auto wrongParent=fixture(); wrongParent.state.definitions[0].source_objects[0].placement.parent_id=id(99);
  const auto wrongRead=roundTrip(operation(wrongParent)); const auto& wrongEdit=change(wrongRead);
  const std::vector<ObjectRecord> wrongLive{*wrongEdit.objects[0].after};
  require(validateComponentDocumentGraph(*wrongEdit.after,wrongLive).issue==ComponentDocumentIssue::kTree,
      "well-formed wire with wrong source parent fails graph");
  ReferenceObjectStore store; AppliedOperationLedger ledger;
  require(OperationEngine{}.prepare(decoded.operation,{store,ledger}).disposition==PrepareDisposition::kRejected,
      "codec roundtrip does not imply operation admission");
  std::cout << "W18 component codec regression passed; admission remains closed\n";
}
