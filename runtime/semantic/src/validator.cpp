#include "canvas/semantic/validator.hpp"
#include "canvas/semantic/rich_text_state.hpp"
#include "canvas/semantic/table_content.hpp"
#include "canvas/semantic/geometry_accounting_v1.hpp"

#include "object_record_semantics_internal.hpp"
#include "container_operation_internal.hpp"
#include "design_value_validation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#include <new>

namespace canvas::semantic {
namespace {

bool validId(const ObjectId& value) noexcept { return !value.isZero(); }

bool finiteVec(const Vec2& value) noexcept;
bool validVectorPath(const VectorPathGeometry& path) noexcept;
bool validRichTextDocument(const RichTextDocument& document) noexcept;

constexpr std::size_t kMaxKeyedBatchItems = 65535U;
constexpr std::size_t kMaxEraseMasksPerObject = 65535U;
constexpr std::size_t kMaxGenericStringBytes = 1024U * 1024U;
constexpr std::size_t kMaxRichTextInsertBytes = 8U * 1024U * 1024U;
constexpr std::size_t kMaxGeometryElements = geometry_accounting_v1::kLimit;

struct GeometryCount final {
    std::size_t units = 0U;
    ValidationIssue issue = ValidationIssue::kNone;
};

GeometryCount addGeometryUnits(GeometryCount total, GeometryCount next) noexcept {
    if (total.issue != ValidationIssue::kNone) return total;
    if (next.issue != ValidationIssue::kNone) return next;
    if (next.units > std::numeric_limits<std::size_t>::max() - total.units) {
        return {0U, ValidationIssue::kIntegerOverflow};
    }
    const auto sum = total.units + next.units;
    if (sum > kMaxGeometryElements) return {sum, ValidationIssue::kGeometryLimitExceeded};
    return {sum, ValidationIssue::kNone};
}

GeometryCount multiplyGeometryUnits(std::size_t count, std::size_t weight) noexcept {
    if (weight != 0U && count > std::numeric_limits<std::size_t>::max() / weight) {
        return {0U, ValidationIssue::kIntegerOverflow};
    }
    const auto units = count * weight;
    return units > kMaxGeometryElements
        ? GeometryCount{units, ValidationIssue::kGeometryLimitExceeded}
        : GeometryCount{units, ValidationIssue::kNone};
}

bool validUtf8(std::string_view text) noexcept {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        std::size_t width = 0;
        if (lead <= 0x7fU) width = 1;
        else if (lead >= 0xc2U && lead <= 0xdfU) width = 2;
        else if (lead >= 0xe0U && lead <= 0xefU) width = 3;
        else if (lead >= 0xf0U && lead <= 0xf4U) width = 4;
        else return false;
        if (index + width > text.size()) return false;
        for (std::size_t offset = 1; offset < width; ++offset) {
            const auto continuation = static_cast<unsigned char>(text[index + offset]);
            if ((continuation & 0xc0U) != 0x80U) return false;
        }
        if (width == 3U) {
            const auto second = static_cast<unsigned char>(text[index + 1U]);
            if ((lead == 0xe0U && second < 0xa0U) || (lead == 0xedU && second >= 0xa0U)) return false;
        } else if (width == 4U) {
            const auto second = static_cast<unsigned char>(text[index + 1U]);
            if ((lead == 0xf0U && second < 0x90U) || (lead == 0xf4U && second > 0x8fU)) return false;
        }
        index += width;
    }
    return true;
}

bool validColor(const ColorValue& value) noexcept {
    return std::isfinite(value.r) && std::isfinite(value.g) && std::isfinite(value.b) &&
           std::isfinite(value.a) && value.r >= 0.0F && value.r <= 1.0F &&
           value.g >= 0.0F && value.g <= 1.0F && value.b >= 0.0F && value.b <= 1.0F &&
           value.a >= 0.0F && value.a <= 1.0F;
}

bool validNormalizedRect(const NormalizedRect& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.width) &&
           std::isfinite(value.height) && value.x >= 0.0 && value.y >= 0.0 &&
           value.width > 0.0 && value.height > 0.0 && value.x + value.width <= 1.0 &&
           value.y + value.height <= 1.0;
}

bool validShape(const ShapeContent& value) noexcept {
    return (value.shape_kind == 1U || value.shape_kind == 2U) &&
           std::isfinite(value.width) && value.width > 0.0 &&
           std::isfinite(value.height) && value.height > 0.0;
}

bool validShapeForVersion(const ShapeContent& value, std::uint32_t version) noexcept {
    if (version == 1U) return validShape(value) && !value.label.has_value();
    if (!std::isfinite(value.width) || value.width <= 0.0 ||
        !std::isfinite(value.height) || value.height <= 0.0) return false;
    if (version == 2U) return value.shape_kind == 3U && !value.label.has_value();
    const bool validLabel = value.label && validRichTextDocument(value.label->document) &&
        canvas::semantic::validRichTextLayoutState(3U, *value.label);
    if (version == 4U) return isFlowchartShape(value.shape_kind) && (!value.label || validLabel);
    return version == 3U && value.shape_kind >= 1U && value.shape_kind <= 3U && validLabel;
}

bool validImage(const ImageContent& value) noexcept {
    if (!validId(value.resource_id.value) || !std::isfinite(value.intrinsic_width) ||
        value.intrinsic_width <= 0.0 || !std::isfinite(value.intrinsic_height) ||
        value.intrinsic_height <= 0.0 || !std::isfinite(value.width) || value.width <= 0.0 ||
        !std::isfinite(value.height) || value.height <= 0.0) return false;
    if (value.source_rect.has_value() && !validNormalizedRect(*value.source_rect)) return false;
    return value.content_mode == ImageContentMode::kStretch ||
           value.content_mode == ImageContentMode::kFit || value.content_mode == ImageContentMode::kFill;
}

bool validTransform2D(const Transform2D& value) noexcept {
    return std::isfinite(value.a) && std::isfinite(value.b) && std::isfinite(value.c) &&
           std::isfinite(value.d) && std::isfinite(value.tx) && std::isfinite(value.ty) &&
           (value.a * value.d - value.b * value.c) != 0.0;
}

bool validStrokeStyle(const SolidStroke& stroke) noexcept {
    if (!validColor(stroke.color) || !std::isfinite(stroke.width) || stroke.width <= 0.0) return false;
    if (stroke.cap != StrokeCap::kButt && stroke.cap != StrokeCap::kRound && stroke.cap != StrokeCap::kSquare) return false;
    if (const auto* miter = std::get_if<MiterJoin>(&stroke.join)) {
        if (!std::isfinite(miter->limit) || miter->limit < 1.0) return false;
    } else if (!std::holds_alternative<RoundJoin>(stroke.join) && !std::holds_alternative<BevelJoin>(stroke.join)) {
        return false;
    }
    if (const auto* pattern = std::get_if<DashPattern>(&stroke.dash)) {
        if (pattern->segments.size() < 2U || (pattern->segments.size() % 2U) != 0U || !std::isfinite(pattern->offset)) return false;
        for (const auto segment : pattern->segments) {
            if (!std::isfinite(segment) || segment <= 0.0) return false;
        }
    } else if (!std::holds_alternative<SolidDash>(stroke.dash)) {
        return false;
    }
    return true;
}

