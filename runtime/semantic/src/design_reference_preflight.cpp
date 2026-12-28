#include "design_reference_preflight.hpp"
#include "design_state_resources.hpp"
#include "design_target_preflight.hpp"
#include "design_text_range_transform.hpp"
#include "design_value_validation.hpp"
#include "frame_document_preflight.hpp"
#include "object_record_semantics_internal.hpp"
#include "text_range_work.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include "canvas/semantic/connector_validation.hpp"
#include "canvas/semantic/operation_state_validator.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/validator.hpp"

#include <algorithm>
#include <limits>
#include <map>

namespace canvas::semantic::internal {
namespace {
using RecordMap = std::map<ObjectId, const ObjectRecord*>;
using DefMap = std::map<ObjectId, RecordMap>;

class ScopeStore final : public ObjectStore {
 public:
    explicit ScopeStore(std::span<const ObjectRecord> records) : records_(records) {
        for (const auto& record : records) byId_.emplace(record.id, &record);
    }
    std::size_t size() const noexcept override { return records_.size(); }
    bool contains(const ObjectId& id) const noexcept override { return byId_.contains(id); }
    const ObjectRecord* find(const ObjectId& id) const noexcept override {
        const auto it = byId_.find(id);
        return it == byId_.end() ? nullptr : it->second;
    }
    std::vector<ObjectRecord> allObjects() const override {
        std::vector<ObjectRecord> result;
        result.reserve(records_.size());
        for (const auto& [id, record] : byId_) { (void)id; result.push_back(*record); }
        return result;
    }
    std::vector<ObjectRecord> children(const std::optional<ObjectId>& parent) const override {
        std::vector<ObjectRecord> result;
        for (const auto& record : records_) if (record.placement.parent_id == parent) result.push_back(record);
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
            if (a.placement.order_key != b.placement.order_key) return a.placement.order_key < b.placement.order_key;
            return a.id < b.id;
        });
        return result;
    }
 private:
    std::span<const ObjectRecord> records_;
    RecordMap byId_;
};

std::optional<ObjectId> invalidConnector(std::span<const ObjectRecord> objects) {
    if (std::none_of(objects.begin(), objects.end(), [](const auto& object) {
            return std::holds_alternative<ConnectorContent>(object.content);
        })) return std::nullopt;
    ScopeStore scope(objects);
    StagedObjectView staged(scope);
    for (const auto& object : objects)
        if (const auto* connector = std::get_if<ConnectorContent>(&object.content);
            connector && !validateConnectorReferences(staged, *connector).ok()) return object.id;
    return std::nullopt;
}

std::optional<ObjectId> invalidHierarchy(std::span<const ObjectRecord> objects) {
    std::map<ObjectId, std::size_t> indices;
    for (std::size_t i = 0; i < objects.size(); ++i) indices.emplace(objects[i].id, i);
    std::map<ObjectId, std::size_t> stickyChildren;
    for (const auto& object : objects) {
        if (!object.placement.parent_id) continue;
        const auto parent = indices.find(*object.placement.parent_id);
        if (parent == indices.end()) return object.id;
        const auto kind = objects[parent->second].kind;
        if (kind == ObjectKind::kGroup || kind == ObjectKind::kSection || kind == ObjectKind::kFrame) continue;
        if (kind != ObjectKind::kSticky || object.kind != ObjectKind::kRichText ||
            ++stickyChildren[*object.placement.parent_id] > 1) return object.id;
    }
    std::vector<unsigned char> color(objects.size(), 0);
    std::vector<std::size_t> path;
    for (std::size_t start = 0; start < objects.size(); ++start) {
        if (color[start] != 0) continue;
        path.clear();
        auto current = start;
        while (color[current] == 0) {
            color[current] = 1;
            path.push_back(current);
            const auto parent = objects[current].placement.parent_id;
            if (!parent) break;
            current = indices.at(*parent);
        }
        if (color[current] == 1 && objects[current].placement.parent_id)
            return objects[current].id;
        for (const auto item : path) color[item] = 2;
    }
    return std::nullopt;
}

