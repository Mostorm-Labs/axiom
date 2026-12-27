#pragma once
#include "canvas/semantic/component_expansion_candidate.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include <optional>

namespace canvas::interaction { class CanvasEditingRuntime; }
namespace canvas::semantic {
enum class ComponentOwnerExpansionIssue { kNeedsResolution, kUnavailable, kStale, kForeignOwner, kAbsent, kInvalid };
struct ComponentOwnerExpansionValue {
  DocumentId document{};
  SemanticGeneration generation{};
  std::uint64_t resourceEpoch = 0;
  std::uint64_t manifestRevision = 0;
  ComponentExpansionCandidate candidate;
};
struct ComponentOwnerExpansionResult {
  ComponentOwnerExpansionIssue issue = ComponentOwnerExpansionIssue::kUnavailable;
  std::optional<ComponentOwnerExpansionValue> value; // absent on every failure
};
// Synchronous owner-thread borrow; no owner lifetime extension. This proves
// neither cross-domain validation nor resource readiness or resolved values.
[[nodiscard]] ComponentOwnerExpansionResult expandComponentOwnerCandidate(
    const interaction::CanvasEditingRuntime&, const SemanticReadView&, ObjectId instanceRoot);
} // namespace canvas::semantic
