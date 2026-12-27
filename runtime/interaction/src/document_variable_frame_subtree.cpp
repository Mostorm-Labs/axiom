#include "document_variable_frame_subtree.hpp"

#include <algorithm>
#include <map>
#include <new>
#include <set>
#include <utility>

namespace canvas::interaction::document_variables {
namespace {
using namespace semantic;
bool spacingKind(DesignTargetKind kind) {
    return kind == DesignTargetKind::kFrameGap || kind == DesignTargetKind::kFramePaddingLeft ||
        kind == DesignTargetKind::kFramePaddingTop || kind == DesignTargetKind::kFramePaddingRight ||
        kind == DesignTargetKind::kFramePaddingBottom;
}
}
FrameSubtreeResult calculateFrameSubtreeValues(const semantic::DesignStateV1& state,
    std::span<const semantic::ObjectRecord> records, semantic::ObjectId root) try {
    using E = FrameSubtreeError;
    using namespace semantic;
    if (state.version != 1 || root.isZero() || records.size() > 65535) return {E::invalid_graph, {}, {}};
    // Until W17 has its own combined proof, do not hide other dynamic targets,
    // component graphs or text range bindings by filtering the input state.
    if (!state.definitions.empty() || !state.ranges.empty()) return {E::unsupported, {}, {}};
    std::map<ObjectId, const ObjectRecord*> byId;
    std::map<ObjectId, std::vector<const ObjectRecord*>> children;
    std::size_t frameCount = 0;
    for (const auto& record : records) {
        if (record.id.isZero() || !byId.emplace(record.id, &record).second) return {E::invalid_graph, {}, {}};
        if (record.kind == ObjectKind::kComponentInstance || std::holds_alternative<ComponentInstanceContentV1>(record.content))
            return {E::unsupported, {}, {}};
        if (record.kind == ObjectKind::kFrame) ++frameCount;
        if (record.placement.parent_id) children[*record.placement.parent_id].push_back(&record);
    }
    // calculateFrameValues scans these collections for each field and frame.
    // Bound the cumulative scans before doing any partial resolution.
    constexpr std::size_t maxWork = 2000000;
    std::size_t maxModeValues = 0;
    for (const auto& mode : state.modes) maxModeValues = std::max(maxModeValues, mode.values.size());
    std::size_t perField = 1;
    for (const auto count : {state.bindings.size(), state.local_overrides.size(), state.variables.size(),
                             state.modes.size(), maxModeValues}) {
        if (count > maxWork - perField) return {E::limit, {}, {}};
        perField += count;
    }
    // The original per-frame function also scans bindings and overrides once
    // before its five per-field passes, so charge six complete passes.
    if (perField > maxWork / 6 || frameCount > maxWork / (perField * 6)) return {E::limit, {}, {}};
    const auto validTarget = [&](const DesignTarget& target) {
        const auto it = byId.find(target.object_id);
        return spacingKind(target.kind) && !target.instance_source && !target.property_field_id &&
            !target.text_range_id && !target.text_container && it != byId.end() && it->second->kind == ObjectKind::kFrame;
    };
    for (const auto& binding : state.bindings) if (!validTarget(binding.target)) return {E::unsupported, {}, {}};
    for (const auto& local : state.local_overrides) if (!validTarget(local.target)) return {E::unsupported, {}, {}};
    const auto rootIt = byId.find(root);
    if (rootIt == byId.end() || rootIt->second->kind != ObjectKind::kFrame) return {E::invalid_graph, {}, {}};
    for (auto& [parent, items] : children) {
        (void)parent;
        std::sort(items.begin(), items.end(), [](const auto* a, const auto* b) { return a->id < b->id; });
    }
    std::vector<std::pair<const ObjectRecord*, std::size_t>> pending{{rootIt->second, 0}};
    std::set<ObjectId> seen;
    std::vector<FrameSubtreeEntry> result;
    while (!pending.empty()) {
        const auto [record, depth] = pending.back(); pending.pop_back();
        if (depth > 32 || seen.size() >= 4096) return {E::limit, {}, {}};
        if (!seen.insert(record->id).second) return {E::invalid_graph, {}, {}};
        const auto descendants = children.find(record->id);
        if (record->kind == ObjectKind::kFrame) {
            const auto value = calculateFrameValues(state, *record);
            if (value.error != FrameValueError::none || !value.values) return {E::invalid_value, value.error, {}};
            result.push_back({record->id, *value.values});
        } else if (descendants != children.end() && !descendants->second.empty()) {
            return {E::unsupported, {}, {}};
        }
        if (descendants != children.end()) {
            if (descendants->second.size() > 4096 - seen.size() || pending.size() > 4096 - seen.size() - descendants->second.size())
                return {E::limit, {}, {}};
            for (auto it = descendants->second.rbegin(); it != descendants->second.rend(); ++it)
                pending.emplace_back(*it, depth + 1);
        }
    }
    return {E::none, FrameValueError::none, std::move(result)};
} catch (const std::bad_alloc&) { return {FrameSubtreeError::limit, FrameValueError::none, {}}; }
} // namespace canvas::interaction::document_variables
