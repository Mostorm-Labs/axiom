#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "canvas/semantic/internal/design_identity.hpp"
#include "object_store_mutator.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <optional>

using namespace canvas;
namespace {
semantic::ObjectId id(unsigned n) { return foundation::ObjectId::fromUint64(n); }
semantic::internal::IdentityRecord identity(unsigned n, unsigned created, std::optional<unsigned> retired = {}) {
  semantic::internal::IdentityRecord r;
  r.key = {semantic::internal::IdentityScope::kDocument, id(n), {}, {}};
  r.role = r.origin.initial_role = semantic::internal::IdentityRole::kObject;
  r.origin.creation_operation = semantic::OperationId{id(created)};
  if (retired) r.retired_by = semantic::OperationId{id(*retired)};
  return r;
}
class Owner final : public interaction::CanvasEditingRuntime {
 public:
  bool ready() const { return historySceneReady(); }
  bool retry() { return recoverHistoryScene(); }
  bool bounds() const { std::optional<foundation::WorldRect> value; return readVisibleContentBounds(value); }
  bool hits(semantic::ObjectId target) const {
    const auto result = selectionPointHits({5, 5});
    return result && std::find(result.value().frontToBack.begin(), result.value().frontToBack.end(), target) != result.value().frontToBack.end();
  }
  bool hitUnavailable() const { return !selectionPointHits({5, 5}); }
  const RuntimeSceneRecord* record(semantic::ObjectId object) const { return sceneCoordinator_->runtimeScene().find(object); }
  std::uint64_t sceneRevisionForTest() const { return runtimeSceneHost_->revision().value(); }
  std::vector<semantic::ObjectId> inspectIndex() const {
    const auto query = runtimeSceneHost_->query(SceneQuery{{-10, -10, 60, 60}});
    return query ? query.value().backToFront : std::vector<semantic::ObjectId>{};
  }
  // Only injects a purported result to exercise current rejection. It is not
  // evidence of a committed or undone EditDesignState, nor a trusted ledger.
  bool injectRoot(std::optional<semantic::DesignStateV1> value) {
    semantic::internal::ObjectStoreMutator::swapDesignState(semanticObjects_, value);
    const auto before = semanticGeneration_.current();
    const semantic::SemanticGeneration after(before.value() + 1);
    semanticGeneration_ = semantic::SemanticGenerationState(after);
    const auto changes = semantic::ChangeSet::fromChanges(before, after, {}, {}, false, true);
    const auto view = captureSemanticReadView();
    return view && static_cast<bool>(sceneCoordinator_->apply(*sceneCompiler_, SceneCommitInput(before, after, *view, &changes)));
  }
};
}
int main() {
  using namespace semantic;
  Owner owner; ResourceManifest manifest; owner.bindResourceManifest(&manifest);
  assert(owner.bindSurface(256, 256));
  ObjectRecord group; group.id = id(1); group.kind = ObjectKind::kGroup; group.kind_version = 1;
  group.placement.order_key = OrderKey({1}); group.content = GroupContent{};
  ObjectRecord shape; shape.id = id(2); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
  shape.placement = {group.id, OrderKey({1})}; shape.content = ShapeContent{1, 30, 20};
  const Operation insert{OperationId{id(10)}, owner.documentId(), 1, 1, InsertObjectsOp{{group, shape}}};
  assert(owner.applyExternalOperation(insert, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied);
  runtime::ImageExportOptions options; options.bounds = std::array<double, 4>{-10, -10, 60, 60};
  const auto normal = owner.exportImage(options);
  assert(owner.ready() && owner.bounds() && owner.hits(shape.id) &&
         normal.status == runtime::ImageExportStatus::kExported && !normal.bytes.empty());
  const auto* original = owner.record(shape.id); assert(original);
  const auto originalBody = original->content.shared(); const auto originalGeometry = original->geometryIndex;
  const auto originalRevision = owner.sceneRevisionForTest(); const auto originalIndex = owner.inspectIndex();
  assert(!originalIndex.empty());
  DesignStateV1 ledger;
  ledger.document_identities = {identity(1, 10), identity(2, 10), identity(3, 11, 12)};
  assert(!owner.injectRoot(ledger));
  auto ledgerView = owner.captureSemanticReadView(); assert(ledgerView && ledgerView->designStateStatus() == DesignStateReadStatus::kPresent);
  const auto blocked = owner.exportImage(options);
  assert(!owner.ready() && !owner.retry() && !owner.bounds() && owner.hitUnavailable() &&
         blocked.status == runtime::ImageExportStatus::kNotReady && blocked.bytes.empty() &&
         !owner.presentCanonicalFrame(owner.nextCanonicalFrameId(), 0, false));
  assert(owner.sceneRevisionForTest() == originalRevision && owner.inspectIndex() == originalIndex &&
         owner.record(shape.id) && owner.record(shape.id)->content.shared() == originalBody &&
         owner.record(shape.id)->geometryIndex == originalGeometry);
  // Unknown version and active residual semantics are not a proof of an inert root.
  auto unknown = ledger; unknown.version = 2; assert(!owner.injectRoot(unknown));
  assert(!owner.ready() && !owner.retry() && owner.hitUnavailable() && owner.exportImage(options).bytes.empty());
  auto residual = ledger; residual.variables.push_back({id(8), VariableType::kSpacing, 5.0});
  assert(!owner.injectRoot(residual));
  assert(!owner.ready() && !owner.retry() && owner.hitUnavailable() && owner.exportImage(options).bytes.empty());
  auto beforeResource = owner.captureSemanticReadView(); assert(beforeResource);
  owner.invalidateResourceReadViews(); assert(!beforeResource->isCurrent());
  assert(!owner.refreshResourceDerivedState() && !owner.ready() && !owner.retry());
  assert(owner.sceneRevisionForTest() == originalRevision && owner.inspectIndex() == originalIndex);
  // Fixture cleanup returns to absent only to test the unchanged legacy path;
  // it is not the stipulated first-edit inverse or a permitted v4 downgrade.
  assert(!owner.injectRoot(std::nullopt));
  assert(!owner.retry()); // stages current Scene, but the resource gate stays shut
  assert(owner.refreshResourceDerivedState() && owner.ready() && owner.bounds() && owner.hits(shape.id));
  const auto restored = owner.exportImage(options);
  assert(restored.status == runtime::ImageExportStatus::kExported && !restored.bytes.empty());

  // A claimed retired-only root on an otherwise empty document remains
  // untrusted. This is injected state, not an accepted inverse operation.
  Owner empty; ResourceManifest emptyManifest; empty.bindResourceManifest(&emptyManifest);
  assert(empty.bindSurface(256, 256));
  const auto emptyRevision = empty.sceneRevisionForTest();
  const auto emptyIndex = empty.inspectIndex();
  assert(emptyIndex.empty());
  DesignStateV1 onlyRetired;
  onlyRetired.document_identities = {identity(70, 71, 72)};
  assert(!empty.injectRoot(onlyRetired));
  const auto retiredView = empty.captureSemanticReadView();
  assert(retiredView && retiredView->designStateStatus() == DesignStateReadStatus::kPresent);
  assert(!empty.ready() && !empty.retry() && !empty.bounds() && empty.hitUnavailable() &&
         empty.exportImage(options).status == runtime::ImageExportStatus::kNotReady &&
         empty.sceneRevisionForTest() == emptyRevision && empty.inspectIndex() == emptyIndex);
  empty.invalidateResourceReadViews();
  assert(!retiredView->isCurrent() && !empty.refreshResourceDerivedState() &&
         !empty.ready() && !empty.retry() && empty.sceneRevisionForTest() == emptyRevision &&
         empty.inspectIndex() == emptyIndex);
}
