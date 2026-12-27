#include "document_variable_object_values.hpp"
#include "document_variable_resolution.hpp"
#include "canvas/text/internal/scoped_font_observation.hpp"
#include "text_range_transform.hpp"
#include "rich_text_state_plan.hpp"
#include "canvas/semantic/operation_state_validator.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <span>
#include <type_traits>
#include <utility>

namespace canvas::interaction::document_variables {
namespace {
using namespace semantic;
using semantic::internal::RangeEndpoint;
using semantic::internal::TextRangeAnchor;
std::optional<Value> convert(const DesignValue& value) {
    return std::visit([](const auto& v) -> std::optional<Value> {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::monostate>) return {};
        else return Value{v};
    }, value);
}
struct Lookup { ObjectValueError error = ObjectValueError::none; std::optional<Value> value; };
Lookup lookup(const DesignStateV1& state, const DesignTarget& target, Value authored, VariableType type) {
    if (target.instance_source) return {ObjectValueError::unsupported_instance, {}};
    const ThemeModeV1* mode = nullptr;
    if (state.modes.empty()) { if (state.active_mode_id) return {ObjectValueError::invalid_mode, {}}; }
    else {
        if (!state.active_mode_id || state.active_mode_id->isZero()) return {ObjectValueError::invalid_mode, {}};
        for (const auto& m : state.modes) if (m.mode_id == *state.active_mode_id) {
            if (mode) return {ObjectValueError::invalid_mode, {}}; mode = &m;
        }
        if (!mode) return {ObjectValueError::invalid_mode, {}};
    }
    const BindingV1* binding = nullptr; const LocalOverrideV1* local = nullptr;
    for (const auto& b : state.bindings) if (b.target == target) {
        if (binding || b.binding_id.isZero() || b.variable_id.isZero()) return {ObjectValueError::invalid_binding, {}};
        binding = &b;
    }
    for (const auto& o : state.local_overrides) if (o.target == target) {
        if (local || o.override_id.isZero()) return {ObjectValueError::invalid_binding, {}};
        local = &o;
    }
    std::optional<Value> fallback, active;
    if (binding) {
        const VariableV1* var = nullptr;
        for (const auto& v : state.variables) if (v.variable_id == binding->variable_id) {
            if (var) return {ObjectValueError::invalid_binding, {}}; var = &v;
        }
        if (!var || var->type != type || !(fallback = convert(var->default_value))) return {ObjectValueError::invalid_binding, {}};
        if (mode) for (const auto& entry : mode->values) if (entry.variable_id == var->variable_id) {
            if (active || !(active = convert(entry.value))) return {ObjectValueError::invalid_binding, {}};
        }
    }
    std::array<Override, 1> candidates{}; std::span<const Override> selected;
    if (local) {
        auto value = convert(local->value); if (!value) return {ObjectValueError::invalid_binding, {}};
        candidates[0] = {1, *value}; selected = candidates;
    }
    const auto out = resolve({std::move(authored), fallback, active, selected});
    if (out.error != Error::none) return {ObjectValueError::invalid_value, {}};
    return {ObjectValueError::none, out.value};
}
const RichTextContent* locate(const ObjectRecord& object, const TextContainer& container) {
    if (container.kind == TextContainerKind::kTextObject && !container.row_id && !container.column_id && object.kind == ObjectKind::kRichText)
        return std::get_if<RichTextContent>(&object.content);
    if (container.kind == TextContainerKind::kShapeLabel && !container.row_id && !container.column_id && object.kind == ObjectKind::kShape) {
        const auto* s = std::get_if<ShapeContent>(&object.content); return s && s->label ? &*s->label : nullptr;
    }
    if (container.kind == TextContainerKind::kTableCell && container.row_id && container.column_id && object.kind == ObjectKind::kTable) {
        const auto* t = std::get_if<TableContent>(&object.content); if (!t) return nullptr;
        for (std::size_t r = 0; r < t->rows.size(); ++r) if (t->rows[r].id == *container.row_id)
            for (std::size_t c = 0; c < t->columns.size(); ++c) if (t->columns[c].id == *container.column_id) {
                if (t->columns.empty() || r > (SIZE_MAX - c) / t->columns.size()) return nullptr;
                const auto i = r * t->columns.size() + c; return i < t->cells.size() ? &t->cells[i].text : nullptr;
            }
    }
    return nullptr;
}
std::optional<RangeEndpoint> endpoint(const TextEndpoint& e) {
    using A = semantic::internal::TextRangeAffinity;
    if (e.affinity == semantic::EndpointAffinity::kBefore) return RangeEndpoint{e.endpoint_id,e.paragraph_id,e.scalar_offset,A::before};
    if (e.affinity == semantic::EndpointAffinity::kAfter) return RangeEndpoint{e.endpoint_id,e.paragraph_id,e.scalar_offset,A::after};
    return {};
}
} // namespace

