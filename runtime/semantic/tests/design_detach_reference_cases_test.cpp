#include "design_detach_reference_cases.hpp"
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::semantic::test;
int main() {
    const auto cases=detachReferenceCases();
    assert(cases.size()==11);
    assert(cases[0].before.bindings.size()==2 && cases[0].before==cases[0].after);
    assert(cases[1].after.bindings.size()==2 && cases[1].after.ranges==cases[1].before.ranges);
    assert(cases[1].expected==ExpectedDetachReference::kRejectUndeclaredChange);
    assert(cases[2].before.bindings.size()==2 && cases[2].after.bindings.size()==1);
    assert(cases[3].before.bindings[0].target.object_id!=cases[3].after.bindings[0].target.object_id);
    assert(cases[4].after.ranges.empty());
    assert(cases[5].after.ranges[0].start.endpoint_id==cases[5].after.ranges[0].end.endpoint_id);
    assert(cases[6].before.local_overrides.size()==1 && cases[6].after.local_overrides.empty());
    assert(std::get<ComponentInstanceContentV1>(cases[7].before_live[0].content).overrides.size()==1);
    assert(std::get<ComponentInstanceContentV1>(cases[7].after_live[0].content).overrides.empty());
    assert(cases[8].before_live.empty() && cases[8].expected==ExpectedDetachReference::kRejectInvalidGraph);
    assert(cases[9].after.bindings[0].target.text_container!=cases[9].after.bindings[1].target.text_container);
    assert(std::get<ComponentInstanceContentV1>(cases[10].before.definitions[0].source_objects[0].content).overrides.size()==1);
    assert(std::get<ComponentInstanceContentV1>(cases[10].after.definitions[0].source_objects[0].content).overrides.empty());
}