bool validParagraphStyle(const ParagraphStyle& style) noexcept {
    return style.alignment != ParagraphAlignment::kInvalid &&
           (style.alignment == ParagraphAlignment::kLeft || style.alignment == ParagraphAlignment::kCenter ||
            style.alignment == ParagraphAlignment::kRight || style.alignment == ParagraphAlignment::kJustify) &&
           std::isfinite(style.line_height) && style.line_height > 0.0 &&
           std::isfinite(style.spacing_before) && style.spacing_before >= 0.0 &&
           std::isfinite(style.spacing_after) && style.spacing_after >= 0.0;
}

bool validTextStyle(const TextStyle& style) noexcept {
    if (!style.font_resource_id.has_value() || !validId(style.font_resource_id->value) ||
        !std::isfinite(style.font_size) || style.font_size <= 0.0 || !validColor(style.color)) return false;
    return style.weight == 100U || style.weight == 200U || style.weight == 300U ||
           style.weight == 400U || style.weight == 500U || style.weight == 600U ||
           style.weight == 700U || style.weight == 800U || style.weight == 900U;
}

bool validRichTextDocument(const RichTextDocument& document) noexcept {
    for (const auto& paragraph : document.paragraphs) {
        if (!validId(paragraph.id) || !validParagraphStyle(paragraph.style)) return false;
        for (const auto& run : paragraph.runs) {
            if (run.text.size() > kMaxGenericStringBytes || !validUtf8(run.text) || !validTextStyle(run.style)) return false;
        }
    }
    return true;
}

bool validConnector(const ConnectorContent& value) noexcept {
    const auto endpoint_valid = [](const ConnectorEndpoint& endpoint) {
        return std::visit([](const auto& item) -> bool {
            using Endpoint = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<Endpoint, FreePointEndpoint>) {
                return finiteVec(item.point);
            } else {
                if (!validId(item.target_object_id)) return false;
                return std::visit([](const auto& anchor) -> bool {
                    using Anchor = std::decay_t<decltype(anchor)>;
                    if constexpr (std::is_same_v<Anchor, AutoPerimeterAnchor>) {
                        if (!anchor.hint.has_value()) return true;
                        return finiteVec(*anchor.hint) && anchor.hint->x >= 0.0 && anchor.hint->x <= 1.0 &&
                               anchor.hint->y >= 0.0 && anchor.hint->y <= 1.0 &&
                               !(anchor.hint->x == 0.5 && anchor.hint->y == 0.5);
                    } else {
                        return anchor.port_id >= 1U && anchor.port_id <= 4U;
                    }
                }, item.anchor);
            }
        }, endpoint.value);
    };
    const bool validRoute = value.routing == ConnectorRouting::kCurved
        ? std::isfinite(value.bend) && std::abs(value.bend) <= kConnectorMaxBend
        : (value.routing == ConnectorRouting::kStraight || value.routing == ConnectorRouting::kOrthogonal) &&
          value.bend == 0.0;
    return validRoute && endpoint_valid(value.start) && endpoint_valid(value.end);
}

GeometryCount geometryUnits(const VectorPathGeometry& path) noexcept {
    GeometryCount total{};
    for (const auto& command : path.commands) {
        std::size_t units = 0U;
        if (std::holds_alternative<MoveTo>(command)) units = geometry_accounting_v1::kMoveToPoint;
        else if (std::holds_alternative<LineTo>(command)) units = geometry_accounting_v1::kLineToEnd;
        else if (std::holds_alternative<QuadTo>(command)) units = geometry_accounting_v1::kQuadTo;
        else if (std::holds_alternative<CubicTo>(command)) units = geometry_accounting_v1::kCubicTo;
        total = addGeometryUnits(total, {units, ValidationIssue::kNone});
        if (total.issue != ValidationIssue::kNone) return total;
    }
    return total;
}

GeometryCount geometryUnits(const ObjectContent& content) noexcept {
    return std::visit([](const auto& value) -> GeometryCount {
        using Item = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Item, VectorPathContent>) return geometryUnits(value.geometry);
        else if constexpr (std::is_same_v<Item, VectorStrokeContent>) {
            if (const auto* data = std::get_if<VectorStrokeData>(&value.stroke.data)) return multiplyGeometryUnits(data->samples.size(), geometry_accounting_v1::kStrokeSample);
            return {0U, ValidationIssue::kIntegerOverflow};
        } else if constexpr (std::is_same_v<Item, DabStrokeContent>) {
            if (const auto* data = std::get_if<DabStrokeData>(&value.stroke.data)) return multiplyGeometryUnits(data->dabs.size(), geometry_accounting_v1::kDabInstance);
            return {0U, ValidationIssue::kIntegerOverflow};
        } else if constexpr (std::is_same_v<Item, CompactStrokeContent>) {
            return multiplyGeometryUnits(value.stroke.knots.size(),1);
        } else if constexpr (std::is_same_v<Item, DabBrushStrokeContent>) {
            return multiplyGeometryUnits(value.stroke.dab_output.dabs.size(), geometry_accounting_v1::kDabInstance);
        }
        else return {0U, ValidationIssue::kNone};
    }, content);
}

GeometryCount geometryUnits(const EraseMaskGeometry& geometry) noexcept {
    return std::visit([](const auto& value) -> GeometryCount {
        using Item = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Item, SweptCircleMask>) {
            return multiplyGeometryUnits(value.segments.size(), geometry_accounting_v1::kEraseCubicSegment);
        } else {
            return geometryUnits(value.path);
        }
    }, geometry);
}

GeometryCount geometryUnits(const ObjectRecord& object) noexcept {
    GeometryCount total = geometryUnits(object.content);
    for (const auto& mask : object.erase_masks) {
        total = addGeometryUnits(total, geometryUnits(mask.geometry));
        if (total.issue != ValidationIssue::kNone) return total;
    }
    return total;
}

GeometryCount geometryUnits(const OperationPayload& payload) noexcept {
    return std::visit([](const auto& value) -> GeometryCount {
        using Payload = std::decay_t<decltype(value)>;
        GeometryCount total{};
        auto addObject = [&total](const ObjectRecord& object) {
            if (total.issue == ValidationIssue::kNone) total = addGeometryUnits(total, geometryUnits(object));
        };
        if constexpr (std::is_same_v<Payload, InsertObjectsOp> ||
                      std::is_same_v<Payload, RestoreObjectsOp>) {
            for (const auto& object : value.objects) addObject(object);
        } else if constexpr (std::is_same_v<Payload, AddStrokeOp>) {
            addObject(value.object);
        } else if constexpr (std::is_same_v<Payload, SplitStrokesOp>) {
            for (const auto& split : value.splits) {
                for (const auto& object : split.replacements) addObject(object);
            }
        } else if constexpr (std::is_same_v<Payload, AddEraseMasksOp>) {
            for (const auto& item : value.items) {
                for (const auto& mask : item.masks) {
                    total = addGeometryUnits(total, geometryUnits(mask.geometry));
                }
            }
        } else if constexpr (std::is_same_v<Payload, SetVectorPathGeometryOp>) {
            total = geometryUnits(value.geometry);
        } else if constexpr (std::is_same_v<Payload, EditDesignStateOpV1>) {
            const auto addState = [&](const std::optional<DesignStateV1>& state) {
                if (!state) return;
                for (const auto& definition : state->definitions)
                    for (const auto& object : definition.source_objects) {
                        addObject(object);
                        if (total.issue != ValidationIssue::kNone) return;
                    }
            };
            addState(value.before);
            addState(value.after);
            for (const auto& item : value.objects) {
                if (item.before) addObject(*item.before);
                if (item.after) addObject(*item.after);
                if (total.issue != ValidationIssue::kNone) break;
            }
        }
        return total;
    }, payload);
}

