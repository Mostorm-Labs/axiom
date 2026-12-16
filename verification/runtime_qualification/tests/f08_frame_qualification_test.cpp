#include "../common/ink_playground_host.hpp"

#include <cassert>
#include <chrono>

namespace {
using Host = canvas::ink_playground::InkPlaygroundHost;

void platform_feedback_is_required_for_qualification_and_retirement() {
  Host host;
  assert(host.bindSurface(256U, 256U));
  host.setPlatformPresentationDeferred(true);
  assert(host.beginBrushSession(8801U, 1U));
  assert(host.appendBrushSample(8801U, 20.0, 20.0, 0.5, 1U));
  assert(host.appendBrushSample(8801U, 120.0, 90.0, 0.5, 2U));
  assert(host.presentBrushPreview());
  assert(host.finishBrushSession(8801U));

  assert(host.previewSurfaceProvider()->overlayVisible());
  assert(host.presentCanonicalFrame(1U, 0.0, true));
  const auto submitted = host.lastSubmittedCanonicalFrame();
  assert(submitted.has_value());
  assert(host.operationOutcome().presentedGeneration.value() == 0U);
  assert(host.previewSurfaceProvider()->overlayVisible());

  auto stale = canvas::render::PresentedFeedback{
      submitted->viewId, canvas::render::FrameId{submitted->frameId.value() + 1U},
      submitted->surfaceGeneration, submitted->metricsGeneration,
      canvas::render::PresentOutcome::kPresented,
      canvas::render::PresentEvidenceKind::kPlatformQualified, std::nullopt};
  assert(!host.receivePlatformPresented(stale));
  assert(host.previewSurfaceProvider()->overlayVisible());

  const auto feedback = canvas::render::PresentedFeedback{
      submitted->viewId, submitted->frameId, submitted->surfaceGeneration,
      submitted->metricsGeneration, canvas::render::PresentOutcome::kPresented,
      canvas::render::PresentEvidenceKind::kPlatformQualified, std::nullopt};
  assert(host.receivePlatformPresented(feedback));
  assert(host.operationOutcome().presentedGeneration == host.semanticGeneration());
  // No matching preview frame was presented in this fixture, so even a
  // qualified canonical feedback cannot retire an unrelated overlay.
  assert(host.previewSurfaceProvider()->overlayVisible());
}
void presentStroke(Host& host, std::uint64_t id) {
  assert(host.beginBrushSession(id, 1U));
  assert(host.appendBrushSample(id, 20.0, 20.0, 0.5, 1U));
  assert(host.appendBrushSample(id, 120.0, 90.0, 0.5, 2U));
  assert(host.finishBrushSession(id));
  canvas::ink_playground::PreviewPresentationCapture capture{};
  std::uint64_t count = 0;
  assert(host.capturePreviewPresentation(capture));
  assert(host.renderPreviewPresentation(capture, &count));
  assert(host.acknowledgePreviewPresentation(capture, count));
  assert(host.presentCanonicalFrame(host.nextCanonicalFrameId(), 0.0, false));
  const auto frame = host.lastSubmittedCanonicalFrame();
  assert(frame);
  assert(host.receivePlatformPresented({frame->viewId, frame->frameId,
      frame->surfaceGeneration, frame->metricsGeneration,
      canvas::render::PresentOutcome::kPresented,
      canvas::render::PresentEvidenceKind::kPlatformQualified, std::nullopt}));
  assert(host.operationOutcome().presentedGeneration == host.semanticGeneration());
  assert(host.pendingCanonicalHandoffCount() == 0);
}

void presented_brush_holds_only_the_overlay() {
  using namespace std::chrono_literals;
  using Clock = std::chrono::steady_clock;
  Host host;
  assert(host.bindSurface(256U, 256U));
  host.setPlatformPresentationDeferred(true);
  presentStroke(host, 901);
  assert(!host.previewActive());
  host.registerDisplayWorkOwner(22);
  host.setBrushPreviewHold(250ms);
  const auto before = Clock::now();
  presentStroke(host, 902);
  assert(host.previewSurfaceProvider()->overlayVisible());
  assert(host.serviceBrushPreviewHolds(before + 249ms));
  assert(!host.serviceBrushPreviewHolds(Clock::now() + 250ms));
  assert(!host.previewActive() && !host.previewSurfaceProvider()->overlayVisible());

  assert(host.setInkPreviewHoldMs(80));
  host.setBrushPreviewHold(250ms); // Surface rebind must preserve the override.
  assert(host.brushPreviewHold() == 80ms && !host.setInkPreviewHoldMs(1001));
  const auto beforeShortHold = Clock::now();
  presentStroke(host, 910);
  assert(host.setInkPreviewHoldMs(0));
  assert(host.serviceBrushPreviewHolds(beforeShortHold + 79ms));
  assert(!host.serviceBrushPreviewHolds(Clock::now() + 80ms));
  presentStroke(host, 911);
  assert(!host.previewActive() && !host.brushPreviewHoldPending());
  assert(host.setInkPreviewHoldMs(1000));
  const auto beforeLongestHold = Clock::now();
  presentStroke(host, 912);
  assert(host.serviceBrushPreviewHolds(beforeLongestHold + 999ms));
  assert(!host.serviceBrushPreviewHolds(Clock::now() + 1000ms));
  assert(host.setInkPreviewHoldMs(250));
  presentStroke(host, 903);
  assert(host.beginBrushSession(904, 1U));
  assert(host.appendBrushSample(904, 12.0, 20.0, 0.5, 1U));
  assert(!host.serviceBrushPreviewHolds(Clock::now() + 250ms));
  assert(host.previewActive());
  canvas::ink_playground::PreviewPresentationCapture capture{};
  assert(host.capturePreviewPresentation(capture));
  assert(capture.geometry.contours.size() == 1 && capture.geometry.contours.front().session == 904);
  assert(host.cancelBrushSession(904));

  presentStroke(host, 905);
  assert(host.undo());
  assert(!host.serviceBrushPreviewHolds(Clock::now()));
  assert(!host.previewActive());

  presentStroke(host, 906);
  presentStroke(host, 907);
  assert(host.serviceBrushPreviewHolds(Clock::now()));
  assert(host.beginBrushSession(907, 1U));
  assert(host.appendBrushSample(907, 22.0, 17.0, 0.5, 1U));
  assert(host.capturePreviewPresentation(capture));
  assert(capture.geometry.contours.size() == 2);
  assert(!host.serviceBrushPreviewHolds(Clock::now() + 250ms));
  assert(host.capturePreviewPresentation(capture));
  assert(capture.geometry.contours.size() == 1 && capture.geometry.contours.front().session == 907);
  assert(host.cancelBrushSession(907));

  presentStroke(host, 908);
  assert(host.setViewportZoomAt(1.25f, 100.f, 100.f));
  assert(!host.serviceBrushPreviewHolds(Clock::now()));
  assert(!host.previewActive());

  assert(host.setInkOptions(4, 1, 0, 0, 1, 0.5f));
  presentStroke(host, 909);
  assert(!host.previewActive());
}
}  // namespace

int main() {
  platform_feedback_is_required_for_qualification_and_retirement();
  presented_brush_holds_only_the_overlay();
  return 0;
}
