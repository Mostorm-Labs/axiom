#pragma once

#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::semantic::internal {

// A narrow audit only: callers supply the source binding IDs identified by
// their occurrence resolver. Even kPreserved leaves provenance, completeness,
// instance references, destination and full-graph validation unproved.
enum class DetachSourceAudit { kPreserved, kInvalid, kChanged, kLimit, kResource };
[[nodiscard]] DetachSourceAudit auditDetachSourcePreservation(
    const DesignStateV1& before, const DesignStateV1& after,
    std::span<const ObjectId> sourceBindingIds);
}
