#include "design_target_preflight.hpp"

#include <map>
#include <string>

namespace canvas::semantic::internal {
namespace {
void appendId(std::string& out, ObjectId id) {
    for (const auto byte : id.bytes) out.push_back(static_cast<char>(byte));
}
void appendU32(std::string& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<char>((value >> shift) & 0xffU));
}
std::string buildKey(const DesignTarget& target, bool overlap) {
    std::string out;
    appendId(out, target.object_id);
    out.push_back(target.instance_source ? 1 : 0);
    if (target.instance_source) {
        appendU32(out, static_cast<std::uint32_t>(target.instance_source->size()));
        for (const auto& item : *target.instance_source) {
            appendId(out, item.definition_id);
            appendId(out, item.source_object_id);
        }
    }
    auto kind = target.kind;
    auto field = target.property_field_id;
    if (overlap && kind == DesignTargetKind::kFillColor) {
        kind = DesignTargetKind::kProperty; field = 0x100U;
    } else if (overlap && kind == DesignTargetKind::kStrokeColor) {
        kind = DesignTargetKind::kProperty; field = 0x101U;
    }
    out.push_back(static_cast<char>(kind));
    out.push_back(field ? 1 : 0);
    if (field) appendU32(out, *field);
    out.push_back(target.text_range_id ? 1 : 0);
    if (target.text_range_id) appendId(out, *target.text_range_id);
    out.push_back(target.text_container ? 1 : 0);
    if (target.text_container) {
        const auto& container = *target.text_container;
        out.push_back(static_cast<char>(container.kind));
        out.push_back(container.row_id ? 1 : 0);
        if (container.row_id) appendId(out, *container.row_id);
        out.push_back(container.column_id ? 1 : 0);
        if (container.column_id) appendId(out, *container.column_id);
    }
    return out;
}
} // namespace

std::string designTargetKey(const DesignTarget& target, bool overlap) {
    return buildKey(target, overlap);
}

DesignTargetPreflightResult preflightDesignTargetConflicts(
    const DesignStateV1& state, std::span<const ObjectRecord> live) {
    if (state.bindings.size() > 65535 || state.local_overrides.size() > 65535 ||
        state.bindings.size() > 65536 - state.local_overrides.size())
        return {DesignTargetPreflightIssue::kLimit};
    std::map<std::string, ObjectId> bindings, overrides;
    const auto add = [](auto& collection, const DesignTarget& target, ObjectId id, bool overlap) {
        return collection.emplace(designTargetKey(target, overlap), id).second;
    };
    for (const auto& binding : state.bindings) {
        if (binding.target.instance_source && binding.target.instance_source->size() > 33)
            return {DesignTargetPreflightIssue::kLimit, binding.binding_id};
        if (!add(bindings, binding.target, binding.binding_id, false))
            return {DesignTargetPreflightIssue::kConflict, binding.binding_id};
    }
    for (const auto& item : state.local_overrides) {
        if (item.target.instance_source && item.target.instance_source->size() > 33)
            return {DesignTargetPreflightIssue::kLimit, item.override_id};
        if (!add(overrides, item.target, item.override_id, true))
            return {DesignTargetPreflightIssue::kConflict, item.override_id};
    }
    std::size_t instanceOverrides = 0;
    const auto check = [&](const ObjectRecord& record) -> DesignTargetPreflightResult {
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&record.content);
        if (!instance) return {};
        if (instance->overrides.size() > 65535 - instanceOverrides)
            return {DesignTargetPreflightIssue::kLimit, record.id};
        instanceOverrides += instance->overrides.size();
        for (const auto& item : instance->overrides) {
            if (item.target && item.target->instance_source && item.target->instance_source->size() > 33)
                return {DesignTargetPreflightIssue::kLimit, item.override_id};
            if (item.action == InstanceOverrideAction::kSetValue && item.target &&
                !add(overrides, *item.target, item.override_id, true))
                return {DesignTargetPreflightIssue::kConflict, item.override_id};
        }
        return {};
    };
    for (const auto& object : live) {
        const auto result = check(object);
        if (result.issue != DesignTargetPreflightIssue::kNeedsCrossDomainValidation) return result;
    }
    for (const auto& definition : state.definitions)
        for (const auto& object : definition.source_objects) {
            const auto result = check(object);
            if (result.issue != DesignTargetPreflightIssue::kNeedsCrossDomainValidation) return result;
        }
    return {};
}
} // namespace canvas::semantic::internal