ObjectColorResult calculateObjectColors(const semantic::DesignStateV1& state, const semantic::ObjectRecord& object) {
    using namespace semantic;
    if (state.version != 1 || object.id.isZero()) return {ObjectValueError::invalid_target, {}};
    ObjectRecord copy = object;
    for (const auto kind : {DesignTargetKind::kFillColor, DesignTargetKind::kStrokeColor}) {
        DesignTarget target; target.object_id = object.id; target.kind = kind;
        bool relevant = false;
        for (const auto& b : state.bindings) if (b.target.object_id == object.id && b.target.kind == kind) {
            if (b.target.instance_source) return {ObjectValueError::unsupported_instance, {}};
            if (b.target != target) return {ObjectValueError::invalid_target, {}}; relevant = true;
        }
        for (const auto& o : state.local_overrides) if (o.target.object_id == object.id && o.target.kind == kind) {
            if (o.target.instance_source) return {ObjectValueError::unsupported_instance, {}};
            if (o.target != target) return {ObjectValueError::invalid_target, {}}; relevant = true;
        }
        if (!relevant) continue;
        PropertyEntry* entry = nullptr;
        for (auto& p : copy.properties.entries) if (p.field_id == (kind == DesignTargetKind::kFillColor ? 0x100U : 0x101U)) {
            if (entry) return {ObjectValueError::invalid_target, {}}; entry = &p;
        }
        if (!entry || !requirePropertyApplicability(copy, entry->field_id, &entry->value).ok())
            return {ObjectValueError::invalid_target, {}};
        ColorValue* color = nullptr;
        if (entry && kind == DesignTargetKind::kFillColor) {
            if (auto* fill = std::get_if<FillStyleValue>(&entry->value)) {
                if (auto* solid = std::get_if<SolidFill>(fill)) color = &solid->color;
                else if (auto* pattern = std::get_if<PatternFillV1>(fill)) color = &pattern->color;
            }
        } else if (entry) {
            if (auto* stroke = std::get_if<StrokeStyleValue>(&entry->value))
                if (auto* solid = std::get_if<SolidStroke>(stroke)) color = &solid->color;
        }
        if (!color) return {ObjectValueError::invalid_target, {}};
        const auto out = lookup(state, target, *color, VariableType::kColor);
        if (out.error != ObjectValueError::none) return {out.error, {}};
        if (!out.value) return {ObjectValueError::invalid_value, {}};
        *color = std::get<ColorValue>(*out.value);
    }
    return {ObjectValueError::none, std::move(copy)};
}

