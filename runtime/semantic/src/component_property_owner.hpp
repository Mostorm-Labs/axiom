#pragma once
#include "component_property_resolution.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include <optional>
namespace canvas::interaction { class CanvasEditingRuntime; }
namespace canvas::semantic::internal {
enum class ComponentPropertyOwnerIssue { kNeedsFinalValidation, kUnavailable, kStale, kForeignOwner, kRejected };
struct ComponentPropertyOwnerValue {
  DocumentId document{}; SemanticGeneration generation{}; std::uint64_t resourceEpoch=0, manifestRevision=0;
  ComponentPropertyResult candidate;
};
struct ComponentPropertyOwnerResult {
  ComponentPropertyOwnerIssue issue=ComponentPropertyOwnerIssue::kUnavailable;
  ComponentPropertyIssue reason=ComponentPropertyIssue::kGraph;
  std::optional<ComponentPropertyOwnerValue> value{};
};
// Owner-thread synchronous borrow; never retain the view after mutation or
// owner destruction. Even a successful candidate is not an SDK/layout grant.
[[nodiscard]] ComponentPropertyOwnerResult resolveComponentOwnerProperties(
    const interaction::CanvasEditingRuntime&,const SemanticReadView&,ObjectId instanceRoot);
} // namespace canvas::semantic::internal
