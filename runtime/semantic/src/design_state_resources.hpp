#pragma once

#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/resource_manifest.hpp"

#include <span>

namespace canvas::semantic::internal {

// Validates semantic font references, not availability of actual font bytes.
// This is one precondition; graph and target validation remain independent.
[[nodiscard]] bool validateDesignFontReferences(
    const DesignStateV1&, std::span<const ObjectRecord>, const ResourceManifest&);

} // namespace canvas::semantic::internal