ObjectValueError preflightTextStyle(const semantic::DesignStateV1& state, const semantic::ObjectRecord& object,
                                   const semantic::DesignTarget& target) {
    using namespace semantic;
    if (state.version != 1 || object.id.isZero() || target.object_id != object.id || target.kind != DesignTargetKind::kTextStyle ||
        target.property_field_id || !target.text_range_id || target.text_range_id->isZero() || !target.text_container)
        return ObjectValueError::invalid_target;
    if (target.instance_source) return ObjectValueError::unsupported_instance;
    const auto* content = locate(object, *target.text_container); if (!content) return ObjectValueError::invalid_target;
    const TextRange* range = nullptr;
    for (const auto& r : state.ranges) if (r.range_id == *target.text_range_id) {
        if (range) return ObjectValueError::invalid_anchor; range = &r;
    }
    if (!range) return ObjectValueError::invalid_anchor;
    auto belongs = [&](const DesignTarget& other) { return !other.text_range_id || *other.text_range_id != range->range_id || other == target; };
    bool referenced = false;
    for (const auto& b : state.bindings) { if (!belongs(b.target)) return ObjectValueError::invalid_anchor; referenced |= b.target == target; }
    for (const auto& o : state.local_overrides) { if (!belongs(o.target)) return ObjectValueError::invalid_anchor; referenced |= o.target == target; }
    if (!referenced) return ObjectValueError::invalid_anchor;
    const auto a = endpoint(range->start), b = endpoint(range->end); if (!a || !b) return ObjectValueError::invalid_anchor;
    TextRangeAnchor privateRange{range->range_id, *a, *b};
    RichTextDelta delta; delta.delta_version = 1; delta.steps.push_back(InsertTextStep{range->start.paragraph_id, 0, "", {}});
    if (!semantic::internal::prepareTextRangeTransform(*content, delta, std::span{&privateRange, 1}).output)
        return ObjectValueError::invalid_anchor;
    const TextStyle* authored = nullptr;
    for (const auto& p : content->document.paragraphs) for (const auto& run : p.runs) if (!authored) authored = &run.style;
    if (!authored) return ObjectValueError::invalid_anchor;
    const auto result = lookup(state, target, *authored, VariableType::kTextStyle);
    if (result.error != ObjectValueError::none) return result.error;
    if (!result.value) return ObjectValueError::invalid_value;
    return ObjectValueError::font_not_ready;
}
TextStyleProjectionResult resolveTextStyleProjection(const semantic::DesignStateV1& state,
                                                     const semantic::ObjectRecord& object,
                                                     TextStyleProjectionBudget& budget) {
    using namespace semantic;
    using Position = std::pair<std::size_t, std::uint32_t>;
    struct Target final {
        const DesignTarget* target = nullptr;
        TextRangeAnchor anchor{};
        Position first{}, last{};
        TextStyle style{};
        bool touched = false;
    };
    const auto fail = [](ObjectValueError error) -> TextStyleProjectionResult { return {error, {}}; };
    const auto charge = [&](std::size_t amount, std::size_t factor, bool bytes) {
        const auto remaining = bytes ? budget.bytes : budget.work;
        if (amount && factor > remaining / amount) return false;
        return bytes ? budget.consume(0, amount * factor, 0) : budget.consume(0, 0, amount * factor);
    };
    if (state.version != 1 || object.id.isZero() || object.kind != ObjectKind::kRichText)
        return fail(ObjectValueError::invalid_target);
    const auto* source = std::get_if<RichTextContent>(&object.content);
    if (!source || !budget.consume(0, sizeof(std::array<Target, 256>) + sizeof(std::array<TextRangeAnchor, 256>), 512))
        return fail(ObjectValueError::invalid_target);
    std::array<Target, 256> targets{};
    std::array<TextRangeAnchor, 256> anchors{};
    std::size_t targetCount = 0;
    const TextContainer textContainer{TextContainerKind::kTextObject, {}, {}};
    const auto collect = [&](const DesignTarget& target) -> ObjectValueError {
        if (target.object_id != object.id || target.kind != DesignTargetKind::kTextStyle) return ObjectValueError::none;
        if (target.instance_source) return ObjectValueError::unsupported_instance;
        if (target.property_field_id || !target.text_range_id || target.text_range_id->isZero() ||
            !target.text_container || *target.text_container != textContainer) return ObjectValueError::invalid_target;
        if (!charge(targetCount, 1, false)) return ObjectValueError::invalid_target;
        for (std::size_t i = 0; i < targetCount; ++i) if (*targets[i].target == target) return ObjectValueError::none;
        if (targetCount == targets.size() || !budget.consume(1, 0, 0)) return ObjectValueError::invalid_target;
        targets[targetCount++].target = &target;
        return ObjectValueError::none;
    };
    if (!charge(state.bindings.size(), 1, false) || !charge(state.local_overrides.size(), 1, false))
        return fail(ObjectValueError::invalid_target);
    for (const auto& binding : state.bindings) if (const auto e = collect(binding.target); e != ObjectValueError::none) return fail(e);
    for (const auto& local : state.local_overrides) if (const auto e = collect(local.target); e != ObjectValueError::none) return fail(e);
    const auto paragraphCount = source->document.paragraphs.size();
    if (!charge(paragraphCount, 1, false)) return fail(ObjectValueError::invalid_target);
    std::size_t runCount = 0, textBytes = 0;
    for (const auto& paragraph : source->document.paragraphs) {
        if (!charge(paragraph.runs.size(), 1, false) || paragraph.runs.size() > 65536 - std::min(runCount, std::size_t{65536}))
            return fail(ObjectValueError::invalid_target);
        runCount += paragraph.runs.size();
        for (const auto& run : paragraph.runs) {
            if (run.text.size() > 8U * 1024U * 1024U - textBytes) return fail(ObjectValueError::invalid_target);
            textBytes += run.text.size();
        }
    }
    if (paragraphCount > 65536) return fail(ObjectValueError::invalid_target);
    for (std::size_t i = 0; i < targetCount; ++i) {
        const auto& target = *targets[i].target;
        // Prepay the repeated reference, mode and variable scans before lookup.
        for (const auto size : {state.ranges.size(), state.bindings.size(), state.local_overrides.size(),
                                state.variables.size(), state.modes.size()})
            if (!charge(size, 3, false)) return fail(ObjectValueError::invalid_target);
        for (const auto& mode : state.modes)
            if (!charge(mode.values.size(), 1, false)) return fail(ObjectValueError::invalid_target);
        const TextRange* range = nullptr;
        for (const auto& candidate : state.ranges) if (candidate.range_id == *target.text_range_id) {
            if (range) return fail(ObjectValueError::invalid_anchor);
            range = &candidate;
        }
        if (!range) return fail(ObjectValueError::invalid_anchor);
        const auto sameReference = [&](const DesignTarget& other) {
            return !other.text_range_id || *other.text_range_id != range->range_id || other == target;
        };
        for (const auto& binding : state.bindings) if (!sameReference(binding.target)) return fail(ObjectValueError::invalid_anchor);
        for (const auto& local : state.local_overrides) if (!sameReference(local.target)) return fail(ObjectValueError::invalid_anchor);
        const auto start = endpoint(range->start), end = endpoint(range->end);
        if (!start || !end) return fail(ObjectValueError::invalid_anchor);
        anchors[i] = {range->range_id, *start, *end};
        targets[i].anchor = anchors[i];
    }
    // validateTextRangeAnchors indexes at most one entry per paragraph, three
    // identities per range, and (if requested) one position per range. One
    // further entry per target covers the resolver override set. These are
    // estimated element costs, not allocator/RSS limits. No delta is applied.
    if (!charge(paragraphCount, 256, true) || !charge(targetCount, 5 * 256, true) ||
        !charge(paragraphCount, 8, false) || !charge(runCount, 8, false) ||
        !charge(targetCount, 8, false) || !charge(paragraphCount, paragraphCount, false) ||
        !charge(targetCount, 9 * targetCount + 2 * paragraphCount, false) ||
        !charge(textBytes, 1, false) || !charge(textBytes, 2, true))
        return fail(ObjectValueError::invalid_target);
    if (semantic::internal::validateTextRangeAnchors(*source, std::span{anchors.data(), targetCount}, false) !=
        semantic::internal::RangeTransformError::none) return fail(ObjectValueError::invalid_anchor);
    const TextStyle* authored = nullptr;
    for (const auto& paragraph : source->document.paragraphs)
        for (const auto& run : paragraph.runs) if (!authored) authored = &run.style;
    if (targetCount && !authored) return fail(ObjectValueError::invalid_anchor);
    for (std::size_t i = 0; i < targetCount; ++i) {
        if (!charge(paragraphCount, 2, false) || !charge(i, 1, false)) return fail(ObjectValueError::invalid_target);
        std::optional<std::size_t> first, last;
        for (std::size_t p = 0; p < paragraphCount; ++p) {
            if (source->document.paragraphs[p].id == targets[i].anchor.start.paragraph) first = p;
            if (source->document.paragraphs[p].id == targets[i].anchor.end.paragraph) last = p;
        }
        if (!first || !last) return fail(ObjectValueError::invalid_anchor);
        targets[i].first = {*first, targets[i].anchor.start.offset};
        targets[i].last = {*last, targets[i].anchor.end.offset};
        for (std::size_t j = 0; j < i; ++j)
            if (targets[i].first < targets[j].last && targets[j].first < targets[i].last)
                return fail(ObjectValueError::overlapping_range);
        const auto value = lookup(state, *targets[i].target, *authored, VariableType::kTextStyle);
        if (value.error != ObjectValueError::none || !value.value || !std::holds_alternative<TextStyle>(*value.value))
            return fail(value.error == ObjectValueError::none ? ObjectValueError::invalid_value : value.error);
        targets[i].style = std::get<TextStyle>(*value.value);
    }
    // Each range introduces at most two split points per paragraph. Charge a
    // conservative run bound for every paragraph before allocating output; the
    // byte-work bound accounts for repeated concatenations of adjacent runs.
    if (!charge(paragraphCount, targetCount * 2, false) ||
        !charge(paragraphCount, sizeof(Paragraph) + 2 * targetCount * sizeof(TextRun), true) ||
        !charge(runCount, sizeof(TextRun), true) ||
        !charge(textBytes, runCount + 2 * targetCount * paragraphCount + 2, true) ||
        !charge(textBytes, targetCount + 3, false)) return fail(ObjectValueError::invalid_target);
    RichTextContent output; output.layout = source->layout;
    output.document.paragraphs.reserve(paragraphCount);
    for (std::size_t p = 0; p < paragraphCount; ++p) {
        const auto& paragraph = source->document.paragraphs[p];
        std::uint32_t paragraphScalars = 0;
        for (const auto& run : paragraph.runs) for (const auto byte : run.text)
            if ((static_cast<unsigned char>(byte) & 0xc0U) != 0x80U) ++paragraphScalars;
        bool affected = false;
        for (std::size_t i = 0; i < targetCount; ++i) {
            if (targets[i].first.first > p || targets[i].last.first < p) continue;
            const auto first = targets[i].first.first == p ? targets[i].first.second : 0;
            const auto last = targets[i].last.first == p ? targets[i].last.second : paragraphScalars;
            if (first < last) affected = true;
        }
        if (!affected) { output.document.paragraphs.push_back(paragraph); continue; }
        Paragraph projected; projected.id = paragraph.id; projected.style = paragraph.style;
        projected.runs.reserve(paragraph.runs.size() + 2 * targetCount);
        std::uint32_t scalar = 0;
        for (const auto& run : paragraph.runs) {
            std::size_t begin = 0, cursor = 0;
            TextStyle segmentStyle = run.style;
            bool haveSegment = false;
            const auto append = [&](std::size_t end, const TextStyle& style) {
                if (end == begin) return;
                if (projected.runs.empty() || projected.runs.back().style != style)
                    projected.runs.push_back({{}, style});
                projected.runs.back().text.append(run.text, begin, end - begin);
            };
            while (cursor < run.text.size()) {
                TextStyle selected = run.style;
                for (std::size_t i = 0; i < targetCount; ++i)
                    if (targets[i].first <= Position{p, scalar} && Position{p, scalar} < targets[i].last) {
                        selected = targets[i].style; targets[i].touched = true;
                    }
                if (haveSegment && selected != segmentStyle) { append(cursor, segmentStyle); begin = cursor; }
                segmentStyle = selected; haveSegment = true;
                ++cursor;
                while (cursor < run.text.size() && (static_cast<unsigned char>(run.text[cursor]) & 0xc0U) == 0x80U) ++cursor;
                ++scalar;
            }
            if (haveSegment) append(cursor, segmentStyle);
        }
        output.document.paragraphs.push_back(std::move(projected));
    }
    for (std::size_t i = 0; i < targetCount; ++i) if (!targets[i].touched) return fail(ObjectValueError::invalid_anchor);
    return {ObjectValueError::none, std::move(output)};
}

