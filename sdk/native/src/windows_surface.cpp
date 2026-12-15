#include "windows_surface.hpp"
#include "skia_native_platform.hpp"
#include "windows_d3d12_surface_provider.hpp"
#include "windows_ink_handoff.hpp"

#include <canvas/runtime/runtime_facade.hpp>
#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace canvas::sdk {
namespace {

struct SurfaceExtent final {
    SIZE window;
    SIZE raster;
};

SurfaceExtent surfaceExtent(const NativeView& view, std::uint32_t limit) noexcept {
    const SIZE window{std::lround(view.width * view.dpr), std::lround(view.height * view.dpr)};
    if (!limit || window.cx <= 0 || window.cy <= 0) return {window, window};

    const bool landscape = window.cx >= window.cy;
    const double longSide = limit * (16.0 / 9.0);
    const double maxWidth = landscape ? longSide : limit;
    const double maxHeight = landscape ? limit : longSide;
    const double scale = (std::min)({1.0, maxWidth / window.cx, maxHeight / window.cy});
    return {window, {(std::max)(1L, std::lround(window.cx * scale)),
                     (std::max)(1L, std::lround(window.cy * scale))}};
}

NativeSurfacePair makeSurfaces(const NativeView& view, bool boardInk, std::uint32_t limit) {
    const auto window = static_cast<HWND>(view.canonical);
    const auto extent = surfaceExtent(view, limit);
    if (extent.raster.cx <= 0 || extent.raster.cy <= 0) return {};

    // Both Skia targets use the same raster size. DirectComposition fills the
    // full-resolution HWND and keeps the host's existing UI cutouts.
    const auto renderWidth = static_cast<std::uint32_t>(extent.raster.cx);
    const auto renderHeight = static_cast<std::uint32_t>(extent.raster.cy);
    const bool scaled = extent.raster.cx != extent.window.cx || extent.raster.cy != extent.window.cy;
    const SIZE scaledDestination = scaled ? extent.window : SIZE{};
    auto canonical = std::make_unique<platform::WindowsD3D12SurfaceProvider>(
        window, true, false, !boardInk, scaledDestination);
    auto preview = std::make_unique<platform::WindowsD3D12SurfaceProvider>(
        window, false, false, true, scaledDestination);
    // The in-progress Axiom stroke shares the canonical transform. A separate
    // popup here would cover InkPresenter's topmost visual on the child HWND.
    if (boardInk) preview->composePreviewAbove(*canonical);
    if (canonical->resize(renderWidth, renderHeight).code != render::BackendSubmissionCode::kAccepted ||
        preview->resize(renderWidth, renderHeight).code != render::BackendSubmissionCode::kAccepted) return {};
    NativeSurfacePair surfaces{std::move(canonical), std::move(preview),
                               "windows-d3d12-canonical", "windows-d3d12-preview"};
    // DXGI Present can succeed before DWM displays the canonical swap chain.
    // Keep Skia strokes visible across that gap, independent of Windows Ink.
    surfaces.brushPreviewHold = std::chrono::milliseconds{250};
    return surfaces;
}

class WindowsPlatform final : public NativeSessionPlatform {
public:
    WindowsPlatform(NativeView view, std::filesystem::path assets) : view_(view), assets_(std::move(assets)) {}
    ~WindowsPlatform() override { stopInk(); }

    Json open(runtime::RuntimeComposition& owner, const Json& options) override {
        const auto ink = options.find("windowsRoundInk");
        if (ink != options.end() && !ink->is_boolean()) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
        const auto config = options.find("windowsInkPreview");
        wantsInk_ = ink == options.end() || ink->get<bool>();
        if (config != options.end()) {
            const auto preview = WindowsInkOptions{}.patched(*config);
            if (!wantsInk_ || !preview) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            handoff_ = WindowsInkHandoff(inkSource, *preview);
        }
        renderer_ = makeSkiaNativePlatform(view_, [this](const NativeView& view) {
            return makeSurfaces(view, wantsInk_, renderLimit_);
        }, assets_);
        owner_ = &owner;
        auto result = renderer_->open(owner, options);
        if (result.value("ok", false)) {
            window_ = static_cast<HWND>(view_.canonical);
            startInk();
        }
        return result;
    }

