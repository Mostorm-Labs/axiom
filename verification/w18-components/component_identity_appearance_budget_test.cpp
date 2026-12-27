// Structural candidate regression only. The ledger below is deliberately a
// fixture: nothing here reserves identities, authorizes, or commits an edit.
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "canvas/semantic/validator.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/codec.hpp"
#include "component_identity_projection.hpp"
#include "design_document_audit.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(unsigned n) {return ObjectId::fromUint64(n);}
void require(bool value,std::string_view message) {if(!value){std::cerr<<"FAILED: "<<message<<'\n';std::exit(1);}}
struct FixtureLedger final : AppliedOperationView {
  std::vector<AppliedOperationEntry> entries;
  std::optional<AppliedOperationEntry> find(const OperationId& target) const override {
    for(const auto& entry:entries) if(entry.canonical_operation.id==target) return entry;
    return std::nullopt;
  }
};
IdentityRecord identity(unsigned n,IdentityRole role,OperationId operation) {
  IdentityRecord result;result.key.id=id(n);result.role=role;
  result.origin.initial_role=role;result.origin.creation_operation=operation;return result;
}
}
int main() {
  const DocumentId doc{id(200)};const OperationId created{id(210)}, undoId{id(211)}, redoId{id(212)};
  ObjectRecord source;source.id=id(11);source.kind=ObjectKind::kShape;source.kind_version=1;
  source.content=ShapeContent{1,10,10,{}};source.placement.order_key=OrderKey({1});
  const SourcePath path{{id(1),source.id}};
  ComponentInstanceContentV1 instance;instance.definition_id=id(1);instance.mappings={{path,id(101)}};
  ObjectRecord root;root.id=id(100);root.kind=ObjectKind::kComponentInstance;root.kind_version=1;
  root.content=instance;root.placement.order_key=OrderKey({1});
  auto mapping=identity(101,IdentityRole::kMaterialized,created);
  mapping.current_owner=root.id;mapping.current_path=path;mapping.origin.initial_owner=root.id;mapping.origin.initial_path=path;
  DesignStateV1 state;state.definitions={{id(1),1,source.id,{source}}};
  state.document_identities={identity(1,IdentityRole::kDefinition,created),identity(11,IdentityRole::kSourceObject,created),
      identity(100,IdentityRole::kInstance,created),mapping};
  EditDesignStateOpV1 edit;edit.after=state;edit.objects={{root.id,std::nullopt,root}};
  const Operation forward{created,doc,1,1,edit};
  const std::vector<ObjectRecord> live{root}, emptyLive;
  require(validatePayloadStructure(forward).ok(),"valid structural operation");
  require(validateComponentDocumentGraph(state,live).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,
      "four-identity component graph");
  require(auditDesignDocument(state,live,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "same-graph audit remains pending");
  require(preflightComponentIdentityProjection(DesignStateV1{},emptyLive,{},state,live,state.document_identities,{}).issue==
      ComponentIdentityIssue::kNeedsFinalValidation,"four roles agree with graph");
  FixtureLedger history;
  require(preflightIdentityTransition(doc,created,{},state.document_identities,history).issue==
      IdentityPreflightIssue::kNeedsFinalValidation,"new identities structurally valid only");
  auto wrong=state;wrong.document_identities.back().current_owner=id(99);
  require(preflightComponentIdentityProjection(DesignStateV1{},emptyLive,{},wrong,live,wrong.document_identities,{}).issue==
      ComponentIdentityIssue::kLocation,"forged mapping owner rejected");
  wrong=state;wrong.document_identities.pop_back();
  require(preflightComponentIdentityProjection(DesignStateV1{},emptyLive,{},wrong,live,wrong.document_identities,{}).issue==
      ComponentIdentityIssue::kMissing,"missing mapping identity rejected");
  ReferenceObjectStore before;StagedObjectView after(before);after.stageDesignState(state);
  require(after.stageCreate(root),"stage fixture only");
  const auto budget=prepareDesignHistoryInverseBudget(forward,before,after);
  require(budget.issue==DesignHistoryInverseBudgetIssue::kReady && budget.bounded_work_units>0,"default shape inverse budget");
  auto group=root;
  group.kind=ObjectKind::kGroup;
  group.content=GroupContent{};
  auto child=source;
  child.id=mapping.key.id;
  child.placement.parent_id=root.id;
  auto detached=state;
  for(auto& record:detached.document_identities) {
    if(record.key.id!=root.id && record.key.id!=child.id) continue;
    record.role=IdentityRole::kObject;
    record.current_owner.reset();
    record.current_path.reset();
  }
  auto detachBudget=[&](const DesignStateV1& next) {
    EditDesignStateOpV1 change;
    change.before=state;
    change.after=next;
    change.objects={{root.id,root,group},{child.id,std::nullopt,child}};
    StagedObjectView staged(static_cast<const ObjectStore&>(after));
    staged.stageDesignState(next);
    require(staged.stageReplace(group) && staged.stageCreate(child),"stage detached objects");
    return prepareDesignHistoryInverseBudget(Operation{OperationId{id(240)},doc,1,1,change},after,staged).issue;
  };
  require(detachBudget(detached)==DesignHistoryInverseBudgetIssue::kReady,"exact detach is measurable");
  require(detachBudget(state)==DesignHistoryInverseBudgetIssue::kUnsupported,"detach retained linked roles");
  history.entries={{forward,std::nullopt}}; // Simulated, not an accepted Runtime ledger.
  const auto inverse=constructAcceptedIdentityInverse(forward,after,undoId,history);
  require(inverse.has_value(),"inverse candidate from simulated history");
  const auto actualMeasure=SemanticCodec::measureProtobufOperation(*inverse);
  const auto actualWire=SemanticCodec::encodeProtobufOperation(*inverse);
  require(actualMeasure.ok() && actualWire.ok() && actualWire.bytes.size()==actualMeasure.bytes &&
      budget.inverse_wire_bytes>=actualWire.bytes.size(),"encoded inverse within bound");
  const auto& undone=std::get<EditDesignStateOpV1>(inverse->payload);
  require(undone.before==edit.after && undone.after && undone.after->definitions.empty() &&
      undone.after->document_identities.size()==4 && undone.objects.size()==1 &&
      undone.objects[0].before==root && !undone.objects[0].after,"inverse retains ledger and removes instance");
  for(const auto& entry:undone.after->document_identities) require(entry.retired_by==undoId,"all four identities retired");
  require(preflightIdentityTransition(*inverse,history).issue==IdentityPreflightIssue::kNeedsFinalValidation,
      "retirement candidate only");
  require(preflightComponentIdentityProjection(state,live,state.document_identities,*undone.after,emptyLive,
      undone.after->document_identities,{}).issue==ComponentIdentityIssue::kNeedsFinalValidation,"retired component projection");
  require(auditDesignDocument(*undone.after,emptyLive,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "retired-only graph audit");
  ReferenceObjectStore empty;StagedObjectView afterUndo(empty);afterUndo.stageDesignState(undone.after);
  history.entries.push_back({*inverse,std::nullopt});
  const auto redo=constructAcceptedIdentityInverse(*inverse,afterUndo,redoId,history);
  require(redo.has_value(),"one redo from simulated forward and inverse");
  const auto& redone=std::get<EditDesignStateOpV1>(redo->payload);
  require(redone.after==std::optional{state} && redone.objects[0].after==root,"redo preserves four IDs");
  require(preflightIdentityTransition(*redo,history).issue==IdentityPreflightIssue::kNeedsFinalValidation,
      "redo identity candidate only");
  history.entries.erase(history.entries.begin());
  require(!constructAcceptedIdentityInverse(*inverse,afterUndo,redoId,history),"missing forward history rejected");
  history.entries={{forward,std::nullopt}};
  auto wrongDoc=forward;wrongDoc.document_id=DocumentId{id(201)};
  require(!constructAcceptedIdentityInverse(wrongDoc,after,undoId,history),"foreign history rejected");
  auto styled=forward;auto& styledEdit=std::get<EditDesignStateOpV1>(styled.payload);
  styledEdit.after->definitions[0].source_objects[0].properties.entries={{3,PropertyValue{0.5F}}};
  StagedObjectView styledAfter(before);styledAfter.stageDesignState(styledEdit.after);require(styledAfter.stageCreate(root),"stage styled fixture");
  require(auditDesignDocument(*styledEdit.after,live,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "styled shape is structurally supported");
  const auto styledBudget=prepareDesignHistoryInverseBudget(styled,before,styledAfter);
  require(styledBudget.issue==DesignHistoryInverseBudgetIssue::kReady,"authored opacity is budgeted");
  history.entries={{styled,std::nullopt}};
  const auto styledInverse=constructAcceptedIdentityInverse(styled,styledAfter,undoId,history);
  require(styledInverse.has_value(),"styled inverse with simulated history");
  const auto styledMeasure=SemanticCodec::measureProtobufOperation(*styledInverse);
  const auto styledWire=SemanticCodec::encodeProtobufOperation(*styledInverse);
  require(styledMeasure.ok() && styledWire.ok() && styledWire.bytes.size()==styledMeasure.bytes &&
      styledBudget.inverse_wire_bytes>=styledWire.bytes.size(),"styled inverse wire bound");
  auto overridden=forward;auto& overriddenEdit=std::get<EditDesignStateOpV1>(overridden.payload);
  overriddenEdit.after->definitions[0].source_objects[0].properties.entries={{3,PropertyValue{0.5F}}};
  DesignTarget target;target.object_id=root.id;target.instance_source=path;
  target.kind=DesignTargetKind::kProperty;target.property_field_id=3;
  InstanceOverride local;local.override_id=id(102);local.action=InstanceOverrideAction::kSetValue;
  local.target=target;local.value=PropertyValue{0.5F};
  auto overriddenRoot=root;
  std::get<ComponentInstanceContentV1>(overriddenRoot.content).overrides.push_back(local);
  overriddenEdit.objects[0].after=overriddenRoot;
  overriddenEdit.after->document_identities.push_back(identity(102,IdentityRole::kInstanceOverride,created));
  const std::vector<ObjectRecord> overriddenLive{overriddenRoot};
  StagedObjectView overriddenAfter(before);overriddenAfter.stageDesignState(overriddenEdit.after);
  require(overriddenAfter.stageCreate(overriddenRoot),"stage override fixture");
  require(auditDesignDocument(*overriddenEdit.after,overriddenLive,ResourceManifest{}).issue==
      DesignDocumentAuditIssue::kNeedsFinalValidation,"explicit override structurally supported");
  const auto canonicalOverride=normalizeOperation(overridden);
  require(canonicalOverride.ok() &&
      std::get<ComponentInstanceContentV1>(std::get<EditDesignStateOpV1>(canonicalOverride.value.payload)
          .objects[0].after->content).overrides.size()==1,"explicit equal override is retained");
  const auto overrideBudget=prepareDesignHistoryInverseBudget(overridden,before,overriddenAfter);
  require(overrideBudget.issue==DesignHistoryInverseBudgetIssue::kReady,"explicit opacity override is budgeted");
  history.entries={{overridden,std::nullopt}};
  const auto overrideInverse=constructAcceptedIdentityInverse(overridden,overriddenAfter,undoId,history);
  require(overrideInverse.has_value(),"override inverse with simulated history");
  const auto overrideMeasure=SemanticCodec::measureProtobufOperation(*overrideInverse);
  const auto overrideWire=SemanticCodec::encodeProtobufOperation(*overrideInverse);
  require(overrideMeasure.ok() && overrideWire.ok() && overrideWire.bytes.size()==overrideMeasure.bytes &&
      overrideBudget.inverse_wire_bytes>=overrideWire.bytes.size(),"override inverse wire bound");
  const OperationId clearId{id(213)};
  EditDesignStateOpV1 clearEdit;
  clearEdit.before=overriddenEdit.after;clearEdit.after=overriddenEdit.after;
  clearEdit.after->document_identities.back().retired_by=clearId;
  clearEdit.objects={{root.id,overriddenRoot,root}};
  require(std::get<ComponentInstanceContentV1>(clearEdit.objects[0].after->content).overrides.empty(),
      "clear removes explicit override record");
  const Operation clear{clearId,doc,1,1,clearEdit};
  StagedObjectView clearAfter(overriddenAfter);clearAfter.stageDesignState(clearEdit.after);
  require(clearAfter.stageReplace(root),"stage clear fixture");
  require(auditDesignDocument(*clearEdit.after,live,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "cleared graph retains retired override identity");
  const auto clearBudget=prepareDesignHistoryInverseBudget(clear,overriddenAfter,clearAfter);
  require(clearBudget.issue==DesignHistoryInverseBudgetIssue::kReady,"override clear is budgeted");
  history.entries={{clear,std::nullopt}};
  const auto clearInverse=constructAcceptedIdentityInverse(clear,clearAfter,undoId,history);
  require(clearInverse.has_value(),"clear inverse with simulated history");
  const auto clearMeasure=SemanticCodec::measureProtobufOperation(*clearInverse);
  const auto clearWire=SemanticCodec::encodeProtobufOperation(*clearInverse);
  require(clearMeasure.ok() && clearWire.ok() && clearWire.bytes.size()==clearMeasure.bytes &&
      clearBudget.inverse_wire_bytes>=clearWire.bytes.size(),"clear inverse wire bound");

  auto solid=forward;auto& solidEdit=std::get<EditDesignStateOpV1>(solid.payload);
  solidEdit.after->definitions[0].source_objects[0].properties.entries=
      {{0x100U,PropertyValue{FillStyleValue{SolidFill{{1,0,0,1}}}}}};
  StagedObjectView solidAfter(before);solidAfter.stageDesignState(solidEdit.after);require(solidAfter.stageCreate(root),"stage solid fill");
  const auto solidBudget=prepareDesignHistoryInverseBudget(solid,before,solidAfter);
  require(solidBudget.issue==DesignHistoryInverseBudgetIssue::kReady,"solid fill is budgeted");
  history.entries={{solid,std::nullopt}};
  const auto solidInverse=constructAcceptedIdentityInverse(solid,solidAfter,undoId,history);
  require(solidInverse.has_value(),"solid inverse with simulated history");
  const auto solidMeasure=SemanticCodec::measureProtobufOperation(*solidInverse);
  const auto solidWire=SemanticCodec::encodeProtobufOperation(*solidInverse);
  require(solidMeasure.ok() && solidWire.ok() && solidWire.bytes.size()==solidMeasure.bytes &&
      solidBudget.inverse_wire_bytes>=solidWire.bytes.size(),"solid inverse wire bound");

  auto noFill=overridden;auto& noFillEdit=std::get<EditDesignStateOpV1>(noFill.payload);
  noFillEdit.after->definitions[0].source_objects[0].properties.entries.clear();
  auto& noFillRoot=*noFillEdit.objects[0].after;
  auto& noFillOverride=std::get<ComponentInstanceContentV1>(noFillRoot.content).overrides[0];
  noFillOverride.target->property_field_id=0x100U;
  noFillOverride.value=PropertyValue{FillStyleValue{NoFill{}}};
  StagedObjectView noFillAfter(before);noFillAfter.stageDesignState(noFillEdit.after);
  require(noFillAfter.stageCreate(noFillRoot),"stage equal NoFill override");
  const std::vector<ObjectRecord> noFillLive{noFillRoot};
  require(auditDesignDocument(*noFillEdit.after,noFillLive,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "equal NoFill override survives in graph");
  const auto noFillBudget=prepareDesignHistoryInverseBudget(noFill,before,noFillAfter);
  require(noFillBudget.issue==DesignHistoryInverseBudgetIssue::kReady,"explicit equal NoFill is budgeted");
  history.entries={{noFill,std::nullopt}};
  const auto noFillInverse=constructAcceptedIdentityInverse(noFill,noFillAfter,undoId,history);
  require(noFillInverse.has_value(),"NoFill inverse with simulated history");
  const auto noFillMeasure=SemanticCodec::measureProtobufOperation(*noFillInverse);
  const auto noFillWire=SemanticCodec::encodeProtobufOperation(*noFillInverse);
  require(noFillMeasure.ok() && noFillWire.ok() && noFillWire.bytes.size()==noFillMeasure.bytes &&
      noFillBudget.inverse_wire_bytes>=noFillWire.bytes.size(),"NoFill inverse wire bound");

  auto invalid=styled;auto& invalidEdit=std::get<EditDesignStateOpV1>(invalid.payload);
  invalidEdit.after->definitions[0].source_objects[0].properties.entries[0].value=PropertyValue{2.0F};
  StagedObjectView invalidAfter(before);invalidAfter.stageDesignState(invalidEdit.after);require(invalidAfter.stageCreate(root),"stage invalid opacity");
  require(prepareDesignHistoryInverseBudget(invalid,before,invalidAfter).issue==DesignHistoryInverseBudgetIssue::kUnsupported,
      "invalid opacity rejected by bounded scanner");
  require(auditDesignDocument(*invalidEdit.after,live,ResourceManifest{}).issue!=DesignDocumentAuditIssue::kNeedsFinalValidation,
      "invalid opacity rejected by graph audit independently");
  auto pattern=solid;auto& patternEdit=std::get<EditDesignStateOpV1>(pattern.payload);
  patternEdit.after->definitions[0].source_objects[0].properties.entries[0].value=PropertyValue{FillStyleValue{PatternFillV1{}}};
  StagedObjectView patternAfter(before);patternAfter.stageDesignState(patternEdit.after);require(patternAfter.stageCreate(root),"stage unsupported pattern");
  require(auditDesignDocument(*patternEdit.after,live,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "pattern is a valid graph outside the bounded history subset");
  require(prepareDesignHistoryInverseBudget(pattern,before,patternAfter).issue==DesignHistoryInverseBudgetIssue::kUnsupported,
      "unsupported pattern rejected by bounded scanner");
  auto wrongPath=overriddenRoot;
  std::get<ComponentInstanceContentV1>(wrongPath.content).overrides[0].target->instance_source=SourcePath{{id(1),id(99)}};
  require(validateComponentDocumentGraph(*overriddenEdit.after,std::vector<ObjectRecord>{wrongPath}).issue==ComponentDocumentIssue::kMapping,
      "graph preflight rejects incorrect path independently of budget");
  require(!before.designState() && before.size()==0 && after.designState()==std::optional{state} && after.size()==1,
      "fixtures unchanged");
  std::cout<<"W18 four-identity component candidates checked; ledger is simulated and admission remains closed\n";
}
