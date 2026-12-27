#include "protobuf_object_mapping.hpp"
#include "compact_stroke_mapping.hpp"
#include "document_background_mapping.hpp"
#include "protobuf_owned_append.hpp"
#include "container_operation_mapping.hpp"

#if defined(CANVAS_SEMANTIC_PROTOBUF)
#include "auditoryworks/axiom/v1/brush_stroke.pb.h"
#include "auditoryworks/axiom/v1/brush_engine.pb.h"
#include "auditoryworks/axiom/v1/connector.pb.h"
#include "auditoryworks/axiom/v1/erase_mask.pb.h"
#include "auditoryworks/axiom/v1/object.pb.h"
#include "auditoryworks/axiom/v1/table.pb.h"
#include "auditoryworks/axiom/v1/operation.pb.h"
#include "auditoryworks/axiom/v1/paint.pb.h"
#include "auditoryworks/axiom/v1/property.pb.h"
#include "auditoryworks/axiom/v1/rich_text.pb.h"
#include "auditoryworks/axiom/v1/snapshot.pb.h"
#include "auditoryworks/axiom/v1/vector_path.pb.h"

#include <algorithm>
#include <string>
#include <memory>

namespace canvas::semantic::internal {
namespace {
namespace p = auditoryworks::axiom::v1;

void setId(const ObjectId& source, p::Id128* destination) {
    destination->set_value(std::string(reinterpret_cast<const char*>(source.bytes.data()), source.bytes.size()));
}
bool getId(const p::Id128& source, ObjectId& destination) {
    if (!source.has_value() || source.value().size() != destination.bytes.size()) return false;
    std::copy_n(source.value().begin(), destination.bytes.size(), destination.bytes.begin());
    return true;
}
void setVec(const Vec2& source, p::Vec2* destination) { destination->set_x(source.x); destination->set_y(source.y); }
bool getVec(const p::Vec2& source, Vec2& destination) { if (!source.has_x() || !source.has_y()) return false; destination={source.x(),source.y()}; return true; }
void setColor(const ColorValue& source, p::ColorValue* destination) { destination->set_r(source.r);destination->set_g(source.g);destination->set_b(source.b);destination->set_a(source.a); }
bool getColor(const p::ColorValue& source, ColorValue& destination) { if(!source.has_r()||!source.has_g()||!source.has_b()||!source.has_a())return false; destination={source.r(),source.g(),source.b(),source.a()}; return true; }

bool mapToProtobufResourceManifestEntry(const ResourceManifestEntry& source, p::ResourceManifestEntry& destination) {
    if (source.resource_id.value.isZero() || !validateResourceManifestEntry(source)) return false;
    setId(source.resource_id.value, destination.mutable_resource_id());
    destination.set_resource_kind(static_cast<std::uint32_t>(source.resource_kind));
    destination.set_resource_revision(source.resource_revision);
    destination.set_content_hash(source.content_hash);
    destination.set_byte_length(source.byte_length);
    destination.set_decode_version(source.decode_version);
    destination.set_layout_version(source.layout_version);
    destination.set_metadata(std::string(reinterpret_cast<const char*>(source.metadata.data()), source.metadata.size()));
    return true;
}

bool mapFromProtobufResourceManifestEntry(const p::ResourceManifestEntry& source, ResourceManifestEntry& destination) {
    ObjectId id;
    if (!source.has_resource_id() || !getId(source.resource_id(), id) || id.isZero() ||
        !source.has_resource_kind() || !source.has_resource_revision() || !source.has_content_hash() ||
        !source.has_byte_length() || !source.has_decode_version() || !source.has_layout_version() ||
        !source.has_metadata()) return false;
    destination.resource_id = ResourceId{id};
    destination.resource_kind = static_cast<ResourceKind>(source.resource_kind());
    destination.resource_revision = source.resource_revision();
    destination.content_hash = source.content_hash();
    destination.byte_length = source.byte_length();
    destination.decode_version = source.decode_version();
    destination.layout_version = source.layout_version();
    const auto metadata = source.metadata();
    destination.metadata.assign(metadata.begin(), metadata.end());
    return validateResourceManifestEntry(destination);
}

bool mapToProtobufResourceManifest(const ResourceManifest& source, p::ResourceManifest& destination) {
    if (!validateResourceManifest(source)) return false;
    destination.set_schema_version(source.schema_version);
    destination.set_manifest_revision(source.manifest_revision);
    for (const auto& entry : source.entries) {
        if (!mapToProtobufResourceManifestEntry(entry, *destination.add_entries())) return false;
    }
    for (const auto& tombstone : source.retired_entries) {
        if (tombstone.resource_id.value.isZero() || tombstone.removal_operation_id.isZero() ||
            tombstone.lineage_token.size() != 32U || !validateResourceManifestEntry(tombstone.preimage)) return false;
        auto* out = destination.add_retired_entries();
        setId(tombstone.resource_id.value, out->mutable_resource_id());
        out->set_retired_revision(tombstone.retired_revision);
        out->set_last_content_hash(tombstone.last_content_hash);
        setId(tombstone.removal_operation_id.value(), out->mutable_removal_operation_id());
        if (!mapToProtobufResourceManifestEntry(tombstone.preimage, *out->mutable_preimage())) return false;
        out->set_lineage_token(std::string(reinterpret_cast<const char*>(tombstone.lineage_token.data()), tombstone.lineage_token.size()));
    }
    return true;
}

bool mapFromProtobufResourceManifest(const p::ResourceManifest& source, ResourceManifest& destination) {
    if (!source.has_schema_version() || !source.has_manifest_revision()) return false;
    destination = ResourceManifest{};
    destination.schema_version = source.schema_version();
    destination.manifest_revision = source.manifest_revision();
    for (const auto& wire : source.entries()) {
        ResourceManifestEntry entry;
        if (!mapFromProtobufResourceManifestEntry(wire, entry)) return false;
        destination.entries.push_back(std::move(entry));
    }
    for (const auto& wire : source.retired_entries()) {
        ResourceManifestTombstone tombstone;
        ObjectId id;
        ObjectId removal;
        if (!wire.has_resource_id() || !getId(wire.resource_id(), id) || id.isZero() ||
            !wire.has_retired_revision() || !wire.has_last_content_hash() ||
            !wire.has_removal_operation_id() || !getId(wire.removal_operation_id(), removal) || removal.isZero() ||
            !wire.has_preimage() || !wire.has_lineage_token()) return false;
        tombstone.resource_id = ResourceId{id};
        tombstone.retired_revision = wire.retired_revision();
        tombstone.last_content_hash = wire.last_content_hash();
        tombstone.removal_operation_id = OperationId{removal};
        if (!mapFromProtobufResourceManifestEntry(wire.preimage(), tombstone.preimage)) return false;
        const auto token = wire.lineage_token();
        tombstone.lineage_token.assign(token.begin(), token.end());
        destination.retired_entries.push_back(std::move(tombstone));
    }
    return normalizeResourceManifest(destination);
}

void setGeometry(const VectorPathGeometry& source, p::VectorPathGeometry* destination) {
    destination->set_fill_rule(static_cast<p::FillRule>(source.fill_rule));
    for (const auto& command : source.commands) std::visit([destination](const auto& value) {
        using Item=std::decay_t<decltype(value)>; auto* command=appendOwned(destination->mutable_commands());
        if constexpr(std::is_same_v<Item,MoveTo>) setVec(value.point,command->mutable_move_to()->mutable_point());
        else if constexpr(std::is_same_v<Item,LineTo>) setVec(value.end,command->mutable_line_to()->mutable_end());
        else if constexpr(std::is_same_v<Item,QuadTo>) { auto* q=command->mutable_quad_to();setVec(value.control,q->mutable_control());setVec(value.end,q->mutable_end()); }
        else if constexpr(std::is_same_v<Item,CubicTo>) { auto* c=command->mutable_cubic_to();setVec(value.control1,c->mutable_control1());setVec(value.control2,c->mutable_control2());setVec(value.end,c->mutable_end()); }
        else command->mutable_close_path();
    }, command);
}
bool getGeometry(const p::VectorPathGeometry& source, VectorPathGeometry& destination) {
    if(!source.has_fill_rule())return false;
    destination.fill_rule=static_cast<FillRule>(source.fill_rule()); destination.commands.clear();
    for (const auto& command : source.commands()) {
        switch (command.command_case()) {
          case p::PathCommand::kMoveTo:{if(!command.move_to().has_point())return false;Vec2 v;if(!getVec(command.move_to().point(),v))return false;destination.commands.emplace_back(MoveTo{v});break;}
          case p::PathCommand::kLineTo:{if(!command.line_to().has_end())return false;Vec2 v;if(!getVec(command.line_to().end(),v))return false;destination.commands.emplace_back(LineTo{v});break;}
          case p::PathCommand::kQuadTo:{if(!command.quad_to().has_control()||!command.quad_to().has_end())return false;Vec2 c,e;if(!getVec(command.quad_to().control(),c)||!getVec(command.quad_to().end(),e))return false;destination.commands.emplace_back(QuadTo{c,e});break;}
          case p::PathCommand::kCubicTo:{if(!command.cubic_to().has_control1()||!command.cubic_to().has_control2()||!command.cubic_to().has_end())return false;Vec2 c1,c2,e;if(!getVec(command.cubic_to().control1(),c1)||!getVec(command.cubic_to().control2(),c2)||!getVec(command.cubic_to().end(),e))return false;destination.commands.emplace_back(CubicTo{c1,c2,e});break;}
          case p::PathCommand::kClosePath:destination.commands.emplace_back(ClosePath{});break;
          default:return false;
        }
    }
    return true;
}

void setTextStyle(const TextStyle& source,p::TextStyle* destination){if(source.font_resource_id)setId(source.font_resource_id->value,destination->mutable_font_resource_id());destination->set_font_size(source.font_size);destination->set_weight(source.weight);destination->set_italic(source.italic);destination->set_underline(source.underline);setColor(source.color,destination->mutable_color());if(source.strikethrough)destination->set_strikethrough(true);}
bool getTextStyle(const p::TextStyle& source,TextStyle& destination){if(!source.has_font_size()||!source.has_weight()||!source.has_italic()||!source.has_underline()||!source.has_color())return false;destination.font_resource_id.reset();if(source.has_font_resource_id()){ObjectId id;if(!getId(source.font_resource_id(),id))return false;destination.font_resource_id=ResourceId{id};}destination.font_size=source.font_size();destination.weight=source.weight();destination.italic=source.italic();destination.underline=source.underline();if(source.has_strikethrough()&&!source.strikethrough())return false;destination.strikethrough=source.strikethrough();return getColor(source.color(),destination.color);}
void setParagraphStyle(const ParagraphStyle& source,p::ParagraphStyle* destination){destination->set_alignment(static_cast<p::ParagraphAlignment>(source.alignment));destination->set_line_height(source.line_height);destination->set_spacing_before(source.spacing_before);destination->set_spacing_after(source.spacing_after);if(source.bulleted)destination->set_bulleted(true);}
bool getParagraphStyle(const p::ParagraphStyle& source,ParagraphStyle& destination){if(!source.has_alignment()||!source.has_line_height()||!source.has_spacing_before()||!source.has_spacing_after())return false;destination={static_cast<ParagraphAlignment>(source.alignment()),source.line_height(),source.spacing_before(),source.spacing_after()};if(source.has_bulleted()&&!source.bulleted())return false;destination.bulleted=source.bulleted();return true;}

template<class Text> void setRichText(const RichTextContent& source,Text* rich){if(source.layout)rich->mutable_layout()->set_wrap_width(source.layout->wrap_width);auto* doc=rich->mutable_document();for(const auto& paragraph:source.document.paragraphs){auto* pgr=appendOwned(doc->mutable_paragraphs());setId(paragraph.id,&*pgr->mutable_paragraph_id());setParagraphStyle(paragraph.style,pgr->mutable_style());for(const auto& run:paragraph.runs){auto* r=appendOwned(pgr->mutable_runs());r->set_text(run.text);setTextStyle(run.style,r->mutable_style());}}}
bool getRichText(const p::ObjectContent& source,RichTextContent& destination){if(!source.rich_text().has_document())return false;destination.layout.reset();if(source.rich_text().has_layout()){if(!source.rich_text().layout().has_wrap_width())return false;destination.layout=RichTextLayout{source.rich_text().layout().wrap_width()};}destination.document.paragraphs.clear();for(const auto& paragraph:source.rich_text().document().paragraphs()){if(!paragraph.has_paragraph_id()||!paragraph.has_style())return false;Paragraph mapped;if(!getId(paragraph.paragraph_id(),mapped.id)||!getParagraphStyle(paragraph.style(),mapped.style))return false;for(const auto& run:paragraph.runs()){if(!run.has_text()||!run.has_style())return false;TextRun item;item.text=run.text();if(!getTextStyle(run.style(),item.style))return false;mapped.runs.push_back(std::move(item));}destination.document.paragraphs.push_back(std::move(mapped));}return true;}

void setBrush(const BrushDescriptor& source,p::BrushDescriptor* destination){destination->set_brush_family_id(source.brush_family_id);destination->set_brush_version(source.brush_version);setColor(source.color,destination->mutable_color());destination->set_nominal_size(source.nominal_size);destination->set_opacity(source.opacity);destination->mutable_pressure()->set_enabled(source.pressure.enabled);if(source.pressure.size_curve){auto* c=destination->mutable_pressure()->mutable_size_curve();for(auto point:source.pressure.size_curve->points){auto* pnt=appendOwned(c->mutable_points());pnt->set_x(point.x);pnt->set_y(point.y);}}if(source.pressure.opacity_curve){auto* c=destination->mutable_pressure()->mutable_opacity_curve();for(auto point:source.pressure.opacity_curve->points){auto* pnt=appendOwned(c->mutable_points());pnt->set_x(point.x);pnt->set_y(point.y);}}destination->mutable_tilt()->set_enabled(source.tilt.enabled);destination->mutable_tilt()->set_size_influence(source.tilt.size_influence);destination->mutable_tilt()->set_angle_influence(source.tilt.angle_influence);destination->mutable_smoothing()->set_amount(source.smoothing.amount);destination->mutable_spacing()->set_normalized_spacing(source.spacing.normalized_spacing);destination->set_blend_mode(static_cast<p::BrushBlendMode>(source.blend_mode));if(source.texture_resource_id)setId(source.texture_resource_id->value,destination->mutable_texture_resource_id());}
bool getBrush(const p::BrushDescriptor& source,BrushDescriptor& destination){if(!source.has_brush_family_id()||!source.has_brush_version()||!source.has_color()||!source.has_nominal_size()||!source.has_opacity()||!source.has_pressure()||!source.has_tilt()||!source.has_smoothing()||!source.has_spacing()||!source.has_blend_mode())return false;const auto& pressure=source.pressure();const auto& tilt=source.tilt();if(!pressure.has_enabled()||!tilt.has_enabled()||!tilt.has_size_influence()||!tilt.has_angle_influence()||!source.smoothing().has_amount()||!source.spacing().has_normalized_spacing())return false;if(pressure.has_size_curve())for(const auto& point:pressure.size_curve().points())if(!point.has_x()||!point.has_y())return false;if(pressure.has_opacity_curve())for(const auto& point:pressure.opacity_curve().points())if(!point.has_x()||!point.has_y())return false;destination.brush_family_id=source.brush_family_id();destination.brush_version=source.brush_version();if(!getColor(source.color(),destination.color))return false;destination.nominal_size=source.nominal_size();destination.opacity=source.opacity();destination.pressure.enabled=pressure.enabled();destination.pressure.size_curve.reset();destination.pressure.opacity_curve.reset();if(pressure.has_size_curve()){PiecewiseLinearCurve01 c;for(auto point:pressure.size_curve().points())c.points.push_back({point.x(),point.y()});destination.pressure.size_curve=c;}if(pressure.has_opacity_curve()){PiecewiseLinearCurve01 c;for(auto point:pressure.opacity_curve().points())c.points.push_back({point.x(),point.y()});destination.pressure.opacity_curve=c;}destination.tilt={tilt.enabled(),tilt.size_influence(),tilt.angle_influence()};destination.smoothing={source.smoothing().amount()};destination.spacing={source.spacing().normalized_spacing()};destination.blend_mode=static_cast<BrushBlendMode>(source.blend_mode());destination.texture_resource_id.reset();if(source.has_texture_resource_id()){ObjectId id;if(!getId(source.texture_resource_id(),id))return false;destination.texture_resource_id=ResourceId{id};}return true;}
void setStroke(const StrokeRecord& source,p::StrokeRecord* destination){setBrush(source.brush,destination->mutable_brush());destination->set_deterministic_seed(source.deterministic_seed);std::visit([destination](const auto& data){using Item=std::decay_t<decltype(data)>;if constexpr(std::is_same_v<Item,VectorStrokeData>){auto* vector=destination->mutable_vector();for(auto sample:data.samples){auto* s=appendOwned(vector->mutable_samples());setVec(sample.position,s->mutable_position());s->set_pressure(sample.pressure);setVec(sample.tilt,s->mutable_tilt());}}else{auto* d=destination->mutable_dab();for(auto dab:data.dabs){auto* x=appendOwned(d->mutable_dabs());setVec(dab.center,x->mutable_center());x->set_size(dab.size);x->set_rotation(dab.rotation);x->set_opacity(dab.opacity);}}},source.data);}
bool getStroke(const p::StrokeRecord& source,StrokeRecord& destination){if(!source.has_brush()||!source.has_deterministic_seed())return false;if(!getBrush(source.brush(),destination.brush))return false;destination.deterministic_seed=source.deterministic_seed();if(source.has_vector()){VectorStrokeData data;for(auto sample:source.vector().samples()){if(!sample.has_position()||!sample.has_pressure()||!sample.has_tilt())return false;Vec2 p,t;if(!getVec(sample.position(),p)||!getVec(sample.tilt(),t))return false;data.samples.push_back({p,sample.pressure(),t});}destination.data=data;}else if(source.has_dab()){DabStrokeData data;for(auto dab:source.dab().dabs()){if(!dab.has_center()||!dab.has_size()||!dab.has_rotation()||!dab.has_opacity())return false;Vec2 p;if(!getVec(dab.center(),p))return false;data.dabs.push_back({p,dab.size(),dab.rotation(),dab.opacity()});}destination.data=data;}else return false;return true;}

void setFill(const FillStyleValue& source, p::FillStyleValue* destination) {
    std::visit([destination](const auto& value) {
        using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,NoFill>) emplaceOwned(*destination,&p::FillStyleValue::set_allocated_none);
        else if constexpr(std::is_same_v<T,PatternFillV1>) {
            auto* f=destination->mutable_pattern();f->set_version(value.version);setColor(value.color,f->mutable_color());f->set_kind(static_cast<p::PatternKind>(value.kind));f->set_angle(value.angle);f->set_gap(value.gap);f->set_width(value.width);
        } else {
            auto* solid=emplaceOwned(*destination,&p::FillStyleValue::set_allocated_solid);
            setColor(value.color,solid->mutable_color());
        }
    },source);
}
bool getFill(const p::FillStyleValue& source, FillStyleValue& destination) {
if(source.has_pattern()){const auto& f=source.pattern();ColorValue c;if(!f.has_version()||!f.has_color()||!getColor(f.color(),c)||!f.has_kind()||!f.has_angle()||!f.has_gap()||!f.has_width())return false;destination=PatternFillV1{f.version(),c,static_cast<PatternKind>(f.kind()),f.angle(),f.gap(),f.width()};return true;} if(source.has_none()){destination=NoFill{};return true;} if(source.has_solid()&&source.solid().has_color()){ColorValue c;if(!getColor(source.solid().color(),c))return false;destination=SolidFill{c};return true;}return false; }
void setJoin(const StrokeJoin& source,p::StrokeJoin* destination){std::visit([destination](const auto& value){using T=std::decay_t<decltype(value)>;if constexpr(std::is_same_v<T,MiterJoin>)destination->mutable_miter()->set_limit(value.limit);else if constexpr(std::is_same_v<T,RoundJoin>)destination->mutable_round();else destination->mutable_bevel();},source);}
bool getJoin(const p::StrokeJoin& source,StrokeJoin& destination){if(source.has_miter()){if(!source.miter().has_limit())return false;destination=MiterJoin{source.miter().limit()};return true;}if(source.has_round()){destination=RoundJoin{};return true;}if(source.has_bevel()){destination=BevelJoin{};return true;}return false;}
void setDash(const StrokeDash& source,p::StrokeDash* destination){std::visit([destination](const auto& value){using T=std::decay_t<decltype(value)>;if constexpr(std::is_same_v<T,SolidDash>)destination->mutable_solid();else{auto*d=destination->mutable_pattern();for(double x:value.segments)d->add_segments(x);d->set_offset(value.offset);}},source);}
bool getDash(const p::StrokeDash& source,StrokeDash& destination){if(source.has_solid()){destination=SolidDash{};return true;}if(source.has_pattern()){if(!source.pattern().has_offset())return false;DashPattern d;d.offset=source.pattern().offset();d.segments.assign(source.pattern().segments().begin(),source.pattern().segments().end());destination=std::move(d);return true;}return false;}
void setStrokeStyle(const StrokeStyleValue& source,p::StrokeStyleValue* destination){std::visit([destination](const auto& value){using T=std::decay_t<decltype(value)>;if constexpr(std::is_same_v<T,NoStroke>)destination->mutable_none();else{auto*s=destination->mutable_solid();setColor(value.color,s->mutable_color());s->set_width(value.width);s->set_cap(static_cast<p::StrokeCap>(value.cap));setJoin(value.join,s->mutable_join());setDash(value.dash,s->mutable_dash());}},source);}
bool getStrokeStyle(const p::StrokeStyleValue& source,StrokeStyleValue& destination){if(source.has_none()){destination=NoStroke{};return true;}if(!source.has_solid()||!source.solid().has_color()||!source.solid().has_join()||!source.solid().has_dash()||!source.solid().has_width()||!source.solid().has_cap())return false;ColorValue c;if(!getColor(source.solid().color(),c))return false;StrokeJoin j;if(!getJoin(source.solid().join(),j))return false;StrokeDash d;if(!getDash(source.solid().dash(),d))return false;destination=SolidStroke{c,source.solid().width(),static_cast<StrokeCap>(source.solid().cap()),std::move(j),std::move(d)};return true;}
bool setProperty(const PropertyValue& source,p::PropertyValue* destination){return std::visit([destination](const auto& value){using Item=std::decay_t<decltype(value)>;if constexpr(std::is_same_v<Item,bool>)destination->set_bool_value(value);else if constexpr(std::is_same_v<Item,float>)destination->set_f32_value(value);else if constexpr(std::is_same_v<Item,ColorValue>)setColor(value,destination->mutable_color_value());else if constexpr(std::is_same_v<Item,FillStyleValue>){setFill(value,emplaceOwned(*destination,&p::PropertyValue::set_allocated_fill_style));}else if constexpr(std::is_same_v<Item,StrokeStyleValue>)setStrokeStyle(value,destination->mutable_stroke_style());else if constexpr(std::is_same_v<Item,CornerStyleV1>){auto* s=destination->mutable_corner_style();s->set_version(value.version);s->set_radius(value.radius);}else if constexpr(std::is_same_v<Item,SketchStyleV1>){auto* s=destination->mutable_sketch_style();s->set_version(value.version);s->set_seed(value.seed);s->set_roughness(value.roughness);s->set_enabled(value.enabled);}else if constexpr(std::is_same_v<Item,BlendModeValue>)destination->set_blend_mode(static_cast<p::BlendModeValue>(value));else if constexpr(std::is_same_v<Item,ConnectorDecorationValue>)destination->set_connector_decoration(static_cast<p::ConnectorDecorationValue>(value));else return false;return true;},source);}
bool getProperty(const p::PropertyValue& source,PropertyValue& destination){switch(source.value_case()){case p::PropertyValue::kCornerStyle:{const auto& s=source.corner_style();if(!s.has_version()||!s.has_radius())return false;destination=CornerStyleV1{s.version(),s.radius()};return true;}case p::PropertyValue::kSketchStyle:{const auto& s=source.sketch_style();if(!s.has_version()||!s.has_seed()||!s.has_roughness()||!s.has_enabled())return false;destination=SketchStyleV1{s.version(),s.seed(),s.roughness(),s.enabled()};return true;}case p::PropertyValue::kBoolValue:destination=source.bool_value();return true;case p::PropertyValue::kF32Value:destination=source.f32_value();return true;case p::PropertyValue::kColorValue:{ColorValue c;if(!getColor(source.color_value(),c))return false;destination=c;return true;}case p::PropertyValue::kFillStyle:{FillStyleValue v;if(!getFill(source.fill_style(),v))return false;destination=std::move(v);return true;}case p::PropertyValue::kStrokeStyle:{StrokeStyleValue v;if(!getStrokeStyle(source.stroke_style(),v))return false;destination=std::move(v);return true;}case p::PropertyValue::kBlendMode:destination=static_cast<BlendModeValue>(source.blend_mode());return true;case p::PropertyValue::kConnectorDecoration:destination=static_cast<ConnectorDecorationValue>(source.connector_decoration());return true;default:return false;}}
void setEndpoint(const ConnectorEndpoint& source,p::ConnectorEndpoint* destination) {
    std::visit([destination](const auto& value) {
        using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,FreePointEndpoint>) {
            auto* endpoint=emplaceOwned(*destination,&p::ConnectorEndpoint::set_allocated_free_point);
            setVec(value.point,endpoint->mutable_point());
        } else {
            auto* endpoint=emplaceOwned(*destination,&p::ConnectorEndpoint::set_allocated_attached);
            setId(value.target_object_id,endpoint->mutable_target_object_id());
            std::visit([&](const auto& anchor) {
                using A=std::decay_t<decltype(anchor)>;
                if constexpr(std::is_same_v<A,AutoPerimeterAnchor>) {
                    auto* ref=emplaceOwned(*endpoint->mutable_anchor(),&p::AnchorRef::set_allocated_auto_perimeter);
                    if(anchor.hint)setVec(*anchor.hint,ref->mutable_hint());
                } else {
                    auto* ref=emplaceOwned(*endpoint->mutable_anchor(),&p::AnchorRef::set_allocated_stable_port);
                    ref->set_port_id(anchor.port_id);
                }
            },value.anchor);
        }
    },source.value);
}
bool getEndpoint(const p::ConnectorEndpoint& source,ConnectorEndpoint& destination){if(source.has_free_point()){if(!source.free_point().has_point())return false;Vec2 p;if(!getVec(source.free_point().point(),p))return false;destination.value=FreePointEndpoint{p};return true;}if(!source.has_attached()||!source.attached().has_target_object_id()||!source.attached().has_anchor())return false;ObjectId id;if(!getId(source.attached().target_object_id(),id))return false;const auto&a=source.attached().anchor();if(a.has_auto_perimeter()){std::optional<Vec2> hint;if(a.auto_perimeter().has_hint()){Vec2 h;if(!getVec(a.auto_perimeter().hint(),h))return false;hint=h;}destination.value=AttachedEndpoint{id,AutoPerimeterAnchor{hint}};return true;}if(a.has_stable_port()){if(!a.stable_port().has_port_id())return false;destination.value=AttachedEndpoint{id,StablePortAnchor{a.stable_port().port_id()}};return true;}return false;}

