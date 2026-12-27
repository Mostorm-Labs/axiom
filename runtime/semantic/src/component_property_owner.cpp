#include "component_property_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include <new>
#include <utility>
namespace canvas::semantic::internal {
ComponentPropertyOwnerResult resolveComponentOwnerProperties(
    const interaction::CanvasEditingRuntime& owner,const SemanticReadView& view,ObjectId root) try {
  if(!view.isOwnerBound()) return {};
  if(!view.isCurrent()) return {ComponentPropertyOwnerIssue::kStale};
  if(!owner.ownsSemanticReadView(view)) return {ComponentPropertyOwnerIssue::kForeignOwner};
  const auto document=view.documentId();const auto epoch=view.resourceEpoch();const auto revision=view.manifestRevision();
  if(!document || document->isZero() || !epoch || !revision)
    return {ComponentPropertyOwnerIssue::kUnavailable};
  const auto generation=view.generation();
  auto candidate=owner.withAuditedDesignDocument(view,
      [root](const DesignStateV1& state,std::span<const ObjectRecord> live,const ResourceManifest&) {
        return resolveComponentPropertiesAfterAudit(state,live,root);
      });
  if(!view.isCurrent() || !owner.ownsSemanticReadView(view)) return {ComponentPropertyOwnerIssue::kStale};
  if(!candidate) return {ComponentPropertyOwnerIssue::kRejected};
  if(candidate->issue!=ComponentPropertyIssue::kNeedsFinalValidation)
    return {ComponentPropertyOwnerIssue::kRejected,candidate->issue,{}};
  return {ComponentPropertyOwnerIssue::kNeedsFinalValidation,candidate->issue,
    ComponentPropertyOwnerValue{*document,generation,*epoch,*revision,std::move(*candidate)}};
} catch(const std::bad_alloc&) {return {ComponentPropertyOwnerIssue::kUnavailable};}
} // namespace canvas::semantic::internal
