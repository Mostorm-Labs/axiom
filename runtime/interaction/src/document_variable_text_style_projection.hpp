#pragma once
#include "document_variable_value_error.hpp"
#include "canvas/semantic/design_state.hpp"
#include <cstddef>
#include <optional>

namespace canvas::interaction::document_variables {
// One instance is owned by the complete audited measurement scope. Measurement
// and every projection must reserve their costs before work/allocation. Costs
// are conservative estimates, not a bound on allocator capacity or RSS.
struct TextStyleProjectionBudget final {
    std::size_t targets = 256;
    std::size_t bytes = 64U * 1024U * 1024U;
    std::size_t work = 2000000;
    [[nodiscard]] bool consume(std::size_t targetCost, std::size_t byteCost,
                               std::size_t workCost) noexcept {
        if (targetCost > targets || byteCost > bytes || workCost > work) return false;
        targets -= targetCost; bytes -= byteCost; work -= workCost;
        return true;
    }
};
struct TextStyleProjectionResult final {
    ObjectValueError error = ObjectValueError::none;
    std::optional<semantic::RichTextContent> content;
};
// Ordinary RichText only. Inputs must come from the same audited owner and live
// graph; this function does not prove provenance, measure, commit or publish.
// Success owns the full content, including when there are no text bindings.
// Errors contain no content and do not refund budget; exceptions propagate and
// invalidate the scope. The owner must recheck all resources before publication.
[[nodiscard]] TextStyleProjectionResult resolveTextStyleProjection(
    const semantic::DesignStateV1&, const semantic::ObjectRecord&, TextStyleProjectionBudget&);
}
