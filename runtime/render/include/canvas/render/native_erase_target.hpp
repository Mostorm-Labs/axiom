#pragma once

#include "canvas/render/render_target.hpp"

namespace canvas::render::internal {

// Only adapters that service pending intents from deferred frame opportunities
// can own a native queue.
constexpr bool supportsNativeErase(RenderTargetKind kind, RenderTargetBackend backend) noexcept {
#if defined(__APPLE__)
    (void)kind;
    return backend == RenderTargetBackend::kMetal;
#elif defined(_WIN32)
    return kind == RenderTargetKind::kGpuWindow && backend == RenderTargetBackend::kD3D12;
#else
    (void)kind;
    (void)backend;
    return false;
#endif
}

}  // namespace canvas::render::internal
