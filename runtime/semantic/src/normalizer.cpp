#include "canvas/semantic/normalizer.hpp"

#include "object_record_semantics_internal.hpp"
#include "container_operation_internal.hpp"
#include "design_state_normalization.hpp"
#include "design_value_validation.hpp"

#include "canvas/semantic/canonical_numeric.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace canvas::semantic {
std::optional<PropertyValue> propertyDefaultValue(ObjectKind kind, std::uint32_t fieldId) noexcept {
    if (kind == ObjectKind::kSticky && fieldId == 0x100U)
        return PropertyValue{FillStyleValue{SolidFill{{1,1,.5F,1}}}};
    if (kind == ObjectKind::kSection && fieldId == 0x101U)
        return PropertyValue{StrokeStyleValue{SolidStroke{{.4F,.45F,.5F,.65F},1,StrokeCap::kButt,MiterJoin{4},SolidDash{}}}};
    return propertyDefaultValue(fieldId);
}
std::optional<PropertyValue> propertyDefaultValue(std::uint32_t fieldId) noexcept {
    switch (fieldId) {
        case 0x00000001U: return PropertyValue{true};
        case 0x00000002U: return PropertyValue{false};
        case 0x00000003U: return PropertyValue{1.0F};
        case 0x00000004U: return PropertyValue{BlendModeValue::kNormal};
        case 0x103U: return PropertyValue{CornerStyleV1{}};
        case 0x00000100U: return PropertyValue{FillStyleValue{NoFill{}}};
        case 0x00000101U: return PropertyValue{StrokeStyleValue{NoStroke{}}};
        case 0x00000200U:
        case 0x00000201U: return PropertyValue{ConnectorDecorationValue::kNone};
        default: return std::nullopt;
    }
}

namespace {

bool normalizeDouble(double& value) noexcept {
    return normalizeFinite(value, value);
}

bool normalizeFloat(float& value) noexcept {
    if (!std::isfinite(value)) return false;
    if (value == 0.0F) value = 0.0F;
    return true;
}

bool normalizeVec(Vec2& value) noexcept {
    return normalizeDouble(value.x) && normalizeDouble(value.y);
}

bool normalizeSourceRect(std::optional<NormalizedRect>& source_rect) noexcept {
    if (!source_rect.has_value()) return true;
    auto& value = *source_rect;
    if (!normalizeDouble(value.x) || !normalizeDouble(value.y) ||
        !normalizeDouble(value.width) || !normalizeDouble(value.height)) {
        return false;
    }
    if (value.x == 0.0 && value.y == 0.0 && value.width == 1.0 && value.height == 1.0) {
        source_rect.reset();
    }
    return true;
}

bool normalizeColor(ColorValue& value) noexcept {
    return normalizeFloat(value.r) && normalizeFloat(value.g) &&
           normalizeFloat(value.b) && normalizeFloat(value.a);
}

bool normalizePropertyValue(PropertyValue& value) {
    return std::visit(
        [](auto& item) -> bool {
            using Item = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<Item, bool> ||
                          std::is_same_v<Item, BlendModeValue> ||
                          std::is_same_v<Item, ConnectorDecorationValue> ||
                          std::is_same_v<Item, NoFill> ||
                          std::is_same_v<Item, NoStroke> ||
                          std::is_same_v<Item, RoundJoin> ||
                          std::is_same_v<Item, BevelJoin> ||
                          std::is_same_v<Item, SolidDash>) {
                return true;
            } else if constexpr (std::is_same_v<Item, float>) {
                return normalizeFloat(item);
            } else if constexpr (std::is_same_v<Item, ColorValue>) {
                return normalizeColor(item);
            } else if constexpr (std::is_same_v<Item, FillStyleValue>) {
                return std::visit(
                    [](auto& fill) -> bool {
                        using Fill = std::decay_t<decltype(fill)>;
                        if constexpr (std::is_same_v<Fill, NoFill>) return true;
                        else if constexpr (std::is_same_v<Fill, PatternFillV1>)
                            return normalizeColor(fill.color) && normalizeDouble(fill.angle) && normalizeDouble(fill.gap) && normalizeDouble(fill.width);
                        else return normalizeColor(fill.color);
                    },
                    item);
            } else if constexpr (std::is_same_v<Item, CornerStyleV1>) {
                return item.version==1 && normalizeDouble(item.radius) && item.radius>=0 && item.radius<=16384;
            } else if constexpr (std::is_same_v<Item, SketchStyleV1>) {
                return normalizeDouble(item.roughness);
            } else if constexpr (std::is_same_v<Item, StrokeStyleValue>) {
                return std::visit(
                    [](auto& stroke) -> bool {
                        using Stroke = std::decay_t<decltype(stroke)>;
                        if constexpr (std::is_same_v<Stroke, NoStroke>) return true;
                        else {
                            if (!normalizeColor(stroke.color) || !normalizeDouble(stroke.width)) return false;
                            if (auto* miter = std::get_if<MiterJoin>(&stroke.join)) {
                                if (!normalizeDouble(miter->limit)) return false;
                            }
                            if (auto* pattern = std::get_if<DashPattern>(&stroke.dash)) {
                                if (!normalizeDouble(pattern->offset)) return false;
                                for (auto& segment : pattern->segments) {
                                    if (!normalizeDouble(segment)) return false;
                                }
                            }
                            return true;
                        }
                    },
                    item);
            }
        },
        value);
}

