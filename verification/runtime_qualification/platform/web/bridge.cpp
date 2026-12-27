#include "ink_playground_host.hpp"
#include "../common/canvas_runtime_facade_adapter.hpp"
#include "platform_brush_baseline_observation.hpp"
#include "canvas/render/webgl_surface_backend.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/runtime/runtime_facade.hpp"
#include "canvas/runtime/diagnostics.hpp"

#include <emscripten/emscripten.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

EM_JS(void, axiom_web_preview_visibility, (int visible), {
  const canvas = document.getElementById("arcPreview");
  if (canvas) canvas.style.visibility = visible ? "visible" : "hidden";
});

// Qualification only. Block on real WebGL work so the deterministic harness
// can inspect both layers before its next pointer sample.
EM_JS(int, axiom_web_completed, (int preview), {
  const gl = document.getElementById(preview ? "arcPreview" : "ink").getContext("webgl2");
  if (!gl || gl.isContextLost()) return 0;
  gl.finish();
  return !gl.isContextLost() && gl.getError() === gl.NO_ERROR;
});

namespace {
using Host = canvas::ink_playground::InkPlaygroundHost;
using Handle = std::uint32_t;

std::unordered_map<Handle, std::unique_ptr<Host>>& hosts() {
  static std::unordered_map<Handle, std::unique_ptr<Host>> values;
  return values;
}

Host* host(Handle value) {
  const auto it = hosts().find(value);
  return it == hosts().end() ? nullptr : it->second.get();
}

struct BrushState final {
  std::uint64_t serial = 0;
  std::uint64_t digest = 0;
  std::uint64_t primitiveCount = 0;
  std::uint32_t family = 1;
  int representation = 1;
#if defined(CANVAS_RENDER_HAS_SKIA)
  std::unique_ptr<canvas::render::SkiaRenderer> renderer;
#endif
};
std::unordered_map<Handle, BrushState>& brushes() {
  static std::unordered_map<Handle, BrushState> values;
  return values;
}

class WebRuntimeFacade final : public canvas::ink_playground::CanvasRuntimeFacadeAdapter {
 public:
  explicit WebRuntimeFacade(Host& host)
      : CanvasRuntimeFacadeAdapter(host, {1U, 1U, 1U, 1U}) {}
  void processCanvasControlsAtSafePoint(std::uint64_t sequence) noexcept {
    (void)processCanvasControls(sequence);
  }
  [[nodiscard]] canvas::runtime::ProductControlReceipt settle(
      canvas::runtime::ProductControlReceipt receipt,
      std::uint64_t sequence) noexcept {
    if (receipt.state != canvas::runtime::ProductControlState::kQueued) return receipt;
    processCanvasControlsAtSafePoint(sequence);
    if (receipt.control.has_value()) {
      if (const auto terminal = canvasControlReceipt(receipt.control->key);
          terminal.has_value()) {
        receipt.control = terminal;
        receipt.state = terminal->state == canvas::runtime::CanvasControlReceiptState::kApplied
            ? canvas::runtime::ProductControlState::kApplied
            : canvas::runtime::ProductControlState::kRejected;
      }
    }
    return receipt;
  }
  [[nodiscard]] std::uint64_t nextRequestId() noexcept {
    if (nextRequest_ == 0U) nextRequest_ = 1U;
    return nextRequest_++;
  }
 private:
  std::uint64_t nextRequest_ = 1U;
};

std::unordered_map<Handle, std::unique_ptr<WebRuntimeFacade>>& runtimeFacades() {
  static std::unordered_map<Handle, std::unique_ptr<WebRuntimeFacade>> values;
  return values;
}
WebRuntimeFacade* runtimeFacade(Handle value) {
  const auto it = runtimeFacades().find(value);
  return it == runtimeFacades().end() ? nullptr : it->second.get();
}


bool initBrushes(Handle handle) { (void)handle; return true; }

bool submitCanonicalForWeb(Host& target) {
  if (!target.presentCanonicalFrame(target.nextCanonicalFrameId(), 0.0, false)) return false;
  const auto frame = target.lastSubmittedCanonicalFrame();
  return frame && axiom_web_completed(0) && target.receivePlatformPresented({
      frame->viewId, frame->frameId, frame->surfaceGeneration, frame->metricsGeneration,
      canvas::render::PresentOutcome::kPresented,
      canvas::render::PresentEvidenceKind::kPlatformQualified, std::nullopt});
}

int submitPlatformBatch(Handle value, std::uint32_t source, std::uint32_t pointer,
                        std::uint64_t sequence, std::uint64_t timestampNs,
                        float x, float y, float pressure, int phase, int family,
                        int pointerTool, float contentX, float contentY) {
  (void)contentX;
  (void)contentY;
  auto* target = host(value);
  if (auto* facade = runtimeFacade(value); facade != nullptr) {
    facade->processCanvasControlsAtSafePoint(sequence);
  }
  const auto brushIt = brushes().find(value);
  if (target == nullptr || brushIt == brushes().end()) return 0;
  canvas::input::PlatformPointerBatch batch;
  canvas::input::PointerCapabilities capabilities{};
  capabilities.tool = pointerTool == 2 ? canvas::input::PointerTool::kPen
      : pointerTool == 3 ? canvas::input::PointerTool::kFinger
                         : canvas::input::PointerTool::kUnknown;
  capabilities.pressure = pointerTool == 2;
  batch.samples.push_back({source, pointer, sequence, timestampNs, x, y, pressure,
                           0.0F, 0.0F, {}, capabilities,
                           canvas::input::SampleProvenance::kConfirmedCurrent,
                           phase == 0 ? canvas::input::PointerPhase::kDown
                           : phase == 2 ? canvas::input::PointerPhase::kUp
                           : phase == 3 ? canvas::input::PointerPhase::kCancel
                                        : canvas::input::PointerPhase::kMove});
  if (!target->acceptPlatformBatch(batch, timestampNs)) return 0;
  auto& state = brushIt->second;
  if (phase == 2) {
    state.digest = target->brushDigest();
    state.primitiveCount = target->brushPrimitiveCount();
  }
  return 1;
}
}