bool validEraseGeometry(const EraseMaskGeometry& geometry) noexcept {
    return std::visit([](const auto& value) -> bool {
        using Item = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Item, SweptCircleMask>) {
            if (value.segments.empty() || value.segments.size() > kMaxGeometryElements) return false;
            for (const auto& segment : value.segments) {
                if (!finiteVec(segment.p0.position) || !finiteVec(segment.p1.position) ||
                    !finiteVec(segment.control1) || !finiteVec(segment.control2) ||
                    !std::isfinite(segment.p0.radius) || segment.p0.radius <= 0.0 ||
                    !std::isfinite(segment.p1.radius) || segment.p1.radius <= 0.0) return false;
            }
            return true;
        } else {
            return validVectorPath(value.path);
        }
    }, geometry);
}

template <typename Range, typename Key>
bool validCanonicalSet(const Range& values, Key key) {
    if (values.empty() || values.size() > kMaxKeyedBatchItems) return false;
    for (std::size_t index = 0; index < values.size(); ++index) {
        const auto current = key(values[index]);
        if constexpr (std::is_same_v<std::decay_t<decltype(current)>, ObjectId>) {
            if (!validId(current)) return false;
        }
        if (index > 0U && !(key(values[index - 1U]) < current)) return false;
    }
    return true;
}

bool validPropertyValue(std::uint32_t field_id, const PropertyValue& value) noexcept {
    switch (field_id) {
        case 0x00000001U:
        case 0x00000002U:
            return std::holds_alternative<bool>(value);
        case 0x00000003U: {
            const auto* opacity = std::get_if<float>(&value);
            return opacity != nullptr && std::isfinite(*opacity) && *opacity >= 0.0F && *opacity <= 1.0F;
        }
        case 0x00000004U:
            return std::holds_alternative<BlendModeValue>(value) &&
                   std::get<BlendModeValue>(value) == BlendModeValue::kNormal;
        case 0x00000100U:
            if (!std::holds_alternative<FillStyleValue>(value)) return false;
            return std::visit([](const auto& fill) -> bool {
                using Fill = std::decay_t<decltype(fill)>;
                if constexpr (std::is_same_v<Fill, NoFill>) return true;
                else if constexpr (std::is_same_v<Fill, PatternFillV1>)
                    return fill.version == 1 && validColor(fill.color) &&
                        (fill.kind == PatternKind::kDiagonal || fill.kind == PatternKind::kCrosshatch) &&
                        std::isfinite(fill.angle) && fill.angle >= -180 && fill.angle <= 180 &&
                        std::isfinite(fill.gap) && fill.gap >= 2 && fill.gap <= 1024 &&
                        std::isfinite(fill.width) && fill.width >= .1 && fill.width <= 64;
                else return validColor(fill.color);
            }, std::get<FillStyleValue>(value));
        case 0x00000101U:
            if (!std::holds_alternative<StrokeStyleValue>(value)) return false;
            return std::visit([](const auto& stroke) -> bool {
                using Stroke = std::decay_t<decltype(stroke)>;
                if constexpr (std::is_same_v<Stroke, NoStroke>) return true;
                else return validStrokeStyle(stroke);
            }, std::get<StrokeStyleValue>(value));
        case 0x103U: {const auto* v=std::get_if<CornerStyleV1>(&value);return v&&v->version==1&&std::isfinite(v->radius)&&v->radius>=0&&v->radius<=16384;}
        case 0x102U: {
            const auto* style = std::get_if<SketchStyleV1>(&value);
            return style && style->version == 1 && style->seed != 0 && std::isfinite(style->roughness) && style->roughness >= 0 && style->roughness <= 3;
        }
        case 0x00000200U:
        case 0x00000201U:
            if (const auto* decoration = std::get_if<ConnectorDecorationValue>(&value)) {
                return *decoration >= ConnectorDecorationValue::kNone &&
                       *decoration <= ConnectorDecorationValue::kDiamond;
            }
            return false;
        default:
            return false;
    }
}

bool fieldAppliesToObjectKind(ObjectKind kind, std::uint32_t field_id) noexcept {
    if(field_id==0x103U)return kind==ObjectKind::kShape||kind==ObjectKind::kConnector;
    if (kind == ObjectKind::kTable) return (field_id>=1U && field_id<=4U) || field_id==0x102U;
    if (kind == ObjectKind::kSection) return field_id == 0x3U || field_id == 0x100U || field_id==0x101U || field_id==0x102U;
    switch (field_id) {
        case 0x00000001U:
        case 0x00000002U:
            return true;
        case 0x00000003U:
        case 0x00000004U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kVectorPath ||
                   kind == ObjectKind::kRichText || kind == ObjectKind::kImage ||
                   kind == ObjectKind::kConnector || kind == ObjectKind::kSticky;
        case 0x00000100U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kVectorPath || kind == ObjectKind::kSticky;
        case 0x00000101U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kVectorPath ||
                   kind == ObjectKind::kConnector || kind == ObjectKind::kSticky;
        case 0x102U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kConnector || kind == ObjectKind::kSticky || kind == ObjectKind::kVectorPath;
        case 0x00000200U:
        case 0x00000201U:
            return kind == ObjectKind::kConnector;
        default:
            return false;
    }
}

bool validPropertyBag(ObjectKind kind, const PropertyBag& bag) {
    if (bag.entries.empty()) return true;
    for (std::size_t index = 0; index < bag.entries.size(); ++index) {
        const auto& entry = bag.entries[index];
        if (!fieldAppliesToObjectKind(kind, entry.field_id) || !validPropertyValue(entry.field_id, entry.value)) return false;
        if (const auto* fill = std::get_if<FillStyleValue>(&entry.value); fill && std::holds_alternative<PatternFillV1>(*fill) && kind != ObjectKind::kShape && kind != ObjectKind::kSticky && kind != ObjectKind::kVectorPath && kind != ObjectKind::kSection) return false;
        if(kind==ObjectKind::kSticky && entry.field_id==0x100U && std::holds_alternative<NoFill>(std::get<FillStyleValue>(entry.value)) &&
            std::none_of(bag.entries.begin(),bag.entries.end(),[](const auto& p){return p.field_id==0x102U&&std::holds_alternative<SketchStyleV1>(p.value);}))return false;
        if(kind==ObjectKind::kSection && entry.field_id==0x101U &&
            std::none_of(bag.entries.begin(),bag.entries.end(),[](const auto& p){return p.field_id==0x102U&&std::holds_alternative<SketchStyleV1>(p.value);}))return false;
        if (index > 0U && bag.entries[index - 1U].field_id >= entry.field_id) return false;
    }
    return true;
}

