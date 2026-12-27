#pragma once
#include "canvas/semantic/component_expansion_candidate.hpp"
#include "canvas/semantic/resource_manifest.hpp"

namespace canvas::semantic::internal {
enum class ComponentPropertyIssue { kNeedsFinalValidation, kCycle, kReference, kMapping, kDepth, kGraph, kUnsupported, kConflict, kLimit, kResource };
struct ComponentPropertyResult {
  ComponentPropertyIssue issue = ComponentPropertyIssue::kGraph;
  std::vector<ComponentExpansionNode> nodes; // empty on every failure
  std::vector<ComponentMaskedChildEvidence> maskedChildren;
};
// Non-authoritative value calculation over one already captured graph. No
// operation, mutation, authorization or persistence is performed.
[[nodiscard]] ComponentPropertyResult resolveComponentProperties(
    const DesignStateV1&, std::span<const ObjectRecord>, const ResourceManifest&, ObjectId instanceRoot);
// Only for the Runtime callback after its same-graph budget and audit pass.
// Does not establish freshness, authority, or validate the input graph itself.
[[nodiscard]] ComponentPropertyResult resolveComponentPropertiesAfterAudit(
    const DesignStateV1&, std::span<const ObjectRecord>, ObjectId instanceRoot);
} // namespace canvas::semantic::internal