template <typename Vector, typename Compare>
bool sortUnique(Vector& values, Compare compare) {
    if (values.empty()) return false;
    std::sort(values.begin(), values.end(), compare);
    for (std::size_t index = 1; index < values.size(); ++index) {
        if (!compare(values[index - 1U], values[index]) &&
            !compare(values[index], values[index - 1U])) {
            return false;
        }
    }
    return true;
}

bool objectIdLess(const ObjectId& left, const ObjectId& right) noexcept {
    return left < right;
}

bool validObjectId(const ObjectId& value) noexcept { return !value.isZero(); }

template <typename Range, typename Extractor>
bool allIdsValid(const Range& values, Extractor extractor) {
    return std::all_of(values.begin(), values.end(), [&](const auto& value) {
        return validObjectId(extractor(value));
    });
}

bool normalizePath(VectorPathGeometry& path);

bool normalizeEraseGeometry(EraseMaskGeometry& geometry) {
    return std::visit(
        [](auto& value) -> bool {
            using Item = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Item, SweptCircleMask>) {
                for (auto& segment : value.segments) {
                    if (!normalizeVec(segment.p0.position) || !normalizeDouble(segment.p0.radius) ||
                        !normalizeVec(segment.p1.position) || !normalizeDouble(segment.p1.radius) ||
                        !normalizeVec(segment.control1) || !normalizeVec(segment.control2)) {
                        return false;
                    }
                }
                return true;
            } else {
                return normalizePath(value.path);
            }
        },
        geometry);
}

bool normalizeEraseMasks(std::vector<EraseMaskRecord>& masks) {
    if (!allIdsValid(masks, [](const auto& mask) { return mask.id; })) return false;
    if (!masks.empty()) {
        if (!sortUnique(masks, [](const auto& left, const auto& right) { return objectIdLess(left.id, right.id); })) {
            return false;
        }
    }
    for (auto& mask : masks) {
        if (!normalizeEraseGeometry(mask.geometry)) return false;
    }
    return true;
}

bool normalizePathCommand(PathCommand& command) {
    return std::visit(
        [](auto& value) -> bool {
            using Item = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Item, ClosePath>) {
                return true;
            } else if constexpr (std::is_same_v<Item, MoveTo>) {
                return normalizeVec(value.point);
            } else if constexpr (std::is_same_v<Item, LineTo>) {
                return normalizeVec(value.end);
            } else if constexpr (std::is_same_v<Item, QuadTo>) {
                return normalizeVec(value.control) && normalizeVec(value.end);
            } else {
                return normalizeVec(value.control1) && normalizeVec(value.control2) && normalizeVec(value.end);
            }
        },
        command);
}

bool normalizePath(VectorPathGeometry& path) {
    for (auto& command : path.commands) {
        if (!normalizePathCommand(command)) return false;
    }
    return true;
}

bool normalizeTextStyle(TextStyle& style) {
    if (!normalizeDouble(style.font_size)) return false;
    if (style.font_resource_id.has_value() && !validObjectId(style.font_resource_id->value)) return false;
    return normalizeColor(style.color);
}

bool normalizeParagraphStyle(ParagraphStyle& style) {
    if (!normalizeDouble(style.line_height) || !normalizeDouble(style.spacing_before) ||
        !normalizeDouble(style.spacing_after)) return false;
    return true;
}

bool normalizeRichTextDocument(RichTextDocument& document) {
    for (auto& paragraph : document.paragraphs) {
        if (!normalizeParagraphStyle(paragraph.style)) return false;
        for (auto& run : paragraph.runs) {
            if (!normalizeTextStyle(run.style)) return false;
        }
    }
    return true;
}

bool normalizeRichTextContent(RichTextContent& content) {
    return normalizeRichTextDocument(content.document) &&
           (!content.layout || normalizeDouble(content.layout->wrap_width));
}

