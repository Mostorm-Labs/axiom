#pragma once

// Synthetic domain inputs and intended decisions for the future index consumer.
// Object records here are deliberately incomplete; no fixture is graph proof.
#include "canvas/semantic/design_state.hpp"
#include <string_view>
#include <vector>

namespace canvas::semantic::test {
enum class ExpectedDetachReference {
    kRejectUndeclaredChange, kRejectInvalidReference, kRejectInvalidGraph, kRequiresGraphAndProvenance
};
struct DetachReferenceCase {
    std::string_view name;
    DesignStateV1 before, after;
    std::vector<ObjectRecord> before_live, after_live;
    ExpectedDetachReference expected;
};
inline std::vector<DetachReferenceCase> detachReferenceCases() {
    const auto id=[](unsigned n) { return ObjectId::fromUint64(n); };
    DesignStateV1 state;
    BindingV1 binding; binding.binding_id=id(1); binding.variable_id=id(2);
    binding.target.object_id=id(3); binding.target.kind=DesignTargetKind::kTextStyle;
    binding.target.text_range_id=id(4);
    binding.target.text_container=TextContainer{TextContainerKind::kTextObject,{},{}};
    TextRange range{id(4),{id(5),id(7),1,EndpointAffinity::kBefore},
                         {id(6),id(7),2,EndpointAffinity::kAfter}};
    state.bindings.push_back(binding); state.ranges.push_back(range);
    auto second=binding; second.binding_id=id(8);
    auto shared=state; shared.bindings.push_back(second);
    auto added=state; added.bindings.push_back(second);
    auto removed=shared; removed.bindings.pop_back();
    auto redirected=state; redirected.bindings[0].target.object_id=id(9);
    auto dangling=state; dangling.ranges.clear();
    auto collision=state; collision.ranges[0].end.endpoint_id=id(5);
    auto local=state; LocalOverrideV1 overrideValue; overrideValue.override_id=id(10);
    overrideValue.target=binding.target; local.local_overrides.push_back(overrideValue);
    auto missingLocal=local; missingLocal.local_overrides.clear();
    ObjectRecord instanceObject; instanceObject.id=id(11); instanceObject.kind=ObjectKind::kComponentInstance;
    ComponentInstanceContentV1 instance; InstanceOverride value; value.override_id=id(12);
    value.action=InstanceOverrideAction::kSetValue; value.target=binding.target;
    instance.overrides.push_back(value); instanceObject.content=instance;
    auto missingInstance=instanceObject;
    std::get<ComponentInstanceContentV1>(missingInstance.content).overrides.clear();
    auto invalidGraph=state; invalidGraph.bindings[0].target.object_id=id(999);
    auto wrongContainer=shared;
    wrongContainer.bindings[1].target.text_container=TextContainer{TextContainerKind::kShapeLabel,{},{}};
    auto definition=state; ComponentDefinitionV1 source; source.definition_id=id(13);
    source.source_objects.push_back(instanceObject); definition.definitions.push_back(source);
    auto changedDefinition=definition;
    std::get<ComponentInstanceContentV1>(changedDefinition.definitions[0].source_objects[0].content).overrides.clear();
    using E=ExpectedDetachReference;
    return {
        {"existing shared reference",shared,shared,{},{},E::kRequiresGraphAndProvenance},
        {"new reference to existing range",state,added,{},{},E::kRejectUndeclaredChange},
        {"removed shared binding",shared,removed,{},{},E::kRejectUndeclaredChange},
        {"redirected binding",state,redirected,{},{},E::kRejectUndeclaredChange},
        {"missing referenced range",state,dangling,{},{},E::kRejectInvalidReference},
        {"duplicate endpoint",state,collision,{},{},E::kRejectInvalidReference},
        {"removed local override",local,missingLocal,{},{},E::kRejectUndeclaredChange},
        {"removed instance override",state,state,{instanceObject},{missingInstance},E::kRejectUndeclaredChange},
        {"unchanged target without object",invalidGraph,invalidGraph,{},{},E::kRejectInvalidGraph},
        {"shared range with mismatched container",state,wrongContainer,{},{},E::kRejectInvalidReference},
        {"removed definition instance override",definition,changedDefinition,{},{},E::kRejectUndeclaredChange},
    };
}
}
