#pragma once

#include "canvas/semantic/internal/design_identity.hpp"
#include "canvas/semantic/semantic_error.hpp"
#include "canvas/semantic/stateful_validation.hpp"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace canvas::semantic::internal {
enum class IdentityPreflightIssue {
    kNeedsFinalValidation, kLimit, kInvalid, kDuplicate, kLedgerLoss,
    kOriginChanged, kRoleChanged, kMissingWitness, kWrongDocument, kResource
};
struct IdentityPreflightResult final {
    IdentityPreflightIssue issue = IdentityPreflightIssue::kNeedsFinalValidation;
    ObjectId identity{};
};
[[nodiscard]] bool validIdentityRecord(const IdentityRecord&);
[[nodiscard]] bool validIdentityKey(const IdentityKey&);
// Owner/path fields are reserved for materialized roles; scoped identities use
// the owner and container in their key. New adoption, reactivation and reverse
// detach stay closed until the owner can prove their exact historical basis.
// A candidate result does not validate actual object ownership, staged graph
// transitions, historical preimages, or a caller-supplied adoption basis.
[[nodiscard]] IdentityPreflightResult preflightIdentityTransition(
    DocumentId document, OperationId operation, std::span<const IdentityRecord> before,
    std::span<const IdentityRecord> after, const AppliedOperationView& accepted,
    std::optional<std::array<std::uint8_t, 32>> adoptionBasis = std::nullopt,
    std::span<const IdentityMigration> migrations = {});

// Same-session candidate check. The owner must supply its actually published
// AppliedOperationLedger, bind the complete candidate images to its current
// document, generation and prepared plan, and validate the full graph before
// committing. This function does not authenticate a loaded document, restore
// History, or grant admission. Its positive result remains needs-final.
// Inverses are limited to exact image swaps with identity creation/retirement;
// role migration and inverse chains longer than a single redo remain closed.
[[nodiscard]] IdentityPreflightResult preflightIdentityTransition(
    const Operation& candidate, const AppliedOperationView& accepted,
    std::span<const IdentityMigration> migrations = {});
// Only the owner may pass the retained, commit-published complete legacy graph.
[[nodiscard]] IdentityPreflightResult preflightIdentityTransition(
    const Operation& candidate, const AppliedOperationView& accepted,
    std::span<const ObjectRecord> acceptedLegacyBefore,
    std::span<const IdentityMigration> migrations = {});

// Owner-thread only: accepted must be the Runtime's actually published ledger,
// current its current document store, and inverseId a fresh Runtime allocation.
// Returns an owned candidate, never an admission or commit. Both design images
// normally exist; a first edit from absent state is limited to an entirely
// new graph with no adoption. The caller must bind document/generation,
// enforce byte/work budgets, validate the full graph and submit atomically.
[[nodiscard]] std::optional<Operation> constructAcceptedIdentityInverse(
    const Operation& original, const ObjectStore& current, OperationId inverseId,
    const AppliedOperationView& accepted);
[[nodiscard]] std::optional<Operation> constructAcceptedIdentityInverse(
    const Operation& original, const ObjectStore& current, OperationId inverseId,
    const AppliedOperationView& accepted, std::span<const ObjectRecord> acceptedLegacyBefore);

enum class DesignHistoryInverseBudgetIssue { kReady, kUnsupported, kGuard, kSourceLimit, kWorkLimit, kEncoding, kResource };
struct DesignHistoryInverseBudgetResult final {
    DesignHistoryInverseBudgetIssue issue = DesignHistoryInverseBudgetIssue::kUnsupported;
    std::size_t inverse_wire_bytes = 0;
    // Bounded source nodes, path elements and key bytes scanned, not heap bytes.
    std::size_t bounded_work_units = 0;
    SemanticError encoding_error = SemanticError::kNone;
};
// Owner supplies the current and staged stores from the same prepared plan.
// Measurement is not admission, history evidence, an allocation, or a
// promise of later acceptance. Unsupported values fail closed.
[[nodiscard]] DesignHistoryInverseBudgetResult prepareDesignHistoryInverseBudget(
    const Operation& forward, const ObjectStore& before, const ObjectStore& after);
} // namespace canvas::semantic::internal