bool normalizeRichTextDelta(RichTextDelta& delta) {
    for (auto& step : delta.steps) {
        const bool valid = std::visit(
            [](auto& value) -> bool {
                using Item = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Item, InsertTextStep>) {
                    return normalizeTextStyle(value.style);
                } else if constexpr (std::is_same_v<Item, DeleteTextStep> ||
                                     std::is_same_v<Item, SplitParagraphStep> ||
                                     std::is_same_v<Item, MergeParagraphStep>) {
                    return true;
                } else if constexpr (std::is_same_v<Item, SetInlineStyleStep>) {
                    return normalizeTextStyle(value.style);
                } else if constexpr (std::is_same_v<Item, SetParagraphStyleStep>) {
                    return normalizeParagraphStyle(value.style);
                } else if constexpr (std::is_same_v<Item, SetRichTextLayoutStep>) {
                    return !value.layout || normalizeDouble(value.layout->wrap_width);
                } else {
                    return normalizeRichTextDocument(value.state.content.document) &&
                        (!value.state.content.layout || normalizeDouble(value.state.content.layout->wrap_width));
                }
            },
            step);
        if (!valid) return false;
    }
    return true;
}

bool normalizeStroke(StrokeRecord& stroke) {
    auto& brush = stroke.brush;
    if (!normalizeColor(brush.color) || !normalizeDouble(brush.nominal_size) ||
        !normalizeFloat(brush.opacity) || !normalizeFloat(brush.tilt.size_influence) ||
        !normalizeFloat(brush.tilt.angle_influence) || !normalizeFloat(brush.smoothing.amount) ||
        !normalizeFloat(brush.spacing.normalized_spacing)) return false;
    if (brush.pressure.size_curve.has_value()) {
        for (auto& point : brush.pressure.size_curve->points) {
            if (!normalizeFloat(point.x) || !normalizeFloat(point.y)) return false;
        }
    }
    if (brush.pressure.opacity_curve.has_value()) {
        for (auto& point : brush.pressure.opacity_curve->points) {
            if (!normalizeFloat(point.x) || !normalizeFloat(point.y)) return false;
        }
    }
    return std::visit(
        [](auto& data) -> bool {
            using Item = std::decay_t<decltype(data)>;
            if constexpr (std::is_same_v<Item, VectorStrokeData>) {
                for (auto& sample : data.samples) {
                    if (!normalizeVec(sample.position) || !normalizeFloat(sample.pressure) ||
                        !normalizeVec(sample.tilt)) return false;
                }
            } else {
                for (auto& dab : data.dabs) {
                    if (!normalizeVec(dab.center) || !normalizeDouble(dab.size) ||
                        !normalizeFloat(dab.rotation) || !normalizeFloat(dab.opacity)) return false;
                }
            }
            return true;
        },
        stroke.data);
}

bool normalizeConnector(ConnectorContent& content) {
    const auto normalizeEndpoint = [](ConnectorEndpoint& endpoint) {
        return std::visit(
            [](auto& item) -> bool {
                using Endpoint = std::decay_t<decltype(item)>;
                if constexpr (std::is_same_v<Endpoint, FreePointEndpoint>) {
                    return normalizeVec(item.point);
                } else {
                    return std::visit(
                        [](auto& anchor) -> bool {
                            using Anchor = std::decay_t<decltype(anchor)>;
                            if constexpr (std::is_same_v<Anchor, AutoPerimeterAnchor>) {
                                return !anchor.hint.has_value() || normalizeVec(*anchor.hint);
                            } else {
                                return true;
                            }
                        },
                        item.anchor);
                }
            },
            endpoint.value);
    };
    return normalizeDouble(content.bend) && normalizeEndpoint(content.start) && normalizeEndpoint(content.end);
}

bool normalizeSection(SectionContent& value) {
    return normalizeDouble(value.boundary.x) && normalizeDouble(value.boundary.y) &&
           normalizeDouble(value.boundary.width) && normalizeDouble(value.boundary.height) &&
           normalizeDouble(value.padding) && normalizeDouble(value.header_height);
}

bool normalizeDesignValue(DesignValue& value) {
    return std::visit([](auto& item) -> bool {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Item, ColorValue>) return normalizeColor(item);
        else if constexpr (std::is_same_v<Item, double>) return normalizeDouble(item);
        else if constexpr (std::is_same_v<Item, TextStyle>) return normalizeTextStyle(item);
        else return false;
    }, value);
}

bool sourcePathLess(const SourcePath& a, const SourcePath& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](const auto& left, const auto& right) {
        return left.definition_id == right.definition_id ? left.source_object_id < right.source_object_id
                                                          : left.definition_id < right.definition_id;
    });
}

