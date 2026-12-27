#include "detach_fixture.hpp"
#include "component_identity_projection.hpp"
#include "design_document_audit.hpp"
#include "design_identity_preflight.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
namespace {
void require(bool ok, std::string_view what) {
  if (!ok) {std::cerr << "W18 detach fixture: " << what << '\n'; std::exit(1);}
}
void checkGraph(const DesignStateV1& state,const std::vector<ObjectRecord>& live,const char* side) {
  const ResourceManifest manifest{};
  const auto graph=validateComponentDocumentGraph(state,live);
  if(graph.issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation) {
    std::cerr << side << " component graph issue=" << static_cast<int>(graph.issue) << '\n'; std::exit(1);
  }
  const auto refs=preflightDesignReferences(state,live,manifest);
  if(refs.issue!=DesignReferenceIssue::kNeedsFinalValidation) {
    std::cerr << side << " references issue=" << static_cast<int>(refs.issue) << '\n'; std::exit(1);
  }
  const auto inventory=auditDesignIdentityInventory(state,live);
  if(inventory.issue!=IdentityInventoryIssue::kNeedsFinalValidation) {
    std::cerr << side << " inventory issue=" << static_cast<int>(inventory.issue) << '\n'; std::exit(1);
  }
  const auto index=buildDesignReferenceIndex(state,live,manifest);
  require(index.issue==DesignReferenceIndexIssue::kNeedsFinalValidation && index.index.has_value(),"reference index");
  const auto audit=auditDesignDocument(state,live,manifest);
  if(audit.issue!=DesignDocumentAuditIssue::kNeedsFinalValidation) {
    std::cerr << side << " audit issue=" << static_cast<int>(audit.issue) << '\n'; std::exit(1);
  }
}
}
int main() {
  const auto f=ordinaryDetachFixture();
  const auto before=f.before,after=f.after; const auto beforeLive=f.beforeLive,afterLive=f.afterLive;
  checkGraph(f.before,f.beforeLive,"before"); checkGraph(f.after,f.afterLive,"after");
  const auto projection=preflightComponentIdentityProjection(f.before,f.beforeLive,f.before.document_identities,
      f.after,f.afterLive,f.after.document_identities,f.migrations);
  require(projection.issue==ComponentIdentityIssue::kNeedsFinalValidation,"detach identity projection");
  const auto detach=validateComponentDetachTransition(f.before,f.beforeLive,f.after,f.afterLive,f.instance,
      ComponentDetachDirection::kDetach,{});
  require(detach.issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,"detach structural transition");
  AppliedOperationLedger accepted;
  const auto identity=preflightIdentityTransition(DocumentId{detachId(241)},OperationId{detachId(242)},
      f.before.document_identities,f.after.document_identities,accepted,{},f.migrations);
  require(identity.issue==IdentityPreflightIssue::kNeedsFinalValidation,"identity transitions");
  auto bad=f.migrations; bad[1].before_owner=f.sibling;
  require(preflightComponentIdentityProjection(f.before,f.beforeLive,f.before.document_identities,
      f.after,f.afterLive,f.after.document_identities,bad).issue==ComponentIdentityIssue::kWitness,"forged owner");
  bad=f.migrations; bad[2].before_path=SourcePath{{f.definition,f.sourceRoot}};
  require(preflightComponentIdentityProjection(f.before,f.beforeLive,f.before.document_identities,
      f.after,f.afterLive,f.after.document_identities,bad).issue==ComponentIdentityIssue::kWitness,"forged path");
  bad=f.migrations; bad[1].before_path=SourcePath{{f.definition,f.sourceChild}};
  require(preflightComponentIdentityProjection(f.before,f.beforeLive,f.before.document_identities,
      f.after,f.afterLive,f.after.document_identities,bad).issue==ComponentIdentityIssue::kWitness,"forged root path");
  auto missing=f.afterLive; missing.pop_back();
  require(validateComponentDocumentGraph(f.before,f.beforeLive).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,
      "before remains valid");
  require(auditDesignDocument(f.after,missing,{}).issue!=DesignDocumentAuditIssue::kNeedsFinalValidation,
      "partial detach must not audit");
  require(f.before==before && f.after==after && f.beforeLive==beforeLive && f.afterLive==afterLive,"inputs unchanged");
  auto masked=f;
  InstanceOverride mask; mask.override_id=detachId(230); mask.action=InstanceOverrideAction::kMaskChild;
  mask.masked_child=SourcePath{{f.definition,f.sourceChild}};
  std::get<ComponentInstanceContentV1>(masked.beforeLive[0].content).overrides.push_back(mask);
  masked.before.document_identities.push_back(detachIdentity(mask.override_id,IdentityRole::kInstanceOverride));
  checkGraph(masked.before,masked.beforeLive,"masked before");
  require(validateComponentDetachTransition(masked.before,masked.beforeLive,masked.after,masked.afterLive,
      f.instance,ComponentDetachDirection::kDetach,{}).issue==ComponentDocumentIssue::kDetach,"retained mask rejected");
  const auto nested=nestedDetachFixture();
  checkGraph(nested.before,nested.beforeLive,"nested before"); checkGraph(nested.after,nested.afterLive,"nested after");
  require(preflightComponentIdentityProjection(nested.before,nested.beforeLive,nested.before.document_identities,
      nested.after,nested.afterLive,nested.after.document_identities,nested.migrations).issue==
      ComponentIdentityIssue::kNeedsFinalValidation,"nested linked identity relocation");
  require(validateComponentDetachTransition(nested.before,nested.beforeLive,nested.after,nested.afterLive,nested.instance,
      ComponentDetachDirection::kDetach,{}).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation,"nested detach");
  auto forged=nested.migrations; forged.back().after_owner=nested.sibling;
  require(preflightComponentIdentityProjection(nested.before,nested.beforeLive,nested.before.document_identities,
      nested.after,nested.afterLive,nested.after.document_identities,forged).issue==ComponentIdentityIssue::kWitness,
      "nested identity owner witness rejected");
  auto spurious=nested.afterLive; auto extra=detachGroup(103,1,detachId(102)); spurious.push_back(extra);
  require(validateComponentDocumentGraph(nested.after,spurious).issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation,
      "linked descendant cannot become extra live object");
  std::cout << "W18 ordinary detach fixture: structural checks need final validation\n";
}
