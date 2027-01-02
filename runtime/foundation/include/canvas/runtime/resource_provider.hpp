#pragma once

#include "canvas/foundation/object_id.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace canvas::runtime {

struct EncodedResource final {
    std::uint64_t generation = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
};

// Application-owned byte supply. Network, file loading and canonical operations
// are outside this renderer-neutral observation boundary.
class ResourceProvider {
  public:
    virtual ~ResourceProvider() = default;
    [[nodiscard]] virtual EncodedResource resolve(foundation::ObjectId id) const = 0;
};

class MemoryResourceProvider final : public ResourceProvider {
  public:
    void publish(foundation::ObjectId id, std::vector<std::uint8_t> bytes) {
        publishShared(id, std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes)));
    }
    void publishShared(foundation::ObjectId id, std::shared_ptr<const std::vector<std::uint8_t>> bytes) {
        auto& resource = resources_[id].value;
        ++resource.generation;
        resource.bytes = std::move(bytes);
    }
    void markMissing(foundation::ObjectId id) {
        auto& resource = resources_[id].value;
        ++resource.generation;
        resource.bytes.reset();
    }
    [[nodiscard]] EncodedResource resolve(foundation::ObjectId id) const override {
        const auto found = resources_.find(id);
        return found == resources_.end() ? EncodedResource{} : found->second.value;
    }
    // Only the obligation to refresh survives a replacement. Never retain a
    // second payload or a request token from a superseded binding.
    void deferRefresh(foundation::ObjectId id) noexcept {
        const auto it = resources_.find(id);
        if (it == resources_.end() || it->second.deferred) return;
        it->second.deferred = true;
        ++deferred_;
    }
    [[nodiscard]] bool refreshPending() const noexcept { return deferred_ != 0; }
    void appendDeferred(std::vector<foundation::ObjectId>& ids) const {
        if (!deferred_) return;
        ids.reserve(ids.size() + deferred_);
        for (const auto& [id, slot] : resources_) if (slot.deferred) ids.push_back(id);
    }
    void acknowledgeRefresh() noexcept {
        if (!deferred_) return;
        for (auto& [_, slot] : resources_) slot.deferred = false;
        deferred_ = 0;
    }
  private:
    struct Slot { EncodedResource value; bool deferred = false; };
    std::map<foundation::ObjectId, Slot> resources_;
    std::size_t deferred_ = 0;
};
} // namespace canvas::runtime