bool normalizeFrame(FrameContentV1& frame) {
    if (frame.children.size() > 4096) return false;
    const auto dimension = [](DesignDimension& value) {
        return !value.fixed_value || normalizeDouble(*value.fixed_value);
    };
    if (!dimension(frame.width) || !dimension(frame.height) || !normalizeDouble(frame.padding_left) ||
        !normalizeDouble(frame.padding_top) || !normalizeDouble(frame.padding_right) ||
        !normalizeDouble(frame.padding_bottom) || !normalizeDouble(frame.gap)) return false;
    if (!frame.children.empty() && !sortUnique(frame.children, [](const auto& a, const auto& b) { return a.object_id < b.object_id; })) return false;
    for (auto& child : frame.children)
        if ((child.width && !dimension(*child.width)) || (child.height && !dimension(*child.height))) return false;
    return internal::validFrameContentV1(frame);
}

bool normalizeInstance(ComponentInstanceContentV1& instance) {
    if (instance.mappings.size() > 65535 || instance.overrides.size() > 65535) return false;
    for (const auto& item : instance.mappings) if (!internal::validSourcePath(item.source)) return false;
    for (const auto& item : instance.overrides) {
        if (item.masked_child && !internal::validSourcePath(*item.masked_child)) return false;
        if (item.target && item.target->instance_source && !internal::validSourcePath(*item.target->instance_source)) return false;
    }
    if (!instance.mappings.empty() && !sortUnique(instance.mappings, [](const auto& a, const auto& b) {
            return sourcePathLess(a.source, b.source);
        })) return false;
    if (!instance.overrides.empty() && !sortUnique(instance.overrides, [](const auto& a, const auto& b) {
            return a.override_id < b.override_id;
        })) return false;
    for (auto& item : instance.overrides) {
        if (auto* property = std::get_if<PropertyValue>(&item.value)) {
            if (!normalizePropertyValue(*property)) return false;
        } else if (auto* design = std::get_if<DesignValue>(&item.value)) {
            if (!normalizeDesignValue(*design)) return false;
        }
    }
    return internal::validInstanceContentV1(instance);
}

bool normalizeContent(ObjectContent& content) {
    return std::visit(
        [](auto& value) -> bool {
            using Item = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Item, ShapeContent>) {
                return normalizeDouble(value.width) && normalizeDouble(value.height) &&
                       (!value.label || normalizeRichTextContent(*value.label));
            } else if constexpr (std::is_same_v<Item, ImageContent>) {
                if (!validObjectId(value.resource_id.value)) return false;
                if (!normalizeDouble(value.intrinsic_width) || !normalizeDouble(value.intrinsic_height) ||
                    !normalizeDouble(value.width) || !normalizeDouble(value.height)) return false;
                return normalizeSourceRect(value.source_rect);
            } else if constexpr (std::is_same_v<Item, VectorPathContent>) {
                return normalizePath(value.geometry);
            } else if constexpr (std::is_same_v<Item, RichTextContent>) {
                return normalizeRichTextContent(value);
            } else if constexpr (std::is_same_v<Item, VectorStrokeContent>) {
                return normalizeStroke(value.stroke);
            } else if constexpr (std::is_same_v<Item, DabStrokeContent>) {
                return normalizeStroke(value.stroke);
            } else if constexpr (std::is_same_v<Item, CompactStrokeContent>) {
                if(!validCompactStroke(value.stroke))return false;
                for(auto& knot:value.stroke.knots)if(!normalizeDouble(knot.x)||!normalizeDouble(knot.y))return false;
                return true;
            } else if constexpr (std::is_same_v<Item, BrushStrokeContent>) {
                auto& snapshot = value.stroke.snapshot;
                if (!normalizeDouble(snapshot.vector.size) || !normalizeDouble(snapshot.vector.thinning) ||
                    !normalizeDouble(snapshot.vector.smoothing) || !normalizeDouble(snapshot.vector.streamline) ||
                    !normalizeDouble(snapshot.vector.start_taper) || !normalizeDouble(snapshot.vector.end_taper) ||
                    !normalizeDouble(snapshot.paint.red) || !normalizeDouble(snapshot.paint.green) ||
                    !normalizeDouble(snapshot.paint.blue) || !normalizeDouble(snapshot.paint.alpha) ||
                    !normalizeDouble(snapshot.paint.opacity)) return false;
                for (auto& sample : value.stroke.confirmed_samples) {
                    if (!normalizeVec(sample.position)) return false;
                    if (sample.pressure.has_value() && !normalizeDouble(*sample.pressure)) return false;
                }
                for (auto& point : value.stroke.vector_output.outline) if (!normalizeVec(point)) return false;
                return true;
            } else if constexpr (std::is_same_v<Item, DabBrushStrokeContent>) {
                auto& snapshot = value.stroke.snapshot;
                if (!normalizeDouble(snapshot.vector.size) || !normalizeDouble(snapshot.vector.thinning) ||
                    !normalizeDouble(snapshot.vector.smoothing) || !normalizeDouble(snapshot.vector.streamline) ||
                    !normalizeDouble(snapshot.paint.red) || !normalizeDouble(snapshot.paint.green) ||
                    !normalizeDouble(snapshot.paint.blue) || !normalizeDouble(snapshot.paint.alpha) ||
                    !normalizeDouble(snapshot.paint.opacity)) return false;
                for (auto& sample : value.stroke.confirmed_samples) {
                    if (!normalizeVec(sample.position)) return false;
                    if (sample.pressure && !normalizeDouble(*sample.pressure)) return false;
                }
                for (auto& dab : value.stroke.dab_output.dabs) {
                    if (!normalizeVec(dab.center) || !normalizeDouble(dab.size) ||
                        !normalizeFloat(dab.rotation) || !normalizeFloat(dab.opacity)) return false;
                }
                return true;
            } else if constexpr (std::is_same_v<Item, ConnectorContent>) {
                return normalizeConnector(value);
            } else if constexpr (std::is_same_v<Item, TableContent>) {
                for(auto& axis:value.rows) if(!normalizeDouble(axis.size))return false;
                for(auto& axis:value.columns) if(!normalizeDouble(axis.size))return false;
                for(auto& cell:value.cells) if(!normalizeRichTextContent(cell.text)||!normalizeColor(cell.fill))return false;
                return normalizeColor(value.grid.color)&&normalizeDouble(value.grid.width);
            } else if constexpr (std::is_same_v<Item, SectionContent>) {
                return normalizeSection(value);
            } else if constexpr (std::is_same_v<Item, StickyContent>) {
                return normalizeDouble(value.width) && normalizeDouble(value.height);
            } else if constexpr (std::is_same_v<Item, FrameContentV1>) {
                return normalizeFrame(value);
            } else if constexpr (std::is_same_v<Item, ComponentInstanceContentV1>) {
                return normalizeInstance(value);
            } else {
                return true;
            }
        },
        content);
}

