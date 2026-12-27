#pragma once

#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::semantic::internal {

enum class IdentityInventoryIssue { kNeedsFinalValidation, kInvalid, kDuplicate, kMissing, kRole, kLimit, kResource };
struct IdentityInventoryResult final {
    IdentityInventoryIssue issue = IdentityInventoryIssue::kNeedsFinalValidation;
    ObjectId identity{};
};

// Matches every active document or container-scoped identity in the supplied
// graph against the ledger. This checks inventory only: callers must separately
// validate the graph, owner, generation, provenance, authorization and history.
// Each identity domain is capped at 65535 entries and work is capped at
// sixteen million logical units. Inputs must already pass the relevant
// operation/snapshot encoded-byte cap.
[[nodiscard]] IdentityInventoryResult auditDesignIdentityInventory(
    const DesignStateV1&, std::span<const ObjectRecord> live);

} // namespace canvas::semantic::internal
