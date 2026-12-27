#pragma once

#include "canvas/semantic/object_store.hpp"
#include "canvas/semantic/document_id.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include "canvas/semantic/semantic_generation.hpp"

#include <cstddef>
#include <optional>
#include <thread>
#include <vector>

namespace canvas::interaction { class CanvasEditingRuntime; }

namespace canvas::semantic {

enum class DesignStateReadStatus : std::uint8_t { kUnavailable, kAbsent, kPresent };

// Synchronous, non-owning view of canonical semantic state at a captured
// SemanticGeneration. This facade does not create a snapshot or own a second
// copy of semantic state; callers must not retain it across canonical mutation.
class SemanticReadView final {
  public:
    SemanticReadView(
        const ObjectStore& objects,
        SemanticGeneration generation,
        const ResourceManifest* manifest = nullptr) noexcept
        : objects_(objects), generation_(generation), manifest_(manifest) {}

    [[nodiscard]] SemanticGeneration generation() const noexcept {
        return generation_;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        if (isOwnerBound() && !isCurrent()) return 0;
        return objects_.size();
    }

    [[nodiscard]] bool contains(const ObjectId& id) const noexcept {
        if (isOwnerBound() && !isCurrent()) return false;
        return objects_.contains(id);
    }

    [[nodiscard]] const ObjectRecord* find(const ObjectId& id) const noexcept {
        if (isOwnerBound() && !isCurrent()) return nullptr;
        return objects_.find(id);
    }

    [[nodiscard]] const ResourceManifest* manifest() const noexcept {
        return isOwnerBound() && !isCurrent() ? nullptr : manifest_;
    }

    // Only an owner-created, current view can distinguish absent state from an
    // unavailable view. All borrowed values expire at mutation/close/destruction.
    [[nodiscard]] bool isOwnerBound() const noexcept { return owner_generation_ != nullptr; }
    [[nodiscard]] bool isCurrent() const noexcept {
        return owner_generation_ && owner_document_ && owner_closed_ && owner_publication_callback_ && owner_surface_available_ && owner_surface_generation_ && owner_resource_epoch_ && owner_manifest_slot_ &&
            std::this_thread::get_id() == owner_thread_ && !*owner_closed_ && !*owner_publication_callback_ && *owner_surface_available_ &&
            *owner_document_ == document_ && owner_generation_->current() == generation_ &&
            *owner_surface_generation_ == surface_generation_ && *owner_resource_epoch_ == resource_epoch_ &&
            *owner_manifest_slot_ == manifest_ && manifest_ && manifest_->manifest_revision == manifest_revision_;
    }
    [[nodiscard]] std::optional<DocumentId> documentId() const noexcept {
        return isCurrent() ? std::optional<DocumentId>{document_} : std::nullopt;
    }
    [[nodiscard]] std::optional<std::uint64_t> resourceEpoch() const noexcept {
        return isCurrent() ? std::optional<std::uint64_t>{resource_epoch_} : std::nullopt;
    }
    [[nodiscard]] std::optional<std::uint64_t> manifestRevision() const noexcept {
        return isCurrent() ? std::optional<std::uint64_t>{manifest_revision_} : std::nullopt;
    }
    [[nodiscard]] DesignStateReadStatus designStateStatus() const noexcept {
        if (!isCurrent()) return DesignStateReadStatus::kUnavailable;
        return objects_.designState() ? DesignStateReadStatus::kPresent : DesignStateReadStatus::kAbsent;
    }
    [[nodiscard]] const DesignStateV1* designState() const noexcept {
        if (designStateStatus() != DesignStateReadStatus::kPresent) return nullptr;
        const auto& state = objects_.designState();
        return &*state;
    }

    [[nodiscard]] std::vector<ObjectRecord> allObjects() const {
        if (isOwnerBound() && !isCurrent()) return {};
        return objects_.allObjects();
    }

    // Synchronous borrow only. A false return includes unsupported scans,
    // stale views and a callback stop; no reference may escape the callback.
    [[nodiscard]] bool visitObjects(const std::function<bool(const ObjectRecord&)>& visitor) const {
        if (!isCurrent()) return false;
        const bool completed = objects_.visitObjects([&](const ObjectRecord& record) {
            return isCurrent() && visitor(record) && isCurrent();
        });
        return completed && isCurrent();
    }

    [[nodiscard]] std::vector<ObjectRecord> children(
        const std::optional<ObjectId>& parent_id) const {
        if (isOwnerBound() && !isCurrent()) return {};
        return objects_.children(parent_id);
    }

  private:
    friend class canvas::interaction::CanvasEditingRuntime;
    SemanticReadView(const ObjectStore& objects, const DocumentId& document,
        const SemanticGenerationState& generation, ResourceManifest* const& manifest,
        const bool& closed, const bool& publication_callback, const bool& surface_available, std::thread::id owner_thread,
        const std::uint64_t& surface_generation, const std::uint64_t& resource_epoch) noexcept
        : objects_(objects), generation_(generation.current()), manifest_(manifest),
          owner_generation_(&generation), owner_document_(&document), owner_closed_(&closed), owner_publication_callback_(&publication_callback),
          owner_surface_available_(&surface_available), owner_surface_generation_(&surface_generation),
          owner_resource_epoch_(&resource_epoch), owner_manifest_slot_(&manifest), owner_thread_(owner_thread), document_(document),
          surface_generation_(surface_generation), resource_epoch_(resource_epoch),
          manifest_revision_(manifest ? manifest->manifest_revision : 0) {}

    const ObjectStore& objects_;
    SemanticGeneration generation_;
    const ResourceManifest* manifest_ = nullptr;
    const SemanticGenerationState* owner_generation_ = nullptr;
    const DocumentId* owner_document_ = nullptr;
    const bool* owner_closed_ = nullptr;
    const bool* owner_publication_callback_ = nullptr;
    const bool* owner_surface_available_ = nullptr;
    const std::uint64_t* owner_surface_generation_ = nullptr;
    const std::uint64_t* owner_resource_epoch_ = nullptr;
    ResourceManifest* const* owner_manifest_slot_ = nullptr;
    std::thread::id owner_thread_{};
    DocumentId document_{};
    std::uint64_t surface_generation_ = 0;
    std::uint64_t resource_epoch_ = 0;
    std::uint64_t manifest_revision_ = 0;
};

} // namespace canvas::semantic
