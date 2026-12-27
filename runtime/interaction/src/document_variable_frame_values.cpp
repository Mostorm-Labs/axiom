#include "document_variable_frame_values.hpp"
#include "document_variable_resolution.hpp"

#include <array>
#include <span>

namespace canvas::interaction::document_variables {
namespace {
using namespace semantic;
FrameValueResult fail(FrameValueError e) { return {e, std::nullopt}; }
bool matches(const DesignTarget& target, ObjectId object, DesignTargetKind kind) {
    return target.object_id == object && target.kind == kind && !target.instance_source &&
        !target.property_field_id && !target.text_range_id && !target.text_container;
}
}
FrameValueResult calculateFrameValues(const semantic::DesignStateV1& state,
                                      const semantic::ObjectRecord& object) {
    using namespace semantic;
    const auto* frame = std::get_if<FrameContentV1>(&object.content);
    if (object.id.isZero() || object.kind != ObjectKind::kFrame || object.kind_version != 1 ||
        !frame || frame->version != 1 || state.version != 1) return fail(FrameValueError::invalid_target);
    const ThemeModeV1* mode = nullptr;
    if (state.modes.empty()) {
        if (state.active_mode_id) return fail(FrameValueError::invalid_mode);
    } else {
        if (!state.active_mode_id || state.active_mode_id->isZero()) return fail(FrameValueError::invalid_mode);
        for (const auto& m : state.modes) if (m.mode_id == *state.active_mode_id) {
            if (mode) return fail(FrameValueError::invalid_mode);
            mode = &m;
        }
        if (!mode) return fail(FrameValueError::invalid_mode);
    }
    for (const auto& b : state.bindings)
        if (b.target.object_id == object.id && b.target.instance_source) return fail(FrameValueError::unsupported_instance);
    for (const auto& o : state.local_overrides)
        if (o.target.object_id == object.id && o.target.instance_source) return fail(FrameValueError::unsupported_instance);
    constexpr std::array kinds{DesignTargetKind::kFrameGap, DesignTargetKind::kFramePaddingLeft,
        DesignTargetKind::kFramePaddingTop, DesignTargetKind::kFramePaddingRight, DesignTargetKind::kFramePaddingBottom};
    const std::array authored{frame->gap, frame->padding_left, frame->padding_top, frame->padding_right, frame->padding_bottom};
    std::array<double, 5> values{};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        const BindingV1* binding = nullptr; const LocalOverrideV1* local = nullptr;
        for (const auto& b : state.bindings) {
            if (b.target.object_id != object.id || b.target.kind != kinds[i]) continue;
            if (!matches(b.target, object.id, kinds[i]) || binding || b.binding_id.isZero() || b.variable_id.isZero())
                return fail(FrameValueError::invalid_binding);
            binding = &b;
        }
        for (const auto& o : state.local_overrides) {
            if (o.target.object_id != object.id || o.target.kind != kinds[i]) continue;
            if (!matches(o.target, object.id, kinds[i]) || local || o.override_id.isZero()) return fail(FrameValueError::invalid_binding);
            local = &o;
        }
        std::optional<Value> fallback, active;
        if (binding) {
            const VariableV1* variable = nullptr;
            for (const auto& v : state.variables) if (v.variable_id == binding->variable_id) {
                if (variable) return fail(FrameValueError::invalid_binding);
                variable = &v;
            }
            if (!variable || variable->type != VariableType::kSpacing || !std::holds_alternative<double>(variable->default_value))
                return fail(FrameValueError::invalid_binding);
            fallback = std::get<double>(variable->default_value);
            if (mode) for (const auto& m : mode->values) if (m.variable_id == variable->variable_id) {
                if (active || !std::holds_alternative<double>(m.value)) return fail(FrameValueError::invalid_binding);
                active = std::get<double>(m.value);
            }
        }
        std::array<Override, 1> overrides{};
        std::span<const Override> selected;
        if (local) {
            if (!std::holds_alternative<double>(local->value)) return fail(FrameValueError::invalid_binding);
            overrides[0] = {1, std::get<double>(local->value)};
            selected = overrides;
        }
        const auto result = resolve({authored[i], fallback, active, selected});
        if (result.error != Error::none || !result.value) return fail(FrameValueError::invalid_value);
        values[i] = std::get<double>(*result.value);
    }
    return {FrameValueError::none, FrameValues{values[0], values[1], values[2], values[3], values[4]}};
}
} // namespace canvas::interaction::document_variables