void setBrushSnapshot(const BrushExecutionSnapshot& source, p::BrushExecutionSnapshot* destination) {
    destination->set_snapshot_version(source.snapshot_version); setId(source.package_id, destination->mutable_package_id());
    destination->set_package_revision(source.package_revision); destination->set_pipeline_version(source.pipeline_version);
    destination->set_defaults_version(source.defaults_version); destination->set_profile_id(source.profile_id);
    for (const auto& stage : source.stages) { auto* out = appendOwned(destination->mutable_stages()); out->set_stage_id(stage.stage_id); out->set_declared_mode(stage.declared_mode); out->set_active(stage.active); out->set_node_id(stage.node_id); out->set_node_version(stage.node_version); }
    auto* v = destination->mutable_vector(); v->set_size(source.vector.size); v->set_thinning(source.vector.thinning); v->set_smoothing(source.vector.smoothing); v->set_streamline(source.vector.streamline); v->set_pressure_source(source.vector.pressure_source); v->set_missing_pressure(source.vector.missing_pressure); v->set_easing_id(source.vector.easing_id); v->set_start_cap(source.vector.start_cap); v->set_end_cap(source.vector.end_cap); v->set_start_taper(source.vector.start_taper); v->set_end_taper(source.vector.end_taper);
    auto* paint = destination->mutable_paint(); paint->set_red(source.paint.red); paint->set_green(source.paint.green); paint->set_blue(source.paint.blue); paint->set_alpha(source.paint.alpha); paint->set_opacity(source.paint.opacity); paint->set_blend(source.paint.blend); paint->set_color_space(source.paint.color_space);
    for (const auto& resource : source.resources) { auto* out = appendOwned(destination->mutable_resources()); setId(resource.resource_id, out->mutable_resource_id()); out->set_content_sha256(resource.content_sha256); out->set_kind(resource.kind); out->set_decode_version(resource.decode_version); out->set_channel(resource.channel); out->set_color_space(resource.color_space); out->set_sampling(resource.sampling); out->set_wrap(resource.wrap); }
    destination->set_seed(source.seed); destination->set_signal_schema_version(source.signal_schema_version);
    destination->set_material_mode(source.material_mode); destination->set_marker_head_angle(source.marker_head_angle); destination->set_marker_head_width(source.marker_head_width);
}
bool getBrushSnapshot(const p::BrushExecutionSnapshot& source, BrushExecutionSnapshot& destination) {
    if (!source.has_snapshot_version() || !source.has_package_id() || !source.has_package_revision() || !source.has_pipeline_version() || !source.has_defaults_version() || !source.has_profile_id() || !source.has_vector() || !source.has_paint() || !source.has_seed() || !source.has_signal_schema_version()) return false;
    if (!getId(source.package_id(), destination.package_id)) return false;
    destination.snapshot_version = source.snapshot_version();
    destination.package_revision = source.package_revision();
    destination.pipeline_version = source.pipeline_version();
    destination.defaults_version = source.defaults_version();
    destination.profile_id = source.profile_id();
    destination.signal_schema_version = source.signal_schema_version();
    destination.seed = source.seed();
    destination.stages.clear(); for (const auto& stage : source.stages()) { if (!stage.has_stage_id() || !stage.has_declared_mode() || !stage.has_active() || !stage.has_node_id() || !stage.has_node_version()) return false; destination.stages.push_back({stage.stage_id(),stage.declared_mode(),stage.node_id(),stage.node_version(),stage.active()}); }
    const auto& v=source.vector(); if(!v.has_size()||!v.has_thinning()||!v.has_smoothing()||!v.has_streamline()||!v.has_pressure_source()||!v.has_missing_pressure()||!v.has_easing_id()||!v.has_start_cap()||!v.has_end_cap()||!v.has_start_taper()||!v.has_end_taper())return false; destination.vector={v.size(),v.thinning(),v.smoothing(),v.streamline(),v.pressure_source(),v.missing_pressure(),v.easing_id(),v.start_cap(),v.end_cap(),v.start_taper(),v.end_taper()};
    const auto& paint=source.paint(); if(!paint.has_red()||!paint.has_green()||!paint.has_blue()||!paint.has_alpha()||!paint.has_opacity()||!paint.has_blend()||!paint.has_color_space())return false; destination.paint={paint.red(),paint.green(),paint.blue(),paint.alpha(),paint.opacity(),paint.blend(),paint.color_space()};
    destination.resources.clear(); for(const auto& resource:source.resources()){if(!resource.has_resource_id()||!resource.has_content_sha256()||!resource.has_kind()||!resource.has_decode_version()||!resource.has_channel()||!resource.has_color_space()||!resource.has_sampling()||!resource.has_wrap())return false; BrushResourceBinding out{}; if(!getId(resource.resource_id(),out.resource_id))return false; out.content_sha256=resource.content_sha256(); out.kind=resource.kind();out.decode_version=resource.decode_version();out.channel=resource.channel();out.color_space=resource.color_space();out.sampling=resource.sampling();out.wrap=resource.wrap();destination.resources.push_back(std::move(out)); }
    destination.material_mode = source.has_material_mode() ? source.material_mode() : 1U;
    destination.marker_head_angle = source.has_marker_head_angle() ? source.marker_head_angle() : 0.0;
    destination.marker_head_width = source.has_marker_head_width() ? source.marker_head_width() : 1.0;
    return true;
}
void setBrushStroke(const BrushStrokeContent& source, p::ObjectContent* destination) { auto* out=destination->mutable_brush_stroke()->mutable_stroke(); setBrushSnapshot(source.stroke.snapshot,out->mutable_snapshot()); for(const auto& sample:source.stroke.confirmed_samples){auto* x=appendOwned(out->mutable_confirmed_samples());setVec(sample.position,x->mutable_position());if(sample.pressure)x->set_pressure(*sample.pressure);}auto* result=out->mutable_vector_output();for(const auto& point:source.stroke.vector_output.outline)setVec(point,appendOwned(result->mutable_outline()));result->set_fill_rule(source.stroke.vector_output.fill_rule);result->set_closed(source.stroke.vector_output.closed); }
bool getBrushStroke(const p::ObjectContent& source, BrushStrokeContent& destination) { if(!source.brush_stroke().has_stroke()||!source.brush_stroke().stroke().has_snapshot()||!source.brush_stroke().stroke().has_vector_output())return false; const auto& in=source.brush_stroke().stroke(); if(!getBrushSnapshot(in.snapshot(),destination.stroke.snapshot))return false; destination.stroke.confirmed_samples.clear();for(const auto& sample:in.confirmed_samples()){if(!sample.has_position())return false;BrushConfirmedSample out{};if(!getVec(sample.position(),out.position))return false;if(sample.has_pressure())out.pressure=sample.pressure();destination.stroke.confirmed_samples.push_back(std::move(out));}const auto& result=in.vector_output();if(!result.has_fill_rule()||!result.has_closed())return false;destination.stroke.vector_output={};destination.stroke.vector_output.fill_rule=result.fill_rule();destination.stroke.vector_output.closed=result.closed();for(const auto& point:result.outline()){Vec2 out;if(!getVec(point,out))return false;destination.stroke.vector_output.outline.push_back(out);}return true;}
void setDabBrushStroke(const DabBrushStrokeContent& source, p::ObjectContent* destination) { auto* out=destination->mutable_dab_brush_stroke()->mutable_stroke(); setBrushSnapshot(source.stroke.snapshot,out->mutable_snapshot()); for(const auto& sample:source.stroke.confirmed_samples){auto* x=appendOwned(out->mutable_confirmed_samples());setVec(sample.position,x->mutable_position());if(sample.pressure)x->set_pressure(*sample.pressure);}for(const auto& dab:source.stroke.dab_output.dabs){auto* x=appendOwned(out->mutable_dab_output()->mutable_dabs());setVec(dab.center,x->mutable_center());x->set_size(dab.size);x->set_rotation(dab.rotation);x->set_opacity(dab.opacity);}out->set_dab_digest(source.stroke.dab_digest); }
bool getDabBrushStroke(const p::ObjectContent& source, DabBrushStrokeContent& destination) { if(!source.dab_brush_stroke().has_stroke()||!source.dab_brush_stroke().stroke().has_snapshot()||!source.dab_brush_stroke().stroke().has_dab_output()||!source.dab_brush_stroke().stroke().has_dab_digest())return false; const auto& in=source.dab_brush_stroke().stroke();if(!getBrushSnapshot(in.snapshot(),destination.stroke.snapshot))return false;destination.stroke.dab_digest=in.dab_digest();destination.stroke.confirmed_samples.clear();for(const auto& sample:in.confirmed_samples()){if(!sample.has_position())return false;BrushConfirmedSample out{};if(!getVec(sample.position(),out.position))return false;if(sample.has_pressure())out.pressure=sample.pressure();destination.stroke.confirmed_samples.push_back(std::move(out));}destination.stroke.dab_output.dabs.clear();for(const auto& dab:in.dab_output().dabs()){if(!dab.has_center()||!dab.has_size()||!dab.has_rotation()||!dab.has_opacity())return false;Vec2 center;if(!getVec(dab.center(),center))return false;destination.stroke.dab_output.dabs.push_back({center,dab.size(),dab.rotation(),dab.opacity()});}return true;}
}

