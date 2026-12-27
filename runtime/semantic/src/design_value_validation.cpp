#include "design_value_validation.hpp"
#include "design_identity_preflight.hpp"

#include <cmath>
#include <algorithm>
#include <vector>
#include <map>
#include <set>

namespace canvas::semantic::internal {
namespace {

constexpr double kMaxLayoutValue = 1000000.0;
constexpr std::size_t kMaxExpandedNodes = 4096;
constexpr std::size_t kMaxPathElements = 33;

bool finiteNonnegative(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= kMaxLayoutValue;
}

bool validDimension(const DesignDimension& value, bool allow_fill) noexcept {
    switch (value.sizing) {
        case DesignSizing::kFixed:
            return value.fixed_value.has_value() && finiteNonnegative(*value.fixed_value);
        case DesignSizing::kHug:
            return !value.fixed_value.has_value();
        case DesignSizing::kFill:
            return allow_fill && !value.fixed_value.has_value();
        case DesignSizing::kInvalid:
            return false;
    }
    return false;
}

bool validAlign(DesignAlign value) noexcept {
    return value == DesignAlign::kStart || value == DesignAlign::kCenter || value == DesignAlign::kEnd;
}

} // namespace

bool validFrameContentV1(const FrameContentV1& value) noexcept {
    if (value.version != 1 || (value.axis != DesignAxis::kHorizontal && value.axis != DesignAxis::kVertical) ||
        !validDimension(value.width, false) || !validDimension(value.height, false) ||
        !validAlign(value.main_align) || !validAlign(value.cross_align) ||
        !finiteNonnegative(value.padding_left) || !finiteNonnegative(value.padding_top) ||
        !finiteNonnegative(value.padding_right) || !finiteNonnegative(value.padding_bottom) ||
        !finiteNonnegative(value.gap) || value.children.size() > kMaxExpandedNodes) return false;
    const ObjectId* previous = nullptr;
    for (const auto& child : value.children) {
        if (child.object_id.isZero() || (previous && !(*previous < child.object_id)) ||
            (!child.width && !child.height) ||
            (child.width && !validDimension(*child.width, true)) ||
            (child.height && !validDimension(*child.height, true))) return false;
        previous = &child.object_id;
    }
    return true;
}

bool validSourcePath(const SourcePath& path) noexcept {
    if (path.empty() || path.size() > kMaxPathElements) return false;
    for (const auto& item : path)
        if (item.definition_id.isZero() || item.source_object_id.isZero()) return false;
    return true;
}

bool validInstanceContentV1(const ComponentInstanceContentV1& value) {
    if (value.version != 1 || value.definition_id.isZero() ||
        value.mappings.size() > 65535 || value.overrides.size() > 65535) return false;
    const auto path_less=[](const SourcePath& a,const SourcePath& b) {
        return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end(),[](const auto& x,const auto& y) {
            if (x.definition_id != y.definition_id) return x.definition_id < y.definition_id;
            return x.source_object_id < y.source_object_id;
        });
    };
    std::vector<ObjectId> materialized;
    materialized.reserve(value.mappings.size());
    const SourcePath* previous = nullptr;
    for (const auto& mapping:value.mappings) {
        if (!validSourcePath(mapping.source) || mapping.source.front().definition_id != value.definition_id ||
            mapping.materialized_id.isZero() || (previous && !path_less(*previous,mapping.source))) return false;
        materialized.push_back(mapping.materialized_id);
        previous=&mapping.source;
    }
    std::sort(materialized.begin(),materialized.end());
    if (std::adjacent_find(materialized.begin(),materialized.end()) != materialized.end()) return false;
    const ObjectId* previous_id = nullptr;
    for (const auto& item:value.overrides) {
        if (item.override_id.isZero() || (previous_id && !(*previous_id < item.override_id))) return false;
        previous_id=&item.override_id;
        switch (item.action) {
            case InstanceOverrideAction::kSetValue:
                if (!item.target || item.target->object_id.isZero() || item.masked_child ||
                    std::holds_alternative<std::monostate>(item.value)) return false;
                if (const auto* design=std::get_if<DesignValue>(&item.value);
                    design && std::holds_alternative<std::monostate>(*design)) return false;
                break;
            case InstanceOverrideAction::kMaskChild:
                if (item.target || !std::holds_alternative<std::monostate>(item.value) ||
                    !item.masked_child || !validSourcePath(*item.masked_child) ||
                    item.masked_child->front().definition_id != value.definition_id) return false;
                break;
            case InstanceOverrideAction::kInvalid:
                return false;
            default:
                return false;
        }
    }
    return true;
}

