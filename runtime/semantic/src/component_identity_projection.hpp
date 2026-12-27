#pragma once
#include "design_identity_preflight.hpp"
#include "canvas/semantic/design_state.hpp"
#include <span>

namespace canvas::semantic::internal {
enum class ComponentIdentityIssue { kNeedsFinalValidation, kGraph, kLimit, kMissing, kDuplicate, kRole, kLocation, kWitness };
struct ComponentIdentityResult {
    ComponentIdentityIssue issue = ComponentIdentityIssue::kNeedsFinalValidation;
    ObjectId identity{};
};
// Pure structural projection, not admission. The caller owns the accepted
// ledger, document basis, copy provenance and exact preimage checks. Ordinary
// live objects are compared only when a component identity changes role;
// unrelated roles and scoped identities are left to their owning validators.
// clearedMaskIds is a declaration, not proof of an operation's clear. Nested
// source masks fail closed until their atomic removal can be proved.
[[nodiscard]] ComponentIdentityResult preflightComponentIdentityProjection(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    std::span<const IdentityRecord> beforeIdentities,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive,
    std::span<const IdentityRecord> afterIdentities,
    std::span<const IdentityMigration> witnesses,
    std::span<const ObjectId> clearedMaskIds = {});
} // namespace canvas::semantic::internal
