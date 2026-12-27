#pragma once

#include "canvas/semantic/object_content.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <variant>

namespace canvas::interaction::document_variables {

// Private, transient inputs from a validated document read view. The owner
// resolves IDs, target applicability, resource existence and range anchors first.
using Value = std::variant<semantic::ColorValue, double, semantic::TextStyle>;
struct Override final {
    std::size_t specificity = 0;
    Value value;
};
struct Input final {
    Value authored;
    std::optional<Value> variable_default;
    std::optional<Value> mode_value;
    std::span<const Override> overrides;
};
enum class Error { none, type_mismatch, invalid_value, mode_without_binding, ambiguous_override };
enum class Source { authored, variable_default, mode, override_value };
struct Result final {
    Error error = Error::none;
    std::optional<Value> value;
    Source source = Source::authored;
};

// This function neither owns state nor establishes that references are valid.
// A mode value requires a resolved binding and each supplied value must have
// the target's type. A missing mode entry uses the variable default.
[[nodiscard]] Result resolve(const Input& input);

} // namespace canvas::interaction::document_variables
