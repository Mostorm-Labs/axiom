#pragma once
#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include <span>
namespace canvas::semantic::internal {
enum class DetachReferenceIssue { kNeedsFinalValidation, kInvalidIndex, kInvalidGraph, kUnprovenChange, kResource };
// Inputs must already satisfy the enclosing operation/snapshot byte budget.
// This restricted stage only accepts unchanged graphs; it proves neither a
// detach nor its authorization. Changed graphs require later copy/move proof.
[[nodiscard]] DetachReferenceIssue compareDetachReferenceInputs(
    const DesignStateV1&, std::span<const ObjectRecord>, const ResourceManifest&,
    const DesignStateV1&, std::span<const ObjectRecord>, const ResourceManifest&);
// Ordinary forward detach with unchanged authored references only. Input byte
// and aggregate operation budgets, history and authorization are caller-owned.
[[nodiscard]] DetachReferenceIssue compareOrdinaryDetachReferences(
    const DesignStateV1&, std::span<const ObjectRecord>,
    const DesignStateV1&, std::span<const ObjectRecord>, ObjectId instance,
    const ResourceManifest&);
}
