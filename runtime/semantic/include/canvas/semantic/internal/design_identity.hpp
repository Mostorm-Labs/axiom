#pragma once

#include "canvas/semantic/design_value.hpp"
#include "canvas/semantic/operation_id.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <tuple>

namespace canvas::semantic::internal {
// Internal persistence value model, not an admission decision. Paragraph keys
// include the full text container; rows and columns use distinct table scopes.
enum class IdentityScope : std::uint8_t { kDocument = 1, kTableRow = 2, kTableColumn = 3, kParagraph = 4 };
enum class IdentityRole : std::uint8_t {
    kObject = 1, kDefinition, kSourceObject, kInstance, kMaterialized, kVariable,
    kMode, kBinding, kLocalOverride, kInstanceOverride, kRange, kEndpoint,
    kTableRow, kTableColumn, kParagraph
};
enum class IdentityOriginKind : std::uint8_t { kCreated = 1, kAdopted = 2 };
struct IdentityKey final {
    IdentityScope scope = IdentityScope::kDocument;
    ObjectId id{};
    std::optional<ObjectId> owner;
    std::optional<TextContainer> text_container;
    bool operator==(const IdentityKey&) const = default;
};
[[nodiscard]] inline auto identityKeyOrder(const IdentityKey& key) {
    return std::tuple{key.scope, key.id, key.owner, key.text_container.has_value(),
        key.text_container ? key.text_container->kind : TextContainerKind::kInvalid,
        key.text_container ? key.text_container->row_id : std::optional<ObjectId>{},
        key.text_container ? key.text_container->column_id : std::optional<ObjectId>{}};
}
// A claim only: the staged graph and accepted operation must prove this
// source, occurrence, and copy preimage before any new identity is admitted.
struct IdentityCopySource final {
    IdentityKey source;
    ObjectId outer_instance{};
    SourcePath source_path;
    // A claim to be checked against the owner's canonical scoped preimage;
    // its presence is not proof of provenance or permission to copy.
    std::optional<std::array<std::uint8_t, 32>> source_preimage_digest;
    bool operator==(const IdentityCopySource&) const = default;
};
struct IdentityOrigin final {
    IdentityOriginKind kind = IdentityOriginKind::kCreated;
    std::optional<OperationId> creation_operation;
    std::optional<std::array<std::uint8_t, 32>> adoption_basis;
    IdentityRole initial_role = IdentityRole::kObject;
    std::optional<ObjectId> initial_owner;
    std::optional<SourcePath> initial_path;
    std::optional<IdentityCopySource> copy_source;
    bool operator==(const IdentityOrigin&) const = default;
};
struct IdentityRecord final {
    IdentityKey key;
    IdentityOrigin origin;
    IdentityRole role = IdentityRole::kObject;
    std::optional<ObjectId> current_owner;
    std::optional<SourcePath> current_path;
    std::optional<OperationId> retired_by;
    bool operator==(const IdentityRecord&) const = default;
};
struct IdentityMigration final {
    IdentityKey key;
    IdentityRole before_role = IdentityRole::kObject, after_role = IdentityRole::kObject;
    std::optional<ObjectId> before_owner, after_owner;
    std::optional<SourcePath> before_path, after_path;
};
} // namespace canvas::semantic::internal
