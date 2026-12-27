#pragma once

#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/document_id.hpp"

#include <span>

namespace canvas::semantic::internal {
enum class IdentityCopyIssue { kNeedsFinalValidation, kInvalid, kGraph, kSource, kMapping, kDigest, kUnsupported, kResource };

// Checks one scoped copy claim against the actual before graph and destination
// object. This is not admission: document owner/generation, after graph,
// references, authorization and accepted history remain caller requirements.
[[nodiscard]] IdentityCopyIssue preflightScopedIdentityCopy(
    DocumentId, OperationId, const IdentityRecord& destination, const DesignStateV1& before,
    std::span<const ObjectRecord> beforeLive, const ObjectRecord& destinationObject);
} // namespace canvas::semantic::internal