bool toProtobufTableContent(const TableContent& t,p::TableContent& out) {
    for(const auto& a:t.rows){auto* x=out.add_rows();setId(a.id,x->mutable_id());x->set_size(a.size);}
    for(const auto& a:t.columns){auto* x=out.add_columns();setId(a.id,x->mutable_id());x->set_size(a.size);}
    for(const auto& c:t.cells){auto* x=out.add_cells();setRichText(c.text,x->mutable_text());setColor(c.fill,x->mutable_fill());}
    auto* grid=out.mutable_grid();grid->set_version(t.grid.version);setColor(t.grid.color,grid->mutable_color());grid->set_width(t.grid.width);return true;
}
bool fromProtobufTableContent(const p::TableContent& in,TableContent& t) {
    if(in.rows_size()<1||in.columns_size()<1||in.rows_size()>64||in.columns_size()>64||in.cells_size()!=in.rows_size()*in.columns_size()||in.cells_size()>1024||!in.has_grid())return false;
    t={};for(const auto& a:in.rows()){TableAxis x;if(!a.has_id()||!a.has_size()||!getId(a.id(),x.id))return false;x.size=a.size();t.rows.push_back(x);}
    for(const auto& a:in.columns()){TableAxis x;if(!a.has_id()||!a.has_size()||!getId(a.id(),x.id))return false;x.size=a.size();t.columns.push_back(x);}
    for(const auto& c:in.cells()){TableCell x;if(!c.has_text()||!c.has_fill()||!([&](){p::ObjectContent view;*view.mutable_rich_text()=c.text();return getRichText(view,x.text);}())||!getColor(c.fill(),x.fill))return false;t.cells.push_back(std::move(x));}
    const auto& g=in.grid();if(!g.has_version()||!g.has_color()||!g.has_width()||!getColor(g.color(),t.grid.color))return false;t.grid.version=g.version();t.grid.width=g.width();return true;
}
bool toProtobufSectionContent(const SectionContent& source, p::SectionContent& destination) {
    auto* boundary = destination.mutable_boundary();
    boundary->set_x(source.boundary.x); boundary->set_y(source.boundary.y);
    boundary->set_width(source.boundary.width); boundary->set_height(source.boundary.height);
    destination.set_title(source.title);
    destination.set_padding(source.padding); destination.set_header_height(source.header_height);
    return true;
}

