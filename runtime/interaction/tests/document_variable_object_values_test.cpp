#include "../src/document_variable_object_values.hpp"
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
DesignTarget colorTarget(ObjectId object, DesignTargetKind kind) { DesignTarget t; t.object_id=object; t.kind=kind; return t; }
DesignTarget textTarget(ObjectId object, ObjectId range) { DesignTarget t; t.object_id=object; t.kind=DesignTargetKind::kTextStyle; t.text_range_id=range; t.text_container=TextContainer{TextContainerKind::kTextObject,{},{}}; return t; }
TextStyle style(unsigned font, double size) { TextStyle s; s.font_resource_id=ResourceId{id(font)}; s.font_size=size; s.weight=400; s.color={0,0,0,1}; return s; }
}
int main() {
    const ColorValue red{1,0,0,1}, blue{0,0,1,1}, green{0,1,0,1};
    ObjectRecord shape; shape.id=id(1); shape.kind=ObjectKind::kShape; shape.kind_version=1;
    PatternFillV1 pattern; pattern.color=red; pattern.gap=13;
    SolidStroke stroke; stroke.color=red; stroke.width=3;
    shape.properties.entries={{0x100,FillStyleValue{pattern}},{0x101,StrokeStyleValue{stroke}}};
    auto original=shape;
    DesignStateV1 state; state.variables.push_back({id(10),VariableType::kColor,red});
    state.bindings.push_back({id(11),colorTarget(shape.id,DesignTargetKind::kFillColor),id(10)});
    state.bindings.push_back({id(12),colorTarget(id(99),DesignTargetKind::kStrokeColor),id(10)});
    state.modes={ThemeModeV1{id(20),{{id(10),blue}}},ThemeModeV1{id(21),{{id(10),green}}}}; state.active_mode_id=id(20);
    auto result=calculateObjectColors(state,shape);
    assert(result.object && std::get<PatternFillV1>(std::get<FillStyleValue>(result.object->properties.entries[0].value)).color==blue);
    assert(std::get<PatternFillV1>(std::get<FillStyleValue>(result.object->properties.entries[0].value)).gap==13 && shape==original);
    state.local_overrides.push_back({id(30),colorTarget(shape.id,DesignTargetKind::kFillColor),red});
    state.active_mode_id=id(21); result=calculateObjectColors(state,shape);
    assert(result.object && std::get<PatternFillV1>(std::get<FillStyleValue>(result.object->properties.entries[0].value)).color==red);
    state.local_overrides.clear(); result=calculateObjectColors(state,shape);
    assert(result.object && std::get<PatternFillV1>(std::get<FillStyleValue>(result.object->properties.entries[0].value)).color==green);
    state.bindings.push_back({id(14),colorTarget(shape.id,DesignTargetKind::kStrokeColor),id(10)});
    result=calculateObjectColors(state,shape);
    assert(result.object);
    const auto resolvedStroke=std::get<SolidStroke>(std::get<StrokeStyleValue>(result.object->properties.entries[1].value));
    assert(resolvedStroke.color==green && resolvedStroke.width==3 && shape==original);
    state.bindings.pop_back();
    state.bindings.push_back({id(13),colorTarget(shape.id,DesignTargetKind::kStrokeColor),id(404)});
    result=calculateObjectColors(state,shape);
    assert(result.error==ObjectValueError::invalid_binding && !result.object && shape==original);
    state.bindings.pop_back(); shape.properties.entries[0].value=FillStyleValue{NoFill{}};
    result=calculateObjectColors(state,shape); assert(result.error==ObjectValueError::invalid_target && !result.object);
    ObjectRecord txt; txt.id=id(2); txt.kind=ObjectKind::kRichText; txt.kind_version=3;
    RichTextContent content; Paragraph p; p.id=id(3); p.runs.push_back({"abc",style(50,14)}); content.document.paragraphs.push_back(p); txt.content=content;
    const auto ta=textTarget(txt.id,id(40)), tb=textTarget(txt.id,id(41));
    state.variables.push_back({id(50),VariableType::kTextStyle,style(50,16)});
    state.bindings.push_back({id(51),ta,id(50)}); state.bindings.push_back({id(52),tb,id(50)});
    state.ranges.push_back({id(40),{id(60),id(3),0,EndpointAffinity::kBefore},{id(61),id(3),1,EndpointAffinity::kAfter}});
    state.ranges.push_back({id(41),{id(62),id(3),1,EndpointAffinity::kBefore},{id(63),id(3),3,EndpointAffinity::kAfter}});
    assert(preflightTextStyle(state,txt,ta)==ObjectValueError::font_not_ready);
    assert(preflightTextStyle(state,txt,tb)==ObjectValueError::font_not_ready);
    state.local_overrides.push_back({id(53),ta,style(50,18)}); state.active_mode_id=id(20);
    assert(preflightTextStyle(state,txt,ta)==ObjectValueError::font_not_ready);
    state.active_mode_id=id(21); assert(preflightTextStyle(state,txt,ta)==ObjectValueError::font_not_ready);
    state.local_overrides.pop_back(); assert(preflightTextStyle(state,txt,ta)==ObjectValueError::font_not_ready);
    state.ranges[0].start.scalar_offset=2;
    assert(preflightTextStyle(state,txt,ta)==ObjectValueError::invalid_anchor);
    state.ranges[0].start.scalar_offset=0; state.bindings.back().target.text_range_id=id(40);
    assert(preflightTextStyle(state,txt,ta)==ObjectValueError::invalid_binding);
    auto foreign=ta; foreign.text_container=TextContainer{TextContainerKind::kShapeLabel,{},{}};
    assert(preflightTextStyle(state,txt,foreign)==ObjectValueError::invalid_target);
}
