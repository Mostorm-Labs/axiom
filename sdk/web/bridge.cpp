#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
#include "session.hpp"

#include <canvas/platform/web_runtime_adapter.hpp>
#include <cmath>
#include <cstring>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdexcept>
#if defined(AXIOM_BUILD_WEB_DIAGNOSTIC_DEMO)
#include <canvas/runtime/internal/runtime_platform_access.hpp>
EM_JS(void, reportDiagnosticCache, (unsigned int optionalMiB, unsigned int sharedMiB, unsigned int entryMiB), {
    Module.onDiagnosticCache ?.(optionalMiB, sharedMiB, entryMiB);
});
#endif

EM_JS(void, notifyOperation, (const std::uint8_t* bytes, std::size_t size), {
    Module.onLocalOperation ?.(HEAPU8.slice(bytes, bytes + size));
});
EM_JS(int, hasLegacyOperationListener, (), { return typeof Module.onLocalOperation === "function"; });
EM_JS(void, notifyDeliveryFailure, (), { Module.onDeliveryError ?.(); });
EM_JS(void, notifyPreview, (int visible), { Module.onPreview ?.(!!visible); });
namespace {
using namespace canvas;
class WebPlatform final : public sdk::SessionPlatform {
    std::unique_ptr<platform::WebRuntimeAdapter> adapter_;
    int canonical_ = 0, preview_ = 0;
    std::uint64_t resizePresented_ = 0;

  public:
    ~WebPlatform() override {
        release();
    }
#if defined(AXIOM_BUILD_WEB_DIAGNOSTIC_DEMO)
    std::uint32_t diagnosticCacheProfile = 0;
#endif
    sdk::Json open(runtime::RuntimeComposition& owner, const sdk::Json& j) override {
#if defined(AXIOM_BUILD_WEB_DIAGNOSTIC_DEMO)
        const auto limits = runtime::RuntimePlatformAccess::configureDiagnosticCache(owner, diagnosticCacheProfile);
        if (!limits) return {{"ok", false}, {"code", "DIAGNOSTIC_CACHE_REJECTED"}};
        reportDiagnosticCache(limits->optionalMiB, limits->sharedMiB, limits->entryMiB);
#endif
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
    bool loadFonts() override {
        return adapter_ && adapter_->loadHostFonts("/axiom-font.otf", "/fonts");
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
        // A completed fence frees this same owner opportunity for latest
        // demand. Pending fences retain bounded backpressure and never block.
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
#if defined(AXIOM_BUILD_WEB_DIAGNOSTIC_DEMO)
EMSCRIPTEN_KEEPALIVE int axiom_diagnostic_set_cache_profile(std::uint32_t profile) {
    auto& host = static_cast<WebPlatform&>(session.platform());
    if (session.composition() || host.diagnosticCacheProfile || profile < 1 || profile > 3) return 0;
    host.diagnosticCacheProfile = profile;
    return 1;
}
#endif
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
