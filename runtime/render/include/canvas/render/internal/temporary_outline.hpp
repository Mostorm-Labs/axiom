#pragma once
#include <memory>
namespace canvas { struct RuntimeSceneRecord; }
namespace canvas::render::internal {
// Disposable presentation geometry; the implementation and native path remain private.
class TemporaryNativeOutline;
[[nodiscard]] std::shared_ptr<const TemporaryNativeOutline>
makeTemporaryNativeOutline(const RuntimeSceneRecord&) noexcept;
}