ObjectColorResult calculateUnboundTextStylesForMeasurement(const semantic::DesignStateV1& state, const semantic::ObjectRecord& object,
                                      text::RichTextLayoutService& service, const runtime::ResourceProvider& resources, float width,
                                      const semantic::ResourceManifest& manifest) {
    using namespace semantic;
    if (state.version != 1 || object.id.isZero() || !std::isfinite(width) || width <= 0)
        return {ObjectValueError::invalid_target, {}};
    std::vector<DesignTarget> targets;
    const auto collect = [&](const DesignTarget& t) -> ObjectValueError {
        if (t.object_id != object.id || t.kind != DesignTargetKind::kTextStyle) return ObjectValueError::none;
        if (t.instance_source) return ObjectValueError::unsupported_instance;
        if (std::find(targets.begin(), targets.end(), t) == targets.end()) {
            if (targets.size() == 256) return ObjectValueError::invalid_target;
            targets.push_back(t);
        }
        return ObjectValueError::none;
    };
    for (const auto& b : state.bindings) if (const auto e = collect(b.target); e != ObjectValueError::none) return {e, {}};
    for (const auto& o : state.local_overrides) if (const auto e = collect(o.target); e != ObjectValueError::none) return {e, {}};
    if (targets.empty() || targets.size() > 256) return {ObjectValueError::invalid_target, {}};
    struct Interval { TextContainer container; std::pair<std::size_t, std::uint32_t> start, end; };
    std::vector<Interval> intervals;
    ObjectRecord copy = object;
    std::size_t byteWork = 0, structureWork = 0;
    for (const auto& target : targets) {
        if (!target.text_container) return {ObjectValueError::invalid_target, {}};
        const auto* source = locate(object, *target.text_container);
        if (!source) return {ObjectValueError::invalid_target, {}};
        constexpr std::size_t maxStructureWork = 2000000, maxByteWork = 64U * 1024U * 1024U;
        if (source->document.paragraphs.size() > maxStructureWork - structureWork)
            return {ObjectValueError::invalid_target, {}};
        structureWork += source->document.paragraphs.size();
        for (const auto& paragraph : source->document.paragraphs) {
            if (paragraph.runs.size() > maxStructureWork - structureWork) return {ObjectValueError::invalid_target, {}};
            structureWork += paragraph.runs.size();
            for (const auto& run : paragraph.runs) {
                if (run.text.size() > maxByteWork - byteWork) return {ObjectValueError::invalid_target, {}};
                byteWork += run.text.size();
            }
        }
        const auto preflight = preflightTextStyle(state, object, target);
        if (preflight != ObjectValueError::font_not_ready) return {preflight, {}};
        const auto* original = locate(object, *target.text_container);
        auto* projected = const_cast<RichTextContent*>(locate(copy, *target.text_container));
        if (!original || !projected) return {ObjectValueError::invalid_target, {}};
        const auto rangeIt = std::find_if(state.ranges.begin(), state.ranges.end(), [&](const auto& r) { return r.range_id == *target.text_range_id; });
        if (rangeIt == state.ranges.end()) return {ObjectValueError::invalid_anchor, {}};
        auto paragraphIndex = [&](ObjectId id) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < original->document.paragraphs.size(); ++i)
                if (original->document.paragraphs[i].id == id) return i;
            return {};
        };
        const auto first = paragraphIndex(rangeIt->start.paragraph_id), last = paragraphIndex(rangeIt->end.paragraph_id);
        if (!first || !last || *first > *last) return {ObjectValueError::invalid_anchor, {}};
        const Interval interval{*target.text_container, {*first,rangeIt->start.scalar_offset}, {*last,rangeIt->end.scalar_offset}};
        for (const auto& other : intervals) if (other.container == interval.container && interval.start < other.end && other.start < interval.end)
            return {ObjectValueError::overlapping_range, {}};
        intervals.push_back(interval);
        const TextStyle* authored = nullptr;
        for (const auto& p : original->document.paragraphs) for (const auto& run : p.runs) if (!authored) authored = &run.style;
        if (!authored) return {ObjectValueError::invalid_anchor, {}};
        const auto value = lookup(state, target, *authored, VariableType::kTextStyle);
        if (value.error != ObjectValueError::none || !value.value || !std::holds_alternative<TextStyle>(*value.value))
            return {value.error == ObjectValueError::none ? ObjectValueError::invalid_value : value.error, {}};
        const auto style = std::get<TextStyle>(*value.value);
        RichTextDelta delta; delta.delta_version = 1;
        for (std::size_t i = *first; i <= *last; ++i) {
            std::uint64_t count = 0;
            for (const auto& run : original->document.paragraphs[i].runs)
                for (const auto byte : run.text) if ((static_cast<unsigned char>(byte) & 0xc0U) != 0x80U) ++count;
            if (count > UINT32_MAX) return {ObjectValueError::invalid_anchor, {}};
            const auto start = i == *first ? rangeIt->start.scalar_offset : 0;
            const auto end = i == *last ? rangeIt->end.scalar_offset : static_cast<std::uint32_t>(count);
            if (end < start || end > count) return {ObjectValueError::invalid_anchor, {}};
            if (end > start) delta.steps.push_back(SetInlineStyleStep{original->document.paragraphs[i].id,start,end-start,style});
        }
        if (delta.steps.empty()) return {ObjectValueError::invalid_anchor, {}};
        RichTextContent next;
        if (!semantic::internal::prepareRichTextDeltaState(*projected, delta, &next).ok()) return {ObjectValueError::invalid_anchor, {}};
        *projected = std::move(next);
    }
    // Shape the final text for each affected container through the real service.
    // Both the service observations and caller's byte provider must still agree.
    std::vector<std::vector<text::internal::ScopedFontObservation>> observations;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        bool seen = false;
        for (std::size_t j = 0; j < i; ++j) if (targets[j].text_container == targets[i].text_container) seen = true;
        if (seen) continue;
        const auto* content = locate(copy, *targets[i].text_container);
        if (!content) return {ObjectValueError::invalid_target, {}};
        const auto snapshot = service.resolveFrameMeasurement(object.id, *content, width);
        if (!snapshot) return {ObjectValueError::font_not_ready, {}};
        auto validated = text::internal::validateScopedFontObservations(manifest, resources, *snapshot);
        if (!validated) return {ObjectValueError::font_not_ready, {}};
        for (const auto& paragraph : content->document.paragraphs) for (const auto& run : paragraph.runs) {
            if (!run.style.font_resource_id) return {ObjectValueError::font_not_ready, {}};
            const auto it = std::find_if(snapshot->fonts.begin(), snapshot->fonts.end(), [&](const auto& f) {
                return f.resourceId == *run.style.font_resource_id && f.weight == run.style.weight && f.italic == run.style.italic;
            });
            if (it == snapshot->fonts.end()) return {ObjectValueError::font_not_ready, {}};
        }
        observations.push_back(std::move(*validated));
    }
    for (const auto& group : observations) {
        if (!text::internal::recheckScopedFontObservations(resources, group))
            return {ObjectValueError::font_not_ready, {}};
    }
    return {ObjectValueError::none, std::move(copy)};
}


} // namespace canvas::interaction::document_variables