bool toProtobufPropertyValue(const PropertyValue& source, p::PropertyValue& destination) { return setProperty(source, &destination); }
bool fromProtobufPropertyValue(const p::PropertyValue& source, PropertyValue& destination) { return getProperty(source, destination); }
void toProtobufTextStyle(const TextStyle& source, p::TextStyle& destination) { setTextStyle(source, &destination); }
bool fromProtobufTextStyle(const p::TextStyle& source, TextStyle& destination) { return getTextStyle(source, destination); }

void toProtobufRichTextDelta(const RichTextDelta& source, p::RichTextDelta& destination) {
    destination.set_delta_version(source.delta_version);
    if (!source.expected_state_digest.empty()) destination.set_expected_state_digest(
        std::string(source.expected_state_digest.begin(), source.expected_state_digest.end()));
    for (const auto& step : source.steps) std::visit([&](const auto& v) {
        using S = std::decay_t<decltype(v)>;
        auto* x = appendOwned(destination.mutable_steps());
        if constexpr(std::is_same_v<S,InsertTextStep>){auto* y=x->mutable_insert_text();setId(v.paragraph_id,y->mutable_paragraph_id());y->set_scalar_offset(v.scalar_offset);y->set_text(v.text);setTextStyle(v.style,y->mutable_style());}
        else if constexpr(std::is_same_v<S,DeleteTextStep>){auto* y=x->mutable_delete_text();setId(v.paragraph_id,y->mutable_paragraph_id());y->set_start_scalar(v.start_scalar);y->set_scalar_count(v.scalar_count);}
        else if constexpr(std::is_same_v<S,SplitParagraphStep>){auto* y=x->mutable_split_paragraph();setId(v.paragraph_id,y->mutable_paragraph_id());y->set_scalar_offset(v.scalar_offset);setId(v.new_paragraph_id,y->mutable_new_paragraph_id());}
        else if constexpr(std::is_same_v<S,MergeParagraphStep>){auto* y=x->mutable_merge_paragraph();setId(v.first_paragraph_id,y->mutable_first_paragraph_id());setId(v.second_paragraph_id,y->mutable_second_paragraph_id());}
        else if constexpr(std::is_same_v<S,SetInlineStyleStep>){auto* y=x->mutable_set_inline_style();setId(v.paragraph_id,y->mutable_paragraph_id());y->set_start_scalar(v.start_scalar);y->set_scalar_count(v.scalar_count);setTextStyle(v.style,y->mutable_style());}
        else if constexpr(std::is_same_v<S,SetParagraphStyleStep>){auto* y=x->mutable_set_paragraph_style();setId(v.paragraph_id,y->mutable_paragraph_id());setParagraphStyle(v.style,y->mutable_style());}
        else if constexpr(std::is_same_v<S,SetRichTextLayoutStep>){auto* y=x->mutable_set_layout();y->set_target_kind_version(v.target_kind_version);if(v.layout)y->mutable_layout()->set_wrap_width(v.layout->wrap_width);}
        else {auto* y=x->mutable_restore_state()->mutable_state();y->set_kind_version(v.state.kind_version);setRichText(v.state.content,y);}
    }, step);
}

