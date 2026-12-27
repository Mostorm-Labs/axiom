#pragma once
#include "design_binding_transfer_claim.hpp"
#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/document_id.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include <span>
namespace canvas::semantic::internal {
enum class ColorTransferIssue { kNeedsFinalValidation, kInvalidGraph, kInvalidClaim, kDigest,
    kUnreportedChange, kUnsupported, kLimit, kResource };
// Unverified private candidate: shared canonical digest crashes in the current
// sanitizer build. Do not integrate or use this result for operation admission.
// Caller must bind inputs to the guarded operation,
// enforce operation byte/work budgets, owner, history and authorization.
[[nodiscard]] ColorTransferIssue compareDetachColorTransfers(
    DocumentId, OperationId, const DesignStateV1&, std::span<const ObjectRecord>,
    const DesignStateV1&, std::span<const ObjectRecord>, const ResourceManifest&,
    ObjectId outer, std::span<const BindingTransferClaim>);
}
