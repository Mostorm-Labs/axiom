#pragma once

#include "canvas/semantic/applied_operation_ledger.hpp"

namespace canvas::semantic::internal {
// Owner-thread-only inspection. The pointer must not escape the synchronous
// read scope or survive a mutation of the ledger. This is not admission.
class AcceptedOperationAccess final {
 public:
    [[nodiscard]] static const Operation* find(const AppliedOperationLedger& ledger, const OperationId& id) {
        const auto found = ledger.entries_.find(id);
        return found == ledger.entries_.end() ? nullptr : &found->second.canonical_operation;
    }
};
} // namespace canvas::semantic::internal
