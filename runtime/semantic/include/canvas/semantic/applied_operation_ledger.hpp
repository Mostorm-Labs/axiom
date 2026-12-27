#pragma once

#include "canvas/semantic/stateful_validation.hpp"

#include <map>
#include <optional>

namespace canvas::semantic {

class OperationEngine;
namespace internal { class AcceptedOperationAccess; }

class AppliedOperationLedger final : public AppliedOperationView {
  public:
    [[nodiscard]] std::optional<AppliedOperationEntry> find(
        const OperationId& id) const override;

  private:
    friend class OperationEngine;
    friend class PreparedEraseOperation;
    friend class internal::AcceptedOperationAccess;

    [[nodiscard]] bool recordApplied(const Operation& canonical_operation);
    using ReservedEntry = std::map<OperationId, AppliedOperationEntry>::node_type;
    [[nodiscard]] std::optional<ReservedEntry> reserveContainerEntry(const Operation&, bool required = false);
    [[nodiscard]] bool recordReservedOrApplied(const Operation&, std::optional<ReservedEntry>);

    std::map<OperationId, AppliedOperationEntry> entries_;
};

} // namespace canvas::semantic