extern "C" {
EMSCRIPTEN_KEEPALIVE int axiom_ink_text_scenario(std::uint32_t value,const char* name,std::uint32_t count) {
  auto* target=host(value);
  if(!target || !name || !target->configureBundledTextResources() || !target->seedTextScenario(name,count)) return 0;
  return submitCanonicalForWeb(*target) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_text_action(std::uint32_t value,const char* action) {
  auto* target=host(value); if(!target || !action) return 0;
  const std::string_view kind(action);
  const bool applied=kind=="missing"?target->setTextFontsAvailable(false):
      kind=="ready"?target->setTextFontsAvailable(true):kind=="transform"?target->transformTextScenario(0):
      target->applyTextScenarioEdit(0,kind);
  return applied && submitCanonicalForWeb(*target) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE const char* axiom_ink_text_metrics(std::uint32_t value) {
  static std::string json;
  json=host(value)?host(value)->textQualificationJson():"{}"; return json.c_str();
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_platform_batch(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint64_t sequence, std::uint64_t timestampNs, float x, float y,
    float pressure, int phase, int family, int pointerTool,
    float contentX, float contentY) {
  return submitPlatformBatch(value, source, pointer, sequence, timestampNs, x, y,
                             pressure, phase, family, pointerTool, contentX, contentY);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_select_brush_profile(
    std::uint32_t value, const char* profile, std::uint32_t revision) {
  auto* facade = runtimeFacade(value);
  if (facade == nullptr || profile == nullptr) return 0;
  static constexpr const char* profiles[] = {
      "vector-solid-v1", "marker-flat-v1", "chalk-grain-v1", "membrane-v1"};
  std::uint32_t brushId = 0;
  for (std::uint32_t i = 0; i < 4U; ++i) {
    if (std::string_view(profile) == profiles[i]) { brushId = i + 1U; break; }
  }
  if (brushId == 0U) return 0;
  const auto generation = facade->readRuntimeState().identity.runtimeGeneration;
  const auto id = facade->nextRequestId();
  return facade->settle(facade->setBrush(brushId, revision, id, generation, 0xC001U), id).state ==
      canvas::runtime::ProductControlState::kApplied ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_select_tool(std::uint32_t value, int tool) {
  auto* facade = runtimeFacade(value);
  if (facade == nullptr || tool < 0 || tool > 2) return 0;
  const auto generation = facade->readRuntimeState().identity.runtimeGeneration;
  const auto id = facade->nextRequestId();
  return facade->settle(facade->setTool(static_cast<std::uint32_t>(tool), id, generation, 0xC001U), id).state ==
      canvas::runtime::ProductControlState::kApplied ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_eraser_begin(std::uint32_t value, std::uint32_t pointer) {
  return host(value) != nullptr && host(value)->eraserBegin(pointer) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_eraser_sample(std::uint32_t value, std::uint32_t pointer,
                                                  float x, float y) {
  return host(value) != nullptr && host(value)->eraserSample(pointer, x, y) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_eraser_finish(std::uint32_t value, std::uint32_t pointer) {
  return host(value) != nullptr && host(value)->eraserFinish(pointer) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_eraser_cancel(std::uint32_t value, std::uint32_t pointer) {
  return host(value) != nullptr && host(value)->eraserCancel(pointer) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE std::uint32_t axiom_ink_create() {
  static Handle nextHandle = 1U;
  while (nextHandle == 0U || hosts().contains(nextHandle)) ++nextHandle;
  const Handle value = nextHandle++;
  hosts().emplace(value, std::make_unique<Host>());
  runtimeFacades().emplace(value, std::make_unique<WebRuntimeFacade>(*hosts().at(value)));
  if (!initBrushes(value)) { hosts().erase(value); return 0; }
  return value;
}
EMSCRIPTEN_KEEPALIVE void axiom_ink_destroy(std::uint32_t value) {
  runtimeFacades().erase(value);
  brushes().erase(value);
  hosts().erase(value);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_selected_tool(std::uint32_t value) {
  const auto* target = host(value);
  if (target == nullptr) return 0;
  if (target->toolMode() == Host::ToolMode::kObjectEraser) return 4105;
  if (target->toolMode() == Host::ToolMode::kPartialEraser) return 4106;
  const auto& profile = target->selectedBrushProfile();
  return profile == "vector-solid-v1" ? 4101
      : profile == "marker-flat-v1" ? 4102
      : profile == "chalk-grain-v1" ? 4103 : 4104;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_begin(std::uint32_t value, std::uint32_t strokeId) {
  return host(value) != nullptr && host(value)->beginStroke(strokeId);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_batch(
    std::uint32_t value, const canvas::input::PointerSample* samples,
    std::uint32_t count, std::uint32_t observationTimeNs) {
  if (host(value) == nullptr || samples == nullptr || count == 0) return 0;
  canvas::input::PointerSampleBatch batch;
  batch.samples.assign(samples, samples + count);
  return host(value)->accept(batch, observationTimeNs);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_sample(
    std::uint32_t value, std::uint32_t sequence, std::uint32_t timestampNs,
    float x, float y, float pressure, int predicted, std::uint32_t observationTimeNs) {
  if (host(value) == nullptr) return 0;
  canvas::input::PointerSampleBatch batch;
  batch.samples.push_back({sequence, timestampNs, x, y, pressure, predicted != 0});
  return host(value)->accept(batch, observationTimeNs);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_begin_pointer(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint32_t generation, std::uint32_t strokeId) {
  return host(value) != nullptr &&
         host(value)->beginStroke({source, pointer, generation}, strokeId);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_pointer_sample(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint32_t generation, std::uint32_t sequence, std::uint32_t timestampNs,
    float x, float y, float pressure, int predicted, std::uint32_t observationTimeNs) {
  if (host(value) == nullptr) return 0;
  canvas::input::PointerSampleBatch batch;
  batch.samples.push_back({sequence, timestampNs, x, y, pressure, predicted != 0,
                           {source, pointer, generation}});
  return host(value)->accept(batch, observationTimeNs);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_pointer_sample_phase(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint32_t generation, std::uint32_t sequence, std::uint32_t timestampNs,
    float x, float y, float pressure, int predicted, int phase,
    std::uint32_t observationTimeNs) {
  if (host(value) == nullptr) return 0;
  canvas::input::PointerSampleBatch batch;
  const auto pointerPhase = phase == 0 ? canvas::input::PointerPhase::kDown
      : phase == 2 ? canvas::input::PointerPhase::kUp
      : phase == 3 ? canvas::input::PointerPhase::kCancel
      : canvas::input::PointerPhase::kMove;
  batch.samples.push_back({sequence, timestampNs, x, y, pressure, predicted != 0,
                           {source, pointer, generation}, {}, {}, pointerPhase});
  return host(value)->accept(batch, observationTimeNs);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_commit_pointer(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint32_t generation, std::uint32_t strokeId, std::uint32_t operationId) {
  return host(value) != nullptr &&
         host(value)->commitStroke({source, pointer, generation}, strokeId, operationId);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_cancel_pointer(
    std::uint32_t value, std::uint32_t source, std::uint32_t pointer,
    std::uint32_t generation) {
  return host(value) != nullptr &&
         host(value)->cancelStroke({source, pointer, generation});
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_brush_begin(std::uint32_t value, std::uint32_t pointer,
                                               std::uint32_t family) {
  const auto found = brushes().find(value);
  if (found == brushes().end()) return 0;
  auto& state = found->second;
  state.family = family;
  return host(value) != nullptr && host(value)->beginBrushSession(pointer, family) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_brush_sample(std::uint32_t value, std::uint32_t pointer,
                                                std::uint32_t sequence, float x, float y, float pressure) {
  const auto found = brushes().find(value);
  if (found == brushes().end()) return 0;
  return host(value) != nullptr && host(value)->appendBrushSample(pointer, x, y, pressure, sequence) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_brush_finish(std::uint32_t value, std::uint32_t pointer) {
  const auto found = brushes().find(value);
  if (found == brushes().end()) return 0;
  auto& state = found->second;
  if (host(value) == nullptr || !host(value)->finishBrushSession(pointer)) return 0;
  state.digest = host(value)->brushDigest();
  state.primitiveCount = host(value)->brushPrimitiveCount();
  return 1;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_brush_render(std::uint32_t value) {
  const auto found = brushes().find(value);
  if (found == brushes().end()) return 0;
#if defined(CANVAS_RENDER_HAS_SKIA)
  auto& state = found->second;
  if (!state.renderer) return 0;
  auto* provider = host(value)->activeSurfaceProvider();
  if (provider == nullptr) return 0;
  return host(value)->presentBrushPreview() ? 1 : 0;
#else
  return 0;
#endif
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_preview_render(std::uint32_t value) {
  const auto found = brushes().find(value);
  if (found == brushes().end() || host(value) == nullptr) return 0;
  auto& target = *host(value);
  if (target.laserActive()) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    target.advanceLaserPresentation(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
  }
  canvas::ink_playground::PreviewPresentationCapture capture;
  if (target.capturePreviewPresentation(capture) &&
      (!target.renderPreviewPresentation(capture) || !axiom_web_completed(1) ||
       !target.acknowledgePreviewPresentation(capture, target.previewPresentCount()))) return 0;
  if (target.canonicalPresentationDirty() && !submitCanonicalForWeb(target)) return 0;
  if (!target.presentBrushPreview()) return 0;
  return target.laserActive() ? 2 : 1;
}
EMSCRIPTEN_KEEPALIVE std::uint64_t axiom_ink_render_submission_count(std::uint32_t value) {
  const auto found = brushes().find(value);
#if defined(CANVAS_RENDER_HAS_SKIA)
  return found == brushes().end() || !found->second.renderer ? 0 : found->second.renderer->submissionCount();
#else
  (void)value; return 0;
#endif
}
EMSCRIPTEN_KEEPALIVE std::uint64_t axiom_ink_render_flush_count(std::uint32_t value) {
  const auto found = brushes().find(value);
#if defined(CANVAS_RENDER_HAS_SKIA)
  return found == brushes().end() || host(value) == nullptr || host(value)->activeSurfaceProvider() == nullptr
      ? 0 : host(value)->activeSurfaceProvider()->presentCount();
#else
  (void)value; return 0;
#endif
}
EMSCRIPTEN_KEEPALIVE const char* axiom_ink_run_baseline_observation(
    std::uint32_t value, const char* artifactIdentity) {
  static std::string json;
  const auto found = brushes().find(value);
  if (host(value) == nullptr || found == brushes().end()) return nullptr;
#if defined(CANVAS_RENDER_HAS_SKIA)
  if (!found->second.renderer || host(value)->activeSurfaceProvider() == nullptr) return nullptr;
  const auto submissions = found->second.renderer->submissionCount();
  const auto presents = host(value)->activeSurfaceProvider()->presentCount();
#else
  const std::uint64_t submissions = 0;
  const std::uint64_t presents = 0;
#endif
  json = canvas::ink_playground::platformBrushBaselineObservationJson(
      "web", "HOSTED", artifactIdentity == nullptr ? "" : artifactIdentity,
      *host(value),
      {"PointerEvent.coalescedEvents→WASM→PlatformPointerBatch", "C++ InkPlaygroundHost",
       "Skia Ganesh", "WebGL2 canvas framebuffer", submissions, 0, 0, presents, "true"});
  return json.c_str();
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_brush_size(std::uint32_t value, std::uint32_t pointer) {
  const auto state = brushes().find(value); if (state == brushes().end()) return 6.0F;
  (void)pointer; return 1.0F;
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_brush_opacity(std::uint32_t value, std::uint32_t pointer) {
  const auto state = brushes().find(value); if (state == brushes().end()) return 1.0F;
  (void)pointer; return 1.0F;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_brush_representation(std::uint32_t value, std::uint32_t pointer) {
  const auto state = brushes().find(value); if (state == brushes().end()) return 1;
  (void)pointer; return 1;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_viewport_claimed(std::uint32_t value) {
  return host(value) != nullptr && host(value)->viewportGestureClaimed();
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_viewport_scale(std::uint32_t value) {
  return host(value) == nullptr ? 1.0F : host(value)->viewportGesture().scale;
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_viewport_translation_x(std::uint32_t value) {
  return host(value) == nullptr ? 0.0F : host(value)->viewportGesture().translationX;
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_viewport_translation_y(std::uint32_t value) {
  return host(value) == nullptr ? 0.0F : host(value)->viewportGesture().translationY;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_apply_viewport_wheel_pan(
    std::uint32_t value, float deltaX, float deltaY) {
  if (host(value) == nullptr) return 0;
  return host(value)->applyViewportNavigation(
      {canvas::interaction::ViewportNavigationKind::kWheelPan, deltaX, deltaY}) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_apply_viewport_ctrl_wheel_zoom(
    std::uint32_t value, float deltaY, float anchorX, float anchorY) {
  if (host(value) == nullptr) return 0;
  return host(value)->applyViewportNavigation(
      {canvas::interaction::ViewportNavigationKind::kCtrlWheelZoom, 0.0F, deltaY,
       anchorX, anchorY}) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_apply_viewport_gesture(
    std::uint32_t value, float scaleDelta, float anchorX, float anchorY) {
  if (host(value) == nullptr) return 0;
  return host(value)->applyViewportNavigation(
      {canvas::interaction::ViewportNavigationKind::kBrowserGesture, 0.0F, 0.0F,
       anchorX, anchorY, scaleDelta}) ? 1 : 0;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_commit(
    std::uint32_t value, std::uint32_t strokeId, std::uint32_t operationId) {
  return host(value) != nullptr && host(value)->commitStroke(strokeId, operationId);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_bind_surface(
    std::uint32_t value, std::uint32_t width, std::uint32_t height) {
  if (host(value) == nullptr || !width || !height) return 0;
#if defined(CANVAS_RENDER_HAS_SKIA)
  auto& state = brushes()[value];
  // The Web App owns the HTMLCanvasElement and WebGL2 context. The provider
  // only wraps the current app-owned context; it never queries #ink or
  // creates a DOM resource on the WASM side.
  // The Emscripten WebGL registry only knows contexts created through its
  // html5_webgl API.  A raw canvas.getContext() is not discoverable through
  // emscripten_webgl_get_current_context(), so create/register the app-owned
  // canvas context here and keep its lifetime in the provider.
  auto provider = std::make_unique<canvas::render::WebGlSurfaceProvider>(
      canvas::render::WebGlSurfaceConfig{"#ink", width, height, 0});
  if (!provider || !provider->ready()) return 0;
  state.renderer = std::make_unique<canvas::render::SkiaRenderer>();
  if (!host(value)->registerSurfaceProvider("webgl-window", std::move(provider))) return 0;
  // This standalone host drives both surfaces synchronously, without an SDK frame pump.
  host(value)->setPlatformPresentationDeferred(false);
#endif
  return 1;
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_bind_preview_surface(
    std::uint32_t value, std::uint32_t width, std::uint32_t height) {
  if (host(value) == nullptr || width == 0U || height == 0U) return 0;
#if defined(CANVAS_RENDER_HAS_SKIA)
  auto provider = std::make_unique<canvas::render::WebGlSurfaceProvider>(
      canvas::render::WebGlSurfaceConfig{"#arcPreview", width, height, 0,
          [](bool visible) { axiom_web_preview_visibility(visible ? 1 : 0); }});
  if (!provider || !provider->ready()) {
    if (provider) EM_ASM_({ console.error("ARC WebGL provider: " + UTF8ToString($0)); },
                           provider->error().c_str());
    return 0;
  }
  const bool registered = host(value)->registerPreviewSurfaceProvider(
      "arc-preview-surface", std::move(provider));
  if (!registered) EM_ASM({ console.error("ARC preview provider registration rejected"); });
  // Registration stages both providers. Commit the pair before accepting input.
  return registered && host(value)->bindSurface(width, height) ? 1 : 0;
#else
  return 0;
#endif
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_resize_surface(
    std::uint32_t value, std::uint32_t width, std::uint32_t height) {
  return host(value) != nullptr && host(value)->resizeSurface(width, height);
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_lose_surface(std::uint32_t value) {
  return host(value) != nullptr && host(value)->loseSurface();
}
EMSCRIPTEN_KEEPALIVE int axiom_ink_rebind_surface(std::uint32_t value) {
  return host(value) != nullptr && host(value)->rebindSurface();
}
EMSCRIPTEN_KEEPALIVE std::uint32_t axiom_ink_point_count(std::uint32_t value) {
  return host(value) == nullptr ? 0U : host(value)->previewPoints().size();
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_point_x(std::uint32_t value, std::uint32_t index) {
  const auto points = host(value)->previewPoints();
  return index < points.size() ? points[index].x : 0.0F;
}
EMSCRIPTEN_KEEPALIVE float axiom_ink_point_y(std::uint32_t value, std::uint32_t index) {
  const auto points = host(value)->previewPoints();
  return index < points.size() ? points[index].y : 0.0F;
}
}