bool fromProtobufSectionContent(const p::SectionContent& source, SectionContent& destination) {
    if (!source.has_boundary() || !source.has_title() || !source.has_padding() || !source.has_header_height()) return false;
    const auto& boundary = source.boundary();
    if (!boundary.has_x() || !boundary.has_y() || !boundary.has_width() || !boundary.has_height()) return false;
    destination.boundary = {boundary.x(), boundary.y(), boundary.width(), boundary.height()};
    const auto title = source.title();
    destination.title.assign(title.data(), title.size());
    destination.padding = source.padding();
    destination.header_height = source.header_height();
    return true;
}

static void putEraseMask(const EraseMaskRecord& mask, p::EraseMaskRecord& wire) {
    setId(mask.id, wire.mutable_mask_id());
    auto* geometry = wire.mutable_geometry();
    std::visit([geometry](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, SweptCircleMask>) {
            auto* swept = geometry->mutable_swept_circle();
            for (const auto& segment : value.segments) {
                auto* out = appendOwned(swept->mutable_segments());
                auto* p0 = out->mutable_p0();
                setVec(segment.p0.position, p0->mutable_position());
                p0->set_radius(segment.p0.radius);
                auto* p1 = out->mutable_p1();
                setVec(segment.p1.position, p1->mutable_position());
                p1->set_radius(segment.p1.radius);
                setVec(segment.control1, out->mutable_control1());
                setVec(segment.control2, out->mutable_control2());
            }
        } else {
            setGeometry(value.path, geometry->mutable_filled_path()->mutable_path());
        }
    }, mask.geometry);
}