namespace {
bool validDesignValue(const DesignValue& value, VariableType type) noexcept {
    if (type == VariableType::kSpacing) {
        const auto* v=std::get_if<double>(&value); return v && finiteNonnegative(*v);
    }
    const auto color=[](const ColorValue& c){return std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&std::isfinite(c.a)&&
        c.r>=0&&c.r<=1&&c.g>=0&&c.g<=1&&c.b>=0&&c.b<=1&&c.a>=0&&c.a<=1;};
    if (type == VariableType::kColor) { const auto* c=std::get_if<ColorValue>(&value); return c && color(*c); }
    if (type == VariableType::kTextStyle) {
        const auto* s=std::get_if<TextStyle>(&value);
        return s && s->font_resource_id && !s->font_resource_id->value.isZero() && std::isfinite(s->font_size) &&
            s->font_size>0 && s->weight>=100 && s->weight<=900 && s->weight%100==0 && color(s->color);
    }
    return false;
}
VariableType targetType(const DesignTarget& target) noexcept {
    switch(target.kind){
        case DesignTargetKind::kFrameGap: case DesignTargetKind::kFramePaddingLeft: case DesignTargetKind::kFramePaddingTop:
        case DesignTargetKind::kFramePaddingRight: case DesignTargetKind::kFramePaddingBottom:return VariableType::kSpacing;
        case DesignTargetKind::kFillColor: case DesignTargetKind::kStrokeColor:return VariableType::kColor;
        case DesignTargetKind::kTextStyle:return VariableType::kTextStyle;
        default:return VariableType::kInvalid;
    }
}
bool validTargetSyntax(const DesignTarget& target, const std::map<ObjectId,const TextRange*>& ranges) {
    if (target.object_id.isZero() || (target.instance_source && !validSourcePath(*target.instance_source)))return false;
    if (target.kind==DesignTargetKind::kProperty)
        return target.property_field_id && *target.property_field_id!=0 && !target.text_range_id && !target.text_container;
    if (targetType(target)==VariableType::kInvalid || target.property_field_id)return false;
    if (target.kind!=DesignTargetKind::kTextStyle)return !target.text_range_id && !target.text_container;
    if (!target.text_range_id || !ranges.contains(*target.text_range_id) || !target.text_container)return false;
    const auto& c=*target.text_container;
    if (c.kind==TextContainerKind::kTextObject || c.kind==TextContainerKind::kShapeLabel)return !c.row_id && !c.column_id;
    return c.kind==TextContainerKind::kTableCell && c.row_id && c.column_id && !c.row_id->isZero() && !c.column_id->isZero();
}
template<class T,class F> bool sortedUniqueIds(const std::vector<T>& values,F key) {
    for(std::size_t i=0;i<values.size();++i){const auto id=key(values[i]);if(id.isZero()||(i && !(key(values[i-1])<id)))return false;}return true;
}
} // namespace

bool validDesignTargetValue(const DesignTarget& target, const DesignValue& value) noexcept {
    return validDesignValue(value, targetType(target));
}

bool validDesignTextTransition(const DesignTextTransitionV1& value) noexcept {
    const auto& owner = value.owner;
    const auto& container = owner.container;
    if (owner.object_id.isZero() || (owner.definition_id && owner.definition_id->isZero()) ||
        value.delta.delta_version < 2 || value.delta.delta_version > 3 ||
        value.delta.expected_state_digest.size() != 32 || value.delta.steps.empty() ||
        value.delta.steps.size() > 4096 || value.repairs.size() > 65535) return false;
    if (container.kind == TextContainerKind::kTextObject || container.kind == TextContainerKind::kShapeLabel) {
        if (container.row_id || container.column_id) return false;
    } else if (container.kind == TextContainerKind::kTableCell) {
        if (!container.row_id || !container.column_id || container.row_id->isZero() || container.column_id->isZero()) return false;
    } else return false;
    const auto validEndpoint = [](const TextEndpoint& endpoint) {
        return !endpoint.endpoint_id.isZero() && !endpoint.paragraph_id.isZero() &&
            (endpoint.affinity == EndpointAffinity::kBefore || endpoint.affinity == EndpointAffinity::kAfter);
    };
    const auto validRange = [&](const TextRange& range) {
        return !range.range_id.isZero() && validEndpoint(range.start) && validEndpoint(range.end) &&
            range.start.endpoint_id != range.end.endpoint_id;
    };
    std::optional<std::pair<std::uint32_t, ObjectId>> previous;
    for (const auto& repair : value.repairs) {
        const auto key = std::pair{repair.step_index, repair.range_id};
        if (repair.step_index >= value.delta.steps.size() || (previous && !(*previous < key)) ||
            (!std::holds_alternative<DeleteTextStep>(value.delta.steps[repair.step_index]) &&
             !std::holds_alternative<MergeParagraphStep>(value.delta.steps[repair.step_index])) ||
            repair.range_id != repair.before.range_id || !validRange(repair.before)) return false;
        previous = key;
        if (repair.action == DesignTextRepairAction::kClearAffected) {
            if (repair.after) return false;
        } else if (repair.action == DesignTextRepairAction::kRepairAffected) {
            if (!repair.after || !validRange(*repair.after) || repair.after->range_id != repair.range_id ||
                repair.after->start.endpoint_id != repair.before.start.endpoint_id ||
                repair.after->end.endpoint_id != repair.before.end.endpoint_id ||
                repair.after->start.affinity != repair.before.start.affinity ||
                repair.after->end.affinity != repair.before.end.affinity) return false;
        } else return false;
    }
    return true;
}

