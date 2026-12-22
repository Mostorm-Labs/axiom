#include "native_platform.hpp"
#if defined(AXIOM_RUNTIME_QUALIFICATION) && AXIOM_RUNTIME_QUALIFICATION
#include "windows_presentation_cache.hpp"
#endif
#include "windows_ink_handoff.hpp"

#include <algorithm>
#include <array>
#include <canvas/platform/windows_runtime_adapter.hpp>
#include <canvas/runtime/internal/runtime_platform_access.hpp>
#include <cmath>
#include <cstdio>
#include <deque>
#include <imm.h>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <windowsx.h>
#include "../common/windows_selection_cursor.hpp"
namespace canvas::sdk {
namespace {
std::mutex classMutex;
unsigned classUsers = 0;
HMODULE module() {
    HMODULE h = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&module),
                            &h))
        throw std::runtime_error("DLL module unavailable");
    return h;
}
std::wstring className() {
    return L"AxiomSdkCanvasV1_" + std::to_wstring(reinterpret_cast<UINT_PTR>(module()));
}
struct HostRef {
    runtime::RuntimeComposition* owner;
    runtime::RuntimeComposition& publicComposition() {
        return *owner;
    }
    bool registerSource(input::InputSourceId id) {
        return owner->registerSource(id);
    }
    bool unregisterSource(input::InputSourceId id, uint64_t seq, uint64_t time) {
        return owner->unregisterSource(id, seq, time);
    }
};
#include "native_collectors.inl"

bool boardInk(const State& s) noexcept { return s.inkPreview == AnnotationInkPreview::kLiveBoard; }

AnnotationInkSettings inkSettings(const State& s) {
    return s.inkHandoff.settings(s.host->publicComposition());
}

void collectWindowsInk(State& s) {
    if (!s.inkPresenter) return;
    auto& owner = s.host->publicComposition();
    const bool ok = boardInk(s) ? s.inkHandoff.collectLive(owner, *s.inkPresenter)
                                : s.inkHandoff.collect(owner, *s.inkPresenter);
    if (!ok) s.inkFault = true;
}

void cancelBoardInk(State& s) {
    if (!boardInk(s) || !s.inkPresenter) return;
    auto& owner = s.host->publicComposition();
    // Drain samples on the old surface before retiring its contact identities.
    if (s.inkPresenter->cancelLive()) collectWindowsInk(s);
    else s.inkPresenter.reset();
    s.inkHandoff.cancelLive(owner);
}

void refreshWindowsInk(State& s) {
    if (s.inkChanging || s.inCallback || s.mouseKey || !s.nativeContacts.empty() ||
        s.inkHandoff.liveContacts() || !s.window) return;
    if (!s.inkPresenter) {
        if (!s.inkHandoff.retryDue()) return;
        s.inkHandoff.clear();
        s.inkPresenter = AnnotationInkPresenter::create(s.window, inkSettings(s), s.inkPreview);
        if (s.inkPresenter) s.inkHandoff.presenterReady();
        return;
    }
    if ((!boardInk(s) && !s.inkPresenter->surfaceFailed()) || s.inkPresenter->outstanding()) return;
    if (!s.inkPresenter->configure(inkSettings(s))) {
        s.inkHandoff.clear();
        s.inkPresenter.reset();
    }
}

bool presenterOwnsPointer(const State& s, UINT32 id) {
    if (!s.inkPresenter || !s.inkPresenter->enabled()) return false;
    if (!boardInk(s)) return true;
    POINTER_INPUT_TYPE type{};
    return GetPointerType(id, &type) && (type == PT_PEN || type == PT_TOUCH);
}

void retirePresentedInk(State& s) {
    if (s.inkPresenter && !s.inkHandoff.retirePresented(s.host->publicComposition(), *s.inkPresenter))
        s.inkFault = true;
}

bool resizeBoundSurface(State& s, std::uint32_t width, std::uint32_t height, float scale) {
    const auto metrics = s.host->publicComposition().surfaceMetrics();
    return metrics && metrics->available ? s.platformAdapter->resize(width, height, scale)
                                         : s.platformAdapter->recoverSurface(width, height, scale);
}