bool toProtobufObjectRecord(const ObjectRecord& source, p::ObjectRecord& destination) {
    if (source.id.isZero() || !isKnownObjectKind(source.kind) || !source.placement.order_key.isValid()) return false;
    setId(source.id,destination.mutable_id());destination.set_kind_id(static_cast<std::uint32_t>(source.kind));destination.set_kind_version(source.kind_version);
    if(source.placement.parent_id) {
        setId(*source.placement.parent_id,destination.mutable_placement()->mutable_parent_id());
    }
    destination.mutable_placement()->mutable_order_key()->set_value(std::string(reinterpret_cast<const char*>(source.placement.order_key.bytes().data()),source.placement.order_key.bytes().size()));
    auto* t=destination.mutable_transform();t->set_a(source.transform.a);t->set_b(source.transform.b);t->set_c(source.transform.c);t->set_d(source.transform.d);t->set_tx(source.transform.tx);t->set_ty(source.transform.ty);
    auto* bag=destination.mutable_properties();for(const auto& entry:source.properties.entries){auto* item=appendOwned(bag->mutable_entries());item->set_field_id(entry.field_id);if(!setProperty(entry.value,item->mutable_value()))return false;}
    auto* content=destination.mutable_content();
    if (const auto* frame = std::get_if<FrameContentV1>(&source.content)) {
        if (!toProtobufFrame(*frame, *content->mutable_frame())) return false;
        for (const auto& mask : source.erase_masks) putEraseMask(mask, *appendOwned(destination.mutable_erase_masks()));
        return true;
    }
    if (const auto* instance = std::get_if<ComponentInstanceContentV1>(&source.content)) {
        if (!toProtobufInstance(*instance, *content->mutable_component_instance())) return false;
        for (const auto& mask : source.erase_masks) putEraseMask(mask, *appendOwned(destination.mutable_erase_masks()));
        return true;
    }
    if (!content->GetArena()) std::visit([content](const auto& value) {
        using T=std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T,ShapeContent>) content->set_allocated_shape(std::make_unique<p::ShapeContent>().release());
        else if constexpr (std::is_same_v<T,ImageContent>) content->set_allocated_image(std::make_unique<p::ImageContent>().release());
        else if constexpr (std::is_same_v<T,VectorPathContent>) content->set_allocated_vector_path(std::make_unique<p::VectorPathContent>().release());
        else if constexpr (std::is_same_v<T,RichTextContent>) content->set_allocated_rich_text(std::make_unique<p::RichTextContent>().release());
        else if constexpr (std::is_same_v<T,VectorStrokeContent>) content->set_allocated_vector_stroke(std::make_unique<p::VectorStrokeContent>().release());
        else if constexpr (std::is_same_v<T,DabStrokeContent>) content->set_allocated_dab_stroke(std::make_unique<p::DabStrokeContent>().release());
        else if constexpr (std::is_same_v<T,ConnectorContent>) content->set_allocated_connector(std::make_unique<p::ConnectorContent>().release());
        else if constexpr (std::is_same_v<T,StickyContent>) content->set_allocated_sticky(std::make_unique<p::StickyContent>().release());
        else if constexpr (std::is_same_v<T,BrushStrokeContent>) content->set_allocated_brush_stroke(std::make_unique<p::BrushStrokeContent>().release());
        else if constexpr (std::is_same_v<T,DabBrushStrokeContent>) content->set_allocated_dab_brush_stroke(std::make_unique<p::DabBrushStrokeContent>().release());
    },source.content);
    std::visit([content](const auto& value){using Item=std::decay_t<decltype(value)>;if constexpr(std::is_same_v<Item,ShapeContent>){auto* x=content->mutable_shape();x->set_shape_kind(value.shape_kind);x->set_width(value.width);x->set_height(value.height);if(value.label){setRichText(*value.label,x->mutable_label());}}else if constexpr(std::is_same_v<Item,ImageContent>){auto*x=content->mutable_image();setId(value.resource_id.value,x->mutable_resource_id());x->set_intrinsic_width(value.intrinsic_width);x->set_intrinsic_height(value.intrinsic_height);if(value.source_rect){auto*r=x->mutable_source_rect();r->set_x(value.source_rect->x);r->set_y(value.source_rect->y);r->set_width(value.source_rect->width);r->set_height(value.source_rect->height);}x->set_content_mode(static_cast<p::ImageContentMode>(value.content_mode));x->set_width(value.width);x->set_height(value.height);}else if constexpr(std::is_same_v<Item,VectorPathContent>)setGeometry(value.geometry,content->mutable_vector_path()->mutable_geometry());else if constexpr(std::is_same_v<Item,RichTextContent>)setRichText(value,content->mutable_rich_text());else if constexpr(std::is_same_v<Item,VectorStrokeContent>)setStroke(value.stroke,content->mutable_vector_stroke()->mutable_stroke());else if constexpr(std::is_same_v<Item,DabStrokeContent>)setStroke(value.stroke,content->mutable_dab_stroke()->mutable_stroke());else if constexpr(std::is_same_v<Item,ConnectorContent>){auto*c=content->mutable_connector();setEndpoint(value.start,c->mutable_start());setEndpoint(value.end,c->mutable_end());c->set_routing(static_cast<p::ConnectorRouting>(value.routing));if(value.routing==ConnectorRouting::kCurved)c->set_bend(value.bend);}else if constexpr(std::is_same_v<Item,StickyContent>){content->mutable_sticky()->set_width(value.width);content->mutable_sticky()->set_height(value.height);}else if constexpr(std::is_same_v<Item,BrushStrokeContent>)setBrushStroke(value,content);else if constexpr(std::is_same_v<Item,DabBrushStrokeContent>)setDabBrushStroke(value,content);else if constexpr(std::is_same_v<Item,TableContent>){(void)toProtobufTableContent(value,*content->mutable_table());}else if constexpr(std::is_same_v<Item,SectionContent>){auto* section=emplaceOwned(*content,&p::ObjectContent::set_allocated_section);(void)toProtobufSectionContent(value,*section);}else emplaceOwned(*content,&p::ObjectContent::set_allocated_group);},source.content);
    if(const auto* compact=std::get_if<CompactStrokeContent>(&source.content))
        setCompactStroke(*compact,*content->mutable_compact_stroke());
    for (const auto& mask : source.erase_masks)
        putEraseMask(mask, *appendOwned(destination.mutable_erase_masks()));
    return true;
}

