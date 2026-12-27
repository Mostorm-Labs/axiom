// Real Runtime and OperationEngine only. The locally constructed operation is
// an untrusted request, not proof of an owner-issued identity or admission.
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/validator.hpp"
#include "design_document_audit.hpp"
#include "detach_fixture.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
void require(bool condition, std::string_view message) {
  if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::exit(1); }
}
Operation makeOperation(DocumentId document, bool withInstances) {
  auto fixture=ordinaryDetachFixture();
  auto state=fixture.before;
  if (!withInstances) {
    std::erase_if(state.document_identities,[](const auto& identity) {
      return identity.role!=IdentityRole::kDefinition && identity.role!=IdentityRole::kSourceObject;
    });
  }
  const auto operationId=OperationId{detachId(withInstances ? 241 : 240)};
  for (auto& identity : state.document_identities) identity.origin.creation_operation=operationId;
  EditDesignStateOpV1 edit; edit.after=std::move(state);
  if (withInstances) for (const auto& object : fixture.beforeLive)
    edit.objects.push_back({object.id,std::nullopt,object});
  return {operationId,document,1,1,std::move(edit)};
}
}
int main() {
  using canvas::interaction::CanvasEditingRuntime;
  CanvasEditingRuntime runtime;
  require(runtime.bindSurface(256,256),"real Runtime surface");
  const auto view=runtime.captureSemanticReadView();
  require(view && view->isCurrent() && view->designStateStatus()==DesignStateReadStatus::kAbsent,
      "real empty document and captured view");
  const auto objects=runtime.snapshotObjects(); const auto generation=runtime.semanticGeneration();
  const auto ordinal=runtime.canonicalCommitOrdinal(); const auto manifest=*view->manifest();
  auto definition=makeOperation(runtime.documentId(),false);
  auto creation=makeOperation(runtime.documentId(),true);
  for (const auto* operation : {&definition,&creation}) {
    const auto& edit=std::get<EditDesignStateOpV1>(operation->payload);
    std::vector<ObjectRecord> candidate;
    for (const auto& item : edit.objects) candidate.push_back(*item.after);
    require(validatePayloadStructure(*operation).ok(),"operation has valid structural carrier");
    require(auditDesignDocument(*edit.after,candidate,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
        "candidate graph is only needs-final, never admission");
    const auto result=runtime.applyExternalOperation(*operation,ApplySource::kRemoteSync);
    require(result.disposition==ApplyDisposition::kRejected && !result.commit_record &&
        result.error.issue==StatefulIssue::kInvalidApplicability,"real design edit remains closed");
    require(view->isCurrent() && runtime.snapshotObjects()==objects && runtime.semanticGeneration()==generation &&
        runtime.canonicalCommitOrdinal()==ordinal && view->designStateStatus()==DesignStateReadStatus::kAbsent &&
        !runtime.canUndo() && !runtime.canRedo() && *view->manifest()==manifest,
        "rejected real operation leaves document, ledger-visible ordinal, history and resources unchanged");
  }
  auto forged=creation;
  auto& edit=std::get<EditDesignStateOpV1>(forged.payload);
  edit.after->document_identities.front().origin.creation_operation=OperationId{detachId(242)};
  const auto bad=runtime.applyExternalOperation(forged,ApplySource::kRemoteSync);
  require(bad.disposition==ApplyDisposition::kRejected && !bad.commit_record && view->isCurrent() &&
      runtime.snapshotObjects()==objects && runtime.semanticGeneration()==generation &&
      runtime.canonicalCommitOrdinal()==ordinal,"untrusted provenance is not accepted");
  std::cout << "W18 real component write requests rejected atomically; design admission remains closed\n";
}