bool finiteVec(const Vec2& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool validVectorPath(const VectorPathGeometry& path) noexcept {
    if (path.commands.empty() ||
        (path.fill_rule != FillRule::kNonZero && path.fill_rule != FillRule::kEvenOdd)) {
        return false;
    }
    bool has_open_subpath = false;
    for (std::size_t index = 0; index < path.commands.size(); ++index) {
        const auto& command = path.commands[index];
        if (const auto* move = std::get_if<MoveTo>(&command)) {
            if (!finiteVec(move->point)) return false;
            has_open_subpath = true;
            continue;
        }
        if (const auto* line = std::get_if<LineTo>(&command)) {
            if (!has_open_subpath || !finiteVec(line->end)) return false;
            continue;
        }
        if (const auto* quad = std::get_if<QuadTo>(&command)) {
            if (!has_open_subpath || !finiteVec(quad->control) || !finiteVec(quad->end)) return false;
            continue;
        }
        if (const auto* cubic = std::get_if<CubicTo>(&command)) {
            if (!has_open_subpath || !finiteVec(cubic->control1) ||
                !finiteVec(cubic->control2) || !finiteVec(cubic->end)) {
                return false;
            }
            continue;
        }
        if (!has_open_subpath) return false;
        has_open_subpath = false;
    }
    return true;
}

bool validRichTextStep(const RichTextStep& step) noexcept {
    return std::visit(
        [](const auto& value) noexcept -> bool {
            using Step = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Step, InsertTextStep>) {
                return validId(value.paragraph_id) && value.text.size() <= kMaxGenericStringBytes &&
                       validUtf8(value.text) && validTextStyle(value.style);
            } else if constexpr (std::is_same_v<Step, DeleteTextStep> ||
                                 std::is_same_v<Step, SetInlineStyleStep> ||
                                 std::is_same_v<Step, SetParagraphStyleStep>) {
                if (!validId(value.paragraph_id)) return false;
                if constexpr (std::is_same_v<Step, SetInlineStyleStep>) {
                    return validTextStyle(value.style);
                } else if constexpr (std::is_same_v<Step, SetParagraphStyleStep>) {
                    return validParagraphStyle(value.style);
                } else {
                    return true;
                }
            } else if constexpr (std::is_same_v<Step, SplitParagraphStep>) {
                return validId(value.paragraph_id) && validId(value.new_paragraph_id);
            } else if constexpr (std::is_same_v<Step, MergeParagraphStep>) {
                return validId(value.first_paragraph_id) && validId(value.second_paragraph_id);
            } else if constexpr (std::is_same_v<Step, SetRichTextLayoutStep>) {
                RichTextContent content;content.layout=value.layout;
                return canvas::semantic::validRichTextLayoutState(value.target_kind_version,content);
            } else {
                return canvas::semantic::validRichTextLayoutState(value.state.kind_version,value.state.content) &&
                       validRichTextDocument(value.state.content.document);
            }
        },
        step);
}

bool validRichTextDelta(const RichTextDelta& delta) noexcept {
    if ((delta.delta_version != 1U && delta.delta_version != 2U && delta.delta_version != 3U) || delta.steps.empty()) return false;
    if (delta.delta_version == 1U ? !delta.expected_state_digest.empty() : delta.expected_state_digest.size()!=32U) return false;
    std::size_t inserted_bytes = 0U;
    for (const auto& step : delta.steps) {
        if ((std::holds_alternative<SetRichTextLayoutStep>(step) || std::holds_alternative<RestoreRichTextStateStep>(step)) &&
            (delta.delta_version<2U || delta.steps.size()!=1U)) return false;
        if (!validRichTextStep(step)) return false;
        if(delta.delta_version<3U && !std::visit([](const auto& v) {
            using T=std::decay_t<decltype(v)>;
            if constexpr(std::is_same_v<T,InsertTextStep> || std::is_same_v<T,SetInlineStyleStep>)return !v.style.strikethrough;
            else if constexpr(std::is_same_v<T,SetParagraphStyleStep>)return !v.style.bulleted;
            else if constexpr(std::is_same_v<T,RestoreRichTextStateStep>)return v.state.kind_version<3U;
            else if constexpr(std::is_same_v<T,SetRichTextLayoutStep>)return v.target_kind_version<3U;
            else return true;
        },step))return false;
        if (const auto* insert = std::get_if<InsertTextStep>(&step)) {
            if (insert->text.size() > kMaxRichTextInsertBytes - inserted_bytes) return false;
            inserted_bytes += insert->text.size();
        }
    }
    return true;
}

bool validPressureCurve(const PiecewiseLinearCurve01& curve) noexcept {
    if (curve.points.size() < 2U) return false;
    if (curve.points.front().x != 0.0F || curve.points.back().x != 1.0F) return false;
    for (std::size_t index = 0; index < curve.points.size(); ++index) {
        const auto& point = curve.points[index];
        if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
            point.x < 0.0F || point.x > 1.0F || point.y < 0.0F || point.y > 1.0F) {
            return false;
        }
        if (index > 0U && !(curve.points[index - 1U].x < point.x)) return false;
    }
    return true;
}

bool validPressureMapping(const PressureMapping& pressure) noexcept {
    if (!pressure.enabled) {
        return !pressure.size_curve.has_value() && !pressure.opacity_curve.has_value();
    }
    return pressure.size_curve.has_value() && pressure.opacity_curve.has_value() &&
           validPressureCurve(*pressure.size_curve) && validPressureCurve(*pressure.opacity_curve);
}

bool validBrush(const BrushDescriptor& brush, bool dab_representation) noexcept {
    if (!validColor(brush.color) || !std::isfinite(brush.nominal_size) || brush.nominal_size <= 0.0 ||
        !std::isfinite(brush.opacity) || brush.opacity < 0.0F || brush.opacity > 1.0F ||
        !validPressureMapping(brush.pressure) || brush.tilt.enabled ||
        !std::isfinite(brush.tilt.size_influence) || !std::isfinite(brush.tilt.angle_influence) ||
        brush.tilt.size_influence != 0.0F || brush.tilt.angle_influence != 0.0F) {
        return false;
    }
    switch (brush.brush_family_id) {
        case 1U:
        case 2U:
            if (brush.brush_version != 1U || dab_representation || brush.texture_resource_id.has_value()) {
                return false;
            }
            return (brush.brush_family_id == 1U && brush.blend_mode == BrushBlendMode::kNormal) ||
                   (brush.brush_family_id == 2U && brush.blend_mode == BrushBlendMode::kHighlighter);
        case 3U:
            return brush.brush_version == 1U && dab_representation &&
                   brush.blend_mode == BrushBlendMode::kNormal &&
                   brush.texture_resource_id.has_value() &&
                   validId(brush.texture_resource_id->value);
        default:
            return false;
    }
}

bool validStrokeRecord(const StrokeRecord& stroke, bool dab_representation) noexcept {
    if (!validBrush(stroke.brush, dab_representation)) return false;
    if (dab_representation) {
        const auto* data = std::get_if<DabStrokeData>(&stroke.data);
        if (data == nullptr || data->dabs.empty()) return false;
        for (const auto& dab : data->dabs) {
            if (!finiteVec(dab.center) || !std::isfinite(dab.size) || dab.size <= 0.0 ||
                !std::isfinite(dab.rotation) || !std::isfinite(dab.opacity) ||
                dab.opacity < 0.0F || dab.opacity > 1.0F) {
                return false;
            }
        }
        return true;
    }
    const auto* data = std::get_if<VectorStrokeData>(&stroke.data);
    if (data == nullptr || data->samples.empty()) return false;
    for (const auto& sample : data->samples) {
        if (!finiteVec(sample.position) || !std::isfinite(sample.pressure) ||
            (stroke.brush.pressure.enabled
                ? (sample.pressure < 0.0F || sample.pressure > 1.0F)
                : sample.pressure != 1.0F) ||
            !finiteVec(sample.tilt) ||
            sample.tilt.x != 0.0 || sample.tilt.y != 0.0) {
            return false;
        }
    }
    return true;
}

bool validSection(const SectionContent& value) noexcept {
    const auto& b = value.boundary;
    return std::isfinite(b.x) && std::isfinite(b.y) && std::isfinite(b.width) && std::isfinite(b.height) &&
           b.width > 0.0 && b.height > 0.0 && std::isfinite(b.x + b.width) && std::isfinite(b.y + b.height) &&
           std::isfinite(value.padding) && value.padding >= 0.0 &&
           std::isfinite(value.header_height) && value.header_height >= 0.0 &&
           value.title.size() <= kMaxGenericStringBytes && validUtf8(value.title);
}

