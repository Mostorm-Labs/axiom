// Builder IDs are deliberately untrusted fixtures. The Runtime, not this test,
// owns reservation and admission. This test does not invoke a local submitter.
#include "first_component_intent.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/validator.hpp"
#include "design_document_audit.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::interaction::internal;
void require(bool value, std::string_view message) {
  if (!value) { std::cerr << "FAILED: " << message << '\n'; std::exit(1); }
}
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
}

int main() {
  canvas::interaction::CanvasEditingRuntime runtime;
  require(runtime.bindSurface(256,256), "real Runtime surface");
  const auto view=runtime.captureSemanticReadView();
  require(view && view->isCurrent() && view->designStateStatus()==DesignStateReadStatus::kAbsent && view->manifest(),
      "real empty Runtime document");
  const auto objects=runtime.snapshotObjects();
  const auto generation=runtime.semanticGeneration();
  const auto ordinal=runtime.canonicalCommitOrdinal();
  const auto submitted=runtime.submittedOperationCount();
  const auto manifest=*view->manifest();
  const auto undo=runtime.canUndo(), redo=runtime.canRedo();
  require(objects.empty(), "empty initial objects");

  FirstComponentRequest request;
  request.shape=ShapeContent{1,20,30,{}};
  request.properties.entries={{3,PropertyValue{0.5F}},
      {0x100U,PropertyValue{FillStyleValue{SolidFill{{1,0,0,1}}}}}};
  FirstComponentIds ids;
  ids.operation=OperationId{id(210)};
  ids.definition=id(90); ids.source=id(7); ids.instance=id(40); ids.materialized=id(2);
  auto candidate=buildFirstComponentOperation(runtime.documentId(),request,ids);
  require(candidate && candidate->id==ids.operation && candidate->document_id==runtime.documentId(),
      "production builder returns untrusted candidate");
  const auto* edit=std::get_if<EditDesignStateOpV1>(&candidate->payload);
  require(edit && !edit->before && edit->after && edit->objects.size()==1 &&
      edit->objects[0].object_id==ids.instance && !edit->objects[0].before && edit->objects[0].after,
      "complete absent-to-present candidate envelope");
  require(edit->after->definitions.size()==1 && edit->after->definitions[0].definition_id==ids.definition &&
      edit->after->definitions[0].root_source_id==ids.source &&
      edit->after->definitions[0].source_objects.size()==1 &&
      edit->after->definitions[0].source_objects[0].id==ids.source &&
      edit->after->definitions[0].source_objects[0].properties==request.properties,
      "request properties remain on expected source");
  const SourcePath path{{ids.definition,ids.source}};
  const auto& live=*edit->objects[0].after;
  const auto* instance=std::get_if<ComponentInstanceContentV1>(&live.content);
  require(instance && instance->definition_id==ids.definition && instance->mappings.size()==1 &&
      instance->mappings[0].source==path && instance->mappings[0].materialized_id==ids.materialized &&
      live.id==ids.instance && live.kind==ObjectKind::kComponentInstance &&
      !live.placement.parent_id && live.placement.order_key==OrderKey({1}) &&
      live.transform==request.instanceTransform,
      "instance record and full source path map to requested identity");
  const auto& source=edit->after->definitions[0].source_objects[0];
  require(source.kind==ObjectKind::kShape && source.kind_version==1 && !source.placement.parent_id &&
      source.placement.order_key==OrderKey({1}) && source.transform==request.sourceTransform &&
      std::get<ShapeContent>(source.content)==request.shape, "source record matches request");
  require(edit->after->document_identities.size()==4 && edit->after->scoped_identities.empty(),
      "exactly four claimed identities");
  const auto checkIdentity=[&](ObjectId key, IdentityRole role) {
    const auto& entries=edit->after->document_identities;
    const auto item=std::find_if(entries.begin(),entries.end(),[&](const auto& value){return value.key.id==key;});
    require(item!=entries.end() && item->role==role && item->origin.initial_role==role &&
        item->origin.creation_operation==ids.operation && !item->retired_by, "claimed identity role and origin");
    if (role==IdentityRole::kMaterialized)
      require(item->current_owner==ids.instance && item->current_path==path &&
          item->origin.initial_owner==ids.instance && item->origin.initial_path==path, "materialized provenance claim");
    else require(!item->current_owner && !item->current_path && !item->origin.initial_owner &&
        !item->origin.initial_path, "non-mapped identity has no path claim");
  };
  checkIdentity(ids.definition,IdentityRole::kDefinition);
  checkIdentity(ids.source,IdentityRole::kSourceObject);
  checkIdentity(ids.instance,IdentityRole::kInstance);
  checkIdentity(ids.materialized,IdentityRole::kMaterialized);
  const std::vector<ObjectRecord> candidateLive{live};
  require(validatePayloadStructure(*candidate).ok() &&
      validateComponentDocumentGraph(*edit->after,candidateLive).issue==ComponentDocumentIssue::kCrossDomainNeedsValidation &&
      auditDesignDocument(*edit->after,candidateLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation,
      "complete graph is structural candidate only");

  auto broken=*candidate;
  auto& brokenEdit=std::get<EditDesignStateOpV1>(broken.payload);
  std::get<ComponentInstanceContentV1>(brokenEdit.objects[0].after->content).mappings.clear();
  const std::vector<ObjectRecord> brokenLive{*brokenEdit.objects[0].after};
  require(validateComponentDocumentGraph(*brokenEdit.after,brokenLive).issue!=
      ComponentDocumentIssue::kCrossDomainNeedsValidation, "missing mapping is a graph error");
  for (const auto* operation : {&*candidate,&broken}) {
    const auto result=runtime.applyExternalOperation(*operation,ApplySource::kRemoteSync);
    require(result.disposition==ApplyDisposition::kRejected && !result.commit_record &&
        result.error.issue==StatefulIssue::kInvalidApplicability,
        "real external engine gate rejects design candidate");
    require(view->isCurrent() && view->designStateStatus()==DesignStateReadStatus::kAbsent &&
        runtime.snapshotObjects()==objects && runtime.semanticGeneration()==generation &&
        runtime.canonicalCommitOrdinal()==ordinal && runtime.submittedOperationCount()==submitted &&
        runtime.canUndo()==undo && runtime.canRedo()==redo && *view->manifest()==manifest,
        "rejection leaves observable document, counters, history and resources unchanged");
  }
  std::cout << "W18 production builder candidates rejected at external gate; no admission proved\n";
}
