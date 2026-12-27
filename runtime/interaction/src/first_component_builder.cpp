// W18-owned graph builder. The Runtime owns reservation and admission; this
// function produces an untrusted candidate only and never allocates IDs.
#include "first_component_intent.hpp"
#include "canvas/semantic/internal/design_identity.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/validator.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "design_document_audit.hpp"
#include "design_identity_preflight.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <utility>

namespace canvas::interaction::internal {
namespace {
bool supportedProperties(const semantic::PropertyBag& bag) {
  if (bag.entries.size()>2) return false;
  bool opacitySeen=false,fillSeen=false;
  const auto channel=[](float value){return std::isfinite(value) && value>=0.0F && value<=1.0F;};
  for (const auto& entry:bag.entries) {
    if (entry.field_id==3U) {
      const auto* opacity=std::get_if<float>(&entry.value);
      if (opacitySeen || !opacity || !channel(*opacity)) return false;
      opacitySeen=true;
    } else if (entry.field_id==0x100U) {
      const auto* fill=std::get_if<semantic::FillStyleValue>(&entry.value);
      if (fillSeen || !fill) return false;
      fillSeen=true;
      if (std::holds_alternative<semantic::NoFill>(*fill)) continue;
      const auto* solid=std::get_if<semantic::SolidFill>(fill);
      if (!solid || !channel(solid->color.r) || !channel(solid->color.g) ||
          !channel(solid->color.b) || !channel(solid->color.a)) return false;
    } else return false;
  }
  return true;
}
}
std::optional<semantic::Operation> buildFirstComponentOperation(
    semantic::DocumentId document, const FirstComponentRequest& request, const FirstComponentIds& ids) try {
  using namespace semantic;
  using semantic::internal::IdentityRecord;
  using semantic::internal::IdentityRole;
  const std::array<ObjectId,4> values{ids.definition,ids.source,ids.instance,ids.materialized};
  if (document.isZero() || ids.operation.isZero() ||
      std::any_of(values.begin(),values.end(),[](const auto& value){return value.isZero();})) return std::nullopt;
  auto sorted=values;
  std::sort(sorted.begin(),sorted.end());
  if (std::adjacent_find(sorted.begin(),sorted.end())!=sorted.end()) return std::nullopt;
  if ((request.shape.shape_kind!=1U && request.shape.shape_kind!=2U) || request.shape.label ||
      !std::isfinite(request.shape.width) || request.shape.width<=0 ||
      !std::isfinite(request.shape.height) || request.shape.height<=0 || !supportedProperties(request.properties))
    return std::nullopt;

  ObjectRecord source;
  source.id=ids.source;source.kind=ObjectKind::kShape;source.kind_version=1;
  source.placement.order_key=OrderKey({1});source.transform=request.sourceTransform;
  source.content=request.shape;source.properties=request.properties;
  const SourcePath path{{ids.definition,ids.source}};
  ComponentInstanceContentV1 instance;instance.definition_id=ids.definition;
  instance.mappings={{path,ids.materialized}};
  ObjectRecord live;
  live.id=ids.instance;live.kind=ObjectKind::kComponentInstance;live.kind_version=1;
  live.placement.order_key=OrderKey({1});live.transform=request.instanceTransform;live.content=std::move(instance);

  const auto record=[&](ObjectId id,IdentityRole role) {
    IdentityRecord value;value.key.id=id;value.role=role;
    value.origin.initial_role=role;value.origin.creation_operation=ids.operation;return value;
  };
  auto mapped=record(ids.materialized,IdentityRole::kMaterialized);
  mapped.current_owner=ids.instance;mapped.current_path=path;
  mapped.origin.initial_owner=ids.instance;mapped.origin.initial_path=path;
  DesignStateV1 after;
  after.definitions={{ids.definition,1,ids.source,{source}}};
  after.document_identities={record(ids.definition,IdentityRole::kDefinition),
      record(ids.source,IdentityRole::kSourceObject),record(ids.instance,IdentityRole::kInstance),std::move(mapped)};
  std::sort(after.document_identities.begin(),after.document_identities.end(),[](const auto& a,const auto& b) {
    return semantic::internal::identityKeyOrder(a.key)<semantic::internal::identityKeyOrder(b.key);
  });
  EditDesignStateOpV1 edit;
  edit.after=std::move(after);edit.objects={{ids.instance,std::nullopt,std::move(live)}};
  Operation candidate{ids.operation,document,1,1,std::move(edit)};
  auto normalized=normalizeOperation(candidate);
  if (!normalized.ok() || !validateEnvelope(normalized.value,OperationFieldPresence{true,true}).ok() ||
      !validatePayloadStructure(normalized.value).ok()) return std::nullopt;
  const auto* prepared=std::get_if<EditDesignStateOpV1>(&normalized.value.payload);
  if (!prepared || !prepared->after || prepared->objects.size()!=1 || !prepared->objects[0].after)
    return std::nullopt;
  const std::vector<ObjectRecord> liveObjects{*prepared->objects[0].after};
  const ResourceManifest manifest;
  if (semantic::internal::auditDesignDocument(*prepared->after,liveObjects,manifest).issue!=
      semantic::internal::DesignDocumentAuditIssue::kNeedsFinalValidation) return std::nullopt;
  ReferenceObjectStore before;
  StagedObjectView stagedAfter(before);
  stagedAfter.stageDesignState(prepared->after);
  if (!stagedAfter.stageCreate(liveObjects.front()) || semantic::internal::prepareDesignHistoryInverseBudget(
      normalized.value,before,stagedAfter).issue!=semantic::internal::DesignHistoryInverseBudgetIssue::kReady)
    return std::nullopt;
  return std::move(normalized.value);
} catch(const std::bad_alloc&) {return std::nullopt;}
} // namespace canvas::interaction::internal
