#pragma once
// Isolated friend fixture for unit tests only. Production builds must compile
// against the real Runtime header from the shared revision.
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/semantic/internal/design_document_read.hpp"
#include <thread>
#include <type_traits>
#include <utility>

namespace canvas::interaction {
class CanvasEditingRuntime {
 public:
  explicit CanvasEditingRuntime(semantic::ObjectStore& store) : store_(store) {}
  semantic::SemanticReadView capture() const {
    return semantic::SemanticReadView(store_,document_,generation_,manifestSlot_,closed_,callback_,surface_,
        std::this_thread::get_id()==owner_,surfaceGeneration_,resourceEpoch_);
  }
  bool ownsSemanticReadView(const semantic::SemanticReadView& view) const noexcept {
    return view.isCurrent() && &view.objects_ == &store_ && view.owner_generation_ == &generation_ &&
        view.owner_document_ == &document_ && view.owner_resource_epoch_ == &resourceEpoch_ &&
        view.owner_manifest_slot_ == &manifestSlot_;
  }
  template <typename Callback>
  auto withAuditedDesignDocument(const semantic::SemanticReadView& view, Callback&& callback) const noexcept
      -> std::optional<std::invoke_result_t<Callback, const semantic::DesignStateV1&,
          std::span<const semantic::ObjectRecord>, const semantic::ResourceManifest&>> {
    using Result=std::invoke_result_t<Callback, const semantic::DesignStateV1&,
        std::span<const semantic::ObjectRecord>, const semantic::ResourceManifest&>;
    if (!ownsSemanticReadView(view)) return std::nullopt;
    try {
      auto read=semantic::internal::readBoundedDesignDocument(view);
      if (read.issue!=semantic::internal::DesignDocumentReadIssue::kReady || !ownsSemanticReadView(view)) return std::nullopt;
      const auto* state=view.designState(); const auto* manifest=view.manifest();
      if (!state || !manifest) return std::nullopt;
      Result result=std::forward<Callback>(callback)(*state,std::span<const semantic::ObjectRecord>{read.live},*manifest);
      if (!ownsSemanticReadView(view) || view.designState()!=state || view.manifest()!=manifest) return std::nullopt;
      return std::optional<Result>{std::move(result)};
    } catch (...) { return std::nullopt; }
  }
  semantic::ObjectStore& store_;
  semantic::DocumentId document_{foundation::ObjectId::fromUint64(7)};
  semantic::SemanticGenerationState generation_;
  semantic::ResourceManifest manifest_;
  semantic::ResourceManifest* manifestSlot_=&manifest_;
  bool closed_=false, surface_=true;
  mutable bool callback_=false;
  std::thread::id owner_=std::this_thread::get_id();
  std::uint64_t surfaceGeneration_=1, resourceEpoch_=1;
};
}
