// Compile only with the 0365f25e candidate header staged in a private include
// directory. This compares value representations; it does not execute edits.
#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/component_reference_graph.hpp"

#include <algorithm>
#include <cassert>
#include <type_traits>
#include <variant>
#include <vector>

using namespace canvas::semantic;

int main() {
  const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
  // The current candidate cannot put an instance into a canonical object,
  // including a definition source object or an operation transition.
  static_assert(!std::is_constructible_v<ObjectContent, ComponentInstanceContentV1>);
  static_assert(!std::is_constructible_v<ObjectContent, FrameContentV1>);

  const SourcePath left{{id(1), id(11)}, {id(2), id(21)}};
  const SourcePath right{{id(1), id(12)}, {id(2), id(21)}};
  assert(left != right);
  const auto lessPath = [](const SourcePath& a, const SourcePath& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
      [](const SourcePathElement& x, const SourcePathElement& y) {
        return x.definition_id == y.definition_id ? x.source_object_id < y.source_object_id
                                                    : x.definition_id < y.definition_id;
      });
  };
  assert(lessPath(left, right));
  assert(lessPath(SourcePath{left.front()}, left));
  auto high = id(1);
  high.bytes[0] = 0x80;
  assert(lessPath(SourcePath{{id(1), id(11)}}, SourcePath{{id(1), high}}));
  ComponentInstanceContentV1 instance;
  instance.definition_id = id(1);
  instance.mappings = {{left, id(101)}, {right, id(102)}};
  assert(instance.mappings[0].source != instance.mappings[1].source);
  assert(instance.mappings[0].materialized_id != instance.mappings[1].materialized_id);

  DesignTarget target;
  target.object_id = id(100);
  target.instance_source = left;
  target.kind = DesignTargetKind::kProperty;
  target.property_field_id = 3;
  InstanceOverride explicitEqual;
  explicitEqual.override_id = id(200);
  explicitEqual.target = target;
  explicitEqual.action = InstanceOverrideAction::kSetValue;
  explicitEqual.value = PropertyValue{0.5F};
  instance.overrides.push_back(explicitEqual);
  const auto overridden = instance;
  assert(std::get<float>(std::get<PropertyValue>(instance.overrides[0].value)) == 0.5F);
  instance.overrides.clear();
  assert(instance != overridden); // Presence is independent of the value.
  instance.overrides = overridden.overrides;
  assert(instance == overridden); // Value-level restoration retains identity.

  InstanceOverride mask;
  mask.override_id = id(201);
  mask.action = InstanceOverrideAction::kMaskChild;
  mask.masked_child = left;
  instance.overrides.push_back(mask);
  assert(!instance.overrides[1].target &&
         std::holds_alternative<std::monostate>(instance.overrides[1].value));
  assert(instance.mappings == overridden.mappings);

  // The comparison type permits malformed variants: admission must reject them.
  mask.target = target;
  mask.value = PropertyValue{true};
  assert(mask.target && !std::holds_alternative<std::monostate>(mask.value));

  // A reference graph can describe repeated edges, but cannot be extracted
  // from ComponentDefinitionV1 until ObjectContent carries instances.
  const std::vector<ComponentReferenceNode> graph{{id(1), {id(2), id(2)}}, {id(2), {}}};
  assert(validateComponentReferenceGraph(graph, 2, 2, 32).ok());
  const std::vector<ComponentReferenceNode> cyclic{{id(1), {id(2)}}, {id(2), {id(1)}}};
  assert(validateComponentReferenceGraph(cyclic, 2, 2, 32).error == ComponentGraphError::kCycle);

  // The preimage/postimage carrier exists, but cannot carry a live instance
  // until ObjectRecord supports the candidate instance content.
  EditDesignStateOpV1 edit;
  edit.before = DesignStateV1{};
  edit.after = DesignStateV1{};
  edit.objects.push_back({id(101), ObjectRecord{}, std::nullopt});
  assert(edit.before && edit.after && edit.objects[0].before && !edit.objects[0].after);
}
