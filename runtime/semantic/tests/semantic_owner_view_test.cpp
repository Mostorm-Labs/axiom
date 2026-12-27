#include "canvas/semantic/semantic_read_view.hpp"
#include "../src/object_store_mutator.hpp"

#include <thread>
#include <vector>

// Isolated friend fixture exercises view lifetime checks. The actual Runtime
// factory still requires separate integration and consumer tests.
namespace canvas::interaction {
class CanvasEditingRuntime {
  public:
    explicit CanvasEditingRuntime(semantic::ObjectStore& objects) : objects_(objects) {}
    semantic::SemanticReadView capture() const {
        return semantic::SemanticReadView(objects_, document_, generation_, manifest_port_, closed_, callback_, available_,
            std::this_thread::get_id() == owner_, surface_generation_, resource_epoch_);
    }
    semantic::ObjectStore& objects_;
    semantic::DocumentId document_{foundation::ObjectId::fromUint64(7)};
    semantic::SemanticGenerationState generation_;
    semantic::ResourceManifest manifest_;
    semantic::ResourceManifest* manifest_port_ = &manifest_;
    bool closed_ = false, available_ = true;
    mutable bool callback_ = false;
    std::thread::id owner_ = std::this_thread::get_id();
    std::uint64_t surface_generation_ = 1, resource_epoch_ = 1;
};
}

namespace {
class EmptyStore final : public canvas::semantic::ObjectStore {
  public:
    std::size_t size() const noexcept override { return 0; }
    bool contains(const canvas::semantic::ObjectId&) const noexcept override { return false; }
    const canvas::semantic::ObjectRecord* find(const canvas::semantic::ObjectId&) const noexcept override { ++find_calls; return nullptr; }
    std::vector<canvas::semantic::ObjectRecord> allObjects() const override { return {}; }
    std::vector<canvas::semantic::ObjectRecord> children(const std::optional<canvas::semantic::ObjectId>&) const override { return {}; }
    mutable unsigned find_calls = 0;
};
}

int main() {
    using namespace canvas::semantic;
    EmptyStore store;
    canvas::interaction::CanvasEditingRuntime owner(store);
    auto unbound=SemanticReadView{store,SemanticGeneration{0}};
    if (unbound.isOwnerBound() || unbound.isCurrent() || unbound.documentId() || unbound.resourceEpoch() ||
        unbound.designStateStatus()!=DesignStateReadStatus::kUnavailable) return 1;
    auto view=owner.capture();
    if (!view.isOwnerBound() || !view.isCurrent() || view.documentId()!=owner.document_ ||
        view.resourceEpoch()!=1 || view.manifestRevision()!=0 || view.designStateStatus()!=DesignStateReadStatus::kAbsent || view.designState()) return 2;
    bool wrong_thread_current=true;
    std::thread other([&]{wrong_thread_current=view.isCurrent();}); other.join();
    if (wrong_thread_current) return 3;
    std::optional<DesignStateV1> state{DesignStateV1{}};
    internal::ObjectStoreMutator::swapDesignState(store,state);
    auto present=owner.capture();
    if (present.designStateStatus()!=DesignStateReadStatus::kPresent || !present.designState()) return 4;
    ++owner.resource_epoch_;
    if (present.isCurrent() || present.resourceEpoch() || present.designState() || present.designStateStatus()!=DesignStateReadStatus::kUnavailable) return 5;
    if (present.find(ObjectId::fromUint64(1)) || present.manifest() || store.find_calls!=0) return 11;
    auto surface=owner.capture(); ++owner.surface_generation_;
    if (surface.isCurrent()) return 6;
    auto generation=owner.capture(); owner.generation_=SemanticGenerationState{SemanticGeneration{1}};
    if (generation.isCurrent()) return 7;
    auto document=owner.capture(); owner.document_=DocumentId{canvas::foundation::ObjectId::fromUint64(8)};
    if (document.isCurrent()) return 8;
    auto unavailable=owner.capture(); owner.available_=false;
    if (unavailable.isCurrent()) return 9;
    owner.available_=true;
    auto manifest=owner.capture(); ++owner.manifest_.manifest_revision;
    if (manifest.isCurrent()) return 12;
    auto rebound=owner.capture(); ResourceManifest other_manifest; owner.manifest_port_=&other_manifest;
    if (rebound.isCurrent()) return 13;
    auto callback=owner.capture(); owner.callback_=true;
    if (callback.isCurrent()) return 14;
    owner.callback_=false;
    auto closed=owner.capture(); owner.closed_=true;
    if (closed.isCurrent()) return 10;
}
