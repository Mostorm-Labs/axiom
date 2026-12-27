#pragma once

#include "document_variable_resolution.hpp"
#include "canvas/semantic/component_expansion_candidate.hpp"

#include <optional>
#include <span>

namespace canvas::interaction::document_variables {

// Pure, non-authoritative calculation only. All arguments must come from the
// same owner-bound, bounded, cross-domain-validated, current synchronous read.
// The caller must recheck freshness after calculation; this function proves none
// of those prerequisites and its result is not a production read or admission.
// In particular, a definition binding plus an occurrence binding, or an outer
// plus a nested occurrence binding, has no specified winner even if they name
// the same variable; all such multiple matches return ambiguous_binding.
enum class InstanceColorError {
    none, invalid_input, unsupported, invalid_mode, invalid_binding,
    ambiguous_binding, conflict, invalid_value, limit
};
struct InstanceColorValue final {
    semantic::FillStyleValue fill;
    Source source;
};
struct InstanceColorResult final {
    InstanceColorError error = InstanceColorError::invalid_input;
    std::optional<InstanceColorValue> value;
};

[[nodiscard]] InstanceColorResult calculateInstanceFillColor(
    const semantic::DesignStateV1&, std::span<const semantic::ObjectRecord> live,
    const semantic::ComponentExpansionCandidate&, semantic::ObjectId instance,
    const semantic::SourcePath&, semantic::ObjectId materialized);

} // namespace canvas::interaction::document_variables