bool updateAnnotationSurface(State& s) {
    RECT client{};
    if (!GetClientRect(s.window, &client) || client.right <= 0 || client.bottom <= 0)
        return false;
    const auto width = static_cast<std::uint32_t>(client.right);
    const auto height = static_cast<std::uint32_t>(client.bottom);
    const auto metrics = s.host->publicComposition().surfaceMetrics();
    const bool alreadySized = metrics && metrics->available && metrics->width == width && metrics->height == height;
    s.annotationResizePending = !alreadySized && !resizeBoundSurface(s, width, height, *s.annotationScale);
    if (!s.annotationResizePending && s.inkPresenter && !s.inkChanging && !s.inCallback &&
        !s.inkPresenter->configure(inkSettings(s))) {
        s.inkHandoff.clear();
        s.inkPresenter.reset();
    }
    return !s.annotationResizePending;
}

void service(State& s) {
    if (!s.facade || s.pumping || s.inCallback)
        return;
    s.pumping = true;
    struct Reset {
        bool& value;
        ~Reset() {
            value = false;
        }
    } reset{s.pumping};
    if (s.annotationResizePending && !updateAnnotationSurface(s))
        return;
    const auto pump = s.importPump;
    if (pump) pump();
    if (s.importBlocked && s.host &&
        !runtime::RuntimePlatformAccess::cpuPendingStatus(s.host->publicComposition()).reserved) {
        (void)s.host->publicComposition().ownerPump();
        return;
    }
    collectWindowsInk(s);
    pumpWindowsText(s);
    refreshWindowsInk(s);
    if (s.platformAdapter && s.platformAdapter->prepareFrame(s.inkHandoff.needsHandoffFrame()))
        (void)s.platformAdapter->present();
    retirePresentedInk(s);
}
LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        s = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);
        s->window = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    }
    if (!s)
        return DefWindowProcW(w, m, a, b);
    // No C++ exception may escape a Windows callback. Failure stays observable.
    try {
        if (m == WM_LBUTTONDBLCLK && isPromotedPointerMouse())
            return 0;
        if ((s->inCallback || s->importBlocked) &&
            ((m >= WM_KEYFIRST && m <= WM_KEYLAST) || (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) ||
             (m >= WM_POINTERUPDATE && m <= WM_POINTERUP) ||
             (m >= WM_IME_STARTCOMPOSITION && m <= WM_IME_COMPOSITION) || m==WM_IME_CHAR))
            return 0;
        if (s->annotationResizePending &&
            ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_POINTERUPDATE && m <= WM_POINTERUP)) &&
            !updateAnnotationSurface(*s))
            return 0;
        if((m==WM_KILLFOCUS||m==WM_CANCELMODE)&&s->host)
            (void)s->host->publicComposition().hoverSelectionAtViewPoint(-1,-1);
        const bool hostFocus = m == WM_KILLFOCUS && a &&
                               (reinterpret_cast<HWND>(a) == GetParent(w) ||
                                IsChild(GetParent(w), reinterpret_cast<HWND>(a)));
        if (hostFocus && s->facade)
            textIntent(*s, runtime::TextIntentKind::kCompleteComposition);
        else if (auto result = windowsTextMessage(*s, m, a, b))
            return *result;
        switch (m) {
        case kAnnotationInkReady:
        case WM_TIMER:
            service(*s);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(w, &paint);
            if (s->platformAdapter)
                (void)s->platformAdapter->present();
            EndPaint(w, &paint);
            return 0;
        }
        case WM_SIZE:
            if (s->platformAdapter && LOWORD(b) && HIWORD(b)) {
                cancelHostPointers(*s, "resize");
                if (s->annotationScale) {
                    s->annotationResizePending = true;
                    (void)updateAnnotationSurface(*s);
                } else {
                    cancelBoardInk(*s);
                    (void)s->platformAdapter->resize(
                        LOWORD(b), HIWORD(b), static_cast<float>(GetDpiForWindow(w)) / 96.0F);
                    refreshWindowsInk(*s);
                }
            }
            return 0;
        case WM_DPICHANGED:
            // The host owns monitor bounds. Keep the canvas mapping fixed so
            // changing UI scale leaves committed ink at the same screen pixels.
            if (s->annotationScale)
                return 0;
            break;
        case WM_MOVE:
            if (s->annotationScale && s->platformAdapter)
                cancelHostPointers(*s, "screen-origin-changed");
            [[fallthrough]];
        case WM_WINDOWPOSCHANGED:
            if (s->platformAdapter)
                s->platformAdapter->reposition();
            break;
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
            if (presenterOwnsPointer(*s, GET_POINTERID_WPARAM(a))) return 0;
            if (sendNativePointer(*s, m, GET_POINTERID_WPARAM(a)))
                return 0;
            break;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_POINTERWHEEL:
        case WM_POINTERHWHEEL:
            if (s->annotationScale) return 0;
            break;
        case WM_POINTERCAPTURECHANGED:
            cancelNativePointer(*s, GET_POINTERID_WPARAM(a), "capture-lost");
            return 0;
        case WM_POINTERDEVICECHANGE:
            if (a == PDC_REMOVAL)
                removeNativeDevice(*s, reinterpret_cast<HANDLE>(b));
            return 0;
        case WM_LBUTTONDOWN:
            if (isPromotedPointerMouse() || (s->inkPresenter && s->inkPresenter->enabled()))
                return 0;
            SetFocus(w);
            SetCapture(w);
            sendPointer(*s, b, input::PointerPhase::kDown, a);
            if (!s->mouseKey)
                releaseHostMouseCapture(*s);
            return 0;
        case WM_MOUSELEAVE:
            if(s->host)(void)s->host->publicComposition().hoverSelectionAtViewPoint(-1,-1);
            return 0;
        case WM_MOUSEMOVE:
            if (isPromotedPointerMouse())
                return 0;
            if (s->mouseKey)
                sendPointer(*s, b, input::PointerPhase::kMove, a);
            else if (s->host) {
                TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT),TME_LEAVE,w,0};
                (void)TrackMouseEvent(&tracking);
                auto metrics = s->host->publicComposition().surfaceMetrics();
                if (metrics && metrics->width && metrics->height) {
                    auto& owner = s->host->publicComposition();
                    const float x = GET_X_LPARAM(b) * metrics->logicalWidth / metrics->width;
                    const float y = GET_Y_LPARAM(b) * metrics->logicalHeight / metrics->height;
                    (void)owner.hoverSelectionAtViewPoint(x,y);
                    setSelectionCursor(runtime::RuntimePlatformAccess::selectionCursor(owner,x,y));
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (isPromotedPointerMouse())
                return 0;
            releaseHostMouseCapture(*s);
            if (s->mouseKey)
                sendPointer(*s, b, input::PointerPhase::kUp, a);
            return 0;
        case WM_CAPTURECHANGED:
            if (!s->releasingPointerUp)
                cancelHostPointers(*s, "capture-lost");
            return 0;
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
            cancelBoardInk(*s);
            cancelHostPointers(*s, "focus-lost");
            break;
        case WM_ACTIVATEAPP:
            if (!a)
                cancelHostPointers(*s, "deactivated");
            break;
        case WM_CLOSE:
            return 0; // embedding application owns controlled close
        case WM_NCDESTROY:
            KillTimer(w, 1);
            SetWindowLongPtrW(w, GWLP_USERDATA, 0);
            s->window = nullptr;
            break;
        }
    } catch (...) {
        s->textFault = true;
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
class Platform final : public NativePlatform {
    State state_;
    HWND parent_;
    std::filesystem::path assetBase_;
    HMODULE module_ = module();
    std::wstring name_ = className();
    bool registered_ = false;
    bool publicationClosing_ = false;
    bool annotationNativeInk_ = false;
    bool annotationInkPresenter_ = false;

  public:
    Platform(HWND parent, const std::filesystem::path& assetBase) : parent_(parent), assetBase_(assetBase) {}
    std::optional<std::string> fontAssetBase() const override {
        const auto utf8 = assetBase_.generic_u8string();
        return std::string(utf8.begin(), utf8.end());
    }
    ~Platform() override {
        release();
    }
    HWND window() const noexcept override {
        return state_.window;
    }
    void inCallback(bool value) override {
        state_.inCallback = value || publicationClosing_;
    }
    void blockInputForImport(bool value) noexcept override { state_.importBlocked = value; }
    void setImportPump(std::function<void()> value) override { state_.importPump = std::move(value); }
    void pauseInputForClose() override { publicationClosing_=true;state_.inCallback=true; }
    bool annotationOverlay() const noexcept override { return state_.annotationScale.has_value(); }
    std::optional<bool> annotationNativeInk() const noexcept override {
        if (!annotationNativeInk_) return std::nullopt;
        return state_.platformAdapter && state_.platformAdapter->delegatedInkAvailable();
    }
    std::optional<bool> annotationInkPresenter() const noexcept override {
        if (!annotationInkPresenter_) return std::nullopt;
        return state_.inkPresenter != nullptr;
    }
    std::optional<bool> windowsBoardInkPreview() const noexcept override {
        if (!boardInk(state_)) return std::nullopt;
        return state_.inkPresenter != nullptr;
    }
    Json windowsInkPreview(const Json& request) override {
        if (!annotationInkPresenter_ && !boardInk(state_)) return {{"ok", false}, {"code", "UNSUPPORTED"}};
        if ((state_.mouseKey || !state_.nativeContacts.empty() || state_.inkChanging) &&
            request.value("action", Json{}) == "configure") return {{"ok", false}, {"code", "BUSY"}};
        return state_.inkHandoff.previewCommand(state_.host->publicComposition(), state_.inkPresenter, request);
    }
    bool beginInkChange() override {
        if (!state_.inkPresenter) return true;
        if (state_.mouseKey || !state_.nativeContacts.empty() || !state_.inkPresenter->pauseIfIdle()) return false;
        state_.inkChanging = true;
        try {
            collectWindowsInk(state_);
            // An edit can remove the stroke, so allow its preview to retire after composition.
            state_.inkHandoff.skipReleaseHold();
        } catch (...) {
            endInkChange();
            throw;
        }
        return true;
    }
    void endInkChange() noexcept override {
        state_.inkChanging = false;
        if (!state_.inkPresenter || publicationClosing_) return;
        try {
            if (state_.inkPresenter->configure(inkSettings(state_))) return;
        } catch (...) {
        }
        state_.inkHandoff.clear();
        state_.inkPresenter.reset();
    }
    Json open(runtime::RuntimeComposition& owner, const Json& settings) override {
        if (settings.contains("windowsAnnotationOverlay")) {
            const auto& overlay = settings.at("windowsAnnotationOverlay");
            if (!overlay.is_boolean())
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            if (overlay.get<bool>()) state_.annotationScale = 1.0F;
        }
        if (const auto ink = settings.find("windowsAnnotationNativeInk"); ink != settings.end()) {
            if (!ink->is_boolean())
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            annotationNativeInk_ = ink->get<bool>();
            if (annotationNativeInk_ && !annotationOverlay())
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
        }
        // A delegated annotation trail owns its own visual. All other
        // eligible HWNDs start with the same WindowsInkOptions as RNW.
        annotationInkPresenter_ = annotationOverlay() && !annotationNativeInk_;
        if (const auto ink = settings.find("windowsAnnotationInkPresenter"); ink != settings.end()) {
            if (!ink->is_boolean()) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            annotationInkPresenter_ = ink->get<bool>();
            if (annotationInkPresenter_ && (!annotationOverlay() || annotationNativeInk_))
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
        }
        WindowsInkOptions preview;
        const auto clearOnRelease = settings.find("windowsAnnotationInkPresenterClearOnRelease");
        if (clearOnRelease != settings.end()) {
            if (!clearOnRelease->is_boolean()) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            if (clearOnRelease->get<bool>()) preview.hideOnLift = true;
        }
        if (const auto blue = settings.find("windowsAnnotationInkPresenterBluePreview"); blue != settings.end()) {
            if (!blue->is_boolean()) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            if (blue->get<bool>()) {
                preview.hideOnLift = true;
                preview.rgb = 0x006eff;
                preview.opacity = 0.65;
            }
        }
        if (preview.hideOnLift && !annotationInkPresenter_) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
        if (preview.hideOnLift) preview.brushes = WindowsInkBrushes::kRoundAndMarker;
        bool boardPreview = !annotationOverlay();
        if (const auto ink = settings.find("windowsBoardInkPreview"); ink != settings.end()) {
            if (!ink->is_boolean() || (ink->get<bool>() && annotationOverlay()))
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            boardPreview = ink->get<bool>();
        }
        if (boardPreview) state_.inkPreview = AnnotationInkPreview::kLiveBoard;
        if (const auto hold = settings.find("windowsInkReleaseHoldMs"); hold != settings.end()) {
            if (!hold->is_number_integer() || hold->get<std::uint64_t>() > WindowsInkOptions::kMaxDelayMs)
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            if (!preview.hideOnLift) preview.hideDelayMs = hold->get<std::uint32_t>();
        }
        if (const auto config = settings.find("windowsInkPreview"); config != settings.end()) {
            if (!annotationInkPresenter_ && !boardInk(state_)) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            const auto next = preview.patched(*config);
            if (!next) return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
            preview = *next;
        }
        POINT origin{};
        if (annotationOverlay() && (GetAncestor(parent_, GA_ROOT) != parent_ || !ClientToScreen(parent_, &origin)))
            return {{"ok", false}, {"code", "INVALID_ARGUMENT"}};
        if (annotationOverlay() && !runtime::RuntimePlatformAccess::configureMultiInk(owner))
            return {{"ok", false}, {"code", "OPEN_REJECTED"}};
        std::unique_lock lock(classMutex);
        WNDCLASSW cls{};
        cls.style = CS_DBLCLKS;
        cls.lpfnWndProc = proc;
        cls.hInstance = module_;
        cls.lpszClassName = name_.c_str();
        cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return {{"ok", false}, {"code", "WINDOW_CLASS_FAILED"}};
        ++classUsers;
        registered_ = true;
        state_.host = std::make_unique<HostRef>(HostRef{&owner});
        RECT r{};
        GetClientRect(parent_, &r);
        auto w = CreateWindowExW(annotationOverlay() ? WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW : 0,
                                 cls.lpszClassName,
                                 L"",
                                 annotationOverlay() ? WS_POPUP : WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                 origin.x,
                                 origin.y,
                                 r.right,
                                 r.bottom,
                                 parent_,
                                 nullptr,
                                 cls.hInstance,
                                 &state_);
        lock.unlock();
        if (!w)
            return {{"ok", false}, {"code", "WINDOW_FAILED"}};
        state_.facade = &owner.controlFacade();
        state_.platformAdapter = std::make_unique<platform::WindowsRuntimeAdapter>(owner, w);
        auto dpi = GetDpiForWindow(w);
        auto scale = dpi ? static_cast<float>(dpi) / 96.0F : 1.0F;
        if (annotationOverlay()) state_.annotationScale = scale;
        if (r.right <= 0 || r.bottom <= 0 ||
            !state_.platformAdapter->bind(
                static_cast<uint32_t>(r.right), static_cast<uint32_t>(r.bottom), scale, annotationOverlay(),
                annotationNativeInk_, !(annotationInkPresenter_ || boardInk(state_)), boardInk(state_)))
            return {{"ok", false}, {"code", "SURFACE_FAILED"}};
        if (annotationInkPresenter_ || boardInk(state_)) {
            const auto source = state_.nextSource++;
            const bool registered = state_.host->registerSource(source);
            state_.inkHandoff = WindowsInkHandoff(registered ? source : 0, preview);
            if (registered) {
                state_.inkPresenter = AnnotationInkPresenter::create(w, inkSettings(state_), state_.inkPreview);
            }
        }
        SetTimer(w, 1, 16, nullptr);
        return {{"ok", true}};
    }
    bool resize(float w, float h, float scale) override {
        if (!state_.window || !state_.platformAdapter)
            return false;
        auto width = static_cast<int>(std::round(w * scale)),
             height = static_cast<int>(std::round(h * scale));
        const UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | (annotationOverlay() ? SWP_NOMOVE : 0U);
        if (!SetWindowPos(state_.window, nullptr, 0, 0, width, height, flags))
            return false;
        if (annotationOverlay()) return updateAnnotationSurface(state_);
        return resizeBoundSurface(state_, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), scale);
    }
    bool lose() override {
        state_.annotationResizePending = false;
        cancelHostPointers(state_, "surface-lost");
        cancelBoardInk(state_);
        return state_.platformAdapter && state_.platformAdapter->loseSurface();
    }
    Json frame(bool force) override {
        if (!state_.window || !state_.platformAdapter)
            return {{"ok", false}, {"code", "WINDOW_DESTROYED"}};
        if (state_.annotationResizePending && !updateAnnotationSurface(state_))
            return {{"ok", false}, {"code", "SURFACE_REJECTED"}};
        collectWindowsInk(state_);
        pumpWindowsText(state_);
        refreshWindowsInk(state_);
        bool ok = state_.platformAdapter->prepareFrame(force || state_.inkHandoff.needsHandoffFrame());
        const auto status = state_.platformAdapter->frameStatus();
        if (ok)
            ok = state_.platformAdapter->present();
        retirePresentedInk(state_);
        const bool inputFault = std::exchange(state_.inkFault, false) || state_.textFault;
        return {{"ok", ok && !inputFault},
                {"code", inputFault ? "NATIVE_INPUT_FAILED" : "FRAME_REJECTED"},
                {"pending", status.needsPaint},
                {"canonicalWork", std::to_string(status.canonicalWorkId)}};
    }
    std::size_t activeContacts() const noexcept override {
        const auto windowsContacts = state_.inkPresenter ? state_.inkPresenter->outstanding() : 0;
        return state_.nativeContacts.size() + (state_.mouseKey ? 1 : 0) +
               (std::max)(windowsContacts, state_.inkHandoff.liveContacts());
    }
    bool finishText(bool keep) override {
        if (!state_.facade)
            return true;
        pumpWindowsText(state_);
        auto s = state_.facade->readTextEditor();
        if (keep ? s.composition == 0 : s.phase == runtime::TextPhase::kClosed)
            return true;
        textIntent(state_,
                   keep ? runtime::TextIntentKind::kCompleteComposition
                        : runtime::TextIntentKind::kFinish);
        pumpWindowsText(state_);
        s = state_.facade->readTextEditor();
        return keep ? s.composition == 0 : s.phase == runtime::TextPhase::kClosed;
    }
    bool shutdown() override {
        state_.inkHandoff.clear();
        state_.inkPresenter.reset();
        return state_.platformAdapter && state_.platformAdapter->shutdown();
    }
    void release() noexcept override {
        if (state_.window)
            KillTimer(state_.window, 1);
        if (state_.host) {
            cancelHostPointers(state_, "release");
            state_.inkHandoff.cancelLive(state_.host->publicComposition());
        }
        state_.inkHandoff.clear();
        state_.inkPresenter.reset();
        state_.facade = nullptr;
        state_.platformAdapter.reset();
        if (state_.window)
            DestroyWindow(state_.window);
        state_.host.reset();
        if (registered_) {
            std::lock_guard lock(classMutex);
            registered_ = false;
            if (--classUsers == 0)
                UnregisterClassW(name_.c_str(), module_);
        }
    }
    uint64_t nowNs() const noexcept override {
        return GetTickCount64() * 1000000;
    }
};
} // namespace
std::unique_ptr<NativePlatform> makeNativePlatform(HWND p, const std::filesystem::path& assetBase) {
    return std::make_unique<Platform>(p, assetBase);
}
} // namespace canvas::sdk
