#pragma once

#include "canvas/semantic/semantic_read_view.hpp"

namespace canvas::scene::internal {
// No Scene path may interpret an unverified Frame as another object kind.
[[nodiscard]] inline bool unverifiedFrame(semantic::ObjectKind kind,
                                          const semantic::ObjectContent& content) noexcept {
    return kind == semantic::ObjectKind::kFrame || std::holds_alternative<semantic::FrameContentV1>(content);
}
// Legacy unbound staged views still require their owner to enforce admission.
[[nodiscard]] inline bool unverifiedDesignProjection(const semantic::SemanticReadView& view) noexcept {
    return view.isOwnerBound() &&
        (!view.isCurrent() || view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent);
}
} // namespace canvas::scene::internal
