#include "canvas/semantic/component_expansion_candidate.hpp"
#include "component_expansion_after_audit.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace canvas::semantic {
namespace {
struct PathLess {
  bool operator()(const SourcePath& a, const SourcePath& b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
      return x.definition_id == y.definition_id ? x.source_object_id < y.source_object_id : x.definition_id < y.definition_id;
    });
  }
};
bool prefix(const SourcePath& a, const SourcePath& b) {
  return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin());
}
struct Work {
  const DesignStateV1& state;
  ObjectId instanceRoot;
  std::map<ObjectId, const ComponentDefinitionV1*> definitions;
  std::map<SourcePath, ObjectId, PathLess> mapping;
  std::vector<ComponentExpansionNode> nodes;
  std::vector<ComponentMaskedChildEvidence> maskedChildren;
  ComponentExpansionIssue error = ComponentExpansionIssue::kInvalidGraph;

  bool visit(ObjectId definition, ObjectId sourceId, SourcePath prefixPath, ObjectId parent,
             const std::vector<SourcePath>& masks, std::size_t depth) {
    if (depth > 32 || nodes.size() + maskedChildren.size() >= 4096) { error = ComponentExpansionIssue::kLimit; return false; }
    const auto found = definitions.find(definition);
    if (found == definitions.end()) return false;
    const auto& def = *found->second;
    const auto source = std::find_if(def.source_objects.begin(), def.source_objects.end(),
                                     [&](const auto& r) { return r.id == sourceId; });
    if (source == def.source_objects.end()) return false;
    prefixPath.push_back({definition, sourceId});
    const auto materialized = mapping.find(prefixPath);
    if (materialized == mapping.end()) return false;
    for (const auto& mask : masks) if (prefix(mask, prefixPath)) {
      maskedChildren.push_back({instanceRoot, parent, prefixPath});
      return true;
    }
    const auto materializedId = materialized->second;
    nodes.push_back({instanceRoot, prefixPath, materializedId, parent, *source});
    std::vector<const ObjectRecord*> children;
    for (const auto& item : def.source_objects)
      if (item.placement.parent_id && *item.placement.parent_id == sourceId) children.push_back(&item);
    std::sort(children.begin(), children.end(), [](const auto* a, const auto* b) {
      return a->placement.order_key < b->placement.order_key;
    });
    for (std::size_t i = 0; i < children.size(); ++i) {
      if (!children[i]->placement.order_key.isValid() ||
          (i && !(children[i-1]->placement.order_key < children[i]->placement.order_key))) {
        error = ComponentExpansionIssue::kInvalidOrder; return false;
      }
    }
    if (const auto* nested = std::get_if<ComponentInstanceContentV1>(&source->content)) {
      if (!children.empty() || !definitions.contains(nested->definition_id)) return false;
      auto nextMasks = masks;
      for (const auto& item : nested->overrides) {
        if (item.action != InstanceOverrideAction::kMaskChild) continue;
        if (!item.masked_child) return false;
        auto full = prefixPath;
        full.insert(full.end(), item.masked_child->begin(), item.masked_child->end());
        nextMasks.push_back(std::move(full));
      }
      return visit(nested->definition_id, definitions.at(nested->definition_id)->root_source_id,
                   prefixPath, materializedId, nextMasks, depth + 1);
    }
    for (const auto* child : children)
      if (!visit(definition, child->id, SourcePath(prefixPath.begin(), prefixPath.end()-1),
                 materializedId, masks, depth + 1)) return false;
    return true;
  }
};
} // namespace

ComponentExpansionCandidate internal::expandComponentAfterAudit(
    const DesignStateV1& state, std::span<const ObjectRecord> live, ObjectId root) {
  const auto item = std::find_if(live.begin(), live.end(), [&](const auto& r) { return r.id == root; });
  if (item == live.end() || item->kind != ObjectKind::kComponentInstance)
    return {ComponentExpansionIssue::kInvalidRoot, {}};
  const auto* instance = std::get_if<ComponentInstanceContentV1>(&item->content);
  if (!instance) return {ComponentExpansionIssue::kInvalidRoot, {}};
  Work work{state, root, {}, {}, {}, {}, ComponentExpansionIssue::kInvalidGraph};
  for (const auto& def : state.definitions) work.definitions.emplace(def.definition_id, &def);
  for (const auto& map : instance->mappings) work.mapping.emplace(map.source, map.materialized_id);
  if (!work.definitions.contains(instance->definition_id)) return {};
  std::vector<SourcePath> masks;
  for (const auto& over : instance->overrides)
    if (over.action == InstanceOverrideAction::kMaskChild && over.masked_child) masks.push_back(*over.masked_child);
  if (!work.visit(instance->definition_id, work.definitions.at(instance->definition_id)->root_source_id,
                  {}, root, masks, 0)) return {work.error, {}};
  return {ComponentExpansionIssue::kNeedsResolution, std::move(work.nodes), std::move(work.maskedChildren)};
}
ComponentExpansionCandidate expandComponentCandidate(
    const DesignStateV1& state, std::span<const ObjectRecord> live, ObjectId root) {
  if (validateComponentDocumentGraph(state, live).issue != ComponentDocumentIssue::kCrossDomainNeedsValidation)
    return {};
  return internal::expandComponentAfterAudit(state, live, root);
}
} // namespace canvas::semantic
