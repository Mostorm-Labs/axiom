#include "document_variable_frame_text_subtree.hpp"
#include "document_variable_resolution.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <new>
#include <set>
#include <utility>

namespace canvas::interaction::document_variables {
namespace {
using namespace semantic;
struct ComparisonLimit final {};
template<class Key> struct CountedLess final {
    std::size_t* remaining;
    bool operator()(const Key& left, const Key& right) const {
        if (*remaining == 0) throw ComparisonLimit{};
        --*remaining;
        return left < right;
    }
};
bool spacingKind(DesignTargetKind kind) {
    return kind == DesignTargetKind::kFrameGap || kind == DesignTargetKind::kFramePaddingLeft ||
        kind == DesignTargetKind::kFramePaddingTop || kind == DesignTargetKind::kFramePaddingRight ||
        kind == DesignTargetKind::kFramePaddingBottom;
}
bool validValue(const DesignValue& value, VariableType type) {
    if (type == VariableType::kSpacing && std::holds_alternative<double>(value))
        return resolve({std::get<double>(value), {}, {}, {}}).error == Error::none;
    if (type == VariableType::kTextStyle && std::holds_alternative<TextStyle>(value))
        return resolve({std::get<TextStyle>(value), {}, {}, {}}).error == Error::none;
    return false;
}
bool validAffinity(EndpointAffinity affinity) {
    return affinity == EndpointAffinity::kBefore || affinity == EndpointAffinity::kAfter;
}
}
FrameTextSubtreeResult calculateFrameTextSubtreeValues(const DesignStateV1& state,
    std::span<const ObjectRecord> records, ObjectId root, TextStyleProjectionBudget& budget) try {
    using E = FrameSubtreeError;
    const auto fail = [](E error, FrameValueError reason = FrameValueError::none) -> FrameTextSubtreeResult {
        return {error, reason, {}};
    };
    const auto work = [&](std::size_t a, std::size_t b) {
        if (a && b > budget.work / a) return false;
        return budget.consume(0, 0, a * b);
    };
    const auto bytes = [&](std::size_t a, std::size_t b) {
        if (a && b > budget.bytes / a) return false;
        return budget.consume(0, a * b, 0);
    };
    if (state.version != 1 || root.isZero() || records.size() > 65535) return fail(E::invalid_graph);
    if (!state.definitions.empty()) return fail(E::unsupported);
    // Prepay the preliminary nonallocating counts before reading them.
    if (!work(records.size(), 1) || !work(state.modes.size(), 1)) return fail(E::limit);
    std::size_t frames = 0, modeValues = 0, largestMode = 0;
    for (const auto& record : records) if (record.kind == ObjectKind::kFrame) ++frames;
    for (const auto& mode : state.modes) {
        if (mode.values.size() > 65535 - std::min(modeValues, std::size_t{65535})) return fail(E::limit);
        modeValues += mode.values.size(); largestMode = std::max(largestMode, mode.values.size());
    }
    // Bound all table/index/sort work and estimated storage before allocating
    // any of it. 64 * ceil(log2(n+1)) conservatively charges each indexed
    // item across the maps, sets, target checks, traversal and sibling sorting.
    // The per-frame resolver separately scans all five fields plus a guard.
    std::size_t items = 1;
    for (const auto count : {records.size(), state.bindings.size(), state.local_overrides.size(),
                             state.ranges.size(), state.variables.size(), state.modes.size(), modeValues}) {
        if (count > budget.work - std::min(items, budget.work)) return fail(E::limit);
        items += count;
    }
    std::size_t levels = 1;
    for (auto n = items; n > 1; n = n / 2 + n % 2) ++levels;
    std::size_t perField = 1;
    for (const auto count : {state.bindings.size(), state.local_overrides.size(), state.variables.size(),
                             state.modes.size(), largestMode}) {
        if (count > budget.work - std::min(perField, budget.work)) return fail(E::limit);
        perField += count;
    }
    if (levels > budget.work / 64 || !work(items, levels * 64) ||
        perField > budget.work / 6 || !work(frames, perField * 6) ||
        !bytes(records.size(), 1024) || !bytes(frames, 1024) || !bytes(state.bindings.size(), 512) ||
        !bytes(state.local_overrides.size(), 512) || !bytes(state.ranges.size(), 512) ||
        !bytes(state.variables.size(), 256) || !bytes(state.modes.size(), 256) ||
        !bytes(modeValues, 256)) return fail(E::limit);
    // Comparator calls are capped as well as prepaid: implementations may
    // choose different map/sort constants. Exhaustion aborts without output.
    std::size_t comparisons = items * levels * 32;
    const CountedLess<ObjectId> ids{&comparisons};
    const CountedLess<std::pair<ObjectId, DesignTargetKind>> spacingKeys{&comparisons};
    std::map<ObjectId, const ObjectRecord*, CountedLess<ObjectId>> byId{ids};
    std::map<ObjectId, std::vector<const ObjectRecord*>, CountedLess<ObjectId>> children{ids};
    for (const auto& record : records) {
        if (record.id.isZero() || !byId.emplace(record.id, &record).second) return fail(E::invalid_graph);
        if (record.kind == ObjectKind::kComponentInstance || std::holds_alternative<ComponentInstanceContentV1>(record.content))
            return fail(E::unsupported);
        if (record.placement.parent_id) children[*record.placement.parent_id].push_back(&record);
    }
    std::map<ObjectId, VariableType, CountedLess<ObjectId>> variables{ids};
    for (const auto& variable : state.variables) {
        if (variable.variable_id.isZero() || !validValue(variable.default_value, variable.type) ||
            !variables.emplace(variable.variable_id, variable.type).second) return fail(E::invalid_value);
    }
    std::set<ObjectId, CountedLess<ObjectId>> modes{ids};
    bool activeFound = false;
    for (const auto& mode : state.modes) {
        if (mode.mode_id.isZero() || !modes.insert(mode.mode_id).second) return fail(E::invalid_value, FrameValueError::invalid_mode);
        activeFound |= state.active_mode_id && *state.active_mode_id == mode.mode_id;
        std::set<ObjectId, CountedLess<ObjectId>> entries{ids};
        for (const auto& entry : mode.values) {
            const auto it = variables.find(entry.variable_id);
            if (it == variables.end() || !entries.insert(entry.variable_id).second || !validValue(entry.value, it->second))
                return fail(E::invalid_value);
        }
    }
    if ((state.modes.empty() && state.active_mode_id) || (!state.modes.empty() && !activeFound))
        return fail(E::invalid_value, FrameValueError::invalid_mode);
    std::map<ObjectId, const TextRange*, CountedLess<ObjectId>> ranges{ids};
    for (const auto& range : state.ranges) {
        if (range.range_id.isZero() || range.start.endpoint_id.isZero() || range.end.endpoint_id.isZero() ||
            range.start.paragraph_id.isZero() || range.end.paragraph_id.isZero() ||
            !validAffinity(range.start.affinity) || !validAffinity(range.end.affinity) ||
            !ranges.emplace(range.range_id, &range).second) return fail(E::invalid_graph);
    }
    struct References { const DesignTarget* target = nullptr; bool binding = false, local = false; };
    std::map<ObjectId, References, CountedLess<ObjectId>> textRanges{ids};
    std::map<std::pair<ObjectId, DesignTargetKind>, References,
             CountedLess<std::pair<ObjectId, DesignTargetKind>>> spacing{spacingKeys};
    std::set<ObjectId, CountedLess<ObjectId>> textObjects{ids};
    const auto classify = [&](const DesignTarget& target, bool binding) {
        const auto it = byId.find(target.object_id);
        if (target.object_id.isZero() || target.instance_source || target.property_field_id || it == byId.end()) return false;
        References* reference = nullptr;
        if (spacingKind(target.kind)) {
            if (target.text_container || target.text_range_id || it->second->kind != ObjectKind::kFrame) return false;
            reference = &spacing[{target.object_id, target.kind}];
        } else if (target.kind == DesignTargetKind::kTextStyle) {
            const TextContainer text{TextContainerKind::kTextObject, {}, {}};
            if (!target.text_range_id || target.text_range_id->isZero() || !target.text_container ||
                *target.text_container != text || !ranges.contains(*target.text_range_id) ||
                it->second->kind != ObjectKind::kRichText || !std::holds_alternative<RichTextContent>(it->second->content)) return false;
            reference = &textRanges[*target.text_range_id];
            textObjects.insert(target.object_id);
        } else return false;
        if (reference->target && *reference->target != target) return false;
        reference->target = &target;
        bool& used = binding ? reference->binding : reference->local;
        if (used) return false;
        used = true;
        return true;
    };
    for (const auto& binding : state.bindings) {
        const auto variable = variables.find(binding.variable_id);
        if (binding.binding_id.isZero() || variable == variables.end() ||
            (spacingKind(binding.target.kind) ? variable->second != VariableType::kSpacing : variable->second != VariableType::kTextStyle) ||
            !classify(binding.target, true)) return fail(E::unsupported);
    }
    for (const auto& local : state.local_overrides) {
        const auto type = spacingKind(local.target.kind) ? VariableType::kSpacing : VariableType::kTextStyle;
        if (local.override_id.isZero() || !validValue(local.value, type) || !classify(local.target, false))
            return fail(E::unsupported);
    }
    if (textRanges.size() != ranges.size()) return fail(E::invalid_graph);
    const auto rootIt = byId.find(root);
    if (rootIt == byId.end() || rootIt->second->kind != ObjectKind::kFrame) return fail(E::invalid_graph);
    for (auto& [parent, itemsForParent] : children) {
        (void)parent;
        std::sort(itemsForParent.begin(), itemsForParent.end(), [&](const auto* a, const auto* b) { return ids(a->id, b->id); });
    }
    std::vector<std::pair<const ObjectRecord*, std::size_t>> pending{{rootIt->second, 0}};
    std::set<ObjectId, CountedLess<ObjectId>> seen{ids};
    FrameTextSubtreeValues result;
    while (!pending.empty()) {
        const auto [record, depth] = pending.back(); pending.pop_back();
        if (depth > 32 || seen.size() >= 4096) return fail(E::limit);
        if (!seen.insert(record->id).second) return fail(E::invalid_graph);
        const auto descendants = children.find(record->id);
        if (record->kind == ObjectKind::kFrame) {
            const auto value = calculateFrameValues(state, *record);
            if (value.error != FrameValueError::none || !value.values) return fail(E::invalid_value, value.error);
            result.frames.push_back({record->id, *value.values});
        } else if (descendants != children.end() && !descendants->second.empty()) return fail(E::unsupported);
        if (descendants != children.end()) {
            if (descendants->second.size() > 4096 - seen.size() || pending.size() > 4096 - seen.size() - descendants->second.size())
                return fail(E::limit);
            for (auto it = descendants->second.rbegin(); it != descendants->second.rend(); ++it)
                pending.emplace_back(*it, depth + 1);
        }
    }
    result.textObjects.assign(textObjects.begin(), textObjects.end());
    return {E::none, FrameValueError::none, std::move(result)};
} catch (const ComparisonLimit&) { return {FrameSubtreeError::limit, FrameValueError::none, {}}; }
  catch (const std::bad_alloc&) { return {FrameSubtreeError::limit, FrameValueError::none, {}}; }
}