    bool attach(const NativeView& view) override {
        if (!renderer_->attach(view)) return false;
        view_ = view;
        window_ = static_cast<HWND>(view.canonical);
        startInk();
        return true;
    }

    bool detach() override {
        cancelPlatformInput();
        if (renderer_->detach()) {
            window_ = nullptr;
            return true;
        }
        startInk();
        return false;
    }

    bool resize(float width, float height, float dpr) override {
        cancelPlatformInput();
        if (!renderer_->resize(width, height, dpr)) return false;
        view_.width = width;
        view_.height = height;
        view_.dpr = dpr;
        startInk();
        return true;
    }

    std::optional<std::uint32_t> windowsRenderLimit() const noexcept override { return renderLimit_; }

    bool setWindowsRenderLimit(std::uint32_t limit) override {
        if (!window_ || !renderer_) return false;
        const auto previous = surfaceExtent(view_, renderLimit_).raster;
        const auto requested = surfaceExtent(view_, limit).raster;
        const auto oldLimit = std::exchange(renderLimit_, limit);
        if (previous.cx == requested.cx && previous.cy == requested.cy) return true;
        // This rebind changes only the Skia targets. The caller has paused
        // input, and Windows Ink keeps the same HWND and host DPI.
        if (renderer_->resize(view_.width, view_.height, view_.dpr)) return true;
        renderLimit_ = oldLimit;
        (void)renderer_->resize(view_.width, view_.height, view_.dpr);
        return false;
    }

    bool lose() override { return detach(); }
    std::uint64_t nowNs() const noexcept override { return renderer_->nowNs(); }

    bool shutdown() override {
        stopInk();
        return renderer_->shutdown();
    }

    void release() noexcept override {
        stopInk();
        if (renderer_) renderer_->release();
        owner_ = nullptr;
        window_ = nullptr;
    }

    std::optional<bool> windowsRoundInk() const noexcept override {
        if (!wantsInk_) return std::nullopt;
        return presenter_ != nullptr;
    }

    Json windowsInkPreview(const Json& request) override {
        if (!wantsInk_) return {{"ok", false}, {"code", "UNSUPPORTED"}};
        if (paused_ && request.value("action", Json{}) == "configure") return {{"ok", false}, {"code", "BUSY"}};
        return handoff_.previewCommand(*owner_, presenter_, request);
    }

    std::size_t activeContacts() const noexcept override { return presenter_ ? presenter_->outstanding() : 0; }

    Json frame(bool force) override {
        // pausePlatformInput holds paused_ through the entire fallback contact.
        // Keep the existing source, session, surfaces and view generation.
        if (!presenter_ && !paused_ && sourceRegistered_ && window_ && handoff_.retryDue()) {
            handoff_.clear();
            startInk();
        }
        const bool hadContacts = handoff_.liveContacts() != 0;
        collectInk();
        // A completed pinch may have changed the brush's physical width.
        if (presenter_ && (hadContacts || presenter_->surfaceFailed()) && !handoff_.liveContacts() && !paused_ &&
            !presenter_->outstanding() && !presenter_->configure(settings())) stopInk();
        auto result = renderer_->frame(force || handoff_.needsHandoffFrame());
        if (presenter_ && !handoff_.retirePresented(*owner_, *presenter_)) inkFault_ = true;
        if (std::exchange(inkFault_, false) && result.value("ok", false))
            return {{"ok", false}, {"code", "NATIVE_INPUT_FAILED"}};
        return result;
    }

    bool pausePlatformInput() override {
        if (paused_) return true;
        if (presenter_ && !presenter_->pauseIfIdle()) return false;
        paused_ = true;
        try {
            collectInk();
            handoff_.skipReleaseHold();
        } catch (...) {
            resumePlatformInput();
            throw;
        }
        return true;
    }

