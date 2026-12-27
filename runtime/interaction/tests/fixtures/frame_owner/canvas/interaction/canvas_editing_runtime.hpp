#pragma once
// Isolated friend fixture; never linked into a Runtime build.
#include "canvas/interaction/internal/frame_layout_document.hpp"
#include <thread>

namespace canvas::interaction {
class CanvasEditingRuntime {
 public:
  explicit CanvasEditingRuntime(semantic::ObjectStore& store) : objects(store) {}
  semantic::SemanticReadView capture() const { return semantic::SemanticReadView(objects, document, generation, manifestPort,
      closed, callback, available, std::this_thread::get_id() == owner, surface, epoch); }
  std::optional<semantic::SemanticReadView> captureSemanticReadView() const {
    if (closed || !available || !manifestPort || std::this_thread::get_id() != owner || callback) return {};
    return capture();
  }
  bool ownsSemanticReadView(const semantic::SemanticReadView& view) const noexcept {
    return view.isCurrent() && &view.objects_ == &objects && view.owner_generation_ == &generation &&
        view.owner_document_ == &document && view.owner_resource_epoch_ == &epoch && view.owner_manifest_slot_ == &manifestPort;
  }
  void invalidateResourceReadViews() noexcept {
    if (!closed && std::this_thread::get_id() == owner) ++epoch;
  }
  internal::FrameReadBasis basis() const { return {document, generation.current(), epoch, manifest.manifest_revision}; }
  semantic::ObjectStore& objects;
  semantic::DocumentId document{foundation::ObjectId::fromUint64(7)};
  semantic::SemanticGenerationState generation;
  semantic::ResourceManifest manifest;
  semantic::ResourceManifest* manifestPort = &manifest;
  bool closed = false, available = true;
  mutable bool callback = false;
  std::thread::id owner = std::this_thread::get_id();
  std::uint64_t surface = 1, epoch = 1;
};
}
