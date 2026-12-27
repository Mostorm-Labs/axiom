// FC08-only cross-owner regression. It observes a real value request; it does
// not inject a design document, accepted ledger, or production submission.
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include "qualification_checkpoint.hpp"
#include <array>
#include <cassert>
#include <memory>

namespace canvas::qualification {
class Access final {
 public:
  static std::shared_ptr<State> bindHistory(interaction::CanvasEditingRuntime& owner,
                                             const std::shared_ptr<Observer>& observer) {
    auto state = std::make_shared<State>();
    state->owner = &owner.history_;
    state->observer = observer;
    owner.history_.fc08Qualification_ = state;
    return state;
  }
  static std::size_t historySize(const interaction::CanvasEditingRuntime& owner) noexcept {
    return owner.history_.entries_.size();
  }
  static std::size_t historyCursor(const interaction::CanvasEditingRuntime& owner) noexcept {
    return owner.history_.cursor_;
  }
};
}
namespace canvas {
class IncrementalRuntimeTestAccess final {
 public:
  static bool pending(const IncrementalRuntimeCoordinator& owner) noexcept {
    return static_cast<bool>(owner.intentScene_) || owner.intentRuntime_.has_value();
  }
};
}
namespace {
using namespace canvas;
class Owner final : public interaction::CanvasEditingRuntime {
 public:
  std::uint64_t objectOrdinal() const noexcept { return nextObjectIdentityOrdinal_; }
  std::uint64_t operationOrdinal() const noexcept { return nextHistoryOperationOrdinal_; }
  const IncrementalRuntimeCoordinator& sceneOwner() const noexcept { return *sceneCoordinator_; }
};
struct Sink final : interaction::LocalOperationSink {
  unsigned prepared = 0, aborted = 0, published = 0;
  bool preparePublication(std::span<const semantic::Operation>) noexcept override { ++prepared; return false; }
  void abortPreparedPublication() noexcept override { ++aborted; }
  void applied(const semantic::Operation&, const semantic::CanonicalCommitRecord&) noexcept override { ++published; }
  interaction::AxisOperationStatus status(const semantic::OperationId&,
      const semantic::CanonicalCommitStamp&) const noexcept override { return {}; }
};
struct Trace final : qualification::Observer {
  std::array<qualification::Event, 8> events{};
  std::size_t count = 0;
  void observe(const qualification::Event& event) noexcept override {
    if (count < events.size()) events[count++] = event;
  }
};
struct Phases { bool scene = false, history = false, bytes = false; };
void observePhase(void* context, unsigned phase, std::size_t) noexcept {
  auto& p = *static_cast<Phases*>(context);
  if (phase == 131U) p.scene = true;
  if (phase == 132U) p.history = true;
  if (phase == 133U) p.bytes = true;
}
}
int main() {
  using namespace canvas;
  Owner owner;
  const auto origin = foundation::ObjectId::fromUint64(901);
  assert(owner.setInitialOperationNamespace(origin));
  semantic::ResourceManifest manifest;
  owner.bindResourceManifest(&manifest);
  assert(owner.bindSurface(256, 256));
  Sink sink;
  owner.setLocalOperationSink(&sink);
  const auto view = owner.captureSemanticReadView();
  assert(view && view->size() == 0 && view->designStateStatus() == semantic::DesignStateReadStatus::kAbsent);
  const auto objectOrdinal = owner.objectOrdinal(), operationOrdinal = owner.operationOrdinal();
  auto bits = foundation::ObjectId::fromUint64(operationOrdinal);
  for (std::size_t i = 0; i < bits.bytes.size(); ++i) bits.bytes[i] ^= origin.bytes[i];
  const semantic::OperationId operationId{bits};
  auto& port = static_cast<interaction::HistorySubmitPort&>(owner);
  const auto oldRevision = owner.sceneRevision();
  const auto oldSceneGeneration = owner.qualificationSceneGeneration();
  const auto oldRuntimeGeneration = owner.sceneOwner().runtimeScene().generation();
  const auto oldSceneCount = owner.sceneOwner().runtimeScene().records().size();
  const auto oldHistorySize = qualification::Access::historySize(owner);
  const auto oldHistoryCursor = qualification::Access::historyCursor(owner);
  assert(oldSceneCount == 0 && oldHistorySize == 0 && oldHistoryCursor == 0 && port.acceptedOperations() &&
      !port.acceptedOperations()->find(operationId));
  auto observer = std::make_shared<Trace>();
  auto state = qualification::Access::bindHistory(owner, observer);
  qualification::Handle handle(state);
  semantic::FrameContentV1 frame;
  frame.axis = semantic::DesignAxis::kHorizontal;
  frame.width = {semantic::DesignSizing::kFixed, 100};
  frame.height = {semantic::DesignSizing::kHug, {}};
  frame.main_align = semantic::DesignAlign::kStart;
  frame.cross_align = semantic::DesignAlign::kStart;
  const semantic::OrderKey order({1});
  const semantic::Transform2D transform{};
  const auto unchanged = [&] {
    return owner.ownsSemanticReadView(*view) && view->size() == 0 &&
        view->designStateStatus() == semantic::DesignStateReadStatus::kAbsent &&
        owner.objectOrdinal() == objectOrdinal && owner.operationOrdinal() == operationOrdinal &&
        owner.semanticGeneration().value() == 0 && owner.canonicalCommitOrdinal() == 0 &&
        qualification::Access::historySize(owner) == oldHistorySize &&
        qualification::Access::historyCursor(owner) == oldHistoryCursor &&
        !owner.canUndo() && !owner.canRedo() && !port.acceptedOperations()->find(operationId) &&
        owner.sceneRevision() == oldRevision && owner.qualificationSceneGeneration() == oldSceneGeneration &&
        owner.sceneOwner().runtimeScene().generation() == oldRuntimeGeneration &&
        owner.sceneOwner().runtimeScene().records().size() == oldSceneCount &&
        !IncrementalRuntimeTestAccess::pending(owner.sceneOwner()) &&
        sink.prepared == 0 && sink.aborted == 0 && sink.published == 0;
  };
  const auto request = [&] {
    Phases phases;
    observer->count = 0;
    semantic::internal::setIntentPrepareTestObserver(&observePhase, &phases);
    const auto result = owner.createEmptyFrame(frame, order, transform);
    semantic::internal::setIntentPrepareTestObserver(nullptr, nullptr);
    assert(!result);
    return phases;
  };
  // Positive control: both reservation checkpoints and byte preparation are
  // observed on the same request, while final publication remains closed.
  auto phases = request();
  assert(phases.scene && phases.history && phases.bytes && observer->count == 2 &&
      observer->events[0].point == qualification::Point::kHistBeforeReserve &&
      observer->events[1].point == qualification::Point::kHistReady &&
      observer->events[0].operation == operationId && observer->events[1].operation == operationId &&
      !observer->events[0].rejectionSelected && !observer->events[1].rejectionSelected && unchanged());
  for (const auto point : {qualification::Point::kHistBeforeReserve, qualification::Point::kHistReady}) {
    assert(handle.arm(point));
    phases = request();
    const auto expectedCount = point == qualification::Point::kHistBeforeReserve ? 1U : 2U;
    assert(phases.scene && !phases.history && !phases.bytes && observer->count == expectedCount &&
        observer->events[0].point == qualification::Point::kHistBeforeReserve &&
        observer->events[expectedCount - 1].point == point &&
        observer->events[expectedCount - 1].rejectionSelected &&
        observer->events[expectedCount - 1].operation == operationId && !handle.armed() && unchanged());
  }
  // A hook for a phase the History owner never emits must not survive this
  // request or affect the next one.
  assert(handle.arm(qualification::Point::kSemPublish));
  phases = request();
  assert(phases.scene && phases.history && phases.bytes && !handle.armed() && unchanged());
  phases = request();
  assert(phases.scene && phases.history && phases.bytes && observer->count == 2 &&
      !observer->events[0].rejectionSelected && !observer->events[1].rejectionSelected && unchanged());
  owner.setLocalOperationSink(nullptr);
  semantic::ObjectRecord group;
  group.id = foundation::ObjectId::fromUint64(1008);
  group.kind = semantic::ObjectKind::kGroup; group.kind_version = 1;
  group.placement.order_key = semantic::OrderKey({1}); group.content = semantic::GroupContent{};
  const semantic::Operation ordinary{semantic::OperationId{foundation::ObjectId::fromUint64(1009)},
      owner.documentId(), 1, 1, semantic::InsertObjectsOp{{group}}};
  assert(owner.applyExternalOperation(ordinary, semantic::ApplySource::kRemoteSync).disposition ==
      semantic::ApplyDisposition::kApplied);
  assert(owner.semanticObjectCount() == 1 && port.acceptedOperations()->find(ordinary.id) &&
      !port.acceptedOperations()->find(operationId) && owner.semanticGeneration().value() == 1 &&
      owner.canonicalCommitOrdinal() == 1);
}
