#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "object_store_mutator.hpp"

#include <cstdlib>
#include <iostream>

namespace {
using namespace canvas;
void require(bool value, const char* message) {
  if (!value) { std::cerr << message << '\n'; std::exit(1); }
}
class TestRuntime final : public interaction::CanvasEditingRuntime {
 public:
  bool ready() const { return historySceneReady(); }
  bool retry() { return recoverHistoryScene(); }
  bool bounds() const { std::optional<foundation::WorldRect> result; return readVisibleContentBounds(result); }
  // Inject a Frame outside OperationEngine solely to exercise downstream
  // fail-closed behavior with a real owner-bound semantic view.
  bool injectFrame(bool present) {
    const auto id = foundation::ObjectId::fromUint64(333);
    if (present) {
      semantic::ObjectRecord r; r.id = id; r.kind = semantic::ObjectKind::kFrame; r.kind_version = 1;
      r.placement.order_key = semantic::OrderKey({3});
      semantic::FrameContentV1 frame; frame.axis = semantic::DesignAxis::kVertical;
      frame.width = {semantic::DesignSizing::kFixed, 20}; frame.height = {semantic::DesignSizing::kHug, {}};
      frame.main_align = frame.cross_align = semantic::DesignAlign::kStart; r.content = frame;
      if (!semantic::internal::ObjectStoreMutator::insertFresh(semanticObjects_, r)) return false;
    } else if (!semantic::internal::ObjectStoreMutator::eraseExisting(semanticObjects_, id)) return false;
    const auto before = semanticGeneration_.current();
    const semantic::SemanticGeneration after(before.value() + 1);
    semanticGeneration_ = semantic::SemanticGenerationState(after);
    if (!present) return false; // Exercise explicit recovery after test cleanup.
    const auto changes = semantic::ChangeSet::fromChanges(before, after,
        {{id, semantic::SemanticChangeFlags::kCreated, {}}});
    const auto view = captureSemanticReadView();
    if (!view) return false;
    return static_cast<bool>(sceneCoordinator_->apply(*sceneCompiler_, SceneCommitInput(before, after, *view, &changes)));
  }
  // Test injection only: the real Engine still rejects design operations.
  bool injectDesignChange(bool present) {
    std::optional<semantic::DesignStateV1> state;
    if (present) state.emplace();
    semantic::internal::ObjectStoreMutator::swapDesignState(semanticObjects_, state);
    const auto before = semanticGeneration_.current();
    const semantic::SemanticGeneration after(before.value() + 1);
    semanticGeneration_ = semantic::SemanticGenerationState(after);
    const auto changes = semantic::ChangeSet::fromChanges(before, after, {}, {}, false, true);
    const semantic::SemanticReadView view(semanticObjects_, after, resourceManifestPort_);
    const SceneCommitInput input(before, after, view, &changes);
    return static_cast<bool>(sceneCoordinator_->apply(*sceneCompiler_, input));
  }
};
}
int main() {
  TestRuntime owner;
  semantic::ResourceManifest manifest;
  owner.bindResourceManifest(&manifest);
  require(owner.bindSurface(256, 256), "surface setup");
  semantic::ObjectRecord shape;
  shape.id = foundation::ObjectId::fromUint64(100); shape.kind = semantic::ObjectKind::kShape;
  shape.kind_version = 1; shape.placement.order_key = semantic::OrderKey({1});
  shape.content = semantic::ShapeContent{1, 30, 20};
  const semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(1)},
      owner.documentId(), 1, 1, semantic::InsertObjectsOp{{shape}}};
  require(owner.applyExternalOperation(insert, semantic::ApplySource::kRemoteSync).disposition ==
          semantic::ApplyDisposition::kApplied && owner.ready() && owner.bounds(), "ordinary scene setup");
  require(!owner.injectDesignChange(true), "design-only scene unexpectedly accepted");
  require(!owner.ready() && !owner.retry() && !owner.bounds() &&
          !owner.fitViewportToObject(shape.id) && !owner.renderSelectionOverlay() &&
          !owner.presentCanonicalFrame(owner.nextCanonicalFrameId(), 0, false) &&
          !owner.lastSubmittedCanonicalFrame(), "unresolved design exposed prior scene");
  require(!owner.injectDesignChange(false), "design clear unexpectedly incremental");
  require(owner.retry() && owner.ready() && owner.bounds(), "absent design full recovery");
  owner.invalidateResourceReadViews();
  require(!owner.ready() && !owner.retry() && !owner.bounds(), "resource publication left scene usable");
  require(owner.refreshResourceDerivedState() && owner.ready() && owner.bounds(), "resource refresh did not restore scene");
  require(!owner.injectFrame(true), "injected Frame unexpectedly published");
  require(!owner.ready() && !owner.retry() && !owner.bounds() && !owner.fitViewportToObject(shape.id) &&
          !owner.presentCanonicalFrame(owner.nextCanonicalFrameId(), 0, false), "stale scene consumed after Frame rejection");
  require(!owner.injectFrame(false), "injected Frame removal unexpectedly published incrementally");
  require(owner.retry() && owner.ready() && owner.bounds(), "ordinary scene did not recover after Frame removal");
}
