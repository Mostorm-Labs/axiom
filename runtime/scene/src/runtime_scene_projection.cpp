#include "canvas/scene/runtime_scene_projection.hpp"
#include "world_record_projection.hpp"

#include "canvas/scene/bounds_system.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/scene/derived_geometry.hpp"
#include "canvas/scene/geometry_chunk.hpp"

#include <algorithm>
#include <sstream>
#include <type_traits>

namespace canvas::scene {
namespace {
void encodeBrush(std::ostringstream& out, const semantic::BrushDescriptor& brush) {
    out << ":brush:" << brush.brush_family_id << ':' << brush.brush_version << ':'
        << brush.color.r << ',' << brush.color.g << ',' << brush.color.b << ',' << brush.color.a
        << ':' << brush.nominal_size << ':' << brush.opacity << ':' << static_cast<unsigned>(brush.blend_mode)
        << ':' << brush.pressure.enabled << ':';
    if (brush.pressure.size_curve) { out << "sc"; for (const auto& p : brush.pressure.size_curve->points) out << ',' << p.x << ',' << p.y; }
    out << ':';
    if (brush.pressure.opacity_curve) { out << "oc"; for (const auto& p : brush.pressure.opacity_curve->points) out << ',' << p.x << ',' << p.y; }
    out << ':' << brush.tilt.enabled << ':'
        << brush.tilt.size_influence << ':' << brush.tilt.angle_influence << ':'
        << brush.smoothing.amount << ':' << brush.spacing.normalized_spacing;
    if (brush.texture_resource_id) { out << ":tex:"; for (const auto byte : brush.texture_resource_id->value.bytes) out << static_cast<unsigned>(byte) << ','; }
}
std::string geometryText(const semantic::ObjectRecord& r) {
    std::ostringstream out;
    out.precision(17);
    const auto encodeId = [&out](const semantic::ObjectId& id) {
        for (const auto byte : id.bytes) out << static_cast<unsigned>(byte) << ',';
    };
    const auto encodeColor = [&out](const semantic::ColorValue& color) {
        out << color.r << ',' << color.g << ',' << color.b << ',' << color.a;
    };
    const auto encodeLabel = [&](const semantic::RichTextContent& label) {
        out << ":label:";
        if (label.layout) out << "layout:" << label.layout->wrap_width;
        else out << "layout:none";
        out << ":paragraphs:" << label.document.paragraphs.size();
        for (const auto& paragraph : label.document.paragraphs) {
            out << ":paragraph:";
            encodeId(paragraph.id);
            out << ':' << static_cast<unsigned>(paragraph.style.alignment)
                << ':' << paragraph.style.line_height
                << ':' << paragraph.style.spacing_before
                << ':' << paragraph.style.spacing_after
                << ':' << paragraph.style.bulleted
                << ":runs:" << paragraph.runs.size();
            for (const auto& run : paragraph.runs) {
                out << ":run:" << run.text << ':';
                if (run.style.font_resource_id) {
                    out << "font:";
                    encodeId(run.style.font_resource_id->value);
                } else {
                    out << "font:none";
                }
                out << ':' << run.style.font_size
                    << ':' << run.style.weight
                    << ':' << run.style.italic
                    << ':' << run.style.underline
                    << ':' << run.style.strikethrough << ":color:";
                encodeColor(run.style.color);
            }
        }
    };
    out << static_cast<unsigned>(r.kind) << ':' << r.transform.a << ',' << r.transform.b << ','
        << r.transform.c << ',' << r.transform.d << ',' << r.transform.tx << ',' << r.transform.ty;
    std::visit([&](const auto& c) {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, semantic::ShapeContent>) {
            out << ":shape:" << c.shape_kind << ':' << c.width << ':' << c.height;
            if (c.label) encodeLabel(*c.label);
        } else if constexpr (std::is_same_v<T, semantic::ImageContent>) {
            out << ":image:";
            for (const auto byte : c.resource_id.value.bytes) out << static_cast<unsigned>(byte) << ',';
            out << ':' << c.intrinsic_width << ':' << c.intrinsic_height << ':'
                << static_cast<unsigned>(c.content_mode) << ':' << c.width << ':' << c.height;
            if (c.source_rect) {
                out << ":source:" << c.source_rect->x << ',' << c.source_rect->y << ','
                    << c.source_rect->width << ',' << c.source_rect->height;
            } else {
                out << ":source:full";
            }
        } else if constexpr (std::is_same_v<T, semantic::VectorPathContent>) {
            out << ":path:" << static_cast<unsigned>(c.geometry.fill_rule) << ':' << c.geometry.commands.size();
            for (const auto& command : c.geometry.commands) {
                std::visit([&](const auto& value) {
                    using C = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<C, semantic::MoveTo>) out << ":M:" << value.point.x << ',' << value.point.y;
                    else if constexpr (std::is_same_v<C, semantic::LineTo>) out << ":L:" << value.end.x << ',' << value.end.y;
                    else if constexpr (std::is_same_v<C, semantic::QuadTo>) out << ":Q:" << value.control.x << ',' << value.control.y << ',' << value.end.x << ',' << value.end.y;
                    else if constexpr (std::is_same_v<C, semantic::CubicTo>) out << ":C:" << value.control1.x << ',' << value.control1.y << ',' << value.control2.x << ',' << value.control2.y << ',' << value.end.x << ',' << value.end.y;
                    else out << ":Z";
                }, command);
            }
        } else if constexpr (std::is_same_v<T, semantic::RichTextContent>) {
            out << ":text:" << c.document.paragraphs.size();
            for (const auto& paragraph : c.document.paragraphs) for (const auto& run : paragraph.runs) out << ':' << run.text;
        } else if constexpr (std::is_same_v<T, semantic::VectorStrokeContent>) {
            out << ":vstroke:" << c.stroke.deterministic_seed; encodeBrush(out, c.stroke.brush);
            if (const auto* data = std::get_if<semantic::VectorStrokeData>(&c.stroke.data)) for (const auto& sample : data->samples) out << ':' << sample.position.x << ',' << sample.position.y << ',' << sample.pressure << ',' << sample.tilt.x << ',' << sample.tilt.y;
        } else if constexpr (std::is_same_v<T, semantic::DabStrokeContent>) {
            out << ":dstroke:" << c.stroke.deterministic_seed; encodeBrush(out, c.stroke.brush);
            if (const auto* data = std::get_if<semantic::DabStrokeData>(&c.stroke.data)) for (const auto& dab : data->dabs) out << ':' << dab.center.x << ',' << dab.center.y << ',' << dab.size << ',' << dab.rotation << ',' << dab.opacity;
        } else if constexpr (std::is_same_v<T, semantic::BrushStrokeContent>) {
            out << ":brush-v2:" << c.stroke.snapshot.snapshot_version << ':'
                << c.stroke.snapshot.package_revision << ':' << c.stroke.snapshot.seed
                << ':' << c.stroke.confirmed_samples.size() << ':'
                << c.stroke.vector_output.outline.size();
            for (const auto& point : c.stroke.vector_output.outline) {
                out << ':' << point.x << ',' << point.y;
            }
        } else if constexpr (std::is_same_v<T, semantic::DabBrushStrokeContent>) {
            out << ":dab-brush-v2:" << c.stroke.snapshot.package_revision << ':'
                << c.stroke.snapshot.seed << ':' << c.stroke.dab_digest;
            for (const auto& dab : c.stroke.dab_output.dabs) {
                out << ':' << dab.center.x << ',' << dab.center.y << ',' << dab.size
                    << ',' << dab.rotation << ',' << dab.opacity;
            }
        } else if constexpr (std::is_same_v<T, semantic::ConnectorContent>) {
            out << ":connector:" << static_cast<unsigned>(c.routing);
            for (const auto* endpoint : {&c.start, &c.end}) std::visit([&](const auto& value) {
                using E = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<E, semantic::FreePointEndpoint>) {
                    out << ":free:" << value.point.x << ',' << value.point.y;
                } else {
                    out << ":attached:";
                    for (const auto byte : value.target_object_id.bytes) out << static_cast<unsigned>(byte) << ',';
                    std::visit([&](const auto& anchor) {
                        using A = std::decay_t<decltype(anchor)>;
                        if constexpr (std::is_same_v<A, semantic::AutoPerimeterAnchor>) {
                            out << ":auto:";
                            if (anchor.hint) out << anchor.hint->x << ',' << anchor.hint->y;
                        } else {
                            out << ":port:" << anchor.port_id;
                        }
                    }, value.anchor);
                }
            }, endpoint->value);
        } else if constexpr (std::is_same_v<T, semantic::StickyContent>) {
            out << ":sticky:" << c.width << ':' << c.height;
        } else if constexpr (std::is_same_v<T, semantic::SectionContent>) {
            out << ":section:" << c.boundary.x << ":" << c.boundary.y << ":" << c.boundary.width << ":" << c.boundary.height << ":" << c.title << ":" << c.padding << ":" << c.header_height;
        } else {
            out << ":group";
        }
    }, r.content);
    return out.str();
}
std::vector<semantic::ObjectId> dependencies(const semantic::ObjectRecord& r) {
    std::vector<semantic::ObjectId> result;
    if (r.placement.parent_id) result.push_back(*r.placement.parent_id);
    if (const auto* image = std::get_if<semantic::ImageContent>(&r.content)) {
        if (!image->resource_id.value.isZero()) result.push_back(image->resource_id.value);
    }
    if (const auto* stroke = std::get_if<semantic::VectorStrokeContent>(&r.content)) {
        if (stroke->stroke.brush.texture_resource_id) result.push_back(stroke->stroke.brush.texture_resource_id->value);
    }
    if (const auto* stroke = std::get_if<semantic::DabStrokeContent>(&r.content)) {
        if (stroke->stroke.brush.texture_resource_id) result.push_back(stroke->stroke.brush.texture_resource_id->value);
    }
    if (const auto* stroke = std::get_if<semantic::BrushStrokeContent>(&r.content)) {
        for (const auto& resource : stroke->stroke.snapshot.resources) {
            if (!resource.resource_id.isZero()) result.push_back(resource.resource_id);
        }
    }
    if (const auto* stroke = std::get_if<semantic::DabBrushStrokeContent>(&r.content)) {
        for (const auto& resource : stroke->stroke.snapshot.resources) {
            if (!resource.resource_id.isZero()) result.push_back(resource.resource_id);
        }
    }
    if (const auto* text = std::get_if<semantic::RichTextContent>(&r.content)) {
        for (const auto& paragraph : text->document.paragraphs) for (const auto& run : paragraph.runs)
            if (run.style.font_resource_id) result.push_back(run.style.font_resource_id->value);
    }
    if (const auto* shape = std::get_if<semantic::ShapeContent>(&r.content); shape && shape->label) {
        for (const auto& paragraph : shape->label->document.paragraphs)
            for (const auto& run : paragraph.runs)
                if (run.style.font_resource_id) result.push_back(run.style.font_resource_id->value);
    }
    if (const auto* connector = std::get_if<semantic::ConnectorContent>(&r.content)) {
        for (const auto* endpoint : {&connector->start, &connector->end}) {
            if (const auto* attached = std::get_if<semantic::AttachedEndpoint>(&endpoint->value)) {
                result.push_back(attached->target_object_id);
            }
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}
}

const InspectionRecord* RuntimeSceneProjection::find(semantic::ObjectId id) const noexcept {
    const auto it = std::find_if(records.begin(), records.end(), [id](const auto& r) { return r.objectId == id; });
    return it == records.end() ? nullptr : &*it;
}

InspectionRecord projectWorldRecord(const semantic::ObjectRecord& record,
                                    const std::vector<semantic::ObjectRecord>& source,
                                    text::RichTextLayoutService* textService, ConnectorRouteBatch& routes) {
    const semantic::RichTextContent* label = nullptr;
    if (const auto* shape = std::get_if<semantic::ShapeContent>(&record.content);
        shape != nullptr && shape->label.has_value()) label = &*shape->label;
    semantic::Transform2D projectedTransform = record.transform;
    const auto layout = textService && record.kind == semantic::ObjectKind::kTable
        ? textService->resolveTable(record.id,std::get<semantic::TableContent>(record.content))
        : textService && record.kind == semantic::ObjectKind::kRichText
        ? [&]() {
            const auto& content = std::get<semantic::RichTextContent>(record.content);
            if (record.placement.parent_id) {
                const auto parent = std::find_if(source.begin(), source.end(), [&](const auto& candidate) {
                    return candidate.id == *record.placement.parent_id;
                });
                if (parent != source.end()) {
                    if (const auto* sticky = std::get_if<semantic::StickyContent>(&parent->content))
                        return textService->resolveStickyLabel(record.id, content, *sticky,
                                                                false, projectedTransform);
                }
            }
            return textService->resolve(record.id, content);
          }()
        : textService && record.kind == semantic::ObjectKind::kSection
            ? textService->resolveSectionTitle(record.id,std::get<semantic::SectionContent>(record.content))
        : textService && std::get_if<semantic::ShapeContent>(&record.content)
            ? textService->resolveShape(record.id, std::get<semantic::ShapeContent>(record.content), record.transform)
            : textService && label != nullptr ? textService->resolve(record.id, *label) : nullptr;
    auto projectedRecord = record;
    projectedRecord.transform = projectedTransform;
    auto derivedGeometry = deriveGeometry(projectedRecord);
    if (record.kind == semantic::ObjectKind::kConnector &&
        std::holds_alternative<semantic::ConnectorContent>(record.content))
        derivedGeometry = connectorDisplayRoute(record, routes.geometry(record));
    const auto bounds = computeBounds(projectedRecord, layout.get(),
        std::get_if<ConnectorGeometry>(&derivedGeometry));
    InspectionRecord projected{record.id, record.kind, record.kind_version,
        record.placement, projectedTransform, record.properties, record.content, record.erase_masks,
        std::move(derivedGeometry),
        bounds.geometry, bounds.visual, bounds.world, layout ? layout->digest : geometryText(record), dependencies(record), buildGeometryChunks(record.content), layout};
    if(record.kind==semantic::ObjectKind::kSection&&layout)
        for(const auto& font:layout->fonts)projected.directDependencies.push_back(font.resourceId.value);
    return projected;
}

foundation::Result<RuntimeSceneProjection> projectSemanticScene(const semantic::SemanticReadView& view, text::RichTextLayoutService* textService, bool deferRoutes) {
    RuntimeSceneProjection out;
    out.generation = view.generation();
    std::vector<semantic::ObjectRecord> source;
    {
        const auto records = view.allObjects();
        // Hierarchy projection checks for unverified Frame records while it
        // builds its normal index, before any text cache mutation. Limit the
        // source copy's lifetime to that projection.
        source = projectWorldObjects(records);
        if (source.size() != records.size()) return foundation::Result<RuntimeSceneProjection>::failure(
            {foundation::ErrorCode::kParticipantRejected, "Frame layout projection is not verified"});
    }
    ConnectorRouteBatch routes(source, deferRoutes);
    out.records.reserve(source.size());
    for (const auto& record : source) {
        if (record.id.isZero() || !semantic::isKnownObjectKind(record.kind)) {
            return foundation::Result<RuntimeSceneProjection>::failure({foundation::ErrorCode::kInvalidRecord, "invalid semantic object"});
        }
        out.records.push_back(projectWorldRecord(record, source, textService, routes));
    }
    projectGroupBounds(out.records);
    return foundation::Result<RuntimeSceneProjection>::success(std::move(out));
}
} // namespace canvas::scene