bool normalizeObject(ObjectRecord& object) {
    for(const auto& p:object.properties.entries)if(p.field_id==0x103U) {
        const auto* shape=std::get_if<ShapeContent>(&object.content);
        if(object.kind!=ObjectKind::kConnector && !(object.kind==ObjectKind::kShape&&shape&&(shape->shape_kind==1||shape->shape_kind==3)))return false;
    }
    if(object.kind==ObjectKind::kTable)for(const auto& entry:object.properties.entries)if(!((entry.field_id>=1U&&entry.field_id<=4U)||entry.field_id==0x102U))return false;
    if (object.kind == ObjectKind::kSection) {
        // Reject forbidden Section properties before explicit defaults disappear.
        for (const auto& entry : object.properties.entries) {
            if(entry.field_id==0x101U && std::none_of(object.properties.entries.begin(),object.properties.entries.end(),[](const auto& e){return e.field_id==0x102U&&std::holds_alternative<SketchStyleV1>(e.value);}))return false;
            if (entry.field_id != 0x3U && entry.field_id != 0x100U && entry.field_id != 0x101U && entry.field_id != 0x102U) return false;
        }
    }
    if (!validObjectId(object.id)) return false;
    if (!normalizeDouble(object.transform.a) || !normalizeDouble(object.transform.b) ||
        !normalizeDouble(object.transform.c) || !normalizeDouble(object.transform.d) ||
        !normalizeDouble(object.transform.tx) || !normalizeDouble(object.transform.ty)) return false;
    if (object.placement.parent_id.has_value() && object.placement.parent_id->isZero()) return false;
    if (!object.properties.entries.empty() &&
        !sortUnique(object.properties.entries, [](const auto& left, const auto& right) {
            return left.field_id < right.field_id;
        })) return false;
    for (auto& entry : object.properties.entries) {
        if (entry.field_id == 0U || !normalizePropertyValue(entry.value)) return false;
    }
    object.properties.entries.erase(
        std::remove_if(object.properties.entries.begin(), object.properties.entries.end(),
                       [&](const auto& entry) { const auto d = propertyDefaultValue(object.kind,entry.field_id); return d && *d == entry.value; }), object.properties.entries.end());
    if (!normalizeContent(object.content) || !normalizeEraseMasks(object.erase_masks)) return false;
    return true;
}