bool validObjectKindTriple(const ObjectRecord& object) noexcept {
    if (!validId(object.id)) return false;
    if (object.kind == ObjectKind::kVectorStroke && object.kind_version == 3U)
        return std::holds_alternative<CompactStrokeContent>(object.content);
    if (object.kind == ObjectKind::kVectorStroke && object.kind_version == 2U) {
        return std::holds_alternative<BrushStrokeContent>(object.content);
    }
    if (object.kind == ObjectKind::kDabStroke && object.kind_version == 2U) {
        return std::holds_alternative<DabBrushStrokeContent>(object.content);
    }
    if (object.kind == ObjectKind::kConnector && object.kind_version == 2U)
        return std::holds_alternative<ConnectorContent>(object.content);
    if (object.kind == ObjectKind::kShape && object.kind_version >= 2U && object.kind_version <= 4U) {
        return std::holds_alternative<ShapeContent>(object.content);
    }
    if (object.kind == ObjectKind::kRichText && (object.kind_version == 2U || object.kind_version == 3U)) {
        return std::holds_alternative<RichTextContent>(object.content);
    }
    if (object.kind_version != 1U) return false;
    switch (object.kind) {
        case ObjectKind::kShape:
            return std::holds_alternative<ShapeContent>(object.content);
        case ObjectKind::kImage:
            return std::holds_alternative<ImageContent>(object.content);
        case ObjectKind::kVectorPath:
            return std::holds_alternative<VectorPathContent>(object.content);
        case ObjectKind::kRichText:
            return std::holds_alternative<RichTextContent>(object.content);
        case ObjectKind::kVectorStroke:
            return std::holds_alternative<VectorStrokeContent>(object.content);
        case ObjectKind::kDabStroke:
            return std::holds_alternative<DabStrokeContent>(object.content);
        case ObjectKind::kConnector:
            return std::holds_alternative<ConnectorContent>(object.content);
        case ObjectKind::kSticky:
            return std::holds_alternative<StickyContent>(object.content);
        case ObjectKind::kGroup:
            return std::holds_alternative<GroupContent>(object.content);
        case ObjectKind::kTable:
            return std::holds_alternative<TableContent>(object.content);
        case ObjectKind::kSection:
            return std::holds_alternative<SectionContent>(object.content);
        case ObjectKind::kFrame:
        case ObjectKind::kComponentInstance:
            return false; // Closed until validation, codec and graph checks agree.
    }
    return false;
}

bool validObjectRecordStructure(const ObjectRecord& object, bool allowDesign = false) {
    bool kindValid = validObjectKindTriple(object);
    if (allowDesign && object.kind == ObjectKind::kFrame) {
        const auto* frame = std::get_if<FrameContentV1>(&object.content);
        kindValid = object.kind_version == 1 && frame && internal::validFrameContentV1(*frame);
    } else if (allowDesign && object.kind == ObjectKind::kComponentInstance) {
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
        kindValid = object.kind_version == 1 && instance && internal::validInstanceContentV1(*instance);
    }
    if ((allowDesign && !validId(object.id)) || !kindValid || !validPropertyBag(object.kind, object.properties)) return false;
    if (const auto* table = std::get_if<TableContent>(&object.content)) {
        if (!internal::validateTableContent(*table) || !object.erase_masks.empty()) return false;
    }
    if (const auto* section = std::get_if<SectionContent>(&object.content)) {
        if (!validSection(*section) || !object.erase_masks.empty()) return false;
    }
    if (!validTransform2D(object.transform)) return false;
    if (geometryUnits(object.content).issue != ValidationIssue::kNone) return false;
    if (object.placement.parent_id.has_value() && !validId(*object.placement.parent_id)) return false;
    if (!object.placement.order_key.isValid()) return false;
    if (!object.erase_masks.empty()) {
        if (object.erase_masks.size() > kMaxEraseMasksPerObject) return false;
        if (!validCanonicalSet(object.erase_masks, [](const EraseMaskRecord& mask) { return mask.id; })) {
            return false;
        }
        for (const auto& mask : object.erase_masks) {
            if (!validEraseGeometry(mask.geometry)) return false;
        }
    }
    if (const auto* vector = std::get_if<VectorStrokeContent>(&object.content)) {
        if (!validStrokeRecord(vector->stroke, false)) return false;
    }
    if (const auto* dab = std::get_if<DabStrokeContent>(&object.content)) {
        if (!validStrokeRecord(dab->stroke, true)) return false;
    }
    if (const auto* path = std::get_if<VectorPathContent>(&object.content)) {
        if (!validVectorPath(path->geometry)) return false;
        const bool styled=std::any_of(object.properties.entries.begin(),object.properties.entries.end(),[](const auto& p){return std::holds_alternative<SketchStyleV1>(p.value)||(std::holds_alternative<FillStyleValue>(p.value)&&std::holds_alternative<PatternFillV1>(std::get<FillStyleValue>(p.value)));});
        if(styled&&!validateSketchVectorPath(path->geometry))return false;
    }
    if (const auto* shape = std::get_if<ShapeContent>(&object.content)) {
        if (!validShapeForVersion(*shape, object.kind_version)) return false;
        if(shape->shape_kind!=1&&shape->shape_kind!=3&&std::any_of(object.properties.entries.begin(),object.properties.entries.end(),[](const auto& p){return p.field_id==0x103U;}))return false;
    }
    if (const auto* image = std::get_if<ImageContent>(&object.content)) {
        if (!validImage(*image)) return false;
    }
    if (const auto* rich = std::get_if<RichTextContent>(&object.content)) {
        if (!validRichTextDocument(rich->document) || !canvas::semantic::validRichTextLayoutState(object.kind_version,*rich)) return false;
    }
    if (const auto* connector = std::get_if<ConnectorContent>(&object.content)) {
        if (!validConnector(*connector) || connectorKindVersion(connector->routing) != object.kind_version)
            return false;
    }
    if(const auto* compact=std::get_if<CompactStrokeContent>(&object.content))
        if(object.kind!=ObjectKind::kVectorStroke||object.kind_version!=3U||!validCompactStroke(compact->stroke))return false;
    if (const auto* brush = std::get_if<BrushStrokeContent>(&object.content)) {
        if (object.kind != ObjectKind::kVectorStroke || object.kind_version != 2U) return false;
        if (brush->stroke.snapshot.snapshot_version != 2U || brush->stroke.snapshot.profile_id == 0U ||
            brush->stroke.confirmed_samples.empty() || brush->stroke.vector_output.outline.empty()) return false;
        for (const auto& sample : brush->stroke.confirmed_samples) {
            if (!finiteVec(sample.position) || (sample.pressure.has_value() && !std::isfinite(*sample.pressure))) return false;
        }
        for (const auto& point : brush->stroke.vector_output.outline) if (!finiteVec(point)) return false;
    }
    if (const auto* dab = std::get_if<DabBrushStrokeContent>(&object.content)) {
        if (object.kind != ObjectKind::kDabStroke || object.kind_version != 2U ||
            dab->stroke.snapshot.snapshot_version != 2U ||
            (dab->stroke.snapshot.profile_id != 3U && dab->stroke.snapshot.profile_id != 4U) ||
            (dab->stroke.snapshot.profile_id == 3U &&
             (dab->stroke.snapshot.package_revision < 2U ||
              dab->stroke.snapshot.package_revision > 4U)) ||
            dab->stroke.confirmed_samples.empty() || dab->stroke.dab_output.dabs.empty() ||
            dab->stroke.dab_digest == 0U) return false;
        for (const auto& sample : dab->stroke.confirmed_samples) {
            if (!finiteVec(sample.position) ||
                (sample.pressure.has_value() && !std::isfinite(*sample.pressure))) return false;
        }
        for (const auto& mark : dab->stroke.dab_output.dabs) {
            if (!finiteVec(mark.center) || !std::isfinite(mark.size) || mark.size <= 0.0 ||
                !std::isfinite(mark.rotation) || !std::isfinite(mark.opacity) ||
                mark.opacity < 0.0F || mark.opacity > 1.0F) return false;
        }
    }
    if (const auto* sticky = std::get_if<StickyContent>(&object.content)) {
        if (!std::isfinite(sticky->width) || sticky->width <= 0.0 ||
            !std::isfinite(sticky->height) || sticky->height <= 0.0) return false;
    }
    if (!object.erase_masks.empty() && object.kind != ObjectKind::kVectorStroke &&
        object.kind != ObjectKind::kDabStroke) return false;
    return true;
}

