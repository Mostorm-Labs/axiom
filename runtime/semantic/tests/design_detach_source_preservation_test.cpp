#include "../src/design_detach_source_preservation.hpp"
#include <array>
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
int main() {
    auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    DesignStateV1 before;
    BindingV1 binding; binding.binding_id=id(1); binding.variable_id=id(2);
    binding.target.object_id=id(3); binding.target.kind=DesignTargetKind::kTextStyle;
    binding.target.text_range_id=id(4); binding.target.text_container=TextContainer{TextContainerKind::kTextObject,{},{}};
    before.bindings.push_back(binding);
    TextRange range; range.range_id=id(4); range.start={id(5),id(7),1,EndpointAffinity::kBefore};
    range.end={id(6),id(7),2,EndpointAffinity::kAfter}; before.ranges.push_back(range);
    const std::array selected{id(1)};
    auto after=before;
    assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kPreserved);
    // The original narrow audit cannot see a new reference to the source range.
    auto extra=binding; extra.binding_id=id(10); after.bindings.push_back(extra);
    assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kPreserved);
    after=before;
    after.bindings.clear(); assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kChanged);
    after=before; after.bindings[0].target.object_id=id(8);
    assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kChanged);
    after=before; after.ranges[0].start.endpoint_id=id(9);
    assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kChanged);
    after=before; after.ranges.clear();
    assert(auditDetachSourcePreservation(before,after,selected)==DetachSourceAudit::kChanged);
    const std::array duplicate{id(1),id(1)};
    assert(auditDetachSourcePreservation(before,before,duplicate)==DetachSourceAudit::kInvalid);
    assert(before.bindings[0]==binding && before.ranges[0]==range);
}
