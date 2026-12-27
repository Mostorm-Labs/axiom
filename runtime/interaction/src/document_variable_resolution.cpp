#include "document_variable_resolution.hpp"

#include <cmath>
#include <type_traits>
#include <unordered_set>

namespace canvas::interaction::document_variables {
namespace {
bool validColor(const semantic::ColorValue& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) &&
           std::isfinite(c.a) && c.r >= 0 && c.r <= 1 && c.g >= 0 && c.g <= 1 &&
           c.b >= 0 && c.b <= 1 && c.a >= 0 && c.a <= 1;
}
bool valid(const Value& value) {
    return std::visit([](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, semantic::ColorValue>) return validColor(v);
        else if constexpr (std::is_same_v<T, double>) return std::isfinite(v) && v >= 0 && v <= 1000000;
        else return v.font_resource_id && !v.font_resource_id->value.isZero() &&
            std::isfinite(v.font_size) && v.font_size > 0 && v.weight >= 100 &&
            v.weight <= 900 && v.weight % 100 == 0 && validColor(v.color);
    }, value);
}
} // namespace

Result resolve(const Input& input) {
    if (input.mode_value && !input.variable_default) return {Error::mode_without_binding, {}, {}};
    const auto check = [&](const Value& value) {
        if (value.index() != input.authored.index()) return Error::type_mismatch;
        return valid(value) ? Error::none : Error::invalid_value;
    };
    if (const auto error = check(input.authored); error != Error::none) return {error, {}, {}};
    if (input.variable_default) {
        if (const auto error = check(*input.variable_default); error != Error::none) return {error, {}, {}};
    }
    if (input.mode_value) {
        if (const auto error = check(*input.mode_value); error != Error::none) return {error, {}, {}};
    }
    const Override* winner = nullptr;
    std::unordered_set<std::size_t> specificities;
    for (const auto& candidate : input.overrides) {
        if (const auto error = check(candidate.value); error != Error::none) return {error, {}, {}};
        if (!specificities.insert(candidate.specificity).second) return {Error::ambiguous_override, {}, {}};
        if (!winner || candidate.specificity > winner->specificity) {
            winner = &candidate;
        }
    }
    if (winner) return {Error::none, winner->value, Source::override_value};
    if (input.mode_value) return {Error::none, *input.mode_value, Source::mode};
    if (input.variable_default) return {Error::none, *input.variable_default, Source::variable_default};
    return {Error::none, input.authored, Source::authored};
}
} // namespace canvas::interaction::document_variables