bool validPatch(const PropertyPatch& patch) noexcept {
    if (!validId(patch.object_id)) return false;
    const auto* value = std::get_if<PropertyValue>(&patch.value);
    switch (patch.action) {
        case PropertyPatchAction::kSet:
            return value != nullptr && validPropertyValue(patch.field_id, *value);
        case PropertyPatchAction::kClear:
            return value == nullptr && patch.field_id != 0U &&
                   (patch.field_id == 0x00000001U || patch.field_id == 0x00000002U ||
                    patch.field_id == 0x00000003U || patch.field_id == 0x00000004U ||
                    patch.field_id == 0x00000100U || patch.field_id == 0x00000101U ||
                    patch.field_id == 0x00000200U || patch.field_id == 0x00000201U || patch.field_id == 0x102U || patch.field_id == 0x103U);
        case PropertyPatchAction::kInvalid:
            return false;
    }
    return false;
}

bool validTableEditChange(const EditTableOp& edit) {
    const auto& before=edit.expected;const auto& after=edit.replacement;
    const auto inserted=[](const TableContent& a,const TableContent& b){
        if(a.grid!=b.grid)return false;
        const bool row=b.rows.size()==a.rows.size()+1&&b.columns==a.columns;
        const bool col=b.columns.size()==a.columns.size()+1&&b.rows==a.rows;
        if(!row&&!col)return false;
        const auto& small=row?a.rows:a.columns;const auto& large=row?b.rows:b.columns;
        std::size_t matched=0;for(const auto& item:large)if(matched<small.size()&&item==small[matched])++matched;
        if(matched!=small.size())return false;
        for(std::size_t i=0;i<a.cells.size();++i){const auto j=tableCellIndex(b,a.rows[i/a.columns.size()].id,a.columns[i%a.columns.size()].id);if(!j||a.cells[i]!=b.cells[*j])return false;}return true;
    };
    if(edit.action==TableEditKind::kInsert)return inserted(before,after);
    if(edit.action==TableEditKind::kRemove)return inserted(after,before);
    if(edit.action==TableEditKind::kResize){
        if(before.grid!=after.grid||before.rows.size()!=after.rows.size()||before.columns.size()!=after.columns.size())return false;
        std::size_t changes=0;const auto axes=[&](const auto& a,const auto& b){for(std::size_t i=0;i<a.size();++i){if(a[i].id!=b[i].id)return false;if(a[i].size!=b[i].size)++changes;}return true;};
        if(!axes(before.rows,after.rows)||!axes(before.columns,after.columns)||changes>1)return false;
        for(std::size_t i=0;i<before.cells.size();++i) {
            if(before.cells[i].fill!=after.cells[i].fill||before.cells[i].text.document!=after.cells[i].text.document) return false;
        }
        return true;
    }
    if(before.rows!=after.rows||before.columns!=after.columns)return false;
    if(edit.action==TableEditKind::kGridStyle)return before.cells==after.cells;
    if(before.grid!=after.grid)return false;
    if (edit.action == TableEditKind::kFill) {
        const auto uniform = [](const TableContent& table) {
            return std::all_of(table.cells.begin(), table.cells.end(),
                [&](const auto& cell) { return cell.fill == table.cells.front().fill; });
        };
        return (uniform(before) || uniform(after)) &&
            std::equal(before.cells.begin(), before.cells.end(), after.cells.begin(),
                [](const auto& a, const auto& b) { return a.text == b.text; });
    }
    if (edit.action == TableEditKind::kClearContent) {
        const auto isCleared = [](const TableContent& original, const TableContent& cleared) {
            return std::equal(original.cells.begin(), original.cells.end(), cleared.cells.begin(),
                [](const auto& a, const auto& b) {
                    if (a.fill != b.fill || a.text.layout != b.text.layout) return false;
                    auto blank = a.text;
                    clearTableCellText(blank);
                    return blank == b.text;
                });
        };
        return isCleared(before, after) || isCleared(after, before);
    }
    std::size_t changes=0;
    const auto plain=[](const RichTextContent& t){std::string text;bool first=true;for(const auto& p:t.document.paragraphs){if(!first)text+='\n';first=false;for(const auto& r:p.runs)text+=r.text;}return text;};
    for(std::size_t i=0;i<before.cells.size();++i){const auto& a=before.cells[i];const auto& b=after.cells[i];if(a==b)continue;if(++changes>1||a.text.layout!=b.text.layout)return false;
        if(edit.action==TableEditKind::kText){if(a.fill!=b.fill)return false;}
        else if(edit.action==TableEditKind::kCellStyle){if(plain(a.text)!=plain(b.text))return false;}
        else return false;
    }
    return true;
}
bool allUnique(std::vector<ObjectId> values) {
    std::sort(values.begin(), values.end());
    return std::adjacent_find(values.begin(), values.end()) == values.end();
}

ValidationResult invalidCollection() noexcept {
    return {ValidationIssue::kInvalidCollection};
}

ValidationResult invalidObjectKind() noexcept {
    return {ValidationIssue::kInvalidObjectKind};
}

ValidationResult invalidPropertyPatch() noexcept {
    return {ValidationIssue::kInvalidPropertyPatch};
}

} // namespace

bool propertyAppliesToObjectKind(ObjectKind kind,std::uint32_t fieldId) noexcept {
    return fieldAppliesToObjectKind(kind,fieldId);
}

bool internal::validateTableContent(const TableContent& t) noexcept {
    if(t.rows.empty()||t.columns.empty()||t.rows.size()>64||t.columns.size()>64||t.rows.size()*t.columns.size()>1024||t.cells.size()!=t.rows.size()*t.columns.size())return false;
    const auto axes=[](const auto& values){for(std::size_t i=0;i<values.size();++i){const auto& a=values[i];if(a.id.isZero()||!std::isfinite(a.size)||a.size<24||a.size>16384)return false;for(std::size_t j=0;j<i;++j)if(values[j].id==a.id)return false;}return true;};
    if(!axes(t.rows)||!axes(t.columns)||t.grid.version!=1||!validColor(t.grid.color)||!std::isfinite(t.grid.width)||t.grid.width<0||t.grid.width>16)return false;
    std::size_t bytes=0;
    for(std::size_t i=0;i<t.cells.size();++i){const auto& c=t.cells[i];if(!validColor(c.fill)||!validRichTextDocument(c.text.document)||!validRichTextLayoutState(3,c.text)||!c.text.layout||c.text.layout->wrap_width!=t.columns[i%t.columns.size()].size-12)return false;
        for(const auto& p:c.text.document.paragraphs)for(const auto& r:p.runs){if(!r.style.font_resource_id||r.style.font_size<1||r.style.font_size>512)return false;bytes+=r.text.size();if(bytes>1048576)return false;}}
    return true;
}
bool internal::validateSectionContent(const SectionContent& content) noexcept {
    return validSection(content);
}

