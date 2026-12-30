#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
#include "session.hpp"
#include "importers/nearhub/legacy_actions.hpp"

#include <canvas/platform/web_runtime_adapter.hpp>
#include <cmath>
#include <cstring>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdexcept>

EM_JS(void, notifyOperation, (const std::uint8_t* bytes, std::size_t size), {
    Module.onLocalOperation ?.(HEAPU8.slice(bytes, bytes + size));
});
EM_JS(int, hasLegacyOperationListener, (), { return typeof Module.onLocalOperation === "function"; });
EM_JS(void, notifyDeliveryFailure, (), { Module.onDeliveryError ?.(); });
// Select once at startup. Keep small devices and unknown capabilities on
// the ordinary policy. Screen dimensions are physical pixels, not CSS area.
EM_JS(int, largeWindowsDisplay, (), {
    const nav = globalThis.navigator;
    const display = globalThis.screen;
    if (!nav || !display || !(nav.deviceMemory >= 8)) return 0;
    const platform = nav.userAgentData?.platform || nav.platform;
    if (platform !== 'Windows' && platform !== 'Win32' && platform !== 'Win64') return 0;
    const scale = globalThis.devicePixelRatio;
    return +(Math.round(Math.max(display.width, display.height) * scale) >= 1920 &&
             Math.round(Math.min(display.width, display.height) * scale) >= 1024);
});
EM_JS(void, notifyPreview, (int visible), { Module.onPreview ?.(!!visible); });
namespace {
using namespace canvas;
class WebPlatform final : public sdk::SessionPlatform {
    std::unique_ptr<platform::WebRuntimeAdapter> adapter_;
    int canonical_ = 0, preview_ = 0;
    std::uint64_t resizePresented_ = 0;

