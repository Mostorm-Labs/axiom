#include "design_detach_reference_cases.hpp"
#include "design_reference_index.hpp"
#include "../src/design_detach_reference_consumer.hpp"
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
int main() {
    const auto cases=detachReferenceCases(); const ResourceManifest manifest{};
    for (const auto& sample:cases) {
        const auto before=sample.before; const auto after=sample.after;
        const auto beforeLive=sample.before_live; const auto afterLive=sample.after_live;
        // Exercise both real index calls even for deliberately malformed graphs.
        const auto a=buildDesignReferenceIndex(sample.before,sample.before_live,manifest);
        const auto b=buildDesignReferenceIndex(sample.after,sample.after_live,manifest);
        const auto result=compareDetachReferenceInputs(sample.before,sample.before_live,manifest,
                                                        sample.after,sample.after_live,manifest);
        assert(result!=DetachReferenceIssue::kNeedsFinalValidation);
        assert(sample.before==before && sample.after==after && sample.before_live==beforeLive && sample.after_live==afterLive);
        if (sample.name=="new reference to existing range") {
            assert(a.index && b.index && a.index->references.size()==1 && b.index->references.size()==2);
        }
        if (sample.name=="unchanged target without object") {
            assert(a.index && b.index && result==DetachReferenceIssue::kInvalidGraph);
        }
    }
    const auto id=[](unsigned n) { return ObjectId::fromUint64(n); };
    ObjectRecord shape; shape.id=id(21); shape.kind=ObjectKind::kShape; shape.kind_version=1;
    shape.placement.order_key=OrderKey({1}); shape.content=ShapeContent{1,10,10};
    DesignStateV1 state; state.definitions={{id(2),1,shape.id,{shape}}};
    ObjectRecord outer; outer.id=id(100); outer.kind=ObjectKind::kComponentInstance; outer.kind_version=1;
    outer.placement.order_key=OrderKey({1}); ComponentInstanceContentV1 instance; instance.definition_id=id(2);
    instance.mappings={{{{id(2),id(21)}},id(101)}}; outer.content=instance;
    const std::vector<ObjectRecord> live{outer};
    assert(compareDetachReferenceInputs(state,live,manifest,state,live,manifest)==DetachReferenceIssue::kNeedsFinalValidation);
}
