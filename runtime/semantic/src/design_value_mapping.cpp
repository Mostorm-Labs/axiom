#include "protobuf_object_mapping.hpp"
#include "design_value_validation.hpp"
#include "design_identity_preflight.hpp"

#if defined(CANVAS_SEMANTIC_PROTOBUF)
#include "auditoryworks/axiom/v1/design_value.pb.h"
#include "auditoryworks/axiom/v1/design_state.pb.h"

#include <algorithm>
#include <string>

namespace canvas::semantic::internal {
namespace {
namespace p = auditoryworks::axiom::v1;

void putId(const ObjectId& id, p::Id128* out) {
    out->set_value(std::string(reinterpret_cast<const char*>(id.bytes.data()), id.bytes.size()));
}
bool getId(const p::Id128& in, ObjectId& out) {
    if (!in.has_value() || in.value().size() != out.bytes.size()) return false;
    std::copy(in.value().begin(), in.value().end(), out.bytes.begin());
    return !out.isZero();
}
void putDimension(const DesignDimension& in, p::DesignDimension* out) {
    out->set_sizing(static_cast<p::DesignSizing>(in.sizing));
    if (in.fixed_value) out->set_fixed_value(*in.fixed_value);
}
bool getDimension(const p::DesignDimension& in, DesignDimension& out) {
    if (!in.has_sizing() || in.sizing() < p::DESIGN_FIXED || in.sizing() > p::DESIGN_FILL) return false;
    out.sizing = static_cast<DesignSizing>(in.sizing());
    out.fixed_value = in.has_fixed_value() ? std::optional<double>(in.fixed_value()) : std::nullopt;
    return true;
}
void putPath(const SourcePath& in, p::SourcePath* out) {
    for (const auto& item : in) {
        auto* e = out->add_elements();
        putId(item.definition_id, e->mutable_definition_id());
        putId(item.source_object_id, e->mutable_source_object_id());
    }
}
bool getPath(const p::SourcePath& in, SourcePath& out) {
    if (in.elements_size() == 0 || in.elements_size() > 33) return false;
    out.clear();
    for (const auto& e : in.elements()) {
        SourcePathElement item;
        if (!e.has_definition_id() || !e.has_source_object_id() ||
            !getId(e.definition_id(), item.definition_id) || !getId(e.source_object_id(), item.source_object_id)) return false;
        out.push_back(item);
    }
    return true;
}
bool putValue(const DesignValue& in, p::DesignValue* out) {
    if (const auto* color = std::get_if<ColorValue>(&in)) {
        auto* c = out->mutable_color(); c->set_r(color->r); c->set_g(color->g); c->set_b(color->b); c->set_a(color->a);
    } else if (const auto* spacing = std::get_if<double>(&in)) out->set_spacing(*spacing);
    else if (const auto* text = std::get_if<TextStyle>(&in)) toProtobufTextStyle(*text, *out->mutable_text_style());
    else return false;
    return true;
}
bool getValue(const p::DesignValue& in, DesignValue& out) {
    switch (in.value_case()) {
        case p::DesignValue::kColor: {
            const auto& c = in.color();
            if (!c.has_r() || !c.has_g() || !c.has_b() || !c.has_a()) return false;
            out = ColorValue{c.r(), c.g(), c.b(), c.a()}; return true;
        }
        case p::DesignValue::kSpacing: out = in.spacing(); return true;
        case p::DesignValue::kTextStyle: {
            TextStyle value; if (!fromProtobufTextStyle(in.text_style(), value)) return false;
            out = std::move(value); return true;
        }
        case p::DesignValue::VALUE_NOT_SET: return false;
    }
    return false;
}
void putTarget(const DesignTarget& in, p::DesignTarget* out) {
    putId(in.object_id, out->mutable_object_id());
    if (in.instance_source) putPath(*in.instance_source, out->mutable_instance_source());
    out->set_kind(static_cast<p::DesignTargetKind>(in.kind));
    if (in.property_field_id) out->set_property_field_id(*in.property_field_id);
    if (in.text_range_id) putId(*in.text_range_id, out->mutable_text_range_id());
    if (in.text_container) {
        auto* c = out->mutable_text_container(); c->set_kind(static_cast<p::TextContainerKind>(in.text_container->kind));
        if (in.text_container->row_id) putId(*in.text_container->row_id, c->mutable_row_id());
        if (in.text_container->column_id) putId(*in.text_container->column_id, c->mutable_column_id());
    }
}
bool getTarget(const p::DesignTarget& in, DesignTarget& out) {
    if (!in.has_object_id() || !getId(in.object_id(), out.object_id) || !in.has_kind() ||
        in.kind() < p::DESIGN_TARGET_PROPERTY || in.kind() > p::DESIGN_TARGET_STROKE_COLOR) return false;
    out.instance_source.reset(); out.property_field_id.reset(); out.text_range_id.reset(); out.text_container.reset();
    if (in.has_instance_source()) { SourcePath value; if (!getPath(in.instance_source(), value)) return false; out.instance_source = std::move(value); }
    out.kind = static_cast<DesignTargetKind>(in.kind());
    if (in.has_property_field_id()) out.property_field_id = in.property_field_id();
    if (in.has_text_range_id()) { ObjectId value; if (!getId(in.text_range_id(), value)) return false; out.text_range_id = value; }
    if (in.has_text_container()) {
        const auto& c = in.text_container(); if (!c.has_kind() || c.kind() < p::TEXT_OBJECT || c.kind() > p::TABLE_CELL) return false;
        TextContainer value; value.kind = static_cast<TextContainerKind>(c.kind());
        if (c.has_row_id()) { ObjectId id; if (!getId(c.row_id(), id)) return false; value.row_id = id; }
        if (c.has_column_id()) { ObjectId id; if (!getId(c.column_id(), id)) return false; value.column_id = id; }
        out.text_container = value;
    }
    return true;
}
void putRange(const TextRange& in, p::TextRange* out) {
    putId(in.range_id, out->mutable_range_id());
    const auto endpoint = [](const TextEndpoint& value, p::TextEndpoint* wire) {
        putId(value.endpoint_id, wire->mutable_endpoint_id());
        putId(value.paragraph_id, wire->mutable_paragraph_id());
        wire->set_scalar_offset(value.scalar_offset);
        wire->set_affinity(static_cast<p::EndpointAffinity>(value.affinity));
    };
    endpoint(in.start, out->mutable_start()); endpoint(in.end, out->mutable_end());
}
bool getRange(const p::TextRange& in, TextRange& out) {
    const auto endpoint = [](const p::TextEndpoint& wire, TextEndpoint& value) {
        if (!wire.has_endpoint_id() || !getId(wire.endpoint_id(), value.endpoint_id) ||
            !wire.has_paragraph_id() || !getId(wire.paragraph_id(), value.paragraph_id) ||
            !wire.has_scalar_offset() || !wire.has_affinity() || wire.affinity() < p::ENDPOINT_BEFORE ||
            wire.affinity() > p::ENDPOINT_AFTER) return false;
        value.scalar_offset = wire.scalar_offset(); value.affinity = static_cast<EndpointAffinity>(wire.affinity());
        return true;
    };
    return in.has_range_id() && getId(in.range_id(), out.range_id) && in.has_start() &&
        endpoint(in.start(), out.start) && in.has_end() && endpoint(in.end(), out.end);
}
void putTextContainer(const TextContainer& in, p::TextContainer* out) {
    out->set_kind(static_cast<p::TextContainerKind>(in.kind));
    if (in.row_id) putId(*in.row_id, out->mutable_row_id());
    if (in.column_id) putId(*in.column_id, out->mutable_column_id());
}
bool getTextContainer(const p::TextContainer& in, TextContainer& out) {
    if (!in.has_kind() || in.kind() < p::TEXT_OBJECT || in.kind() > p::TABLE_CELL) return false;
    out = {}; out.kind = static_cast<TextContainerKind>(in.kind());
    if (in.has_row_id()) { ObjectId id; if (!getId(in.row_id(), id)) return false; out.row_id = id; }
    if (in.has_column_id()) { ObjectId id; if (!getId(in.column_id(), id)) return false; out.column_id = id; }
    return true;
}
void putIdentityKey(const IdentityKey& in, p::DesignIdentityKeyV1* out) {
    out->set_scope(static_cast<p::DesignIdentityScope>(in.scope));
    putId(in.id, out->mutable_id());
    if (in.owner) putId(*in.owner, out->mutable_owner());
    if (in.text_container) putTextContainer(*in.text_container, out->mutable_text_container());
}
bool getIdentityKey(const p::DesignIdentityKeyV1& in, IdentityKey& out) {
    if (!in.has_scope() || in.scope() < p::DESIGN_IDENTITY_DOCUMENT || in.scope() > p::DESIGN_IDENTITY_PARAGRAPH ||
        !in.has_id() || !getId(in.id(), out.id)) return false;
    out.scope = static_cast<IdentityScope>(in.scope());
    if (in.has_owner()) { ObjectId id; if (!getId(in.owner(), id)) return false; out.owner = id; }
    if (in.has_text_container()) { TextContainer value; if (!getTextContainer(in.text_container(), value)) return false; out.text_container = value; }
    return true;
}
std::string putDigest(const std::array<std::uint8_t, 32>& in) {
    return {reinterpret_cast<const char*>(in.data()), in.size()};
}
template<class String> bool getDigest(const String& in, std::array<std::uint8_t, 32>& out) {
    if (in.size() != out.size()) return false;
    std::copy(in.begin(), in.end(), out.begin()); return true;
}
bool putIdentity(const IdentityRecord& in, p::DesignIdentityRecordV1* out) {
    if (!validIdentityRecord(in)) return false;
    putIdentityKey(in.key, out->mutable_key());
    auto* origin = out->mutable_origin();
    origin->set_kind(static_cast<p::DesignIdentityOriginKind>(in.origin.kind));
    if (in.origin.creation_operation) putId(in.origin.creation_operation->value(), origin->mutable_creation_operation());
    if (in.origin.adoption_basis) origin->set_adoption_basis(putDigest(*in.origin.adoption_basis));
    origin->set_initial_role(static_cast<p::DesignIdentityRole>(in.origin.initial_role));
    if (in.origin.initial_owner) putId(*in.origin.initial_owner, origin->mutable_initial_owner());
    if (in.origin.initial_path) putPath(*in.origin.initial_path, origin->mutable_initial_path());
    if (in.origin.copy_source) {
        auto* copy = origin->mutable_copy_source();
        putIdentityKey(in.origin.copy_source->source, copy->mutable_source());
        putId(in.origin.copy_source->outer_instance, copy->mutable_outer_instance());
        putPath(in.origin.copy_source->source_path, copy->mutable_source_path());
        copy->set_source_preimage_digest(putDigest(*in.origin.copy_source->source_preimage_digest));
    }
    out->set_role(static_cast<p::DesignIdentityRole>(in.role));
    if (in.current_owner) putId(*in.current_owner, out->mutable_current_owner());
    if (in.current_path) putPath(*in.current_path, out->mutable_current_path());
    if (in.retired_by) putId(in.retired_by->value(), out->mutable_retired_by());
    return true;
}
bool getIdentity(const p::DesignIdentityRecordV1& in, IdentityRecord& out) {
    if (!in.has_key() || !getIdentityKey(in.key(), out.key) || !in.has_origin() || !in.has_role() ||
        in.role() < p::DESIGN_IDENTITY_OBJECT || in.role() > p::DESIGN_IDENTITY_PARAGRAPH_ROLE) return false;
    out.role = static_cast<IdentityRole>(in.role());
    const auto& origin = in.origin();
    if (!origin.has_kind() || origin.kind() < p::DESIGN_IDENTITY_CREATED || origin.kind() > p::DESIGN_IDENTITY_ADOPTED ||
        !origin.has_initial_role() || origin.initial_role() < p::DESIGN_IDENTITY_OBJECT ||
        origin.initial_role() > p::DESIGN_IDENTITY_PARAGRAPH_ROLE) return false;
    out.origin.kind = static_cast<IdentityOriginKind>(origin.kind());
    out.origin.initial_role = static_cast<IdentityRole>(origin.initial_role());
    if (origin.has_creation_operation()) { ObjectId id; if (!getId(origin.creation_operation(), id)) return false; out.origin.creation_operation = OperationId{id}; }
    if (origin.has_adoption_basis()) { std::array<std::uint8_t, 32> value; if (!getDigest(origin.adoption_basis(), value)) return false; out.origin.adoption_basis = value; }
    if (origin.has_initial_owner()) { ObjectId id; if (!getId(origin.initial_owner(), id)) return false; out.origin.initial_owner = id; }
    if (origin.has_initial_path()) { SourcePath path; if (!getPath(origin.initial_path(), path)) return false; out.origin.initial_path = std::move(path); }
    if (origin.has_copy_source()) {
        const auto& wire = origin.copy_source(); IdentityCopySource copy;
        if (!wire.has_source() || !getIdentityKey(wire.source(), copy.source) || !wire.has_outer_instance() ||
            !getId(wire.outer_instance(), copy.outer_instance) || !wire.has_source_path() ||
            !getPath(wire.source_path(), copy.source_path) || !wire.has_source_preimage_digest()) return false;
        std::array<std::uint8_t, 32> digest;
        if (!getDigest(wire.source_preimage_digest(), digest)) return false;
        copy.source_preimage_digest = digest; out.origin.copy_source = std::move(copy);
    }
    if (in.has_current_owner()) { ObjectId id; if (!getId(in.current_owner(), id)) return false; out.current_owner = id; }
    if (in.has_current_path()) { SourcePath path; if (!getPath(in.current_path(), path)) return false; out.current_path = std::move(path); }
    if (in.has_retired_by()) { ObjectId id; if (!getId(in.retired_by(), id)) return false; out.retired_by = OperationId{id}; }
    return validIdentityRecord(out);
}
} // namespace

bool toProtobufDesignIdentityKey(const IdentityKey& in, p::DesignIdentityKeyV1& out) {
    if (!validIdentityKey(in)) return false;
    putIdentityKey(in, &out); return true;
}
bool toProtobufDesignSourcePath(const SourcePath& in, p::SourcePath& out) {
    if (!validSourcePath(in)) return false;
    putPath(in, &out); return true;
}

bool toProtobufFrame(const FrameContentV1& in, p::FrameContentV1& out) {
    if (!validFrameContentV1(in)) return false;
    out.set_version(in.version); out.set_axis(static_cast<p::DesignAxis>(in.axis));
    putDimension(in.width, out.mutable_width()); putDimension(in.height, out.mutable_height());
    out.set_padding_left(in.padding_left); out.set_padding_top(in.padding_top);
    out.set_padding_right(in.padding_right); out.set_padding_bottom(in.padding_bottom); out.set_gap(in.gap);
    out.set_main_align(static_cast<p::DesignAlign>(in.main_align)); out.set_cross_align(static_cast<p::DesignAlign>(in.cross_align));
    for (const auto& child : in.children) {
        auto* c = out.add_children(); putId(child.object_id, c->mutable_object_id());
        if (child.width) putDimension(*child.width, c->mutable_width());
        if (child.height) putDimension(*child.height, c->mutable_height());
    }
    return true;
}
bool fromProtobufFrame(const p::FrameContentV1& in, FrameContentV1& out) {
    if (!in.has_version() || !in.has_axis() || !in.has_width() || !in.has_height() ||
        !in.has_padding_left() || !in.has_padding_top() || !in.has_padding_right() || !in.has_padding_bottom() ||
        !in.has_gap() || !in.has_main_align() || !in.has_cross_align() || in.children_size() > 4096 ||
        in.axis() < p::DESIGN_HORIZONTAL || in.axis() > p::DESIGN_VERTICAL ||
        in.main_align() < p::DESIGN_START || in.main_align() > p::DESIGN_END ||
        in.cross_align() < p::DESIGN_START || in.cross_align() > p::DESIGN_END) return false;
    out = {}; out.version = in.version(); out.axis = static_cast<DesignAxis>(in.axis());
    if (!getDimension(in.width(), out.width) || !getDimension(in.height(), out.height)) return false;
    out.padding_left=in.padding_left(); out.padding_top=in.padding_top(); out.padding_right=in.padding_right(); out.padding_bottom=in.padding_bottom();
    out.gap=in.gap(); out.main_align=static_cast<DesignAlign>(in.main_align()); out.cross_align=static_cast<DesignAlign>(in.cross_align());
    for (const auto& child : in.children()) {
        FrameChildConstraint c; if (!child.has_object_id() || !getId(child.object_id(), c.object_id)) return false;
        if (child.has_width()) { DesignDimension v; if (!getDimension(child.width(), v)) return false; c.width=v; }
        if (child.has_height()) { DesignDimension v; if (!getDimension(child.height(), v)) return false; c.height=v; }
        out.children.push_back(std::move(c));
    }
    return validFrameContentV1(out);
}
bool toProtobufInstance(const ComponentInstanceContentV1& in, p::ComponentInstanceContentV1& out) {
    if (!validInstanceContentV1(in)) return false;
    out.set_version(in.version); putId(in.definition_id, out.mutable_definition_id());
    for (const auto& m : in.mappings) { if (!validSourcePath(m.source) || m.materialized_id.isZero()) return false; auto* x=out.add_mappings(); putPath(m.source,x->mutable_source()); putId(m.materialized_id,x->mutable_materialized_id()); }
    for (const auto& o : in.overrides) {
        if (o.override_id.isZero()) return false; auto* x=out.add_overrides(); putId(o.override_id,x->mutable_override_id());
        x->set_action(static_cast<p::InstanceOverrideAction>(o.action)); if(o.target)putTarget(*o.target,x->mutable_target());
        if (const auto* property=std::get_if<PropertyValue>(&o.value)) { if(!toProtobufPropertyValue(*property,*x->mutable_property_value()))return false; }
        else if(const auto* value=std::get_if<DesignValue>(&o.value)) { if(!putValue(*value,x->mutable_design_value()))return false; }
        if(o.masked_child)putPath(*o.masked_child,x->mutable_masked_child());
    }
    return true;
}
bool fromProtobufInstance(const p::ComponentInstanceContentV1& in, ComponentInstanceContentV1& out) {
    if(!in.has_version() || in.version()!=1 || !in.has_definition_id() || !getId(in.definition_id(),out.definition_id) || in.mappings_size()>65535 || in.overrides_size()>65535)return false;
    out.version=in.version(); out.mappings.clear(); out.overrides.clear();
    for(const auto& m:in.mappings()){InstanceMapping x;if(!m.has_source()||!m.has_materialized_id()||!getPath(m.source(),x.source)||!getId(m.materialized_id(),x.materialized_id))return false;out.mappings.push_back(std::move(x));}
    for(const auto& o:in.overrides()){
        InstanceOverride x;if(!o.has_override_id()||!getId(o.override_id(),x.override_id)||!o.has_action()||o.action()<p::INSTANCE_SET_VALUE||o.action()>p::INSTANCE_MASK_CHILD)return false;x.action=static_cast<InstanceOverrideAction>(o.action());
        if(o.has_target()){DesignTarget t;if(!getTarget(o.target(),t))return false;x.target=std::move(t);}
        if(o.has_property_value()){PropertyValue v;if(!fromProtobufPropertyValue(o.property_value(),v))return false;x.value=std::move(v);}
        else if(o.has_design_value()){DesignValue v;if(!getValue(o.design_value(),v))return false;x.value=std::move(v);}
        if(o.has_masked_child()){SourcePath v;if(!getPath(o.masked_child(),v))return false;x.masked_child=std::move(v);}out.overrides.push_back(std::move(x));
    }
    return validInstanceContentV1(out);
}

bool toProtobufDesignState(const DesignStateV1& in, p::DesignStateV1& out) {
    if(!validDesignStateSyntax(in)) return false;
    out.set_version(in.version);
    for(const auto& d:in.definitions){
        if(d.definition_id.isZero()||d.root_source_id.isZero()||d.source_objects.size()>4096)return false;
        auto* x=out.add_definitions();putId(d.definition_id,x->mutable_definition_id());x->set_revision(d.revision);putId(d.root_source_id,x->mutable_root_source_id());
        for(const auto& object:d.source_objects)if(!toProtobufObjectRecord(object,*x->add_source_objects()))return false;
    }
    for(const auto& v:in.variables){if(v.variable_id.isZero())return false;auto* x=out.add_variables();putId(v.variable_id,x->mutable_variable_id());x->set_type(static_cast<p::VariableType>(v.type));if(!putValue(v.default_value,x->mutable_default_value()))return false;}
    for(const auto& m:in.modes){if(m.mode_id.isZero()||m.values.size()>4096)return false;auto* x=out.add_modes();putId(m.mode_id,x->mutable_mode_id());for(const auto& v:m.values){if(v.variable_id.isZero())return false;auto* y=x->add_values();putId(v.variable_id,y->mutable_variable_id());if(!putValue(v.value,y->mutable_value()))return false;}}
    if(in.active_mode_id)putId(*in.active_mode_id,out.mutable_active_mode_id());
    for(const auto& b:in.bindings){if(b.binding_id.isZero()||b.variable_id.isZero())return false;auto* x=out.add_bindings();putId(b.binding_id,x->mutable_binding_id());putTarget(b.target,x->mutable_target());putId(b.variable_id,x->mutable_variable_id());}
    for(const auto& o:in.local_overrides){if(o.override_id.isZero())return false;auto* x=out.add_local_overrides();putId(o.override_id,x->mutable_override_id());putTarget(o.target,x->mutable_target());if(!putValue(o.value,x->mutable_value()))return false;}
    const auto putEndpoint=[](const TextEndpoint& e,p::TextEndpoint* x){putId(e.endpoint_id,x->mutable_endpoint_id());putId(e.paragraph_id,x->mutable_paragraph_id());x->set_scalar_offset(e.scalar_offset);x->set_affinity(static_cast<p::EndpointAffinity>(e.affinity));};
    for(const auto& r:in.ranges){auto* x=out.add_ranges();putId(r.range_id,x->mutable_range_id());putEndpoint(r.start,x->mutable_start());putEndpoint(r.end,x->mutable_end());}
    for (const auto& record : in.document_identities) if (!putIdentity(record, out.add_document_identities())) return false;
    for (const auto& record : in.scoped_identities) if (!putIdentity(record, out.add_scoped_identities())) return false;
    return true;
}

bool fromProtobufDesignState(const p::DesignStateV1& in, DesignStateV1& out) {
    if(!in.has_version()||in.version()!=1||in.definitions_size()>65535||in.variables_size()>4096||in.modes_size()>256||
       in.bindings_size()>65535||in.local_overrides_size()>65535||in.ranges_size()>65535||
       in.document_identities_size()>65535||in.scoped_identities_size()>65535)return false;
    DesignStateV1 result;result.version=in.version();
    for(const auto& d:in.definitions()){
        ComponentDefinitionV1 x;if(!d.has_definition_id()||!getId(d.definition_id(),x.definition_id)||!d.has_revision()||!d.has_root_source_id()||!getId(d.root_source_id(),x.root_source_id)||d.source_objects_size()>4096)return false;x.revision=d.revision();
        for(const auto& object:d.source_objects()){ObjectRecord record;if(!fromProtobufObjectRecord(object,record))return false;x.source_objects.push_back(std::move(record));}result.definitions.push_back(std::move(x));
    }
    for(const auto& v:in.variables()){VariableV1 x;if(!v.has_variable_id()||!getId(v.variable_id(),x.variable_id)||!v.has_type()||v.type()<p::VARIABLE_COLOR||v.type()>p::VARIABLE_TEXT_STYLE||!v.has_default_value()||!getValue(v.default_value(),x.default_value))return false;x.type=static_cast<VariableType>(v.type());result.variables.push_back(std::move(x));}
    for(const auto& m:in.modes()){ThemeModeV1 x;if(!m.has_mode_id()||!getId(m.mode_id(),x.mode_id)||m.values_size()>4096)return false;for(const auto& v:m.values()){ModeValueV1 y;if(!v.has_variable_id()||!getId(v.variable_id(),y.variable_id)||!v.has_value()||!getValue(v.value(),y.value))return false;x.values.push_back(std::move(y));}result.modes.push_back(std::move(x));}
    if(in.has_active_mode_id()){ObjectId id;if(!getId(in.active_mode_id(),id))return false;result.active_mode_id=id;}
    for(const auto& b:in.bindings()){BindingV1 x;if(!b.has_binding_id()||!getId(b.binding_id(),x.binding_id)||!b.has_variable_id()||!getId(b.variable_id(),x.variable_id)||!b.has_target()||!getTarget(b.target(),x.target))return false;result.bindings.push_back(std::move(x));}
    for(const auto& o:in.local_overrides()){LocalOverrideV1 x;if(!o.has_override_id()||!getId(o.override_id(),x.override_id)||!o.has_target()||!getTarget(o.target(),x.target)||!o.has_value()||!getValue(o.value(),x.value))return false;result.local_overrides.push_back(std::move(x));}
    const auto getEndpoint=[](const p::TextEndpoint& e,TextEndpoint& x){if(!e.has_endpoint_id()||!getId(e.endpoint_id(),x.endpoint_id)||!e.has_paragraph_id()||!getId(e.paragraph_id(),x.paragraph_id)||!e.has_scalar_offset()||!e.has_affinity()||e.affinity()<p::ENDPOINT_BEFORE||e.affinity()>p::ENDPOINT_AFTER)return false;x.scalar_offset=e.scalar_offset();x.affinity=static_cast<EndpointAffinity>(e.affinity());return true;};
    for(const auto& r:in.ranges()){TextRange x;if(!r.has_range_id()||!getId(r.range_id(),x.range_id)||!r.has_start()||!getEndpoint(r.start(),x.start)||!r.has_end()||!getEndpoint(r.end(),x.end))return false;result.ranges.push_back(std::move(x));}
    for (const auto& record : in.document_identities()) { IdentityRecord value; if (!getIdentity(record, value)) return false; result.document_identities.push_back(std::move(value)); }
    for (const auto& record : in.scoped_identities()) { IdentityRecord value; if (!getIdentity(record, value)) return false; result.scoped_identities.push_back(std::move(value)); }
    if(!validDesignStateSyntax(result))return false;
    out=std::move(result);return true;
}

bool toProtobufDesignOperation(const EditDesignStateOpV1& in, p::EditDesignStateOpV1& out) {
    if (in.objects.size() > 65535 || in.text_transitions.size() > 65535) return false;
    std::size_t steps = 0, inserted = 0;
    for (const auto& transition : in.text_transitions) {
        if (transition.delta.steps.size() > 4096 - steps) return false;
        steps += transition.delta.steps.size();
        for (const auto& step : transition.delta.steps) if (const auto* text = std::get_if<InsertTextStep>(&step)) {
            if (text->text.size() > 8U * 1024U * 1024U - inserted) return false;
            inserted += text->text.size();
        }
    }
    if (in.before && !toProtobufDesignState(*in.before, *out.mutable_before())) return false;
    if (in.after && !toProtobufDesignState(*in.after, *out.mutable_after())) return false;
    for (const auto& transition : in.objects) {
        if (transition.object_id.isZero() || (!transition.before && !transition.after) ||
            (transition.before && transition.before->id != transition.object_id) ||
            (transition.after && transition.after->id != transition.object_id)) return false;
        auto* x = out.add_objects(); putId(transition.object_id, x->mutable_object_id());
        if (transition.before && !toProtobufObjectRecord(*transition.before, *x->mutable_before())) return false;
        if (transition.after && !toProtobufObjectRecord(*transition.after, *x->mutable_after())) return false;
    }
    std::size_t repairs = 0;
    for (const auto& transition : in.text_transitions) {
        if (transition.repairs.size() > 65535 - repairs || !validDesignTextTransition(transition)) return false;
        repairs += transition.repairs.size();
        auto* wire = out.add_text_transitions();
        auto* owner = wire->mutable_owner();
        putId(transition.owner.object_id, owner->mutable_object_id());
        if (transition.owner.definition_id) putId(*transition.owner.definition_id, owner->mutable_definition_id());
        putTextContainer(transition.owner.container, owner->mutable_container());
        toProtobufRichTextDelta(transition.delta, *wire->mutable_delta());
        for (const auto& repair : transition.repairs) {
            auto* item = wire->add_repairs(); item->set_step_index(repair.step_index);
            putId(repair.range_id, item->mutable_range_id());
            item->set_action(static_cast<p::DesignTextRepairAction>(repair.action));
            putRange(repair.before, item->mutable_before());
            if (repair.after) putRange(*repair.after, item->mutable_after());
        }
    }
    if (in.inverse_of_operation_id) {
        if (in.inverse_of_operation_id->isZero()) return false;
        putId(in.inverse_of_operation_id->value(), out.mutable_inverse_of_operation_id());
    }
    return true;
}

bool fromProtobufDesignOperation(const p::EditDesignStateOpV1& in, EditDesignStateOpV1& out) {
    if (in.objects_size() > 65535 || in.text_transitions_size() > 65535) return false;
    std::size_t steps = 0, inserted = 0;
    for (const auto& transition : in.text_transitions()) {
        if (!transition.has_delta() || static_cast<std::size_t>(transition.delta().steps_size()) > 4096 - steps) return false;
        steps += static_cast<std::size_t>(transition.delta().steps_size());
        for (const auto& step : transition.delta().steps()) if (step.has_insert_text()) {
            if (step.insert_text().text().size() > 8U * 1024U * 1024U - inserted) return false;
            inserted += step.insert_text().text().size();
        }
    }
    EditDesignStateOpV1 result;
    if (in.has_before()) { DesignStateV1 s; if (!fromProtobufDesignState(in.before(), s)) return false; result.before=std::move(s); }
    if (in.has_after()) { DesignStateV1 s; if (!fromProtobufDesignState(in.after(), s)) return false; result.after=std::move(s); }
    for (const auto& transition : in.objects()) {
        DesignObjectTransitionV1 x;
        if (!transition.has_object_id() || !getId(transition.object_id(),x.object_id) || (!transition.has_before() && !transition.has_after())) return false;
        if (transition.has_before()) { ObjectRecord o; if(!fromProtobufObjectRecord(transition.before(),o) || o.id!=x.object_id)return false; x.before=std::move(o); }
        if (transition.has_after()) { ObjectRecord o; if(!fromProtobufObjectRecord(transition.after(),o) || o.id!=x.object_id)return false; x.after=std::move(o); }
        result.objects.push_back(std::move(x));
    }
    std::size_t repairs = 0;
    for (const auto& wire : in.text_transitions()) {
        if (!wire.has_owner() || !wire.owner().has_object_id() || !wire.owner().has_container() ||
            !wire.has_delta() || static_cast<std::size_t>(wire.repairs_size()) > 65535 - repairs) return false;
        DesignTextTransitionV1 value;
        if (!getId(wire.owner().object_id(), value.owner.object_id) ||
            !getTextContainer(wire.owner().container(), value.owner.container) ||
            !fromProtobufRichTextDelta(wire.delta(), value.delta)) return false;
        if (wire.owner().has_definition_id()) { ObjectId id; if (!getId(wire.owner().definition_id(), id)) return false; value.owner.definition_id = id; }
        repairs += static_cast<std::size_t>(wire.repairs_size());
        for (const auto& item : wire.repairs()) {
            DesignTextRepairV1 repair;
            if (!item.has_step_index() || !item.has_range_id() || !getId(item.range_id(), repair.range_id) ||
                !item.has_action() || item.action() < p::DESIGN_TEXT_REPAIR_AFFECTED ||
                item.action() > p::DESIGN_TEXT_CLEAR_AFFECTED || !item.has_before() ||
                !getRange(item.before(), repair.before)) return false;
            repair.step_index = item.step_index(); repair.action = static_cast<DesignTextRepairAction>(item.action());
            if (item.has_after()) { TextRange after; if (!getRange(item.after(), after)) return false; repair.after = after; }
            value.repairs.push_back(std::move(repair));
        }
        if (!validDesignTextTransition(value)) return false;
        result.text_transitions.push_back(std::move(value));
    }
    if (in.has_inverse_of_operation_id()) {
        ObjectId id; if (!getId(in.inverse_of_operation_id(), id)) return false;
        result.inverse_of_operation_id = OperationId{id};
    }
    out=std::move(result); return true;
}

} // namespace canvas::semantic::internal
#endif
