#pragma once

#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::semantic {

// Read-only preflight, not a substitute for semantic leaf, cross-domain,
// capability, document-basis or operation validation.
enum class ComponentDocumentIssue {
  kNone, kLimit, kIdentity, kDefinition, kTree, kReference, kCycle, kDepth,
  kMapping, kOverrideNeedsValidation, kCrossDomainNeedsValidation, kDetach
};
struct ComponentDocumentResult {
  ComponentDocumentIssue issue = ComponentDocumentIssue::kNone;
  ObjectId object{};
  [[nodiscard]] bool ok() const noexcept { return issue == ComponentDocumentIssue::kNone; }
};
[[nodiscard]] ComponentDocumentResult validateComponentDocumentGraph(
    const DesignStateV1&, std::span<const ObjectRecord> live);
// Forward detach or inverse restore. Cleared masks must explicitly list every
// mask in the linked preimage; this does not verify property/binding transfer.
enum class ComponentDetachDirection { kDetach, kRestore };
[[nodiscard]] ComponentDocumentResult validateComponentDetachTransition(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive,
    ObjectId instanceId, ComponentDetachDirection direction,
    std::span<const ObjectId> clearedMaskIds);
} // namespace canvas::semantic
