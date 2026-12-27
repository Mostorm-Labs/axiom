#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/component_reference_graph.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace canvas::semantic {
namespace {
using DefMap = std::map<ObjectId, const ComponentDefinitionV1*>;
struct PathLess {
  bool operator()(const SourcePath& a, const SourcePath& b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
      [](const auto& x, const auto& y) {
        return x.definition_id == y.definition_id ? x.source_object_id < y.source_object_id
                                                  : x.definition_id < y.definition_id;
      });
  }
};
struct Pending { ObjectId definition; SourcePath prefix; };
}

ComponentDocumentResult validateComponentDocumentGraph(
    const DesignStateV1& state, std::span<const ObjectRecord> live) {
  if (state.definitions.size() > 65535 || live.size() > 65535)
    return {ComponentDocumentIssue::kLimit};
  std::set<ObjectId> ids;
  const auto insert = [&](ObjectId id) { return !id.isZero() && ids.insert(id).second; };
  for (const auto& variable : state.variables) if (!insert(variable.variable_id)) return {ComponentDocumentIssue::kIdentity, variable.variable_id};
  for (const auto& mode : state.modes) if (!insert(mode.mode_id)) return {ComponentDocumentIssue::kIdentity, mode.mode_id};
  for (const auto& binding : state.bindings) if (!insert(binding.binding_id)) return {ComponentDocumentIssue::kIdentity, binding.binding_id};
  for (const auto& item : state.local_overrides) if (!insert(item.override_id)) return {ComponentDocumentIssue::kIdentity, item.override_id};
  for (const auto& range : state.ranges) {
    if (!insert(range.range_id) || !insert(range.start.endpoint_id) || !insert(range.end.endpoint_id))
      return {ComponentDocumentIssue::kIdentity, range.range_id};
  }
  DefMap defs;
  for (const auto& def : state.definitions) {
    if (!insert(def.definition_id)) return {ComponentDocumentIssue::kIdentity, def.definition_id};
    if (def.revision == 0 || def.source_objects.empty() || def.source_objects.size() > 4096)
      return {ComponentDocumentIssue::kDefinition, def.definition_id};
    defs.emplace(def.definition_id, &def);
  }
  for (const auto& object : live) if (!insert(object.id)) return {ComponentDocumentIssue::kIdentity, object.id};
  std::vector<ComponentReferenceNode> graph;
  for (const auto& def : state.definitions) {
    std::map<ObjectId, const ObjectRecord*> records;
    for (const auto& object : def.source_objects) {
      if (!insert(object.id)) return {ComponentDocumentIssue::kIdentity, object.id};
      records.emplace(object.id, &object);
    }
    if (!records.contains(def.root_source_id)) return {ComponentDocumentIssue::kTree, def.definition_id};
    ComponentReferenceNode node{def.definition_id, {}};
    for (const auto& object : def.source_objects) {
      if ((object.id == def.root_source_id) != !object.placement.parent_id)
        return {ComponentDocumentIssue::kTree, object.id};
      std::set<ObjectId> ancestors;
      auto current = &object;
      while (current->placement.parent_id) {
        if (!ancestors.insert(current->id).second || !records.contains(*current->placement.parent_id))
          return {ComponentDocumentIssue::kTree, object.id};
        current = records.at(*current->placement.parent_id);
      }
      if (current->id != def.root_source_id) return {ComponentDocumentIssue::kTree, object.id};
      const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
      if ((object.kind == ObjectKind::kComponentInstance) != (instance != nullptr))
        return {ComponentDocumentIssue::kDefinition, object.id};
      if (instance) node.references.push_back(instance->definition_id);
    }
    graph.push_back(std::move(node));
  }
  const auto graphResult = validateComponentReferenceGraph(graph, 65535, 65535, 32);
  if (!graphResult.ok()) {
    const auto issue = graphResult.error == ComponentGraphError::kCycle ? ComponentDocumentIssue::kCycle :
        graphResult.error == ComponentGraphError::kDepth ? ComponentDocumentIssue::kDepth : ComponentDocumentIssue::kReference;
    return {issue, graphResult.from};
  }
  std::size_t totalMappings = 0, totalOverrides = 0;
  const auto validateInstance = [&](const ObjectRecord& object) -> ComponentDocumentResult {
    const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
    if ((object.kind == ObjectKind::kComponentInstance) != (instance != nullptr))
      return {ComponentDocumentIssue::kDefinition, object.id};
    if (!instance) return {};
    if (instance->version != 1 || !defs.contains(instance->definition_id)) return {ComponentDocumentIssue::kReference, object.id};
    if (instance->mappings.size() > 65535 - totalMappings) return {ComponentDocumentIssue::kLimit, object.id};
    totalMappings += instance->mappings.size();
    if (instance->overrides.size() > 65535 - totalOverrides) return {ComponentDocumentIssue::kLimit, object.id};
    totalOverrides += instance->overrides.size();
    std::set<SourcePath, PathLess> expected;
    std::vector<Pending> pending{{instance->definition_id, {}}};
    while (!pending.empty()) {
      auto item = std::move(pending.back()); pending.pop_back();
      for (const auto& source : defs.at(item.definition)->source_objects) {
        auto path = item.prefix;
        path.push_back({item.definition, source.id});
        if (expected.size() == 65535) return {ComponentDocumentIssue::kLimit, object.id};
        expected.insert(path);
        if (const auto* nested = std::get_if<ComponentInstanceContentV1>(&source.content))
          pending.push_back({nested->definition_id, std::move(path)});
      }
    }
    const auto allPaths = expected;
    if (expected.size() != instance->mappings.size()) return {ComponentDocumentIssue::kMapping, object.id};
    for (const auto& mapping : instance->mappings) {
      if (!expected.erase(mapping.source)) return {ComponentDocumentIssue::kMapping, object.id};
      // Linked mapping identities are derived and must not be live records.
      if (!insert(mapping.materialized_id)) return {ComponentDocumentIssue::kIdentity, mapping.materialized_id};
    }
    std::set<SourcePath, PathLess> masks;
    for (const auto& over : instance->overrides) {
      if (!insert(over.override_id)) return {ComponentDocumentIssue::kIdentity, over.override_id};
      if (over.action == InstanceOverrideAction::kMaskChild) {
        if (over.target || !std::holds_alternative<std::monostate>(over.value) ||
            !over.masked_child || !allPaths.contains(*over.masked_child) ||
            !masks.insert(*over.masked_child).second)
          return {ComponentDocumentIssue::kMapping, object.id};
        const auto& last = over.masked_child->back();
        if (defs.at(last.definition_id)->root_source_id == last.source_object_id)
          return {ComponentDocumentIssue::kMapping, object.id};
      } else if (over.action == InstanceOverrideAction::kSetValue) {
        if (!over.target || over.masked_child || over.target->object_id != object.id ||
            !over.target->instance_source || !allPaths.contains(*over.target->instance_source) ||
            std::holds_alternative<std::monostate>(over.value))
          return {ComponentDocumentIssue::kMapping, object.id};
      } else return {ComponentDocumentIssue::kMapping, object.id};
    }
    return {};
  };
  for (const auto& def : state.definitions) for (const auto& object : def.source_objects) {
    auto result = validateInstance(object); if (!result.ok()) return result;
  }
  for (const auto& object : live) {
    auto result = validateInstance(object); if (!result.ok()) return result;
  }
  return {ComponentDocumentIssue::kCrossDomainNeedsValidation};
}