  public:
    bool largeWindowsWebSurface() const noexcept override { return largeWindowsDisplay() != 0; }
    ~WebPlatform() override {
        release();
    }
    sdk::Json open(runtime::RuntimeComposition& owner, const sdk::Json& j) override {
        EmscriptenWebGLContextAttributes attr;
        emscripten_webgl_init_context_attributes(&attr);
        attr.majorVersion = 2;
        attr.stencil = true;
        attr.alpha = true;
        attr.antialias = false;
        attr.preserveDrawingBuffer = true;
        canonical_ =
            emscripten_webgl_create_context(j.at("canonical").get<std::string>().c_str(), &attr);
        preview_ =
            emscripten_webgl_create_context(j.at("preview").get<std::string>().c_str(), &attr);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        std::fprintf(stderr,"AXIOM_SNR_LIFECYCLE {\"event\":\"context-register\",\"owner\":\"%llu\",\"canonical\":%d,\"preview\":%d}\n",(unsigned long long)reinterpret_cast<std::uintptr_t>(this),canonical_,preview_);
#endif
        if (canonical_ <= 0 || preview_ <= 0)
            return {{"ok", false}, {"code", "WEBGL_UNAVAILABLE"}};
        adapter_ = std::make_unique<platform::WebRuntimeAdapter>(
            owner, [](void*, bool visible) { notifyPreview(visible); });
        const bool bound = resize(j.at("width"), j.at("height"), j.at("dpr"));
        return {{"ok", bound}, {"code", "SURFACE_REJECTED"}};
    }
    bool resize(float w, float h, float d) override {
        if (!std::isfinite(w) || !std::isfinite(h) || !std::isfinite(d) || w <= 0 || h <= 0 ||
            d <= 0 || w * d > 16384 || h * d > 16384)
            return false;
        if (!adapter_) return false;
        resizePresented_ = adapter_->presentedCount();
        return adapter_->bind(canonical_,
                                          preview_,
                                          w,
                                          h,
                                          static_cast<std::uint32_t>(std::round(w * d)),
                                          static_cast<std::uint32_t>(std::round(h * d)),
                                          d);
    }
    bool lose() override {
        return adapter_ && adapter_->loseSurface();
    }
    sdk::Json frame(bool force) override {
        const bool wasPending=adapter_->frameStatus().pending;
        auto result = wasPending ? adapter_->pollFrame()
                                                       : adapter_->prepareFrame(force);
        // Completing a fence or dropping an obsolete preview makes this
        // opportunity available for the latest input.
        if (wasPending && result == platform::WebFrameResult::kRetry && !adapter_->frameStatus().pending)
            result = adapter_->prepareFrame(force);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        std::fprintf(stderr,"AXIOM_SNR_LIFECYCLE {\"event\":\"frame-outcome\",\"owner\":\"%llu\",\"was_pending\":%s,\"pending\":%s,\"result\":%u,\"presented\":\"%llu\"}\n",(unsigned long long)reinterpret_cast<std::uintptr_t>(this),wasPending?"true":"false",adapter_->frameStatus().pending?"true":"false",unsigned(result),(unsigned long long)adapter_->presentedCount());
#endif
        sdk::Json report = {{"ok", result != platform::WebFrameResult::kRejected},
                {"code", "FRAME_REJECTED"},
                {"pending", adapter_->frameStatus().pending},
                {"retry", result == platform::WebFrameResult::kRetry},
                // Private transport fact: a qualified canonical completion
                // since the latest binding, never disposable navigation work.
                {"surfaceReady", adapter_->presentedCount() > resizePresented_},
                {"presented", std::to_string(adapter_->presentedCount())}};
        if (const auto viewport = adapter_->submittedViewport())
            report["submittedViewport"] = *viewport;
        return report;
    }
    bool shutdown() override {
        return !adapter_ || adapter_->shutdown();
    }
    void release() noexcept override {
        if (adapter_) {
            (void)adapter_->shutdown();
            adapter_.reset();
        }
        if (preview_ > 0)
            emscripten_webgl_destroy_context(preview_);
        if (canonical_ > 0)
            emscripten_webgl_destroy_context(canonical_);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
        std::fprintf(stderr,"AXIOM_SNR_LIFECYCLE {\"event\":\"context-registry-destroy\",\"owner\":\"%llu\",\"canonical\":%d,\"preview\":%d}\n",(unsigned long long)reinterpret_cast<std::uintptr_t>(this),canonical_,preview_);
#endif
        preview_ = canonical_ = 0;
    }
    std::uint64_t nowNs() const noexcept override {
        return static_cast<std::uint64_t>(emscripten_get_now() * 1000000.0);
    }
};
sdk::Session session(std::make_unique<WebPlatform>(),
                     {nullptr,
                      hasLegacyOperationListener() ? +[](void*, const std::uint8_t* bytes, std::size_t size) noexcept {
                          notifyOperation(bytes, size);
                      } : nullptr,
                      [](void*) noexcept { notifyDeliveryFailure(); }});
} // namespace
extern "C" {
EMSCRIPTEN_KEEPALIVE const std::uint8_t* axiom_js_bytes() {
    return session.bytes().data();
}
EMSCRIPTEN_KEEPALIVE std::size_t axiom_js_size() {
    return session.bytes().size();
}
EMSCRIPTEN_KEEPALIVE const char*
axiom_js_call(const char* input, const std::uint8_t* data, std::size_t size) {
    static std::string output;
    if (!input || std::strlen(input) > 1048576 || size > 134217728 || (size && !data))
        return "{\"ok\":false,\"code\":\"INVALID_REQUEST\"}";
    try {
        session.activateTextAccess();
        output = session.call(input, {data, size});
        return output.c_str();
    } catch (const std::bad_alloc&) {
        return "{\"ok\":false,\"code\":\"OUT_OF_MEMORY\"}";
    } catch (...) {
        return "{\"ok\":false,\"code\":\"INTERNAL_FAILURE\"}";
    }
}
// Private WASM bridge for the root SDK's named importer facade.
EMSCRIPTEN_KEEPALIVE const char* axiom_js_import_legacy(std::uint32_t action,
    const std::uint8_t* data, std::size_t size, const char* font, std::size_t fontSize) {
    static std::string output;
    if (action >= canvas::sdk::nearhub::kActions.size() || size > 134217728 || (size && !data) ||
        (fontSize != 0 && fontSize != 32) || (fontSize && (!font || action > 1)))
        return "{\"ok\":false,\"code\":\"INVALID_ARGUMENT\"}";
    try {
        session.activateTextAccess();
        output = session.importLegacyAction(canvas::sdk::nearhub::kActions[action], {data, size},
                                           fontSize ? std::string_view(font, fontSize) : std::string_view{});
        return output.c_str();
    } catch (const std::bad_alloc&) {
        return "{\"ok\":false,\"code\":\"OUT_OF_MEMORY\"}";
    } catch (...) {
        return "{\"ok\":false,\"code\":\"INTERNAL_FAILURE\"}";
    }
}
EMSCRIPTEN_KEEPALIVE const char* axiom_js_import_legacy_advance() {
    static std::string output;
    try {
        session.activateTextAccess();
        output = session.importLegacyAction("advanceSingle");
        return output.c_str();
    } catch (...) {
        return "{\"ok\":false,\"code\":\"INTERNAL_FAILURE\"}";
    }
}
// Private worker-to-Session transport. It is not exported from the JS facade.
EMSCRIPTEN_KEEPALIVE const char* axiom_js_nearhub_planned(std::uint32_t action,
    const std::uint8_t* data, std::size_t size) {
    static std::string output;
    static constexpr std::string_view actions[] = {"beginPlanned", "reportPlanned", "appendPlanned", "finishPlanned"};
    if (action >= 4 || size > 32 * 1024 * 1024 || (size && !data))
        return "{\"ok\":false,\"code\":\"INVALID_ARGUMENT\"}";
    try {
        session.activateTextAccess();
        output = session.importLegacyAction(actions[action], {data, size});
        return output.c_str();
    } catch (...) { return "{\"ok\":false,\"code\":\"INTERNAL_FAILURE\"}"; }
}
}

#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
extern "C" {
EMSCRIPTEN_KEEPALIVE int axiom_g5_trace_control(std::uint32_t op,std::uint32_t value) {
 return canvas::foundation::internal::g5::control(op,value);
}
EMSCRIPTEN_KEEPALIVE const char* axiom_g5_trace_bytes() {
 return canvas::foundation::internal::g5::bytes();
}
EMSCRIPTEN_KEEPALIVE std::uint32_t axiom_g5_trace_size() {
 return canvas::foundation::internal::g5::size();
}
}
#endif
