#pragma once

#include "canvas/semantic/delete_closure.hpp"
#include "canvas/semantic/operation.hpp"
#include "canvas/semantic/restore_planner.hpp"
#include "canvas/semantic/operation_specific_validation.hpp"
#include "canvas/semantic/change_set.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace canvas::semantic {

enum class PrepareDisposition : std::uint8_t {
    kPrepared = 0,
    kAlreadyApplied,
    kRejected,
};

struct PreparedApplyPlan final {
    Operation operation{};
    std::vector<ObjectRecord> creates;
    std::vector<ObjectRecord> replacements;
    std::vector<ObjectId> deletes;
    std::optional<DeleteClosure> delete_closure;
    std::optional<ResourceManifest> manifest;
    std::optional<foundation::DocumentBackground> background;
    // Outer presence denotes a change; inner absence removes design state.
    std::optional<std::optional<DesignStateV1>> design_state;
    std::vector<ResourceManifestSemanticChange> resource_changes;
};

struct PrepareResult final {
    PrepareDisposition disposition = PrepareDisposition::kRejected;
    StatefulResult error{};
    std::optional<PreparedApplyPlan> plan;
};

[[nodiscard]] PrepareResult prepareApplyPlan(
    const Operation& operation,
    const StatefulValidationContext& context);

} // namespace canvas::semantic
