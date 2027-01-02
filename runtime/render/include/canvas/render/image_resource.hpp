#pragma once

#include "canvas/runtime/resource_provider.hpp"
#include "canvas/semantic/object_content.hpp"
#include "canvas/scene/shared_scene_value.hpp"

#include <map>
#include <memory>
#include <string>
#include <vector>

template <typename T> class sk_sp;
class SkImage;
namespace canvas::render {
enum class ImageResourceState { kMissing, kReady, kDecodeFailed };
struct DecodedImage final {
    semantic::ResourceId resourceId{};
    std::uint64_t generation = 0;
    ImageResourceState state = ImageResourceState::kMissing;
    int width = 0, height = 0;
    // Pending and canonical snapshots have different generations and leases,
    // but share the immutable pixel allocation.
    scene::SharedVector<std::uint8_t> rgba;
    bool opaque = false;
    std::string diagnostic;
    std::string mimeType;
    std::shared_ptr<void> pendingLease;
};
struct PreparedImage final {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    std::shared_ptr<const DecodedImage> decoded;
    std::string contentHash;
};
class ImageResourceResolver final {
  public:
    explicit ImageResourceResolver(const runtime::ResourceProvider& provider);
    ~ImageResourceResolver();
    [[nodiscard]] static std::optional<std::size_t> decodedRgbaBytes(std::span<const std::uint8_t>);
    // Private derived preview custody. Never registers a canonical manifest.
    [[nodiscard]] PreparedImage prepare(semantic::ResourceId, const std::vector<std::uint8_t>&, std::string hash);
    [[nodiscard]] bool adopt(const PreparedImage&);
    bool retainPending(const PreparedImage&, std::shared_ptr<void> lease);
    [[nodiscard]] const PreparedImage* pending(semantic::ResourceId) const noexcept;
    void releasePending(semantic::ResourceId)noexcept;
    [[nodiscard]] std::shared_ptr<const DecodedImage> resolve(semantic::ResourceId id);
    [[nodiscard]] sk_sp<SkImage> resolveSkImage(semantic::ResourceId id);
    [[nodiscard]] std::uint64_t decodeCount() const;
    [[nodiscard]] std::uint64_t imageBuildCount() const;
  private:
    [[nodiscard]] std::shared_ptr<DecodedImage> decode(semantic::ResourceId, const runtime::EncodedResource&);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace canvas::render
