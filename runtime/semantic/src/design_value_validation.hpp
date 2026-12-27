#pragma once

#include "canvas/semantic/design_value.hpp"
#include "canvas/semantic/design_state.hpp"
#include <tuple>

namespace canvas::semantic::internal {

// Structural checks only. The document owner must additionally validate
// hierarchy, identities, referenced values, resources and resulting state.
[[nodiscard]] bool validFrameContentV1(const FrameContentV1&) noexcept;
[[nodiscard]] bool validSourcePath(const SourcePath&) noexcept;
[[nodiscard]] bool validInstanceContentV1(const ComponentInstanceContentV1&);
// Pure syntax/reference subset, not a substitute for final document-graph validation.
[[nodiscard]] bool validDesignStateSyntax(const DesignStateV1&);
[[nodiscard]] bool validDesignTargetValue(const DesignTarget&, const DesignValue&) noexcept;
[[nodiscard]] bool validDesignTextTransition(const DesignTextTransitionV1&) noexcept;
[[nodiscard]] inline auto designTextOwnerKey(const DesignTextOwnerV1& owner) {
    return std::tuple{owner.definition_id, owner.object_id, owner.container.kind,
                      owner.container.row_id, owner.container.column_id};
}

} // namespace canvas::semantic::internal
