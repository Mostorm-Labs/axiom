#pragma once

#include "canvas/semantic/design_state.hpp"
#include <span>
#include <string>

namespace canvas::semantic::internal {
// Checks only explicit target collisions. References, types, ranges, resources,
// hierarchy and full transaction validation remain separate gates.
enum class DesignTargetPreflightIssue { kNeedsCrossDomainValidation, kLimit, kConflict };
struct DesignTargetPreflightResult final {
    DesignTargetPreflightIssue issue = DesignTargetPreflightIssue::kNeedsCrossDomainValidation;
    ObjectId object{};
};
[[nodiscard]] DesignTargetPreflightResult preflightDesignTargetConflicts(
    const DesignStateV1&, std::span<const ObjectRecord> live);
// Internal equality key only, not a wire encoding or ordering contract.
[[nodiscard]] std::string designTargetKey(const DesignTarget&, bool overlap);
} // namespace canvas::semantic::internal
