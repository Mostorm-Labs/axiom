#pragma once

#include "canvas/foundation/object_id.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <span>
#include <vector>

namespace canvas::semantic {

// Transient validation input only; canonical definitions remain in Semantic.
struct ComponentReferenceNode final {
  foundation::ObjectId id{};
  std::vector<foundation::ObjectId> references;
};

enum class ComponentGraphError {
  kNone, kLimit, kZeroId, kDuplicateDefinition, kMissingDefinition, kCycle, kDepth
};

struct ComponentGraphResult final {
  ComponentGraphError error = ComponentGraphError::kNone;
  foundation::ObjectId from{};
  foundation::ObjectId to{};
  [[nodiscard]] bool ok() const noexcept { return error == ComponentGraphError::kNone; }
};

// Limits are supplied by the eventual shared contract, not assigned here.
// Reference multiplicity is valid: distinct nested instances can reference the
// same definition. Iterative traversal avoids stack growth for hostile graphs.
[[nodiscard]] inline ComponentGraphResult validateComponentReferenceGraph(
    std::span<const ComponentReferenceNode> nodes, std::size_t maxDefinitions,
    std::size_t maxReferences, std::size_t maxDepth) {
  using Id = foundation::ObjectId;
  if (nodes.size() > maxDefinitions) return {ComponentGraphError::kLimit};
  std::size_t edges = 0;
  std::map<Id, std::vector<Id>> graph;
  for (const auto& node : nodes) {
    if (node.id.isZero()) return {ComponentGraphError::kZeroId};
    if (node.references.size() > maxReferences - edges) return {ComponentGraphError::kLimit};
    edges += node.references.size();
    auto [it, inserted] = graph.emplace(node.id, node.references);
    if (!inserted) return {ComponentGraphError::kDuplicateDefinition, node.id};
    std::sort(it->second.begin(), it->second.end());
  }
  for (const auto& [id, refs] : graph) {
    for (const auto& ref : refs) {
      if (ref.isZero()) return {ComponentGraphError::kZeroId, id, ref};
      if (!graph.contains(ref)) return {ComponentGraphError::kMissingDefinition, id, ref};
    }
  }

  struct Visit { unsigned char color = 0; std::size_t depth = 0; };
  struct Frame { Id id; std::size_t next = 0; };
  std::map<Id, Visit> visits;
  for (const auto& [id, unused] : graph) { (void)unused; visits.emplace(id, Visit{}); }
  std::vector<Frame> stack;
  for (const auto& [root, unused] : graph) {
    (void)unused;
    if (visits.at(root).color != 0) continue;
    visits.at(root).color = 1;
    stack.push_back({root, 0});
    while (!stack.empty()) {
      auto& frame = stack.back();
      const auto& refs = graph.at(frame.id);
      if (frame.next < refs.size()) {
        const auto ref = refs[frame.next++];
        auto& visit = visits.at(ref);
        if (visit.color == 1) return {ComponentGraphError::kCycle, frame.id, ref};
        if (visit.color == 0) {
          visit.color = 1;
          stack.push_back({ref, 0});
        }
        continue;
      }
      auto& current = visits.at(frame.id);
      for (const auto& ref : refs) {
        const auto childDepth = visits.at(ref).depth;
        if (childDepth >= maxDepth) return {ComponentGraphError::kDepth, frame.id, ref};
        current.depth = std::max(current.depth, childDepth + 1);
      }
      current.color = 2;
      stack.pop_back();
    }
  }
  return {};
}

} // namespace canvas::semantic