const ObjectRecord* targetRecord(const DesignTarget& target, const RecordMap& records, const DefMap& definitions) {
    const auto owner = records.find(target.object_id);
    if (owner == records.end()) return nullptr;
    if (!target.instance_source) return owner->second;
    const auto* current = std::get_if<ComponentInstanceContentV1>(&owner->second->content);
    if (!current || target.instance_source->empty()) return nullptr;
    ObjectId definition = current->definition_id;
    const ObjectRecord* result = nullptr;
    for (std::size_t i = 0; i < target.instance_source->size(); ++i) {
        const auto& step = (*target.instance_source)[i];
        const auto def = definitions.find(definition);
        if (step.definition_id != definition || def == definitions.end()) return nullptr;
        const auto found = def->second.find(step.source_object_id);
        if (found == def->second.end()) return nullptr;
        result = found->second;
        if (i + 1 != target.instance_source->size()) {
            const auto* nested = std::get_if<ComponentInstanceContentV1>(&result->content);
            if (!nested) return nullptr;
            definition = nested->definition_id;
        }
    }
    return result;
}

bool targetHasColor(const ObjectRecord& record, std::uint32_t field) {
    if (!requirePropertyApplicability(record, field, nullptr).ok()) return false;
    const PropertyValue* value = nullptr;
    for (const auto& entry : record.properties.entries) {
        if (entry.field_id == field) { value = &entry.value; break; }
    }
    const auto fallback = propertyDefaultValue(record.kind, field);
    if (!value && fallback) value = &*fallback;
    if (!value) return false;
    if (field == 0x100U) {
        const auto* fill = std::get_if<FillStyleValue>(value);
        return fill && (std::holds_alternative<SolidFill>(*fill) || std::holds_alternative<PatternFillV1>(*fill));
    }
    const auto* stroke = std::get_if<StrokeStyleValue>(value);
    return stroke && std::holds_alternative<SolidStroke>(*stroke);
}

const RichTextContent* textContainer(const ObjectRecord& record, const TextContainer& container) {
    if (container.kind == TextContainerKind::kTextObject && record.kind == ObjectKind::kRichText)
        return std::get_if<RichTextContent>(&record.content);
    if (container.kind == TextContainerKind::kShapeLabel && record.kind == ObjectKind::kShape) {
        const auto* shape = std::get_if<ShapeContent>(&record.content);
        return shape && shape->label ? &*shape->label : nullptr;
    }
    if (container.kind != TextContainerKind::kTableCell || record.kind != ObjectKind::kTable ||
        !container.row_id || !container.column_id) return nullptr;
    const auto* table = std::get_if<TableContent>(&record.content);
    if (!table || table->columns.empty()) return nullptr;
    const auto row = std::find_if(table->rows.begin(), table->rows.end(), [&](const auto& item) { return item.id == *container.row_id; });
    const auto column = std::find_if(table->columns.begin(), table->columns.end(), [&](const auto& item) { return item.id == *container.column_id; });
    if (row == table->rows.end() || column == table->columns.end()) return nullptr;
    const auto r = static_cast<std::size_t>(row - table->rows.begin());
    const auto c = static_cast<std::size_t>(column - table->columns.begin());
    if (r > (std::numeric_limits<std::size_t>::max() - c) / table->columns.size()) return nullptr;
    const auto index = r * table->columns.size() + c;
    return index < table->cells.size() ? &table->cells[index].text : nullptr;
}

bool propertyValueValid(const ObjectRecord& record, std::uint32_t field, const PropertyValue& value) {
    if (!requirePropertyApplicability(record, field, &value).ok()) return false;
    Operation op;
    op.payload = PatchPropertiesOp{{{record.id, field, PropertyPatchAction::kSet, value}}};
    return validatePayloadStructure(op).ok();
}
} // namespace

