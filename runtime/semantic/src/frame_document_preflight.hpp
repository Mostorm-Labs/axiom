#pragma once

#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::semantic::internal {

// Local structural preflight only; it does not approve expanded instances,
// dependency cycles, target resolution or a complete document transaction.
enum class FramePreflightIssue { kNeedsCrossDomainValidation, kInvalidFrame, kChild, kTransform };
struct FramePreflightResult final {
    FramePreflightIssue issue = FramePreflightIssue::kNeedsCrossDomainValidation;
    ObjectId object{};
};
[[nodiscard]] FramePreflightResult preflightFrameDocument(
    const DesignStateV1&, std::span<const ObjectRecord> live);

} // namespace canvas::semantic::internal
