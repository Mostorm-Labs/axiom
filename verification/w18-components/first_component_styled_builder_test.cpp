// Builder-only tests: IDs below are supplied fixtures, not Runtime reservations.
#include "first_component_intent.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "design_document_audit.hpp"
#include "design_identity_preflight.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>

namespace {
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::interaction::internal;
ObjectId id(unsigned n){return ObjectId::fromUint64(n);}
void require(bool value,std::string_view reason){if(!value){std::cerr<<"FAILED: "<<reason<<'\n';std::exit(1);}}
}
int main() {
  const DocumentId document{id(200)};
  FirstComponentRequest request;
  request.shape=ShapeContent{1,20,30,{}};
  request.sourceTransform.tx=2;
  request.instanceTransform.ty=3;
  FirstComponentIds ids;
  ids.operation=OperationId{id(210)};
  ids.definition=id(90);ids.source=id(7);ids.instance=id(40);ids.materialized=id(2);
  const auto operation=buildFirstComponentOperation(document,request,ids);
  require(operation && operation->id==ids.operation && operation->document_id==document,"candidate operation envelope");
  const auto* edit=std::get_if<EditDesignStateOpV1>(&operation->payload);
  require(edit && !edit->before && edit->after && edit->objects.size()==1 &&
      !edit->objects[0].before && edit->objects[0].after && edit->objects[0].object_id==ids.instance,
      "absent preimage and one live instance");
  const auto& state=*edit->after;const auto& live=*edit->objects[0].after;
  require(state.definitions.size()==1 && state.definitions[0].definition_id==ids.definition &&
      state.definitions[0].root_source_id==ids.source && state.definitions[0].source_objects.size()==1,
      "single definition and source");
  const auto& source=state.definitions[0].source_objects[0];
  require(source.id==ids.source && source.kind==ObjectKind::kShape && source.kind_version==1 &&
      !source.placement.parent_id && source.placement.order_key==OrderKey({1}) &&
      source.transform==request.sourceTransform && std::get<ShapeContent>(source.content)==request.shape,
      "source graph and placement");
  const SourcePath path{{ids.definition,ids.source}};
  const auto* body=std::get_if<ComponentInstanceContentV1>(&live.content);
  require(body && body->definition_id==ids.definition && body->mappings.size()==1 &&
      body->mappings[0].source==path && body->mappings[0].materialized_id==ids.materialized &&
      live.kind==ObjectKind::kComponentInstance && !live.placement.parent_id &&
      live.placement.order_key==OrderKey({1}) && live.transform==request.instanceTransform,
      "live instance and full path mapping");
  require(state.document_identities.size()==4 && state.scoped_identities.empty(),"four document identities");
  require(std::is_sorted(state.document_identities.begin(),state.document_identities.end(),
      [](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);}),"canonical identity ordering");
  const auto check=[&](ObjectId key,IdentityRole role){
    const auto entry=std::find_if(state.document_identities.begin(),state.document_identities.end(),
        [&](const auto& item){return item.key.id==key;});
    require(entry!=state.document_identities.end() && entry->role==role && entry->origin.initial_role==role &&
        entry->origin.creation_operation==ids.operation && !entry->retired_by,"identity role and origin");
    if(role==IdentityRole::kMaterialized)
      require(entry->current_owner==ids.instance && entry->origin.initial_owner==ids.instance &&
          entry->current_path==path && entry->origin.initial_path==path,"mapping provenance");
    else require(!entry->current_owner && !entry->current_path && !entry->origin.initial_owner &&
        !entry->origin.initial_path,"unmapped identity location");
  };
  check(ids.definition,IdentityRole::kDefinition);check(ids.source,IdentityRole::kSourceObject);
  check(ids.instance,IdentityRole::kInstance);check(ids.materialized,IdentityRole::kMaterialized);
  const std::vector<ObjectRecord> objects{live};
  require(validateComponentDocumentGraph(state,objects).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,
      "component graph is a candidate");
  require(auditDesignDocument(state,objects,ResourceManifest{}).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "cross-domain audit remains needs-final");
  auto bad=ids;bad.materialized=ids.source;
  require(!buildFirstComponentOperation(document,request,bad),"duplicate document ID rejected");
  bad=ids;bad.instance={};require(!buildFirstComponentOperation(document,request,bad),"zero instance rejected");
  bad=ids;bad.operation={};require(!buildFirstComponentOperation(document,request,bad),"zero operation rejected");
  require(!buildFirstComponentOperation(DocumentId{},request,ids),"zero document rejected");
  auto invalid=request;invalid.shape.width=0;
  require(!buildFirstComponentOperation(document,invalid,ids),"invalid shape rejected");
  invalid=request;invalid.shape.shape_kind=3;
  require(!buildFirstComponentOperation(document,invalid,ids),"unsupported shape version rejected");
  invalid=request;invalid.shape.label=RichTextContent{};
  require(!buildFirstComponentOperation(document,invalid,ids),"shape text rejected");
  invalid=request;invalid.instanceTransform.tx=std::numeric_limits<double>::infinity();
  require(!buildFirstComponentOperation(document,invalid,ids),"non-finite transform rejected");
  auto defaults=request;
  defaults.properties.entries={{3,PropertyValue{1.0F}},{0x100U,PropertyValue{FillStyleValue{NoFill{}}}}};
  auto defaultOp=buildFirstComponentOperation(document,defaults,ids);
  require(defaultOp && std::get<EditDesignStateOpV1>(defaultOp->payload).after->definitions[0]
      .source_objects[0].properties.entries.empty(),"source defaults normalize away");
  auto styled=request;
  styled.properties.entries={{3,PropertyValue{0.5F}},{0x100U,PropertyValue{FillStyleValue{SolidFill{{1,0,0,1}}}}}};
  auto styledOp=buildFirstComponentOperation(document,styled,ids);
  require(styledOp.has_value(),"budgeted shape properties construct");
  const auto& styledEdit=std::get<EditDesignStateOpV1>(styledOp->payload);
  require(styledEdit.after->definitions[0].source_objects[0].properties==styled.properties,
      "authored non-default opacity and fill preserved");
  const auto encoded=SemanticCodec::encodeProtobufOperation(*styledOp);
  require(encoded.ok() && !encoded.bytes.empty(),"styled candidate has real encoded bytes");
  ReferenceObjectStore base;StagedObjectView staged(base);
  staged.stageDesignState(styledEdit.after);require(staged.stageCreate(*styledEdit.objects[0].after),"stage styled candidate");
  require(prepareDesignHistoryInverseBudget(*styledOp,base,staged).issue==DesignHistoryInverseBudgetIssue::kReady,
      "styled candidate has measurable inverse budget");
  const auto liveShape=*styledEdit.objects[0].after;
  auto withOverride=liveShape;
  DesignTarget target;target.object_id=ids.instance;target.instance_source=path;
  target.kind=DesignTargetKind::kProperty;target.property_field_id=3;
  InstanceOverride over;over.override_id=id(120);over.action=InstanceOverrideAction::kSetValue;
  over.target=target;over.value=PropertyValue{0.5F};
  std::get<ComponentInstanceContentV1>(withOverride.content).overrides.push_back(over);
  auto setState=*styledEdit.after;
  IdentityRecord overrideIdentity;overrideIdentity.key.id=over.override_id;overrideIdentity.role=IdentityRole::kInstanceOverride;
  overrideIdentity.origin.initial_role=IdentityRole::kInstanceOverride;overrideIdentity.origin.creation_operation=OperationId{id(211)};
  setState.document_identities.push_back(overrideIdentity);
  std::sort(setState.document_identities.begin(),setState.document_identities.end(),
      [](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);});
  EditDesignStateOpV1 setEdit;setEdit.before=styledEdit.after;setEdit.after=setState;
  setEdit.objects={{ids.instance,liveShape,withOverride}};
  Operation setOp{OperationId{id(211)},document,1,1,setEdit};
  auto normalizedSet=normalizeOperation(setOp);
  require(normalizedSet.ok() && std::get<ComponentInstanceContentV1>(std::get<EditDesignStateOpV1>(normalizedSet.value.payload)
      .objects[0].after->content).overrides.size()==1,"equal explicit override retained");
  StagedObjectView setAfter(staged);setAfter.stageDesignState(setState);
  require(setAfter.stageReplace(withOverride),"stage equal override");
  require(auditDesignDocument(setState,std::vector<ObjectRecord>{withOverride},ResourceManifest{}).issue==
      DesignDocumentAuditIssue::kNeedsFinalValidation &&
      prepareDesignHistoryInverseBudget(setOp,staged,setAfter).issue==DesignHistoryInverseBudgetIssue::kReady,
      "equal override is valid and bounded candidate");
  auto noFillRoot=withOverride;
  auto& noFillOverride=std::get<ComponentInstanceContentV1>(noFillRoot.content).overrides[0];
  noFillOverride.target->property_field_id=0x100U;
  noFillOverride.value=PropertyValue{FillStyleValue{NoFill{}}};
  auto noFillEdit=setEdit;noFillEdit.objects[0].after=noFillRoot;
  Operation noFillOp{OperationId{id(211)},document,1,1,noFillEdit};
  auto normalizedNoFill=normalizeOperation(noFillOp);
  require(normalizedNoFill.ok() && std::get<ComponentInstanceContentV1>(std::get<EditDesignStateOpV1>(normalizedNoFill.value.payload)
      .objects[0].after->content).overrides.size()==1,"explicit NoFill override retained");
  StagedObjectView noFillAfter(staged);noFillAfter.stageDesignState(setState);
  require(noFillAfter.stageReplace(noFillRoot),"stage explicit NoFill override");
  require(auditDesignDocument(setState,std::vector<ObjectRecord>{noFillRoot},ResourceManifest{}).issue==
      DesignDocumentAuditIssue::kNeedsFinalValidation &&
      prepareDesignHistoryInverseBudget(noFillOp,staged,noFillAfter).issue==DesignHistoryInverseBudgetIssue::kReady,
      "explicit NoFill override is valid and bounded candidate");
  auto clearedState=setState;
  const auto clearedIdentity=std::find_if(clearedState.document_identities.begin(),clearedState.document_identities.end(),
      [&](const auto& value){return value.key.id==over.override_id;});
  require(clearedIdentity!=clearedState.document_identities.end(),"override identity present");
  clearedIdentity->retired_by=OperationId{id(212)};
  EditDesignStateOpV1 clearEdit;clearEdit.before=setState;clearEdit.after=clearedState;
  clearEdit.objects={{ids.instance,withOverride,liveShape}};
  Operation clearOp{OperationId{id(212)},document,1,1,clearEdit};
  StagedObjectView cleared(setAfter);cleared.stageDesignState(clearedState);
  require(cleared.stageReplace(liveShape),"stage clear");
  require(std::get<ComponentInstanceContentV1>(clearEdit.objects[0].after->content).overrides.empty() &&
      auditDesignDocument(clearedState,std::vector<ObjectRecord>{liveShape},ResourceManifest{}).issue==
          DesignDocumentAuditIssue::kNeedsFinalValidation &&
      prepareDesignHistoryInverseBudget(clearOp,setAfter,cleared).issue==DesignHistoryInverseBudgetIssue::kReady,
      "clear removes record and retains retired identity");
  invalid=request;invalid.properties.entries={{3,PropertyValue{2.0F}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"out-of-range opacity rejected");
  invalid=request;invalid.properties.entries={{3,PropertyValue{true}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"wrong opacity type rejected");
  invalid=request;invalid.properties.entries={{0x100U,PropertyValue{FillStyleValue{SolidFill{{-1,0,0,1}}}}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"out-of-range color rejected");
  invalid=request;invalid.properties.entries={{0x100U,PropertyValue{FillStyleValue{PatternFillV1{}}}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"unsupported pattern rejected");
  invalid=request;invalid.properties.entries={{1,PropertyValue{true}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"unsupported default field rejected before normalization");
  invalid=request;invalid.properties.entries={{3,PropertyValue{0.5F}},{3,PropertyValue{0.5F}}};
  require(!buildFirstComponentOperation(document,invalid,ids),"duplicate field rejected");
  invalid=styled;invalid.properties.entries.push_back({3,PropertyValue{0.5F}});
  require(!buildFirstComponentOperation(document,invalid,ids),"oversized property bag rejected");
  std::cout<<"W18 styled builder and override candidates checked; admission remains closed\n";
}