bool normalizeOperationPayload(OperationPayload& payload) {
    return std::visit(
        [](auto& value) -> bool {
            using Item = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Item, InsertObjectsOp> || std::is_same_v<Item, RestoreObjectsOp>) {
                if (!allIdsValid(value.objects, [](const auto& object) { return object.id; })) return false;
                if (!sortUnique(value.objects, [](const auto& left, const auto& right) { return objectIdLess(left.id, right.id); })) return false;
                for (auto& object : value.objects) if (!internal::normalizeObjectRecord(object)) return false;
                return true;
            } else if constexpr (std::is_same_v<Item, DeleteObjectsOp>) {
                if (!allIdsValid(value.object_ids, [](const auto& object_id) { return object_id; })) return false;
                return sortUnique(value.object_ids, objectIdLess);
            } else if constexpr (std::is_same_v<Item, SetPlacementsOp>) {
                if (!allIdsValid(value.items, [](const auto& item) { return item.object_id; })) return false;
                if (!sortUnique(value.items, [](const auto& left, const auto& right) { return objectIdLess(left.object_id, right.object_id); })) return false;
                return std::all_of(value.items.begin(), value.items.end(), [](auto& item) {
                    return item.placement.order_key.isValid() &&
                           (!item.placement.parent_id.has_value() || !item.placement.parent_id->isZero());
                });
            } else if constexpr (std::is_same_v<Item, SetTransformsOp>) {
                if (!allIdsValid(value.items, [](const auto& item) { return item.object_id; })) return false;
                if (!sortUnique(value.items, [](const auto& left, const auto& right) { return objectIdLess(left.object_id, right.object_id); })) return false;
                for (auto& item : value.items) {
                    if (!normalizeDouble(item.transform.a) || !normalizeDouble(item.transform.b) ||
                        !normalizeDouble(item.transform.c) || !normalizeDouble(item.transform.d) ||
                        !normalizeDouble(item.transform.tx) || !normalizeDouble(item.transform.ty)) return false;
                }
                return true;
            } else if constexpr (std::is_same_v<Item, PatchPropertiesOp>) {
                if (!allIdsValid(value.patches, [](const auto& patch) { return patch.object_id; })) return false;
                if (!sortUnique(value.patches, [](const auto& left, const auto& right) {
                        if (left.object_id != right.object_id) return objectIdLess(left.object_id, right.object_id);
                        return left.field_id < right.field_id;
                    })) return false;
                for (auto& patch : value.patches) {
                    if (patch.field_id == 0U) return false;
                    if (std::holds_alternative<PropertyValue>(patch.value) &&
                        !normalizePropertyValue(std::get<PropertyValue>(patch.value))) return false;
                }
                return true;
            } else if constexpr (std::is_same_v<Item, SetObjectSizeOp>) {
                if (!allIdsValid(value.items, [](const auto& item) { return item.object_id; })) return false;
                if (!sortUnique(value.items, [](const auto& left, const auto& right) { return objectIdLess(left.object_id, right.object_id); })) return false;
                for (auto& item : value.items) if (!normalizeDouble(item.width) || !normalizeDouble(item.height)) return false;
                return true;
            } else if constexpr (std::is_same_v<Item, SetVectorPathGeometryOp>) {
                if (!validObjectId(value.object_id)) return false;
                return normalizePath(value.geometry);
            } else if constexpr (std::is_same_v<Item, SetImageContentOp>) {
                if (!validObjectId(value.object_id) || !validObjectId(value.content.resource_id.value)) return false;
                if (!normalizeDouble(value.content.intrinsic_width) ||
                    !normalizeDouble(value.content.intrinsic_height) ||
                    !normalizeDouble(value.content.width) || !normalizeDouble(value.content.height)) return false;
                return normalizeSourceRect(value.content.source_rect);
            } else if constexpr (std::is_same_v<Item, AddStrokeOp>) {
                return internal::normalizeObjectRecord(value.object);
            } else if constexpr (std::is_same_v<Item, SplitStrokesOp>) {
                if (!allIdsValid(value.splits, [](const auto& split) { return split.source_stroke_id; })) return false;
                if (!sortUnique(value.splits, [](const auto& left, const auto& right) { return objectIdLess(left.source_stroke_id, right.source_stroke_id); })) return false;
                std::vector<ObjectId> replacement_ids;
                for (auto& split : value.splits) {
                    if (!sortUnique(split.replacements, [](const auto& left, const auto& right) { return objectIdLess(left.id, right.id); })) return false;
                    for (auto& replacement : split.replacements) {
                        if (!internal::normalizeObjectRecord(replacement)) return false;
                        replacement_ids.push_back(replacement.id);
                    }
                }
                return sortUnique(replacement_ids, objectIdLess);
            } else if constexpr (std::is_same_v<Item, AddEraseMasksOp>) {
                if (!allIdsValid(value.items, [](const auto& item) { return item.object_id; })) return false;
                if (!sortUnique(value.items, [](const auto& left, const auto& right) { return objectIdLess(left.object_id, right.object_id); })) return false;
                std::vector<ObjectId> mask_ids;
                for (auto& item : value.items) {
                    if (!normalizeEraseMasks(item.masks)) return false;
                    for (const auto& mask : item.masks) mask_ids.push_back(mask.id);
                }
                return sortUnique(mask_ids, objectIdLess);
            } else if constexpr (std::is_same_v<Item, RemoveEraseMasksOp>) {
                if (!allIdsValid(value.items, [](const auto& item) { return item.object_id; })) return false;
                if (!sortUnique(value.items, [](const auto& left, const auto& right) { return objectIdLess(left.object_id, right.object_id); })) return false;
                for (auto& item : value.items) if (!sortUnique(item.mask_ids, objectIdLess)) return false;
                return true;
            } else if constexpr (std::is_same_v<Item, EditRichTextOp>) {
                if (!validObjectId(value.object_id)) return false;
                return normalizeRichTextDelta(value.delta);
            } else if constexpr (std::is_same_v<Item, EditTableOp>) {
                return internal::normalizeTableContent(value.expected)&&internal::normalizeTableContent(value.replacement);
            } else if constexpr (std::is_same_v<Item, SetDocumentBackgroundOp>) {
                if (!foundation::validDocumentBackground(value.value)) return false;
                for (auto* color : {&value.value.color, &value.value.patternColor})
                    for (auto& component : *color) if (component == 0) component = 0;
                return true;
            } else if constexpr (std::is_same_v<Item, SetSectionContentOp> || std::is_same_v<Item, EditContainerTopologyOp>) {
                return internal::normalizeContainerOperation(value);
            } else if constexpr (std::is_same_v<Item, UpdateResourceManifestOp>) {
                if (value.expected_manifest_revision == 0 && value.upserts.empty() && value.removes.empty() && value.reactivations.empty()) return false;
                for (auto& entry : value.upserts) if (!normalizeResourceManifestEntry(entry)) return false;
                std::sort(value.upserts.begin(), value.upserts.end(), [](const auto& a, const auto& b) { return a.resource_id.value < b.resource_id.value; });
                std::sort(value.removes.begin(), value.removes.end(), [](const auto& a, const auto& b) { return a.value < b.value; });
                std::sort(value.reactivations.begin(), value.reactivations.end(), [](const auto& a, const auto& b) { return a.entry.resource_id.value < b.entry.resource_id.value; });
                std::sort(value.expectations.begin(), value.expectations.end(), [](const auto& a, const auto& b) { return a.resource_id.value < b.resource_id.value; });
                for (std::size_t i = 1; i < value.upserts.size(); ++i) if (value.upserts[i-1].resource_id == value.upserts[i].resource_id) return false;
                for (std::size_t i = 1; i < value.removes.size(); ++i) if (value.removes[i-1] == value.removes[i]) return false;
                for (std::size_t i = 1; i < value.reactivations.size(); ++i) if (value.reactivations[i-1].entry.resource_id == value.reactivations[i].entry.resource_id) return false;
                return true;
            } else if constexpr (std::is_same_v<Item, EditDesignStateOpV1>) {
                // Encoding normalization is independent of staged admission.
                return internal::normalizeDesignOperation(value);
            } else {
                if (!validObjectId(value.object_id)) return false;
                return normalizeConnector(value.content);
            }
        },
        payload);
}

} // namespace