ComponentDocumentResult validateComponentDetachTransition(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive,
    ObjectId instanceId, ComponentDetachDirection direction,
    std::span<const ObjectId> clearedMaskIds) {
  if (direction != ComponentDetachDirection::kDetach && direction != ComponentDetachDirection::kRestore)
    return {ComponentDocumentIssue::kDetach, instanceId};
  const auto& linked = direction == ComponentDetachDirection::kDetach ? before : after;
  const auto linkedLive = direction == ComponentDetachDirection::kDetach ? beforeLive : afterLive;
  const auto& detached = direction == ComponentDetachDirection::kDetach ? after : before;
  const auto detachedLive = direction == ComponentDetachDirection::kDetach ? afterLive : beforeLive;
  const auto linkedResult = validateComponentDocumentGraph(linked, linkedLive);
  if (linkedResult.issue != ComponentDocumentIssue::kCrossDomainNeedsValidation) return linkedResult;
  const auto detachedResult = validateComponentDocumentGraph(detached, detachedLive);
  if (detachedResult.issue != ComponentDocumentIssue::kCrossDomainNeedsValidation) return detachedResult;
  if (linked.definitions != detached.definitions) return {ComponentDocumentIssue::kDetach, instanceId};
  std::map<ObjectId, const ObjectRecord*> first, second;
  for (const auto& item : linkedLive) first.emplace(item.id, &item);
  for (const auto& item : detachedLive) second.emplace(item.id, &item);
  if (!first.contains(instanceId) || !second.contains(instanceId)) return {ComponentDocumentIssue::kDetach, instanceId};
  const auto* instance = std::get_if<ComponentInstanceContentV1>(&first.at(instanceId)->content);
  if (!instance || std::holds_alternative<ComponentInstanceContentV1>(second.at(instanceId)->content))
    return {ComponentDocumentIssue::kDetach, instanceId};
  std::set<ObjectId> masks, supplied;
  for (const auto& item : instance->overrides)
    if (item.action == InstanceOverrideAction::kMaskChild) masks.insert(item.override_id);
  for (const auto id : clearedMaskIds) if (id.isZero() || !supplied.insert(id).second) return {ComponentDocumentIssue::kDetach, id};
  if (masks != supplied) return {ComponentDocumentIssue::kDetach, instanceId};
  std::set<ObjectId> added;
  std::map<SourcePath, ObjectId, PathLess> originalMappings;
  for (const auto& map : instance->mappings) originalMappings.emplace(map.source, map.materialized_id);
  std::map<ObjectId, std::map<SourcePath, ObjectId, PathLess>> relocatedMappings;
  for (const auto& map : instance->mappings) {
    if (map.source.size() != 1 || !second.contains(map.materialized_id)) continue;
    const auto* nested = std::get_if<ComponentInstanceContentV1>(&second.at(map.materialized_id)->content);
    if (!nested) continue;
    auto& mappings = relocatedMappings[map.materialized_id];
    for (const auto& item : nested->mappings) mappings.emplace(item.source, item.materialized_id);
  }
  for (const auto& map : instance->mappings) {
    if (first.contains(map.materialized_id))
      return {ComponentDocumentIssue::kDetach, map.materialized_id};
    if (map.source.size() == 1) {
      if (!second.contains(map.materialized_id)) return {ComponentDocumentIssue::kDetach, map.materialized_id};
      added.insert(map.materialized_id);
      continue;
    }
    if (second.contains(map.materialized_id)) return {ComponentDocumentIssue::kDetach, map.materialized_id};
    const SourcePath prefix{map.source.front()};
    const auto owner = originalMappings.find(prefix);
    if (owner == originalMappings.end() || !relocatedMappings.contains(owner->second))
      return {ComponentDocumentIssue::kDetach, map.materialized_id};
    const SourcePath suffix(map.source.begin() + 1, map.source.end());
    const auto& mappings = relocatedMappings.at(owner->second);
    const auto relocated = mappings.find(suffix);
    if (relocated == mappings.end() || relocated->second != map.materialized_id)
      return {ComponentDocumentIssue::kDetach, map.materialized_id};
  }
  for (const auto& [id, value] : first)
    if (id != instanceId && (!second.contains(id) || *second.at(id) != *value))
      return {ComponentDocumentIssue::kDetach, id};
  for (const auto& [id, value] : second) {
    (void)value;
    if (!first.contains(id) && !added.contains(id)) return {ComponentDocumentIssue::kDetach, id};
  }
  return {ComponentDocumentIssue::kCrossDomainNeedsValidation, instanceId};
}
} // namespace canvas::semantic
