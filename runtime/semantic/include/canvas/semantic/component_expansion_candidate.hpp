#pragma once
#include "canvas/semantic/component_document_graph.hpp"
#include <vector>

namespace canvas::semantic {
// Structural candidate only. It has no document/generation ownership proof,
// resolved overrides, resource validation, or admission capability. Never pass
// it directly to layout, rendering, an SDK, or a persistence boundary.
enum class ComponentExpansionIssue { kNeedsResolution, kInvalidGraph, kInvalidRoot, kInvalidOrder, kLimit };
struct ComponentExpansionNode {
  ObjectId instance_root{};
  SourcePath source_path;
  ObjectId materialized_id{};
  ObjectId parent_id{}; // live instance root or another materialized ID
  ObjectRecord source;  // authored source, not a resolved materialized object
};
struct ComponentMaskedChildEvidence {
  ObjectId instanceRoot{};
  ObjectId parentMaterialized{};
  SourcePath sourcePath;
};
struct ComponentExpansionCandidate {
  ComponentExpansionIssue issue = ComponentExpansionIssue::kInvalidGraph;
  std::vector<ComponentExpansionNode> nodes; // empty on error
  std::vector<ComponentMaskedChildEvidence> maskedChildren{}; // explicit direct masks only
};
[[nodiscard]] ComponentExpansionCandidate expandComponentCandidate(
    const DesignStateV1&, std::span<const ObjectRecord>, ObjectId instanceRoot);
} // namespace canvas::semantic