bool internal::normalizeTableContent(TableContent& content) {
    ObjectContent value=content;
    if(!normalizeContent(value))return false;
    content=std::get<TableContent>(std::move(value));return true;
}
bool internal::normalizeSectionContent(SectionContent& content) {
    return normalizeSection(content);
}

bool internal::normalizeObjectRecord(ObjectRecord& object) {
    return normalizeObject(object);
}

bool internal::normalizeDesignState(DesignStateV1& state) {
    if (state.definitions.size() > 65535 || state.variables.size() > 4096 || state.modes.size() > 256 ||
        state.bindings.size() > 65535 || state.local_overrides.size() > 65535 || state.ranges.size() > 65535 ||
        state.document_identities.size() > 65535 || state.scoped_identities.size() > 65535 ||
        state.bindings.size() > 65536 - state.local_overrides.size()) return false;
    for (const auto& definition : state.definitions) if (definition.source_objects.size() > 4096) return false;
    for (const auto& mode : state.modes) if (mode.values.size() > 65535) return false;
    for (const auto& binding : state.bindings)
        if (binding.target.instance_source && !validSourcePath(*binding.target.instance_source)) return false;
    for (const auto& item : state.local_overrides)
        if (item.target.instance_source && !validSourcePath(*item.target.instance_source)) return false;
    const auto sortBy = [](auto& values, auto key) {
        return values.empty() || sortUnique(values, [&](const auto& a, const auto& b) { return key(a) < key(b); });
    };
    if (!sortBy(state.definitions, [](const auto& x) { return x.definition_id; }) ||
        !sortBy(state.variables, [](const auto& x) { return x.variable_id; }) ||
        !sortBy(state.modes, [](const auto& x) { return x.mode_id; }) ||
        !sortBy(state.bindings, [](const auto& x) { return x.binding_id; }) ||
        !sortBy(state.local_overrides, [](const auto& x) { return x.override_id; }) ||
        !sortBy(state.ranges, [](const auto& x) { return x.range_id; }) ||
        !sortBy(state.document_identities, [](const auto& x) { return internal::identityKeyOrder(x.key); }) ||
        !sortBy(state.scoped_identities, [](const auto& x) { return internal::identityKeyOrder(x.key); })) return false;
    for (auto& definition : state.definitions) {
        if (!sortBy(definition.source_objects, [](const auto& x) { return x.id; })) return false;
        for (auto& object : definition.source_objects) if (!normalizeObject(object)) return false;
    }
    for (auto& variable : state.variables) if (!normalizeDesignValue(variable.default_value)) return false;
    for (auto& mode : state.modes) {
        if (!sortBy(mode.values, [](const auto& x) { return x.variable_id; })) return false;
        for (auto& value : mode.values) if (!normalizeDesignValue(value.value)) return false;
    }
    for (auto& value : state.local_overrides) if (!normalizeDesignValue(value.value)) return false;
    return validDesignStateSyntax(state);
}

