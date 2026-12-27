#pragma once

#include "canvas/semantic/design_value.hpp"
#include <array>
#include <cstdint>

namespace canvas::semantic::internal {

// A private comparison input, not yet a serialized or authorized operation.
// The owner must bind it to the guarded Operation and exact before/after graph;
// a separately supplied claim alone must never authorize a transfer.
enum class BindingTransferKind : std::uint8_t { kInvalid = 0, kCopy = 1, kMove = 2 };
struct BindingTransferClaim final {
    BindingTransferKind kind = BindingTransferKind::kInvalid;
    ObjectId source_binding_id{};
    ObjectId destination_binding_id{};
    ObjectId outer_instance_id{};
    SourcePath source_path;
    // Recomputed from the owner-guarded document, full source state and path
    // using designIdentityCopyDigest with IdentityRole::kBinding.
    std::array<std::uint8_t, 32> source_preimage_digest{};
    bool operator==(const BindingTransferClaim&) const = default;
};

} // namespace canvas::semantic::internal
