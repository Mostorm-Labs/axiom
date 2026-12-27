// Structural candidate regression only. The ledger below is deliberately a
// fixture: nothing here reserves identities, authorizes, or commits an edit.
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "canvas/semantic/validator.hpp"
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
  history.entries={{forward,std::nullopt}}; // Simulated, not an accepted Runtime ledger.
  const auto inverse=constructAcceptedIdentityInverse(forward,after,undoId,history);
  require(inverse.has_value(),"inverse candidate from simulated history");
  const auto actualMeasure=SemanticCodec::measureProtobufOperation(*inverse);
  require(actualMeasure.ok() && budget.inverse_wire_bytes>=actualMeasure.bytes,"measured inverse within bound");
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
  require(prepareDesignHistoryInverseBudget(styled,before,styledAfter).issue==DesignHistoryInverseBudgetIssue::kUnsupported,
      "authored opacity exceeds current supported budget domain");
  auto overridden=forward;auto& overriddenEdit=std::get<EditDesignStateOpV1>(overridden.payload);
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
  require(prepareDesignHistoryInverseBudget(overridden,before,overriddenAfter).issue==
      DesignHistoryInverseBudgetIssue::kUnsupported,"explicit override exceeds current supported budget domain");
  require(!before.designState() && before.size()==0 && after.designState()==std::optional{state} && after.size()==1,
      "fixtures unchanged");
  std::cout<<"W18 four-identity component candidates checked; ledger is simulated and admission remains closed\n";
}