bool validDesignStateSyntax(const DesignStateV1& state) {
    if (state.version!=1 || state.definitions.size()>65535 || state.variables.size()>4096 || state.modes.size()>256 ||
        state.bindings.size()>65535 || state.local_overrides.size()>65535 ||
        state.bindings.size()>65536-state.local_overrides.size() || state.ranges.size()>65535 ||
        state.document_identities.size()>65535 || state.scoped_identities.size()>65535) return false;
    if (!sortedUniqueIds(state.definitions,[](const auto& x){return x.definition_id;}) ||
        !sortedUniqueIds(state.variables,[](const auto& x){return x.variable_id;}) ||
        !sortedUniqueIds(state.modes,[](const auto& x){return x.mode_id;}) ||
        !sortedUniqueIds(state.bindings,[](const auto& x){return x.binding_id;}) ||
        !sortedUniqueIds(state.local_overrides,[](const auto& x){return x.override_id;}) ||
        !sortedUniqueIds(state.ranges,[](const auto& x){return x.range_id;}))return false;
    const auto validLedger = [](const auto& values, bool documentScope) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto& record = values[i];
            if ((record.key.scope == IdentityScope::kDocument) != documentScope || !validIdentityRecord(record) ||
                (i && !(identityKeyOrder(values[i - 1].key) < identityKeyOrder(record.key)))) return false;
        }
        return true;
    };
    if (!validLedger(state.document_identities, true) || !validLedger(state.scoped_identities, false)) return false;
    std::set<ObjectId> identities;
    std::map<ObjectId,VariableType> variables;
    for(const auto& v:state.variables){if(!identities.insert(v.variable_id).second||!validDesignValue(v.default_value,v.type))return false;variables.emplace(v.variable_id,v.type);}
    bool active_found=false;
    for(const auto& mode:state.modes){
        if(!identities.insert(mode.mode_id).second || !sortedUniqueIds(mode.values,[](const auto& x){return x.variable_id;}))return false;
        active_found=active_found||(state.active_mode_id&&*state.active_mode_id==mode.mode_id);
        for(const auto& v:mode.values){const auto it=variables.find(v.variable_id);if(it==variables.end()||!validDesignValue(v.value,it->second))return false;}
    }
    if ((state.modes.empty() && state.active_mode_id) || (!state.modes.empty() && !active_found))return false;
    std::map<ObjectId,const TextRange*> ranges;
    for(const auto& range:state.ranges){
        if(!identities.insert(range.range_id).second||range.start.endpoint_id.isZero()||range.end.endpoint_id.isZero()||
           !identities.insert(range.start.endpoint_id).second||!identities.insert(range.end.endpoint_id).second||
           range.start.paragraph_id.isZero()||range.end.paragraph_id.isZero()||
           (range.start.affinity!=EndpointAffinity::kBefore&&range.start.affinity!=EndpointAffinity::kAfter)||
           (range.end.affinity!=EndpointAffinity::kBefore&&range.end.affinity!=EndpointAffinity::kAfter))return false;
        ranges.emplace(range.range_id,&range);
    }
    for(const auto& binding:state.bindings){
        const auto it=variables.find(binding.variable_id);
        if(!identities.insert(binding.binding_id).second||it==variables.end()||!validTargetSyntax(binding.target,ranges)||targetType(binding.target)!=it->second)return false;
    }
    for(const auto& item:state.local_overrides){
        if(!identities.insert(item.override_id).second||!validTargetSyntax(item.target,ranges)||!validDesignValue(item.value,targetType(item.target)))return false;
    }
    for(const auto& definition:state.definitions){
        if(!identities.insert(definition.definition_id).second||definition.revision==0||definition.root_source_id.isZero()||definition.source_objects.empty()||definition.source_objects.size()>4096||
           !sortedUniqueIds(definition.source_objects,[](const auto& x){return x.id;}))return false;
        bool found=false;
        for(const auto& object:definition.source_objects){
            if(!identities.insert(object.id).second)return false;found=found||object.id==definition.root_source_id;
            if(const auto* instance=std::get_if<ComponentInstanceContentV1>(&object.content)){
                if(!validInstanceContentV1(*instance))return false;
            }
        }
        if(!found)return false;
    }
    return true;
}

} // namespace canvas::semantic::internal