bool fromProtobufObjectRecord(const p::ObjectRecord& source, ObjectRecord& destination) {
    if(!source.has_id()||!source.has_kind_id()||!source.has_kind_version()||!source.has_placement()||!source.has_transform()||!source.has_properties()||!source.has_content())return false;
    if(source.kind_id()>255U||!getId(source.id(),destination.id)||destination.id.isZero()||!isKnownObjectKind(static_cast<ObjectKind>(source.kind_id())))return false;
    destination.kind=static_cast<ObjectKind>(source.kind_id()); destination.kind_version=source.kind_version(); destination.placement.parent_id.reset();
    if(source.placement().has_parent_id()){ObjectId parent;if(!getId(source.placement().parent_id(),parent))return false;destination.placement.parent_id=parent;}
    if(!source.placement().has_order_key()||!source.placement().order_key().has_value())return false;
    destination.placement.order_key=OrderKey({source.placement().order_key().value().begin(),source.placement().order_key().value().end()});
    if(!destination.placement.order_key.isValid())return false;
    if(!source.transform().has_a()||!source.transform().has_b()||!source.transform().has_c()||!source.transform().has_d()||!source.transform().has_tx()||!source.transform().has_ty())return false;
    destination.transform={source.transform().a(),source.transform().b(),source.transform().c(),source.transform().d(),source.transform().tx(),source.transform().ty()};
    destination.properties.entries.clear(); for(const auto& item:source.properties().entries()){if(!item.has_field_id()||!item.has_value())return false;PropertyValue value;if(!getProperty(item.value(),value))return false;destination.properties.entries.push_back({item.field_id(),std::move(value)});}
    switch(source.content().value_case()){
      case p::ObjectContent::kShape:{const auto& x=source.content().shape();if(!x.has_shape_kind()||!x.has_width()||!x.has_height())return false;ShapeContent shape{x.shape_kind(),x.width(),x.height()};if(x.has_label()){p::ObjectContent label;label.mutable_rich_text()->CopyFrom(x.label());RichTextContent mapped;if(!getRichText(label,mapped))return false;shape.label=std::move(mapped);}destination.content=std::move(shape);break;}
      case p::ObjectContent::kImage:{const auto&x=source.content().image();if(!x.has_resource_id()||!x.has_intrinsic_width()||!x.has_intrinsic_height()||!x.has_content_mode()||!x.has_width()||!x.has_height())return false;if(x.has_source_rect()&&(!x.source_rect().has_x()||!x.source_rect().has_y()||!x.source_rect().has_width()||!x.source_rect().has_height()))return false;ObjectId id;if(!getId(x.resource_id(),id))return false;destination.content=ImageContent{ResourceId{id},x.intrinsic_width(),x.intrinsic_height(),x.has_source_rect()?std::optional<NormalizedRect>(NormalizedRect{x.source_rect().x(),x.source_rect().y(),x.source_rect().width(),x.source_rect().height()}):std::nullopt,static_cast<ImageContentMode>(x.content_mode()),x.width(),x.height()};break;}
      case p::ObjectContent::kVectorPath:{if(!source.content().vector_path().has_geometry())return false;VectorPathGeometry g;if(!getGeometry(source.content().vector_path().geometry(),g))return false;destination.content=VectorPathContent{std::move(g)};break;}
      case p::ObjectContent::kRichText:{RichTextContent x;if(!getRichText(source.content(),x))return false;destination.content=std::move(x);break;}
      case p::ObjectContent::kVectorStroke:{if(!source.content().vector_stroke().has_stroke())return false;StrokeRecord x;if(!getStroke(source.content().vector_stroke().stroke(),x))return false;destination.content=VectorStrokeContent{std::move(x)};break;}
      case p::ObjectContent::kDabStroke:{if(!source.content().dab_stroke().has_stroke())return false;StrokeRecord x;if(!getStroke(source.content().dab_stroke().stroke(),x))return false;destination.content=DabStrokeContent{std::move(x)};break;}
      case p::ObjectContent::kConnector: {
        const auto& value = source.content().connector();
        ConnectorContent connector;
        if (!value.has_start() || !value.has_end() || !value.has_routing() ||
            !getEndpoint(value.start(), connector.start) || !getEndpoint(value.end(), connector.end)) return false;
        connector.routing = static_cast<ConnectorRouting>(value.routing());
        if (value.has_bend() != (connector.routing == ConnectorRouting::kCurved)) return false;
        connector.bend = value.bend();
        destination.content = std::move(connector);
        break;
      }
      case p::ObjectContent::kSticky:{const auto& x=source.content().sticky();if(!x.has_width()||!x.has_height())return false;destination.content=StickyContent{x.width(),x.height()};break;}
      case p::ObjectContent::kGroup: destination.content=GroupContent{}; break;
      case p::ObjectContent::kTable: {TableContent value;if(!fromProtobufTableContent(source.content().table(),value))return false;destination.content=std::move(value);break;}
      case p::ObjectContent::kSection: { SectionContent value; if(!fromProtobufSectionContent(source.content().section(),value))return false;destination.content=std::move(value);break; }
      case p::ObjectContent::kBrushStroke: { BrushStrokeContent value; if(!getBrushStroke(source.content(),value))return false; destination.content=std::move(value); break; }
      case p::ObjectContent::kDabBrushStroke: { DabBrushStrokeContent value; if(!getDabBrushStroke(source.content(),value))return false; destination.content=std::move(value); break; }
      case p::ObjectContent::kCompactStroke: {CompactStrokeContent value;if(!getCompactStroke(source.content().compact_stroke(),value))return false;destination.content=std::move(value);break;}
      case p::ObjectContent::kFrame: {FrameContentV1 value;if(!fromProtobufFrame(source.content().frame(),value))return false;destination.content=std::move(value);break;}
      case p::ObjectContent::kComponentInstance: {ComponentInstanceContentV1 value;if(!fromProtobufInstance(source.content().component_instance(),value))return false;destination.content=std::move(value);break;}
      default:return false;
    }
    destination.erase_masks.clear();
    for(const auto& item:source.erase_masks()){EraseMaskRecord mask;if(!item.has_mask_id()||!getId(item.mask_id(),mask.id)||!item.has_geometry())return false;switch(item.geometry().geometry_case()){case p::EraseMaskGeometry::kSweptCircle:{SweptCircleMask geometry;for(const auto& segment:item.geometry().swept_circle().segments()){if(!segment.has_p0()||!segment.has_p1()||!segment.has_control1()||!segment.has_control2()||!segment.p0().has_position()||!segment.p0().has_radius()||!segment.p1().has_position()||!segment.p1().has_radius())return false;EraseCubicSegment out;if(!getVec(segment.p0().position(),out.p0.position)||!getVec(segment.p1().position(),out.p1.position)||!getVec(segment.control1(),out.control1)||!getVec(segment.control2(),out.control2))return false;out.p0.radius=segment.p0().radius();out.p1.radius=segment.p1().radius();geometry.segments.push_back(std::move(out));}mask.geometry=std::move(geometry);break;}case p::EraseMaskGeometry::kFilledPath:{if(!item.geometry().filled_path().has_path())return false;VectorPathGeometry g;if(!getGeometry(item.geometry().filled_path().path(),g))return false;mask.geometry=FilledPathMask{std::move(g)};break;}default:return false;}destination.erase_masks.push_back(std::move(mask));}
    return true;
}

