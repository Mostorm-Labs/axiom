#pragma once
#include "canvas/semantic/component_expansion_candidate.hpp"

namespace canvas::semantic::internal {
// Call only within the same synchronous scope as a successful same-graph
// audit. This is not a public validation or admission entry point.
[[nodiscard]] ComponentExpansionCandidate expandComponentAfterAudit(
    const DesignStateV1&, std::span<const ObjectRecord>, ObjectId instanceRoot);
}
