#pragma once

#include "canvas/semantic/design_state.hpp"

namespace canvas::semantic::internal {
// Private canonicalization helpers. They do not admit Operations or snapshots.
// On failure the passed scratch value may be partially normalized.
[[nodiscard]] bool normalizeDesignState(DesignStateV1&);
[[nodiscard]] bool normalizeDesignOperation(EditDesignStateOpV1&);
} // namespace canvas::semantic::internal
