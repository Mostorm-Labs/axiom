#include "canvas/semantic/operation_state_validator.hpp"

#include "canvas/semantic/operation.hpp"
#include "object_record_semantics_internal.hpp"

namespace canvas::semantic {
namespace {

[[nodiscard]] bool supportsRule(StateRule rule, ObjectKind kind) noexcept {
    switch (rule) {
        case StateRule::kCreateAbsent:
        case StateRule::kEditExisting:
        case StateRule::kPlacementTarget:
        case StateRule::kTransformTarget:
            return true;
        case StateRule::kSizeTarget:
            return kind == ObjectKind::kShape || kind == ObjectKind::kImage || kind == ObjectKind::kSticky;
        case StateRule::kVectorPathTarget:
            return kind == ObjectKind::kVectorPath;
        case StateRule::kImageTarget:
            return kind == ObjectKind::kImage;
        case StateRule::kStrokeTarget:
            return kind == ObjectKind::kVectorStroke || kind == ObjectKind::kDabStroke;
        case StateRule::kRichTextTarget:
            return kind == ObjectKind::kRichText || kind == ObjectKind::kShape;
        case StateRule::kConnectorTarget:
            return kind == ObjectKind::kConnector;
    }
    return false;
}

[[nodiscard]] bool supportsField(ObjectKind kind, std::uint32_t field_id) noexcept {
    if (kind == ObjectKind::kTable) return (field_id>=1U && field_id<=4U) || field_id==0x102U;
    if (kind == ObjectKind::kSection) return field_id == 0x3U || field_id == 0x100U || field_id==0x101U || field_id==0x102U;
    switch (field_id) {
        case 0x00000001U:
        case 0x00000002U:
            return true;
        case 0x00000003U:
        case 0x00000004U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kImage ||
                   kind == ObjectKind::kVectorPath || kind == ObjectKind::kRichText ||
                   kind == ObjectKind::kConnector || kind == ObjectKind::kSticky;
        case 0x00000100U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kVectorPath ||
                   kind == ObjectKind::kSticky;
        case 0x00000101U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kVectorPath ||
                   kind == ObjectKind::kConnector || kind == ObjectKind::kSticky;
        case 0x103U: return kind==ObjectKind::kShape||kind==ObjectKind::kConnector;
        case 0x102U:
            return kind == ObjectKind::kShape || kind == ObjectKind::kConnector || kind == ObjectKind::kSticky || kind == ObjectKind::kVectorPath;
        case 0x00000200U:
        case 0x00000201U:
            return kind == ObjectKind::kConnector;
        default:
            return false;
    }
}

[[nodiscard]] bool valueMatchesField(std::uint32_t field_id, const PropertyValue& value) noexcept {
    switch (field_id) {
        case 0x00000001U:
        case 0x00000002U:
            return std::holds_alternative<bool>(value);
        case 0x00000003U:
            return std::holds_alternative<float>(value);
        case 0x00000004U:
            return std::holds_alternative<BlendModeValue>(value);
        case 0x00000100U:
            return std::holds_alternative<FillStyleValue>(value);
        case 0x00000101U:
            return std::holds_alternative<StrokeStyleValue>(value);
        case 0x103U: return std::holds_alternative<CornerStyleV1>(value);
        case 0x102U: return std::holds_alternative<SketchStyleV1>(value);
        case 0x00000200U:
        case 0x00000201U:
            return std::holds_alternative<ConnectorDecorationValue>(value);
        default:
            return false;
    }
}

[[nodiscard]] StatefulResult invalid(StatefulIssue issue) noexcept {
    return StatefulResult{issue};
}

} // namespace

StatefulResult requireExisting(const StagedObjectView& staged, ObjectId id) {
    return staged.find(id) == nullptr ? invalid(StatefulIssue::kObjectMissing) : StatefulResult{};
}

StatefulResult requireAbsent(const StagedObjectView& staged, ObjectId id) {
    return staged.find(id) == nullptr ? StatefulResult{} : invalid(StatefulIssue::kObjectAlreadyExists);
}

StatefulResult requireKindVersion(
    const ObjectRecord& record, ObjectKind kind, std::uint32_t kind_version) {
    if (!isKnownObjectKind(record.kind) || !isKnownObjectKind(kind)) {
        return invalid(StatefulIssue::kInvalidKindVersion);
    }
    const bool compact = kind == ObjectKind::kVectorStroke && kind_version == 3U &&
                          std::holds_alternative<CompactStrokeContent>(record.content);
    const bool brush_v2 = kind == ObjectKind::kVectorStroke && kind_version == 2U &&
                          std::holds_alternative<BrushStrokeContent>(record.content);
    const bool dab_v2 = kind == ObjectKind::kDabStroke && kind_version == 2U &&
                        std::holds_alternative<DabBrushStrokeContent>(record.content);
    const bool shape_v2 = kind == ObjectKind::kShape && kind_version == 2U &&
                          std::holds_alternative<ShapeContent>(record.content);
    const bool connector_v2 = kind == ObjectKind::kConnector && kind_version == 2U &&
                              std::holds_alternative<ConnectorContent>(record.content);
    const bool shape_label_version = kind == ObjectKind::kShape && (kind_version == 3U || kind_version == 4U) &&
                          std::holds_alternative<ShapeContent>(record.content);
    if (record.kind != kind || record.kind_version != kind_version ||
        (!compact && !brush_v2 && !dab_v2 && !shape_v2 && !shape_label_version && !connector_v2 && !(kind==ObjectKind::kRichText && (kind_version==2U || kind_version==3U)) && kind_version != 1U)) {
        return invalid(StatefulIssue::kInvalidKindVersion);
    }
    return StatefulResult{};
}

StatefulResult requirePropertyApplicability(
    const ObjectRecord& record, std::uint32_t field_id, const PropertyValue* value) {
    const auto validRecord = validateRecordStateForOperation(record, StateRule::kEditExisting);
    if (!validRecord.ok()) return validRecord;
    if(field_id==0x103U&&record.kind==ObjectKind::kShape){const auto* shape=std::get_if<ShapeContent>(&record.content);if(!shape||(shape->shape_kind!=1&&shape->shape_kind!=3))return invalid(StatefulIssue::kInvalidApplicability);}
    if (!supportsField(record.kind, field_id) ||
        (value && record.kind != ObjectKind::kShape && internal::hasRetainedPaint(*value))) {
        return invalid(StatefulIssue::kInvalidApplicability);
    }
    return value == nullptr || valueMatchesField(field_id, *value)
               ? StatefulResult{}
               : invalid(StatefulIssue::kInvalidApplicability);
}

StatefulResult validateRecordStateForOperation(const ObjectRecord& record, StateRule rule) {
    if (!isKnownObjectKind(record.kind) ||
        (record.kind_version != 1U &&
         !(record.kind == ObjectKind::kRichText && (record.kind_version == 2U || record.kind_version == 3U) && std::holds_alternative<RichTextContent>(record.content)) &&
         !(record.kind == ObjectKind::kConnector && record.kind_version == 2U && std::holds_alternative<ConnectorContent>(record.content)) &&
         !(record.kind == ObjectKind::kShape && record.kind_version >= 2U && record.kind_version <= 4U &&
           std::holds_alternative<ShapeContent>(record.content)) &&
         !(record.kind == ObjectKind::kVectorStroke && record.kind_version == 3U && std::holds_alternative<CompactStrokeContent>(record.content)) &&
         !(record.kind == ObjectKind::kVectorStroke && record.kind_version == 2U &&
           std::holds_alternative<BrushStrokeContent>(record.content)) &&
         !(record.kind == ObjectKind::kDabStroke && record.kind_version == 2U &&
           std::holds_alternative<DabBrushStrokeContent>(record.content)))) {
        return invalid(StatefulIssue::kInvalidKindVersion);
    }
    return supportsRule(rule, record.kind) ? StatefulResult{}
                                           : invalid(StatefulIssue::kInvalidApplicability);
}

} // namespace canvas::semantic