    void resumePlatformInput() noexcept override {
        paused_ = false;
        if (!presenter_) return;
        try {
            if (presenter_->configure(settings())) return;
        } catch (...) {
        }
        stopInk();
    }

    void cancelPlatformInput() override {
        if (presenter_ && presenter_->cancelLive()) collectInk();
        stopInk();
    }

private:
    // Source IDs 1 through 3 belong to the host's ordinary pointer batches.
    static constexpr std::uint64_t inkSource = 4;
    NativeView view_;
    std::uint32_t renderLimit_ = 1080;
    std::filesystem::path assets_;
    std::unique_ptr<NativeSessionPlatform> renderer_;
    runtime::RuntimeComposition* owner_ = nullptr;
    HWND window_ = nullptr;
    std::unique_ptr<AnnotationInkPresenter> presenter_;
    WindowsInkHandoff handoff_{inkSource};
    bool wantsInk_ = false, sourceRegistered_ = false, subclassInstalled_ = false;
    bool paused_ = false, inkFault_ = false;

    AnnotationInkSettings settings() const {
        return handoff_.settings(*owner_);
    }

    void startInk() noexcept {
        if (!wantsInk_ || !window_ || GetWindowThreadProcessId(window_, nullptr) != GetCurrentThreadId() ||
            !(GetWindowLongPtrW(window_, GWL_STYLE) & WS_CHILD)) return;
        try {
            if (!sourceRegistered_) sourceRegistered_ = owner_->registerSource(inkSource);
            if (!sourceRegistered_) return;
            // Only live board input lets the Runtime arbitrate a finger stroke
            // versus a viewport gesture before the Ink thread shows its points.
            presenter_ = AnnotationInkPresenter::create(window_, settings(), AnnotationInkPreview::kLiveBoard,
                                                       WindowsInkDevices::kPenTouchAndMouse);
            if (!presenter_) return;
            subclassInstalled_ = SetWindowSubclass(window_, windowProc, reinterpret_cast<UINT_PTR>(this),
                                                   reinterpret_cast<DWORD_PTR>(this)) != FALSE;
            if (!subclassInstalled_) presenter_.reset();
            else handoff_.presenterReady();
        } catch (...) {
            stopInk();
        }
    }

    void stopInk() noexcept {
        if (subclassInstalled_) RemoveWindowSubclass(window_, windowProc, reinterpret_cast<UINT_PTR>(this));
        subclassInstalled_ = false;
        if (owner_ && handoff_.liveContacts()) handoff_.cancelLive(*owner_);
        presenter_.reset();
        handoff_.clear();
        paused_ = false;
    }

    void collectInk() {
        if (presenter_ && !handoff_.collectLive(*owner_, *presenter_)) inkFault_ = true;
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) noexcept {
        auto& self = *reinterpret_cast<WindowsPlatform*>(data);
        if (message == WM_NCDESTROY) {
            self.stopInk();
            self.window_ = nullptr;
        } else if (self.presenter_ && self.presenter_->enabled()) {
            if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ||
                (message == WM_MOUSEMOVE && (w & MK_LBUTTON))) return 0;
            if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE || message == WM_POINTERUP) {
                POINTER_INPUT_TYPE type = PT_POINTER;
                // Suppress only the contacts already routed through InkPresenter.
                // When Ink is off, the RNW view still owns normal WM_POINTER input.
                if (GetPointerType(GET_POINTERID_WPARAM(w), &type) && (type == PT_PEN || type == PT_TOUCH)) return 0;
            }
        }
        return DefSubclassProc(window, message, w, l);
    }
};
} // namespace

std::unique_ptr<NativeSessionPlatform> makeWindowsNativePlatform(const NativeView& view,
                                                                 const std::filesystem::path& assets) {
    return std::make_unique<WindowsPlatform>(view, assets);
}
} // namespace canvas::sdk
