#pragma once
#include "native_session.hpp"
#include <canvas/render/skia_surface_provider.hpp>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
namespace canvas::sdk {
// A callback can outlive the binding. It owns only this submission's result.
struct NativeDrawablePresentation final {
 static constexpr std::uint64_t kPending = 0;
 static constexpr std::uint64_t kDropped = std::numeric_limits<std::uint64_t>::max();
 std::atomic<std::uint64_t> timeNs{kPending};
};
struct NativeSurfacePair final {
 std::unique_ptr<render::SkiaSurfaceProvider> canonical,preview;
 std::string canonicalProfile,previewProfile;
 std::function<std::shared_ptr<const NativeDrawablePresentation>()> latestCanonicalPresentation;
 // Optional one-shot work on the owner thread of the newly bound pair.
 std::function<void()> primePreview{};
 std::chrono::milliseconds brushPreviewHold{};
};
using NativeSurfaceFactory=std::function<NativeSurfacePair(const NativeView&)>;
std::unique_ptr<NativeSessionPlatform> makeSkiaNativePlatform(
    const NativeView&, NativeSurfaceFactory, const std::filesystem::path& assetRoot,
    std::optional<runtime::DiagnosticCacheProfile> defaultCacheProfile = std::nullopt);
}