bool internal::validateObjectRecord(const ObjectRecord& object) noexcept {
    return validObjectRecordStructure(object);
}

bool internal::validateDesignObjectRecord(const ObjectRecord& object) {
    return validObjectRecordStructure(object, true);
}

ValidationResult validateEnvelope(
    const Operation& operation,
    const OperationFieldPresence& presence) noexcept {
    if (operation.id.isZero() || operation.document_id.isZero()) {
        return {ValidationIssue::kInvalidId};
    }
    const auto isNewBrush = [](const ObjectRecord& object) noexcept {
        return (object.kind == ObjectKind::kVectorStroke && object.kind_version == 2U &&
                std::holds_alternative<BrushStrokeContent>(object.content)) ||
               (object.kind == ObjectKind::kDabStroke && object.kind_version == 2U &&
                std::holds_alternative<DabBrushStrokeContent>(object.content));
    };
    bool containsCompact = false;
    bool onlyCompact = true;
    bool containsNewBrush = false;
    bool containsLegacyStroke = false;
    bool containsOther = false;
    const auto classify = [&](const ObjectRecord& object) noexcept {
        const bool compact=object.kind==ObjectKind::kVectorStroke&&object.kind_version==3U&&std::holds_alternative<CompactStrokeContent>(object.content);
        containsCompact|=compact;onlyCompact&=compact;
        const bool newBrush = isNewBrush(object);
        const bool legacyStroke = object.kind == ObjectKind::kVectorStroke &&
                                  object.kind_version == 1U &&
                                  std::holds_alternative<VectorStrokeContent>(object.content);
        containsNewBrush |= newBrush;
        containsLegacyStroke |= legacyStroke;
        containsOther |= !newBrush && !legacyStroke;
    };
    std::visit([&](const auto& payload) {
        using Payload = std::decay_t<decltype(payload)>;
        if constexpr (std::is_same_v<Payload, AddStrokeOp>) {
            classify(payload.object);
        } else if constexpr (std::is_same_v<Payload, InsertObjectsOp> ||
                             std::is_same_v<Payload, RestoreObjectsOp>) {
            for (const auto& object : payload.objects) classify(object);
        } else if constexpr (std::is_same_v<Payload, SplitStrokesOp>) {
            for (const auto& split : payload.splits)
                for (const auto& object : split.replacements) classify(object);
        }
    }, operation.payload);
    if (!presence.schema_version || !presence.payload_version || operation.schema_version != 1U ||
        (operation.payload_version != 1U &&
         !(containsNewBrush && !containsLegacyStroke && !containsOther &&
           operation.payload_version == 2U) &&
         !(containsCompact&&onlyCompact&&operation.payload_version==3U))) {
        return {ValidationIssue::kUnsupportedVersion};
    }
    return {};
}