bool toProtobufOperation(const Operation& source, p::Operation& destination) {
    setId(source.id.value(), destination.mutable_operation_id());
    setId(source.document_id.value(), destination.mutable_document_id());
    destination.set_schema_version(source.schema_version);
    destination.set_payload_version(source.payload_version);
    auto* payload = destination.mutable_payload();
    // Heap-owned callers need the oneof child before setting its discriminator.
    if (!payload->GetArena()) std::visit([payload](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, InsertObjectsOp>) payload->set_allocated_insert_objects(std::make_unique<p::InsertObjectsOp>().release());
        else if constexpr (std::is_same_v<T, RestoreObjectsOp>) payload->set_allocated_restore_objects(std::make_unique<p::RestoreObjectsOp>().release());
        else if constexpr (std::is_same_v<T, DeleteObjectsOp>) payload->set_allocated_delete_objects(std::make_unique<p::DeleteObjectsOp>().release());
        else if constexpr (std::is_same_v<T, SetTransformsOp>) payload->set_allocated_set_transforms(std::make_unique<p::SetTransformsOp>().release());
        else if constexpr (std::is_same_v<T, PatchPropertiesOp>) payload->set_allocated_patch_properties(std::make_unique<p::PatchPropertiesOp>().release());
    }, source.payload);
    return std::visit([&](const auto& value) -> bool {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, InsertObjectsOp> || std::is_same_v<T, RestoreObjectsOp>) {
            for (const auto& object : value.objects) {
                auto* out = [&] { if constexpr(std::is_same_v<T, InsertObjectsOp>) return appendOwned(payload->mutable_insert_objects()->mutable_objects()); else return appendOwned(payload->mutable_restore_objects()->mutable_objects()); }();
                if (!toProtobufObjectRecord(object, *out)) return false;
            }
        } else if constexpr (std::is_same_v<T, DeleteObjectsOp>) {
            for (const auto& id : value.object_ids) setId(id, appendOwned(payload->mutable_delete_objects()->mutable_object_ids()));
        } else if constexpr (std::is_same_v<T, SetPlacementsOp>) {
            for (const auto& item : value.items) {
                auto* out = appendOwned(payload->mutable_set_placements()->mutable_items()); setId(item.object_id,out->mutable_object_id());
                if(item.placement.parent_id) setId(*item.placement.parent_id,out->mutable_placement()->mutable_parent_id());
                const auto& key=item.placement.order_key.bytes(); out->mutable_placement()->mutable_order_key()->set_value(std::string(reinterpret_cast<const char*>(key.data()),key.size()));
            }
        } else if constexpr (std::is_same_v<T, SetTransformsOp>) {
            for (const auto& item : value.items) {
                auto* out = appendOwned(payload->mutable_set_transforms()->mutable_items()); setId(item.object_id,out->mutable_object_id());
                auto* t=out->mutable_transform(); t->set_a(item.transform.a);t->set_b(item.transform.b);t->set_c(item.transform.c);t->set_d(item.transform.d);t->set_tx(item.transform.tx);t->set_ty(item.transform.ty);
            }
        } else if constexpr (std::is_same_v<T, PatchPropertiesOp>) {
            for (const auto& item : value.patches) {
                auto* out=appendOwned(payload->mutable_patch_properties()->mutable_patches());setId(item.object_id,out->mutable_object_id());out->set_field_id(item.field_id);out->set_action(static_cast<p::PropertyPatchAction>(item.action));
                if(const auto* property=std::get_if<PropertyValue>(&item.value)) if(!setProperty(*property,out->mutable_value())) return false;
            }
        } else if constexpr (std::is_same_v<T, SetObjectSizeOp>) {
            for(const auto& item:value.items) {auto* out=appendOwned(payload->mutable_set_object_size()->mutable_items());setId(item.object_id,out->mutable_object_id());out->set_width(item.width);out->set_height(item.height);}
        } else if constexpr (std::is_same_v<T, SetVectorPathGeometryOp>) {
            auto* out=payload->mutable_set_vector_path_geometry();setId(value.object_id,out->mutable_object_id());setGeometry(value.geometry,out->mutable_geometry());
        } else if constexpr (std::is_same_v<T, SetImageContentOp>) {
            auto* out=payload->mutable_set_image_content();setId(value.object_id,out->mutable_object_id());
            ObjectRecord record{};record.id=value.object_id;record.kind=ObjectKind::kImage;record.kind_version=1;record.placement.order_key=OrderKey({1});record.content=value.content;
            p::ObjectRecord heapRecord;
            auto* arena=out->GetArena();
            auto& mapped=arena ? *google::protobuf::Arena::Create<p::ObjectRecord>(arena) : heapRecord;
            if(!toProtobufObjectRecord(record,mapped)) return false;
            *out->mutable_content()=mapped.content().image();
        } else if constexpr (std::is_same_v<T, AddStrokeOp>) {
            if (!toProtobufObjectRecord(value.object, *payload->mutable_add_stroke()->mutable_object())) return false;
        } else if constexpr (std::is_same_v<T, SplitStrokesOp>) {
            for(const auto& item:value.splits) {auto* out=appendOwned(payload->mutable_split_strokes()->mutable_splits());setId(item.source_stroke_id,out->mutable_source_stroke_id());for(const auto& record:item.replacements) if(!toProtobufObjectRecord(record,*appendOwned(out->mutable_replacements())))return false;}
        } else if constexpr (std::is_same_v<T, AddEraseMasksOp>) {
            for(const auto& item:value.items) {
                auto* out=appendOwned(payload->mutable_add_erase_masks()->mutable_items());setId(item.object_id,out->mutable_object_id());
                for (const auto& mask : item.masks) putEraseMask(mask, *appendOwned(out->mutable_masks()));
            }
        } else if constexpr (std::is_same_v<T, RemoveEraseMasksOp>) {
            for(const auto& item:value.items) {auto* out=appendOwned(payload->mutable_remove_erase_masks()->mutable_items());setId(item.object_id,out->mutable_object_id());for(const auto& id:item.mask_ids)setId(id,appendOwned(out->mutable_mask_ids()));}
        } else if constexpr (std::is_same_v<T, EditRichTextOp>) {
            auto* out=payload->mutable_edit_rich_text(); setId(value.object_id, out->mutable_object_id());
            toProtobufRichTextDelta(value.delta, *out->mutable_delta());
        } else if constexpr (std::is_same_v<T, EditTableOp>) {
            auto* x=payload->mutable_edit_table();setId(value.object_id,x->mutable_object_id());x->set_action(static_cast<unsigned>(value.action));
            if (!toProtobufTableContent(value.expected,*x->mutable_expected()) || !toProtobufTableContent(value.replacement,*x->mutable_replacement())) return false;
        } else if constexpr (std::is_same_v<T, EditDesignStateOpV1>) {
            if (!toProtobufDesignOperation(value, *payload->mutable_edit_design_state())) return false;
        } else if constexpr (std::is_same_v<T, SetDocumentBackgroundOp>) {
            toProtobufBackground(value.value, *payload->mutable_set_document_background()->mutable_value());
        } else if constexpr (std::is_same_v<T, SetSectionContentOp> || std::is_same_v<T, EditContainerTopologyOp>) {
            if (!toProtobufContainerOperation(source.payload, *payload)) return false;
        } else if constexpr (std::is_same_v<T, SetConnectorContentOp>) {
            auto* out=payload->mutable_set_connector_content();setId(value.object_id,out->mutable_object_id());setEndpoint(value.content.start,out->mutable_content()->mutable_start());setEndpoint(value.content.end,out->mutable_content()->mutable_end());out->mutable_content()->set_routing(static_cast<p::ConnectorRouting>(value.content.routing));
            if (value.content.routing == ConnectorRouting::kCurved) out->mutable_content()->set_bend(value.content.bend);
        } else if constexpr (std::is_same_v<T, UpdateResourceManifestOp>) {
            auto* out = payload->mutable_update_resource_manifest();
            out->set_expected_manifest_revision(value.expected_manifest_revision);
            for (const auto& entry : value.upserts) {
                if (!mapToProtobufResourceManifestEntry(entry, *appendOwned(out->mutable_upserts()))) return false;
            }
            for (const auto& id : value.removes) setId(id.value, appendOwned(out->mutable_removes()));
            for (const auto& expectation : value.expectations) {
                auto* item = appendOwned(out->mutable_expectations());
                setId(expectation.resource_id.value, item->mutable_resource_id());
                item->set_state(static_cast<std::uint32_t>(expectation.state));
                item->set_revision(expectation.revision);
            }
            for (const auto& reactivation : value.reactivations) {
                auto* item = appendOwned(out->mutable_reactivations());
                if (!mapToProtobufResourceManifestEntry(reactivation.entry, *item->mutable_entry()) ||
                    !mapToProtobufResourceManifestEntry(reactivation.expected_preimage, *item->mutable_expected_preimage())) return false;
                setId(reactivation.expected_removal_operation_id.value(), item->mutable_expected_removal_operation_id());
                item->set_expected_lineage_token(std::string(reinterpret_cast<const char*>(reactivation.expected_lineage_token.data()), reactivation.expected_lineage_token.size()));
            }
        }
        return true;
    }, source.payload);
}

bool toProtobufResourceManifestEntry(const ResourceManifestEntry& source, p::ResourceManifestEntry& destination) {
    return mapToProtobufResourceManifestEntry(source, destination);
}
bool fromProtobufResourceManifestEntry(const p::ResourceManifestEntry& source, ResourceManifestEntry& destination) {
    return mapFromProtobufResourceManifestEntry(source, destination);
}
bool toProtobufResourceManifest(const ResourceManifest& source, p::ResourceManifest& destination) {
    return mapToProtobufResourceManifest(source, destination);
}
bool fromProtobufResourceManifest(const p::ResourceManifest& source, ResourceManifest& destination) {
    return mapFromProtobufResourceManifest(source, destination);
}

bool roundTripProtobufObjectRecord(const ObjectRecord& source, ObjectRecord& destination) {
    p::ObjectRecord wire;
    return toProtobufObjectRecord(source, wire) && fromProtobufObjectRecord(wire, destination);
}

} // namespace canvas::semantic::internal
#endif