DesignReferenceResult preflightDesignReferences(
    const DesignStateV1& state, std::span<const ObjectRecord> live, const ResourceManifest& manifest) {
    if (!validDesignStateSyntax(state)) return {DesignReferenceIssue::kSyntax};
    const auto graph = validateComponentDocumentGraph(state, live);
    if (graph.issue != ComponentDocumentIssue::kCrossDomainNeedsValidation)
        return {DesignReferenceIssue::kGraph, graph.object};
    const auto frames = preflightFrameDocument(state, live);
    if (frames.issue != FramePreflightIssue::kNeedsCrossDomainValidation)
        return {DesignReferenceIssue::kFrame, frames.object};
    for (const auto& object : live)
        if (!validateDesignObjectRecord(object)) return {DesignReferenceIssue::kLeaf, object.id};
    for (const auto& definition : state.definitions)
        for (const auto& object : definition.source_objects)
            if (!validateDesignObjectRecord(object)) return {DesignReferenceIssue::kLeaf, object.id};
    if (const auto invalid = invalidHierarchy(live)) return {DesignReferenceIssue::kHierarchy, *invalid};
    for (const auto& definition : state.definitions)
        if (const auto invalid = invalidHierarchy(definition.source_objects))
            return {DesignReferenceIssue::kHierarchy, *invalid};
    if (const auto invalid = invalidConnector(live)) return {DesignReferenceIssue::kConnector, *invalid};
    for (const auto& definition : state.definitions)
        if (const auto invalid = invalidConnector(definition.source_objects))
            return {DesignReferenceIssue::kConnector, *invalid};
    const auto conflicts = preflightDesignTargetConflicts(state, live);
    if (conflicts.issue != DesignTargetPreflightIssue::kNeedsCrossDomainValidation)
        return {DesignReferenceIssue::kConflict, conflicts.object};
    if (!validateDesignFontReferences(state, live, manifest)) return {DesignReferenceIssue::kResource};
    RecordMap records;
    DefMap definitions;
    std::map<ObjectId, const TextRange*> ranges;
    for (const auto& object : live) records.emplace(object.id, &object);
    for (const auto& definition : state.definitions) {
        RecordMap sourceRecords;
        for (const auto& object : definition.source_objects) {
            // The graph check above establishes one document-wide namespace
            // for live and source objects. Both are valid authored owners;
            // a source instance can itself own nested occurrence targets.
            if (!records.emplace(object.id, &object).second)
                return {DesignReferenceIssue::kGraph, object.id};
            sourceRecords.emplace(object.id, &object);
        }
        definitions.emplace(definition.definition_id, std::move(sourceRecords));
    }
    for (const auto& range : state.ranges) ranges.emplace(range.range_id, &range);
    std::map<ObjectId, DesignTarget> rangeOwners;
    struct RangeGroup { const RichTextContent* text = nullptr; std::vector<TextRange> ranges; };
    std::map<std::string, RangeGroup> rangeGroups;
    const auto checkTarget = [&](const DesignTarget& target) -> DesignReferenceResult {
        const auto* record = targetRecord(target, records, definitions);
        if (!record) return {DesignReferenceIssue::kReference, target.object_id};
        if ((target.kind == DesignTargetKind::kProperty) != target.property_field_id.has_value() ||
            (target.kind != DesignTargetKind::kTextStyle && (target.text_range_id || target.text_container)))
            return {DesignReferenceIssue::kType, target.object_id};
        switch (target.kind) {
            case DesignTargetKind::kProperty:
                if (!target.property_field_id || !requirePropertyApplicability(*record, *target.property_field_id, nullptr).ok())
                    return {DesignReferenceIssue::kType, target.object_id};
                break;
            case DesignTargetKind::kFrameGap: case DesignTargetKind::kFramePaddingLeft:
            case DesignTargetKind::kFramePaddingTop: case DesignTargetKind::kFramePaddingRight:
            case DesignTargetKind::kFramePaddingBottom:
                if (record->kind != ObjectKind::kFrame || !std::holds_alternative<FrameContentV1>(record->content))
                    return {DesignReferenceIssue::kType, target.object_id};
                break;
            case DesignTargetKind::kFillColor: case DesignTargetKind::kStrokeColor:
                if (!targetHasColor(*record, target.kind == DesignTargetKind::kFillColor ? 0x100U : 0x101U))
                    return {DesignReferenceIssue::kType, target.object_id};
                break;
            case DesignTargetKind::kTextStyle: {
                if (!target.text_range_id || !ranges.contains(*target.text_range_id) || !target.text_container)
                    return {DesignReferenceIssue::kRange, target.object_id};
                const auto* text = textContainer(*record, *target.text_container);
                if (!text) return {DesignReferenceIssue::kRange, target.object_id};
                if (target.text_container->kind != TextContainerKind::kTableCell &&
                    (target.text_container->row_id || target.text_container->column_id))
                    return {DesignReferenceIssue::kRange, target.object_id};
                auto owner = target;
                owner.text_range_id.reset();
                const auto [it, inserted] = rangeOwners.emplace(*target.text_range_id, std::move(owner));
                if (inserted) {
                    auto& group = rangeGroups[designTargetKey(it->second, false)];
                    group.text = text;
                    group.ranges.push_back(*ranges.at(*target.text_range_id));
                } else {
                    auto expected = target;
                    expected.text_range_id.reset();
                    if (it->second != expected) return {DesignReferenceIssue::kRange, *target.text_range_id};
                }
                break;
            }
            default: return {DesignReferenceIssue::kType, target.object_id};
        }
        return {};
    };
    for (const auto& binding : state.bindings) {
        const auto result = checkTarget(binding.target);
        if (result.issue != DesignReferenceIssue::kNeedsFinalValidation) return result;
    }
    for (const auto& item : state.local_overrides) {
        const auto result = checkTarget(item.target);
        if (result.issue != DesignReferenceIssue::kNeedsFinalValidation) return result;
    }
    const auto checkInstance = [&](const ObjectRecord& object) -> DesignReferenceResult {
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
        if (!instance) return {};
        for (const auto& item : instance->overrides) {
            if (item.action != InstanceOverrideAction::kSetValue || !item.target) continue;
            const auto result = checkTarget(*item.target);
            if (result.issue != DesignReferenceIssue::kNeedsFinalValidation) return result;
            const auto* record = targetRecord(*item.target, records, definitions);
            if (const auto* property = std::get_if<PropertyValue>(&item.value)) {
                if (item.target->kind != DesignTargetKind::kProperty || !item.target->property_field_id ||
                    !propertyValueValid(*record, *item.target->property_field_id, *property))
                    return {DesignReferenceIssue::kType, item.override_id};
            } else if (const auto* design = std::get_if<DesignValue>(&item.value)) {
                if (!validDesignTargetValue(*item.target, *design)) return {DesignReferenceIssue::kType, item.override_id};
            } else return {DesignReferenceIssue::kType, item.override_id};
        }
        return {};
    };
    for (const auto& object : live) {
        const auto result = checkInstance(object);
        if (result.issue != DesignReferenceIssue::kNeedsFinalValidation) return result;
    }
    for (const auto& definition : state.definitions) for (const auto& object : definition.source_objects) {
        const auto result = checkInstance(object);
        if (result.issue != DesignReferenceIssue::kNeedsFinalValidation) return result;
    }
    if (rangeOwners.size() != state.ranges.size()) return {DesignReferenceIssue::kRange};
    constexpr std::size_t maxBytes = 64U * 1024U * 1024U, maxWork = 2000000U;
    std::size_t bytes = 0, work = 0;
    const auto add = [](std::size_t& total, std::size_t value, std::size_t limit) {
        if (value > limit - total) return false;
        total += value;
        return true;
    };
    for (const auto& [key, group] : rangeGroups) {
        (void)key;
        std::size_t runs = 0;
        for (const auto& paragraph : group.text->document.paragraphs) {
            if (!add(runs, paragraph.runs.size(), maxWork)) return {DesignReferenceIssue::kLimit};
            for (const auto& run : paragraph.runs)
                if (!add(bytes, run.text.size(), maxBytes)) return {DesignReferenceIssue::kLimit};
        }
        if (!chargeTextRangeValidationWork(group.ranges.size(), group.text->document.paragraphs.size(),
                                           runs, true, work, maxWork)) return {DesignReferenceIssue::kLimit};
        const auto result = validateDesignTextRanges(*group.text, group.ranges, true);
        if (result == RangeTransformError::limit) return {DesignReferenceIssue::kLimit};
        if (result != RangeTransformError::none) return {DesignReferenceIssue::kRange};
    }
    return {};
}
} // namespace canvas::semantic::internal
