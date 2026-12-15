#include "ink_playground_host.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>

namespace canvas {
extern thread_local void (*observeSceneQuery)(const SceneQuery&, const SceneQueryResult&) noexcept;
}

namespace {
struct Observation {
  unsigned calls = 0;
  canvas::foundation::WorldRect bounds{};
  canvas::SceneQueryDiagnostics diagnostics{};
  std::uint64_t targets = 0;
};

Observation observed;

Observation dragNearNeighbour(std::size_t count) {
  using Phase = canvas::input::PointerPhase;
  canvas::ink_playground::InkPlaygroundHost host;
  assert(host.bindSurface(640, 480));
  assert(host.seedQualificationFixture(count));
  host.setPlatformPresentationDeferred(true);
  assert(host.setSelectionMode(true) && host.selectAtViewPoint(16, 16));
  assert(host.applyViewportNavigation({
      canvas::interaction::ViewportNavigationKind::kBrowserGesture, 0, 0, 0, 0, 3}));
  assert(host.presentCanonicalFrame(host.nextCanonicalFrameId(), 0.0));
  const auto generation = host.semanticGeneration();
  // The first 24x24 shape is centred at (36,36) at 3x. Move its right
  // edge to within two screen pixels of the adjacent column at x=96.
  assert(host.selectionPointer(104U, Phase::kDown, 36, 36));
  observed = {};
  canvas::observeSceneQuery = [](const auto& request, const auto& result) noexcept {
    ++observed.calls;
    observed.bounds = request.worldRect;
    observed.diagnostics = result.diagnostics;
  };
  assert(host.selectionPointer(104U, Phase::kMove, 58, 36));
  canvas::observeSceneQuery = nullptr;
  observed.targets = host.snapCandidateCount();
  const auto& bounds = observed.bounds;
  const auto& diagnostics = observed.diagnostics;
  std::printf("objects=%zu queries=%u bounds=[%.2f,%.2f,%.2f,%.2f] examined=%llu visible=%llu targets=%llu\n",
      count, observed.calls, bounds.left, bounds.top, bounds.right, bounds.bottom,
      static_cast<unsigned long long>(diagnostics.candidatesExamined),
      static_cast<unsigned long long>(diagnostics.visibleRecords),
      static_cast<unsigned long long>(observed.targets));
  assert(observed.calls == 1U);
  assert(bounds.left < 0 && bounds.left > -64 && bounds.top < 0 && bounds.top > -64);
  assert(bounds.right > 64 && bounds.right < 96 && bounds.bottom > 64 && bounds.bottom < 96);
  assert(diagnostics.visibleRecords == 9U && observed.targets == 8U);
  assert(diagnostics.candidatesExamined >= diagnostics.visibleRecords && diagnostics.candidatesExamined < count);
  assert(host.selectionOverlay());
  const auto& guides = host.selectionOverlay()->guides();
  assert(std::any_of(guides.begin(), guides.end(), [](const auto& guide) {
    return guide.axis == canvas::render::SnapGuideAxis::kVertical && std::abs(guide.start.x - 96.0F) < 0.01F;
  }));
  assert(host.selectionPointer(104U, Phase::kCancel, 58, 36));
  assert(host.semanticGeneration() == generation && !host.selectionTransformActive());
  return observed;
}

void snap_pointer_path_uses_scene_query() {
  const auto base = dragNearNeighbour(256);
  for (const auto count : {4096U, 16384U}) {
    const auto more = dragNearNeighbour(count);
    assert(more.bounds == base.bounds);
    assert(more.diagnostics.candidatesExamined == base.diagnostics.candidatesExamined);
    assert(more.targets == base.targets);
  }
}

}  // namespace

int main() {
  snap_pointer_path_uses_scene_query();
  canvas::ink_playground::InkPlaygroundHost host;
  assert(host.bindSurface(640, 480));
  assert(host.beginBrushSession(1U));
  assert(host.appendBrushSample(1U, 20.0, 20.0, 0.5, 1U));
  assert(host.finishBrushSession(1U));
  assert(host.sceneRevision() > 0U);
  const auto semantic = host.semanticGeneration();
  const auto camera = host.cameraGeneration();
  assert(host.fitViewportToContent());
  assert(host.semanticGeneration() == semantic);
  assert(host.cameraGeneration() > camera);
  assert(host.sceneRevision() > 0U);
  return 0;
}