ValidationResult validatePayloadStructure(const Operation& operation) noexcept try {
    const auto geometry = geometryUnits(operation.payload);
    if (geometry.issue != ValidationIssue::kNone) return {geometry.issue};
    return std::visit(
        [](const auto& payload) -> ValidationResult {
            using Payload = std::decay_t<decltype(payload)>;
            if constexpr (std::is_same_v<Payload, InsertObjectsOp> ||
                          std::is_same_v<Payload, RestoreObjectsOp>) {
                if (!validCanonicalSet(payload.objects, [](const ObjectRecord& object) { return object.id; })) {
                    return invalidCollection();
                }
                for (const auto& object : payload.objects) {
                    if (!internal::validateObjectRecord(object)) return invalidObjectKind();
                }
            } else if constexpr (std::is_same_v<Payload, DeleteObjectsOp>) {
                if (!validCanonicalSet(payload.object_ids, [](const ObjectId& value) { return value; })) {
                    return invalidCollection();
                }
            } else if constexpr (std::is_same_v<Payload, SetPlacementsOp>) {
                if (!validCanonicalSet(payload.items, [](const PlacementItem& item) { return item.object_id; })) {
                    return invalidCollection();
                }
                for (const auto& item : payload.items) {
                    if (!item.placement.order_key.isValid() ||
                        (item.placement.parent_id.has_value() && !validId(*item.placement.parent_id))) {
                        return invalidCollection();
                    }
                }
            } else if constexpr (std::is_same_v<Payload, SetTransformsOp>) {
                if (!validCanonicalSet(payload.items, [](const TransformItem& item) { return item.object_id; })) {
                    return invalidCollection();
                }
                for (const auto& item : payload.items) {
                    if (!validTransform2D(item.transform)) return {ValidationIssue::kInvalidLeaf};
                }
            } else if constexpr (std::is_same_v<Payload, PatchPropertiesOp>) {
                if (payload.patches.empty() || payload.patches.size() > kMaxKeyedBatchItems) return invalidCollection();
                for (std::size_t index = 0; index < payload.patches.size(); ++index) {
                    const auto& patch = payload.patches[index];
                    if (!validPatch(patch)) return invalidPropertyPatch();
                    if (index > 0U) {
                        const auto& previous = payload.patches[index - 1U];
                        const bool ordered = previous.object_id < patch.object_id ||
                                             (previous.object_id == patch.object_id &&
                                              previous.field_id < patch.field_id);
                        if (!ordered) return invalidCollection();
                    }
                }
            } else if constexpr (std::is_same_v<Payload, SetObjectSizeOp>) {
                if (!validCanonicalSet(payload.items, [](const ObjectSizeItem& item) { return item.object_id; })) {
                    return invalidCollection();
                }
                for (const auto& item : payload.items) {
                    if (!std::isfinite(item.width) || item.width <= 0.0 ||
                        !std::isfinite(item.height) || item.height <= 0.0) return {ValidationIssue::kInvalidLeaf};
                }
            } else if constexpr (std::is_same_v<Payload, SetVectorPathGeometryOp> ||
                                 std::is_same_v<Payload, SetImageContentOp> ||
                                 std::is_same_v<Payload, EditRichTextOp> ||
                                 std::is_same_v<Payload, SetConnectorContentOp>) {
                if (!validId(payload.object_id)) return invalidCollection();
                if constexpr (std::is_same_v<Payload, SetVectorPathGeometryOp>) {
                    if (payload.geometry.commands.size() > kMaxGeometryElements ||
                        !validVectorPath(payload.geometry)) return {ValidationIssue::kInvalidLeaf};
                }
                if constexpr (std::is_same_v<Payload, SetImageContentOp>) {
                    if (!validImage(payload.content)) return {ValidationIssue::kInvalidLeaf};
                }
                if constexpr (std::is_same_v<Payload, EditRichTextOp>) {
                    if (!validRichTextDelta(payload.delta)) return {ValidationIssue::kInvalidLeaf};
                }
                if constexpr (std::is_same_v<Payload, SetConnectorContentOp>) {
                    if (!validConnector(payload.content)) return {ValidationIssue::kInvalidLeaf};
                }
            } else if constexpr (std::is_same_v<Payload, EditTableOp>) {
                if(!validId(payload.object_id)||!isKnownTableEditKind(static_cast<unsigned>(payload.action))||!internal::validateTableContent(payload.expected)||!internal::validateTableContent(payload.replacement)||!validTableEditChange(payload))return {ValidationIssue::kInvalidLeaf};
            } else if constexpr (std::is_same_v<Payload, SetDocumentBackgroundOp>) {
                if (!foundation::validDocumentBackground(payload.value)) return {ValidationIssue::kInvalidLeaf};
            } else if constexpr (std::is_same_v<Payload, SetSectionContentOp> || std::is_same_v<Payload, EditContainerTopologyOp>) {
                if (!internal::validateContainerOperation(payload)) return invalidCollection();
            } else if constexpr (std::is_same_v<Payload, UpdateResourceManifestOp>) {
                if (payload.upserts.empty() && payload.removes.empty() && payload.reactivations.empty()) return invalidCollection();
                if (payload.upserts.size() > kMaxKeyedBatchItems || payload.removes.size() > kMaxKeyedBatchItems || payload.reactivations.size() > kMaxKeyedBatchItems) return invalidCollection();
                for (const auto& entry : payload.upserts) if (!validateResourceManifestEntry(entry)) return {ValidationIssue::kInvalidLeaf};
                for (const auto& id : payload.removes) if (!validId(id.value)) return invalidCollection();
                // Continue to the common success return below.
            } else if constexpr (std::is_same_v<Payload, AddStrokeOp>) {
                if (!internal::validateObjectRecord(payload.object)) return invalidObjectKind();
            } else if constexpr (std::is_same_v<Payload, SplitStrokesOp>) {
                if (!validCanonicalSet(payload.splits, [](const StrokeSplit& split) { return split.source_stroke_id; })) {
                    return invalidCollection();
                }
                std::vector<ObjectId> replacement_ids;
                for (const auto& split : payload.splits) {
                    if (!validCanonicalSet(split.replacements, [](const ObjectRecord& object) { return object.id; })) {
                        return invalidCollection();
                    }
                    for (const auto& replacement : split.replacements) {
                        if (!internal::validateObjectRecord(replacement)) return invalidObjectKind();
                        replacement_ids.push_back(replacement.id);
                    }
                }
                if (!allUnique(std::move(replacement_ids))) return invalidCollection();
            } else if constexpr (std::is_same_v<Payload, AddEraseMasksOp>) {
                if (!validCanonicalSet(payload.items, [](const EraseMaskAddItem& item) { return item.object_id; })) {
                    return invalidCollection();
                }
                std::vector<ObjectId> mask_ids;
                for (const auto& item : payload.items) {
                    if (!validCanonicalSet(item.masks, [](const EraseMaskRecord& mask) { return mask.id; }) ||
                        item.masks.size() > kMaxEraseMasksPerObject) {
                        return invalidCollection();
                    }
                    for (const auto& mask : item.masks) {
                        if (!validEraseGeometry(mask.geometry)) return {ValidationIssue::kInvalidLeaf};
                        mask_ids.push_back(mask.id);
                    }
                }
                if (!allUnique(std::move(mask_ids))) return invalidCollection();
            } else if constexpr (std::is_same_v<Payload, RemoveEraseMasksOp>) {
                if (!validCanonicalSet(payload.items, [](const EraseMaskRemoveItem& item) { return item.object_id; })) {
                    return invalidCollection();
                }
                for (const auto& item : payload.items) {
                    if (!validCanonicalSet(item.mask_ids, [](const ObjectId& value) { return value; })) {
                        return invalidCollection();
                    }
                }
            } else if constexpr (std::is_same_v<Payload, EditDesignStateOpV1>) {
                const auto validState = [](const std::optional<DesignStateV1>& state) {
                    if (!state) return true;
                    if (!internal::validDesignStateSyntax(*state)) return false;
                    for (const auto& definition : state->definitions)
                        for (const auto& object : definition.source_objects)
                            if (!internal::validateDesignObjectRecord(object)) return false;
                    return true;
                };
                const bool changesState = payload.before != payload.after || std::any_of(payload.objects.begin(),
                    payload.objects.end(), [](const auto& item) { return item.before != item.after; });
                if (!validState(payload.before) || !validState(payload.after) || !changesState ||
                    (payload.inverse_of_operation_id && payload.inverse_of_operation_id->isZero()) ||
                    (!payload.text_transitions.empty() && !validCanonicalSet(payload.text_transitions,
                        [](const auto& item) { return internal::designTextOwnerKey(item.owner); })) ||
                    (!payload.objects.empty() && !validCanonicalSet(payload.objects, [](const auto& item) { return item.object_id; })))
                    return {ValidationIssue::kInvalidCollection};
                std::size_t repairCount = 0, stepCount = 0, insertedBytes = 0;
                for (const auto& transition : payload.text_transitions) {
                    if (transition.repairs.size() > 65535 - repairCount || transition.delta.steps.size() > 4096 - stepCount ||
                        !internal::validDesignTextTransition(transition) || !validRichTextDelta(transition.delta))
                        return {ValidationIssue::kInvalidLeaf};
                    repairCount += transition.repairs.size();
                    stepCount += transition.delta.steps.size();
                    for (const auto& step : transition.delta.steps) {
                        if (std::holds_alternative<RestoreRichTextStateStep>(step) && !payload.inverse_of_operation_id)
                            return {ValidationIssue::kInvalidLeaf};
                        if (const auto* insert = std::get_if<InsertTextStep>(&step)) {
                            if (insert->text.size() > kMaxRichTextInsertBytes - insertedBytes) return {ValidationIssue::kInvalidLeaf};
                            insertedBytes += insert->text.size();
                        }
                    }
                }
                std::vector<ObjectId> guardedObjects;
                for (const auto& transition : payload.text_transitions)
                    if (!transition.owner.definition_id) guardedObjects.push_back(transition.owner.object_id);
                std::sort(guardedObjects.begin(), guardedObjects.end());
                for (const auto& item : payload.objects) {
                    const bool guardedText = payload.inverse_of_operation_id ||
                        std::binary_search(guardedObjects.begin(), guardedObjects.end(), item.object_id);
                    if ((!item.before && !item.after) ||
                        (item.before && (item.before->id != item.object_id || !internal::validateDesignObjectRecord(*item.before))) ||
                        (item.after && (item.after->id != item.object_id || !internal::validateDesignObjectRecord(*item.after))) ||
                        (item.before && item.after && *item.before == *item.after && !guardedText)) return {ValidationIssue::kInvalidLeaf};
                }
            }
            return {};
        },
        operation.payload);
} catch(const std::bad_alloc&) {
    return {ValidationIssue::kInvalidCollection};
}

bool validateSketchVectorPath(const VectorPathGeometry& path) noexcept {
    if(path.commands.size()>4096 || !validVectorPath(path))return false;
    const auto point=[](Vec2 p){return std::abs(p.x)<=1e7&&std::abs(p.y)<=1e7;};
    for(const auto& c:path.commands)if(!std::visit([&](const auto& v){using T=std::decay_t<decltype(v)>;if constexpr(std::is_same_v<T,MoveTo>)return point(v.point);else if constexpr(std::is_same_v<T,ClosePath>)return true;else if constexpr(std::is_same_v<T,QuadTo>)return point(v.control)&&point(v.end);else if constexpr(std::is_same_v<T,CubicTo>)return point(v.control1)&&point(v.control2)&&point(v.end);else return point(v.end);},c))return false;
    return true;
}

} // namespace canvas::semantic