bool internal::normalizeDesignOperation(EditDesignStateOpV1& operation) {
    if (operation.objects.size() > 65535 || operation.text_transitions.size() > 65535 ||
        (operation.inverse_of_operation_id && operation.inverse_of_operation_id->isZero())) return false;
    if ((operation.before && !normalizeDesignState(*operation.before)) ||
        (operation.after && !normalizeDesignState(*operation.after))) return false;
    if (!operation.objects.empty() && !sortUnique(operation.objects, [](const auto& a, const auto& b) {
            return a.object_id < b.object_id;
        })) return false;
    if (!operation.text_transitions.empty() && !sortUnique(operation.text_transitions, [](const auto& a, const auto& b) {
            return internal::designTextOwnerKey(a.owner) < internal::designTextOwnerKey(b.owner);
        })) return false;
    std::size_t repairCount = 0;
    for (auto& transition : operation.text_transitions) {
        if (transition.repairs.size() > 65535 - repairCount) return false;
        repairCount += transition.repairs.size();
        if (!transition.repairs.empty() && !sortUnique(transition.repairs, [](const auto& a, const auto& b) {
                return std::pair{a.step_index, a.range_id} < std::pair{b.step_index, b.range_id};
            })) return false;
        if (!normalizeRichTextDelta(transition.delta) || !internal::validDesignTextTransition(transition)) return false;
    }
    const bool changesState = operation.before != operation.after || std::any_of(operation.objects.begin(),
        operation.objects.end(), [](const auto& item) { return item.before != item.after; });
    if (!changesState) return false;
    std::vector<ObjectId> guardedObjects;
    for (const auto& transition : operation.text_transitions)
        if (!transition.owner.definition_id) guardedObjects.push_back(transition.owner.object_id);
    std::sort(guardedObjects.begin(), guardedObjects.end());
    for (auto& item : operation.objects) {
        const bool guardedText = operation.inverse_of_operation_id ||
            std::binary_search(guardedObjects.begin(), guardedObjects.end(), item.object_id);
        if (item.object_id.isZero() || (!item.before && !item.after) ||
            (item.before && (item.before->id != item.object_id || !normalizeObject(*item.before))) ||
            (item.after && (item.after->id != item.object_id || !normalizeObject(*item.after))) ||
            (item.before && item.after && *item.before == *item.after && !guardedText)) return false;
    }
    return true;
}

NormalizeResult normalizeOperation(const Operation& input) {
    NormalizeResult result;
    result.value = input;
    if (!normalizeOperationPayload(result.value.payload)) {
        result.error = SemanticError::kInvalidSemanticValue;
    }
    return result;
}

} // namespace canvas::semantic
