#include "../src/document_variable_frame_values.hpp"
#include <cassert>
using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
DesignTarget target(ObjectId object, DesignTargetKind kind) { DesignTarget t; t.object_id=object; t.kind=kind; return t; }
}
int main() {
    ObjectRecord frame; frame.id=id(1); frame.kind=ObjectKind::kFrame; frame.kind_version=1;
    FrameContentV1 data; data.gap=5; data.padding_left=1; data.padding_top=2; data.padding_right=3; data.padding_bottom=4; frame.content=data;
    DesignStateV1 state; auto plain=calculateFrameValues(state,frame);
    assert(plain.values && plain.values->gap==5 && plain.values->left==1);
    state.variables.push_back({id(10),VariableType::kSpacing,8.0});
    state.bindings.push_back({id(11),target(id(1),DesignTargetKind::kFrameGap),id(10)});
    state.bindings.push_back({id(12),target(id(9),DesignTargetKind::kFrameGap),id(10)});
    state.modes.push_back({id(20),{{id(10),12.0}}}); state.modes.push_back({id(21),{{id(10),24.0}}});
    state.active_mode_id=id(20);
    state.local_overrides.push_back({id(30),target(id(1),DesignTargetKind::kFramePaddingLeft),16.0});
    auto light=calculateFrameValues(state,frame); assert(light.values && light.values->gap==12 && light.values->left==16);
    state.active_mode_id=id(21); auto dark=calculateFrameValues(state,frame);
    assert(dark.values && dark.values->gap==24 && dark.values->left==16);
    state.modes[1].values.clear(); auto fallback=calculateFrameValues(state,frame);
    assert(fallback.values && fallback.values->gap==8 && fallback.values->left==16);
    state.local_overrides.push_back({id(31),target(id(1),DesignTargetKind::kFrameGap),17.0});
    state.active_mode_id=id(20); auto overridden=calculateFrameValues(state,frame);
    assert(overridden.values && overridden.values->gap==17);
    state.active_mode_id=id(21); overridden=calculateFrameValues(state,frame);
    assert(overridden.values && overridden.values->gap==17 && state.bindings[0].variable_id==id(10));
    state.local_overrides.pop_back();
    state.active_mode_id=id(99); auto invalid=calculateFrameValues(state,frame);
    assert(invalid.error==FrameValueError::invalid_mode && !invalid.values);
    state.active_mode_id=id(20); state.bindings[0].variable_id=id(99);
    invalid=calculateFrameValues(state,frame); assert(invalid.error==FrameValueError::invalid_binding && !invalid.values);
    state.bindings[0].variable_id=id(10); state.local_overrides[0].value=ColorValue{};
    invalid=calculateFrameValues(state,frame); assert(invalid.error==FrameValueError::invalid_binding && !invalid.values);
    state.local_overrides[0].value=16.0; state.bindings[0].target.instance_source=SourcePath{};
    invalid=calculateFrameValues(state,frame); assert(invalid.error==FrameValueError::unsupported_instance && !invalid.values);
    state.bindings[0].target.instance_source.reset(); state.bindings[0].target.text_range_id=id(44);
    invalid=calculateFrameValues(state,frame); assert(invalid.error==FrameValueError::invalid_binding && !invalid.values);
}
