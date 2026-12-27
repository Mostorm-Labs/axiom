#pragma once
// Internal value model; persistence and admission remain in Semantic owners.
#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/operation_id.hpp"
#include "canvas/semantic/internal/design_identity.hpp"
#include <cstdint>
#include <optional>
#include <vector>
namespace canvas::semantic {

struct ComponentDefinitionV1 final {
    ObjectId definition_id{};
    std::uint64_t revision = 0;
    ObjectId root_source_id{};
    std::vector<ObjectRecord> source_objects;
    bool operator==(const ComponentDefinitionV1&) const = default;
};
struct VariableV1 final {
    ObjectId variable_id{};
    VariableType type = VariableType::kInvalid;
    DesignValue default_value;
    bool operator==(const VariableV1&) const = default;
};
struct ModeValueV1 final {
    ObjectId variable_id{};
    DesignValue value;
    bool operator==(const ModeValueV1&) const = default;
};
struct ThemeModeV1 final {
    ObjectId mode_id{};
    std::vector<ModeValueV1> values;
    bool operator==(const ThemeModeV1&) const = default;
};
struct BindingV1 final {
    ObjectId binding_id{};
    DesignTarget target{};
    ObjectId variable_id{};
    bool operator==(const BindingV1&) const = default;
};
struct LocalOverrideV1 final {
    ObjectId override_id{};
    DesignTarget target{};
    DesignValue value;
    bool operator==(const LocalOverrideV1&) const = default;
};
struct DesignStateV1 final {
    std::uint32_t version = 1;
    std::vector<ComponentDefinitionV1> definitions;
    std::vector<VariableV1> variables;
    std::vector<ThemeModeV1> modes;
    std::optional<ObjectId> active_mode_id;
    std::vector<BindingV1> bindings;
    std::vector<LocalOverrideV1> local_overrides;
    std::vector<TextRange> ranges;
    std::vector<internal::IdentityRecord> document_identities;
    std::vector<internal::IdentityRecord> scoped_identities;
    bool operator==(const DesignStateV1&) const = default;
};
struct DesignObjectTransitionV1 final {
    ObjectId object_id{};
    std::optional<ObjectRecord> before, after;
    bool operator==(const DesignObjectTransitionV1&) const = default;
};
struct DesignTextOwnerV1 final {
    ObjectId object_id{};
    std::optional<ObjectId> definition_id;
    TextContainer container{};
    bool operator==(const DesignTextOwnerV1&) const = default;
};
enum class DesignTextRepairAction : std::uint8_t { kInvalid = 0, kRepairAffected = 1, kClearAffected = 2 };
struct DesignTextRepairV1 final {
    std::uint32_t step_index = 0;
    ObjectId range_id{};
    DesignTextRepairAction action = DesignTextRepairAction::kInvalid;
    TextRange before{};
    std::optional<TextRange> after;
    bool operator==(const DesignTextRepairV1&) const = default;
};
struct DesignTextTransitionV1 final {
    DesignTextOwnerV1 owner{};
    RichTextDelta delta{};
    std::vector<DesignTextRepairV1> repairs;
    bool operator==(const DesignTextTransitionV1&) const = default;
};
struct EditDesignStateOpV1 final {
    std::optional<DesignStateV1> before, after;
    std::vector<DesignObjectTransitionV1> objects;
    std::vector<DesignTextTransitionV1> text_transitions;
    std::optional<OperationId> inverse_of_operation_id;
    bool operator==(const EditDesignStateOpV1&) const = default;
};

} // namespace canvas::semantic
