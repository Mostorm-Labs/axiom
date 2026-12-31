#include "annotation_ink_presenter.hpp"
#include "windows_ink_clock.hpp"
#include "windows_ink_surface.hpp"

#include <dcomp.h>
#include <dwmapi.h>
#include <inkpresenterdesktop.h>
#include <wrl.h>
#include <winrt/Windows.Devices.Input.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Input.Inking.h>
#include <winrt/Windows.UI.Input.Inking.Core.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace canvas::sdk {
namespace {
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using winrt::Windows::Devices::Input::PointerDeviceType;
using winrt::Windows::UI::Core::CoreInputDeviceTypes;
using winrt::Windows::UI::Core::PointerEventArgs;
using winrt::Windows::UI::Input::PointerPoint;
namespace Ink = winrt::Windows::UI::Input::Inking;
namespace InkCore = Ink::Core;

void waitForSignal(HANDLE handle) noexcept {
    DWORD completed = 0;
    // Dispatch COM calls while keeping window input and SDK commands on their
    // normal path through the owner message loop.
    if (FAILED(CoWaitForMultipleHandles(COWAIT_DISPATCH_CALLS, INFINITE, 1, &handle, &completed)))
        WaitForSingleObject(handle, INFINITE);
}

struct WorkItem final : Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IInkHostWorkItem, Microsoft::WRL::FtmBase> {
    WorkItem(std::function<void()> run, bool wait) : action(std::move(run)) {
        if (wait) {
            done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!done) winrt::throw_last_error();
        }
    }
    ~WorkItem() noexcept { if (done) CloseHandle(done); }

    HRESULT Invoke() noexcept override {
        try {
            action();
            result = S_OK;
        } catch (...) {
            result = winrt::to_hresult();
        }
        action = nullptr;
        if (done) SetEvent(done);
        return S_OK;
    }

    std::function<void()> action;
    HANDLE done = nullptr;
    std::atomic<HRESULT> result{E_PENDING};
};

struct InkCommitHandler final : Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IInkCommitRequestHandler, Microsoft::WRL::FtmBase> {
    explicit InkCommitHandler(ComPtr<IDCompositionDesktopDevice> device) : device_(std::move(device)) {}
    HRESULT OnCommitRequested() noexcept override { return device_->Commit(); }

private:
    ComPtr<IDCompositionDesktopDevice> device_;
};

// At zero opacity DirectComposition can drop the Ink visual from hit testing.
// Keep it hittable while the reveal timer is armed, below one 8-bit color step.
constexpr float kWaitingForInkOpacity = 0.0001F;

struct TouchPreview {
    std::uint64_t generation;
    bool admitted = false;
    std::vector<Ink::InkPoint> buffered;
};

struct Mailbox {
    explicit Mailbox(HWND window) : window(window) {}

    // Called under mutex, before the HWND owner can observe the matching
    // release. No graphics calls or waits are allowed on this path.
    void enqueuePreview(WindowsInkUpdate update, bool admitted, bool expedite = false) {
        const auto delay = frames.push(std::move(update), admitted, GetTickCount64(),
                                       std::chrono::steady_clock::now(), expedite);
        if (!delay) return;
        LARGE_INTEGER relative{};
        using Tick = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
        relative.QuadPart = -std::max<std::int64_t>(1, std::chrono::duration_cast<Tick>(*delay).count());
        FILETIME fallback{relative.LowPart, static_cast<DWORD>(relative.HighPart)};
        const bool armed = SetWaitableTimer(previewTimer.get(), &relative, 0, nullptr, nullptr, FALSE) != FALSE;
        SetThreadpoolWait(previewWait, previewTimer.get(), armed ? nullptr : &fallback);
    }

    // Independent input can overlap the last InkDesktopHost work item.
    // Drain callbacks already using the session before revoking and reusing.
    std::mutex input;
    bool closed = false;
    std::mutex mutex;
    HWND window;
    winrt::handle previewTimer;
    PTP_WAIT previewWait = nullptr;
    WindowsInkPreviewQueue frames;
    std::map<std::uint32_t, std::deque<bool>> contacts;
    std::map<std::uint32_t, AnnotationInkStroke> annotations;
    std::uint32_t nextAnnotation = 0;
    std::deque<AnnotationInkStroke> completed;
    std::deque<WindowsInkUpdate> live;
    std::uint64_t nextTouchGeneration = 0;
    std::map<std::uint32_t, TouchPreview> touchPreviews;
    std::uint64_t lastRelease = 0;
    WindowsInkDryBatch drying;
    bool finishQueued = false;
    std::uint64_t waitingForDisplay = 0;
    std::uint64_t displayedGeneration = 0;
};

void CALLBACK waitForCompositor(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) noexcept {
    auto& box = *static_cast<Mailbox*>(context);
    // The canonical frame has been submitted. Wait for composition without
    // stalling either the Axiom owner or the independent ink input thread.
    const auto result = DwmFlush();
    std::lock_guard lock(box.mutex);
    if (SUCCEEDED(result)) {
        box.displayedGeneration = box.waitingForDisplay;
        if (box.window) PostMessageW(box.window, kAnnotationInkReady, 0, 0);
    }
    box.waitingForDisplay = 0;
}

void endContact(Mailbox& box, std::uint32_t id) {
    const auto found = box.contacts.find(id);
    if (found == box.contacts.end()) return;
    found->second.pop_front();
    if (found->second.empty()) box.contacts.erase(found);
}

AnnotationInkPoint copyPoint(const PointerPoint& point) {
    const auto position = point.Position();
    const auto properties = point.Properties();
    AnnotationInkPoint sample{position.X, position.Y, properties.Pressure(), properties.XTilt(),
                              properties.YTilt(), point.Timestamp()};
    if (point.PointerDevice().PointerDeviceType() == PointerDeviceType::Touch) {
        const auto rect = properties.ContactRect();
        sample.touchWidth = rect.Width;
        sample.touchHeight = rect.Height;
        sample.touchOrientation = properties.Orientation();
        // HasUsage distinguishes measured HID contact dimensions from the
        // default values returned for unsupported properties.
        try {
            sample.touchGeometryAvailable = properties.HasUsage(0x0d, 0x48) &&
                properties.HasUsage(0x0d, 0x49) && std::isfinite(rect.Width) &&
                std::isfinite(rect.Height) && rect.Width > 0 && rect.Height > 0;
        } catch (const winrt::hresult_error&) {
            sample.touchGeometryAvailable = false;
        }
    }
    return sample;
}

std::optional<WindowsInkPhase> publishInput(Mailbox& box, const PointerEventArgs& args, WindowsInkPhase phase,
                                           bool board, bool independent) {
    const auto current = args.CurrentPoint();
    const auto properties = current.Properties();
    if (properties.IsCanceled()) phase = WindowsInkPhase::kCancel;
    if (phase == WindowsInkPhase::kMove && !current.IsInContact()) return std::nullopt;
    const auto id = current.PointerId();
    const auto device = current.PointerDevice().PointerDeviceType();
    if (device == PointerDeviceType::Mouse &&
        ((phase == WindowsInkPhase::kDown && !properties.IsLeftButtonPressed()) ||
         (phase == WindowsInkPhase::kUp && properties.IsLeftButtonPressed()))) return std::nullopt;
    const bool touch = device == PointerDeviceType::Touch;
    const auto kind = touch ? WindowsInkContactKind::kTouch
        : device == PointerDeviceType::Pen ? WindowsInkContactKind::kPen : WindowsInkContactKind::kMouse;
    WindowsInkUpdate update{id, phase, kind, {}};
    if (phase == WindowsInkPhase::kMove || phase == WindowsInkPhase::kUp) {
        try {
            for (const auto& point : args.GetIntermediatePoints()) {
                if (point.PointerId() == id && point.Timestamp() < current.Timestamp())
                    update.points.push_back(copyPoint(point));
            }
            std::stable_sort(update.points.begin(), update.points.end(), [](const auto& a, const auto& b) {
                return a.timestampUs < b.timestampUs;
            });
        } catch (const winrt::hresult_error&) {
            // Some desktop presenters only provide CurrentPoint.
        }
    }
    update.points.push_back(copyPoint(current));
    std::lock_guard lock(box.mutex);
    if (!box.window) return std::nullopt;
    if (phase == WindowsInkPhase::kDown) {
        if (box.contacts.contains(id)) return std::nullopt;
        box.contacts[id].push_back(kind == WindowsInkContactKind::kPen);
    } else if (!box.contacts.contains(id)) {
        return std::nullopt;
    }
    if (!board) {
        // Annotation owns every touch and submits one complete measured
        // stroke on lift. Never enqueue its moves as live board input.
        auto& stroke = box.annotations[id];
        stroke.pen = kind == WindowsInkContactKind::kPen;
        for (const auto& point : update.points) {
            const bool terminal = phase == WindowsInkPhase::kUp && &point == &update.points.back();
            if (!terminal && !stroke.points.empty() && point.timestampUs && point.timestampUs <= stroke.points.back().timestampUs)
                continue;
            stroke.points.push_back(point);
        }
        if (phase == WindowsInkPhase::kUp) {
            stroke.id = ++box.nextAnnotation;
            update.release = stroke.id;
            box.completed.push_back(std::move(stroke));
            PostMessageW(box.window, kAnnotationInkReady, 0, 0);
        }
        if (phase == WindowsInkPhase::kUp || phase == WindowsInkPhase::kCancel) {
            box.annotations.erase(id);
            endContact(box, id);
        }
        box.enqueuePreview(std::move(update), true);
        return phase;
    }
    bool admitted = !touch;
    if (touch) {
        if (phase == WindowsInkPhase::kDown)
            box.touchPreviews.insert_or_assign(id, TouchPreview{++box.nextTouchGeneration});
        if (const auto it = box.touchPreviews.find(id); it != box.touchPreviews.end()) {
            update.touchGeneration = it->second.generation;
            admitted = it->second.admitted;
            if (independent && (phase == WindowsInkPhase::kUp || phase == WindowsInkPhase::kCancel))
                box.touchPreviews.erase(it);
        }
    }
    if (phase == WindowsInkPhase::kUp) update.release = ++box.lastRelease;
    if (phase == WindowsInkPhase::kUp || phase == WindowsInkPhase::kCancel) endContact(box, id);
    const bool wake = box.live.empty();
    if (independent) {
        box.live.push_back(update);
        box.enqueuePreview(std::move(update), admitted);
    } else {
        box.live.push_back(std::move(update));
    }
    if (wake) PostMessageW(box.window, kAnnotationInkReady, 0, 0);
    return phase;
}

void filterTouchPreview(Mailbox& box, const InkCore::CoreWetStrokeUpdateEventArgs& args) {
    std::lock_guard lock(box.mutex);
    const auto found = box.touchPreviews.find(args.PointerId());
    if (found == box.touchPreviews.end()) return;
    auto& preview = found->second;
    const auto points = args.NewInkPoints();
    if (!preview.admitted) {
        // The Runtime may still claim a pinch. Buffer a bounded prefix so
        // the eventual blue stroke can start where the finger landed.
        constexpr std::size_t kPendingPoints = 64;
        for (const auto& point : points) {
            if (preview.buffered.size() == kPendingPoints) preview.buffered.back() = point;
            else preview.buffered.push_back(point);
        }
        points.Clear();
        return;
    }
    for (std::uint32_t i = 0; i < preview.buffered.size(); ++i)
        points.InsertAt(i, preview.buffered[i]);
    preview.buffered.clear();
}

// Windows 11 retains kernel handles for the independent input thread of
// each retired presenter. Keep its apartment and device together across
// sequential windows, with no HWND, event subscription or session state.
struct InkBackend {
    ComPtr<IInkDesktopHost> host;
    winrt::handle inkThread;
    winrt::com_ptr<IInkPresenterDesktop> desktop;
    Ink::InkPresenter ink{nullptr};
    Ink::InkSynchronizer boardSynchronizer{nullptr};
    InkCore::CoreInkIndependentInputSource raw{nullptr};
    InkCore::CoreWetStrokeUpdateSource wet{nullptr};
    ComPtr<IDCompositionDesktopDevice> composition;
    ComPtr<IDCompositionVisual3> opacityVisual;
    ComPtr<IDCompositionVisual2> visual;
    std::unique_ptr<WindowsInkSurface> surface;

    template <typename Action>
    bool run(Action&& action, bool wait = true) noexcept {
        try {
            const auto work = Make<WorkItem>(std::forward<Action>(action), wait);
            if (!work || FAILED(host->QueueWorkItem(work.Get()))) return false;
            if (!wait) return true;
            waitForSignal(work->done);
            const auto hr = work->result.load();
            if (FAILED(hr)) std::fprintf(stderr, "[axiom-ink] Ink thread operation failed hr=0x%08lx\n", static_cast<unsigned long>(hr));
            return SUCCEEDED(hr);
        } catch (...) {
            return false;
        }
    }

    void shutdown() noexcept {
        if (!host) return;
        (void)run([this] {
            wet = nullptr;
            raw = nullptr;
            boardSynchronizer = nullptr;
            ink = nullptr;
            desktop = nullptr;
            if (opacityVisual) (void)opacityVisual->RemoveAllVisuals();
            surface.reset();
            visual.Reset();
            opacityVisual.Reset();
            // Submit the visual detach before releasing the drawing device.
            // Otherwise Intel D3D11 can retain the entire backing surface.
            if (composition && SUCCEEDED(composition->Commit()))
                (void)composition->WaitForCommitCompletion();
            composition.Reset();
        });
        host.Reset();
        // The final work item can signal before returning from Invoke.
        if (inkThread) waitForSignal(inkThread.get());
    }
};

// The creating UI thread owns both slots. Active boards always take
// exclusive ownership. Never wait for COM from a DLL or TLS destructor.
struct InkScope {
    std::uint64_t token;
    unsigned active = 0;
    bool ownsCom = false;
    InkBackend board, annotation;
    InkBackend& slot(AnnotationInkPreview preview) {
        return preview == AnnotationInkPreview::kLiveBoard ? board : annotation;
    }
};
thread_local InkScope* scope = nullptr;
} // namespace

bool beginWindowsInkScope(std::uint64_t token) {
    if (scope) return false;
    auto pending = std::make_unique<InkScope>();
    pending->token = token;
    const auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) winrt::throw_hresult(hr);
    pending->ownsCom = SUCCEEDED(hr);
    scope = pending.release();
    return true;
}

bool endWindowsInkScope(std::uint64_t token, bool& busy) noexcept {
    if (!scope || !token || scope->token != token) return false;
    if (scope->active) {
        busy = true;
        return false;
    }
    scope->token = 0;
    scope->board.shutdown();
    scope->annotation.shutdown();
    if (scope->ownsCom) CoUninitialize();
    delete std::exchange(scope, nullptr);
    return true;
}

class AnnotationInkPresenter::Impl : public InkBackend {
public:
    Impl(HWND window, AnnotationInkPreview preview) : box(std::make_shared<Mailbox>(window)), preview(preview) {}

    // Post to InkDesktopHost. Its work can overlap independent input.
    static void CALLBACK timerFired(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept {
        auto* self = static_cast<Impl*>(context);
        (void)self->run([self] { self->serveDeadlines(); }, false);
    }

    static void CALLBACK previewDue(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) noexcept {
        auto* self = static_cast<Impl*>(context);
        if (!self->run([self] { self->flushPreview(); }, false)) {
            self->previewFailed = true;
            std::lock_guard lock(self->box->mutex);
            self->box->frames.clear();
            if (self->box->window) PostMessageW(self->box->window, kAnnotationInkReady, 0, 0);
        }
    }

    // InkDesktopHost serializes this with resize, tip expiry and retirement.
    // The independent pointer thread can fill the next frame during Commit.
    void flushPreview() {
        auto batch = [&] {
            std::lock_guard lock(box->mutex);
            return box->frames.take(std::chrono::steady_clock::now());
        }();
        if (batch.empty()) return;
        for (const auto& entry : batch) {
            const auto& display = entry.update;
            if (display.phase == WindowsInkPhase::kDown) contactStarted(entry.receivedMs);
            surface->update(display, entry.admitted, inkSettings, entry.receivedMs);
            if (display.release) {
                if (preview == AnnotationInkPreview::kLiveBoard) {
                    requestBoardDry(display.release, entry.receivedMs);
                } else if (!visible || inkSettings.hideOnLift) {
                    const auto id = static_cast<std::uint32_t>(display.release);
                    if (visible && inkSettings.hideDelayMs)
                        clock.hold(id, entry.receivedMs, inkSettings.hideDelayMs);
                    else removeStrokes({id});
                }
            }
            if (display.phase == WindowsInkPhase::kUp || display.phase == WindowsInkPhase::kCancel) contactEnded();
            if (display.phase == WindowsInkPhase::kCancel) resetVisibilityIfIdle();
        }
        scheduleDeadline();
    }

    void scheduleDeadline() {
        // Do not wait for a drawing transaction while holding the input mailbox.
        const auto expiry = surface ? surface->deadline() : std::nullopt;
        std::lock_guard lock(box->mutex);
        if (!box->window) return;
        const auto delay = clock.relativeDueTime100ns(GetTickCount64(), expiry);
        if (!delay) {
            SetThreadpoolTimer(timer, nullptr, 0, 0);
            return;
        }
        LARGE_INTEGER relative{};
        relative.QuadPart = *delay;
        FILETIME due{relative.LowPart, static_cast<DWORD>(relative.HighPart)};
        SetThreadpoolTimer(timer, &due, 0, 0);
    }

    void setVisible(bool show) {
        winrt::check_hresult(opacityVisual->SetOpacity(show ? inkSettings.opacity : kWaitingForInkOpacity));
        winrt::check_hresult(composition->Commit());
        visible = show;
    }

    void contactStarted(std::uint64_t receivedMs = GetTickCount64()) {
        // One InkPresenter has one opacity visual. Overlapping contacts
        // share its reveal so a new contact never blanks an older stroke.
        if (!inkSettings.showDelayMs || visible || clock.waitingToShow()) return;
        clock.begin(receivedMs, inkSettings.showDelayMs);
        scheduleDeadline();
    }

    void contactEnded() {
        if (!clock.waitingToShow()) return;
        {
            std::lock_guard lock(box->mutex);
            if (!box->contacts.empty()) return;
        }
        clock.cancelReveal();
        scheduleDeadline();
    }

    void resetVisibilityIfIdle() {
        if (!inkSettings.showDelayMs || !visible || boardDryActive || boardDryRequested) return;
        {
            std::lock_guard lock(box->mutex);
            if (!box->contacts.empty()) return;
        }
        if (preview == AnnotationInkPreview::kCompletedStroke && (!surface->empty() || !systemStrokes.empty())) return;
        setVisible(false);
    }

    void removeStrokes(const std::vector<std::uint32_t>& ids) {
        if (ids.empty()) return;
        surface->retireAnnotations(ids);
        if (!systemStrokes.empty()) {
            const auto container = ink.StrokeContainer();
            for (const auto& stroke : container.GetStrokes()) {
                const auto found = systemStrokes.find(stroke.Id());
                const bool remove = found != systemStrokes.end() &&
                    std::binary_search(ids.begin(), ids.end(), found->second);
                stroke.Selected(remove);
                if (remove) systemStrokes.erase(found);
            }
            container.DeleteSelected();
            winrt::check_hresult(composition->Commit());
        }
        resetVisibilityIfIdle();
    }

    void serveDeadlines() {
        if (surface) surface->expire(GetTickCount64());
        if (clock.reveal(GetTickCount64())) setVisible(true);
        const auto due = clock.takeDue(GetTickCount64());
        if (preview == AnnotationInkPreview::kLiveBoard) {
            if (!due.empty() && boardDryActive) finishBoardDry(0);
        } else {
            removeStrokes(due);
        }
        scheduleDeadline();
    }

    bool reusable = false;
    InkScope* owner = nullptr;

    ~Impl() noexcept {
        // Windows 11 can still dispatch an InputHost callback after the
        // InkDesktopHost thread exits and CoUninitialize returns. Keep the
        // already loaded system module mapped for the lifetime of this process.
        // The SDK itself remains unloadable after the owner scope exits.
        HMODULE inputHost = nullptr;
        if (host) (void)GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"InputHost.dll", &inputHost);
        {
            std::lock_guard drain(box->input);
            box->closed = true;
            std::lock_guard lock(box->mutex);
            reusable = reusable && box->contacts.empty() && box->completed.empty();
            box->window = nullptr;
            box->frames.clear();
        }
        if (box->previewWait) {
            SetThreadpoolWait(box->previewWait, nullptr, nullptr);
            WaitForThreadpoolWaitCallbacks(box->previewWait, TRUE);
            CloseThreadpoolWait(box->previewWait);
        }
        if (timer) {
            SetThreadpoolTimer(timer, nullptr, 0, 0);
            WaitForThreadpoolTimerCallbacks(timer, TRUE);
            CloseThreadpoolTimer(timer);
        }
        if (displayWait) {
            WaitForThreadpoolWorkCallbacks(displayWait, TRUE);
            CloseThreadpoolWork(displayWait);
        }
        if (host) {
            const bool detached = run([this] {
                rawPress.revoke();
                rawMove.revoke();
                rawUp.revoke();
                rawLost.revoke();
                wetStart.revoke();
                wetMove.revoke();
                wetStop.revoke();
                wetDone.revoke();
                wetCancel.revoke();
                started.revoke();
                cancelled.revoke();
                collected.revoke();
                if (boardDryActive && !surfaceDry) {
                    try { boardSynchronizer.EndDry(); } catch (...) { reusable = false; }
                }
                if (ink) {
                    try {
                        ink.IsInputEnabled(false);
                        if (reusable) {
                            // A custom-drying board has no system stroke container.
                            if (const auto strokes = ink.StrokeContainer()) strokes.Clear();
                            ink.InputProcessingConfiguration().Mode(Ink::InkInputProcessingMode::Inking);
                        }
                    } catch (...) { reusable = false; }
                }
                if (desktop) {
                    if (preview == AnnotationInkPreview::kLiveBoard &&
                        FAILED(desktop->SetCommitRequestHandler(nullptr))) reusable = false;
                    if (FAILED(desktop->SetRootVisual(nullptr, nullptr))) reusable = false;
                }
                if (target && FAILED(target->SetRoot(nullptr))) reusable = false;
                target.Reset();
                if (composition && FAILED(composition->Commit())) reusable = false;
                if (previewFailed) reusable = false;
                if (surface && reusable) {
                    surface->cancel();
                    if (surface->failed()) reusable = false;
                }
            });
            if (owner && detached && reusable && !owner->slot(preview).host)
                owner->slot(preview) = std::move(static_cast<InkBackend&>(*this));
            else
                shutdown();
        }
        if (owner) --owner->active;
        if (ownsCom) CoUninitialize();
    }

    bool initialize(WindowsInkDevices inputDevices) {
        // A normal threadpool deadline can round a 16.7 ms frame out to
        // two system ticks. Use a per-presenter timer, without changing
        // system timer resolution or polling between contacts.
        box->previewTimer.attach(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                       TIMER_MODIFY_STATE | SYNCHRONIZE));
        if (!box->previewTimer) box->previewTimer.attach(CreateWaitableTimerW(nullptr, FALSE, nullptr));
        if (!box->previewTimer) return false;
        box->previewWait = CreateThreadpoolWait(previewDue, this, nullptr);
        if (!box->previewWait) return false;
        DWM_TIMING_INFO timing{};
        timing.cbSize = sizeof(timing);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &timing)) && timing.rateRefresh.uiNumerator &&
            timing.rateRefresh.uiDenominator) {
            const auto us = 1000000LL * timing.rateRefresh.uiDenominator / timing.rateRefresh.uiNumerator;
            box->frames.interval = std::chrono::microseconds(std::clamp(us, 4000LL, 16667LL));
        }
        timer = CreateThreadpoolTimer(timerFired, this, nullptr);
        if (!timer) return false;
        displayWait = CreateThreadpoolWork(waitForCompositor, box.get(), nullptr);
        if (!displayWait) return false;
        const auto comStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ownsCom = SUCCEEDED(comStatus);
        if (!ownsCom && comStatus != RPC_E_CHANGED_MODE) return false;
        if (scope && scope->token) {
            owner = scope;
            ++owner->active;
            static_cast<InkBackend&>(*this) = std::move(owner->slot(preview));
        }
        if (!host && FAILED(CoCreateInstance(__uuidof(InkDesktopHost), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&host)))) return false;
        return run([this, inputDevices] {
            if (!inkThread) inkThread.attach(OpenThread(SYNCHRONIZE, FALSE, GetCurrentThreadId()));
            if (!inkThread) winrt::throw_last_error();
            const bool board = preview == AnnotationInkPreview::kLiveBoard;
            if (!composition) {
                winrt::check_hresult(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&composition)));
                // Apply brush opacity to live strokes and strokes awaiting the canonical frame.
                ComPtr<IDCompositionVisual2> root;
                winrt::check_hresult(composition->CreateVisual(&root));
                winrt::check_hresult(root.As(&opacityVisual));
                winrt::check_hresult(composition->CreateVisual(&visual));
                winrt::check_hresult(root->AddVisual(visual.Get(), TRUE, nullptr));
                surface = std::make_unique<WindowsInkSurface>(composition.Get(), root.Get());
            }
            winrt::check_hresult(composition->CreateTargetForHwnd(box->window, TRUE, &target));
            winrt::check_hresult(target->SetRoot(opacityVisual.Get()));
            winrt::check_hresult(composition->Commit());
            if (!ink) {
                winrt::check_hresult(host->CreateInkPresenter(winrt::guid_of<Ink::InkPresenter>(), winrt::put_abi(ink)));
                desktop = ink.as<IInkPresenterDesktop>();
            }
            winrt::check_hresult(desktop->SetRootVisual(visual.Get(), board ? composition.Get() : nullptr));
            ink.IsInputEnabled(false);
            auto devices = CoreInputDeviceTypes::Pen | CoreInputDeviceTypes::Mouse;
            if (inputDevices == WindowsInkDevices::kPenTouchAndMouse) devices |= CoreInputDeviceTypes::Touch;
            ink.InputDeviceTypes(devices);
            // A single independent input source drives both host profiles.
            // Markers still use the system's rotated rectangular tip.
            const auto callback = [this, board](WindowsInkPhase phase) {
                return [this, box = box, board, phase](const auto&, const PointerEventArgs& args) {
                    std::lock_guard drain(box->input);
                    if (box->closed) return;
                    const bool useSurface = independent.load();
                    if (!board && !useSurface) return;
                    const auto accepted = publishInput(*box, args, phase, board, useSurface);
                    if (!accepted || useSurface) return;
                    if (accepted == WindowsInkPhase::kDown) contactStarted();
                    if (accepted == WindowsInkPhase::kUp || accepted == WindowsInkPhase::kCancel) contactEnded();
                    if (accepted == WindowsInkPhase::kCancel) resetVisibilityIfIdle();
                };
            };
            if (!raw) raw = InkCore::CoreInkIndependentInputSource::Create(ink);
            rawPress = raw.PointerPressing(winrt::auto_revoke, callback(WindowsInkPhase::kDown));
            rawMove = raw.PointerMoving(winrt::auto_revoke, callback(WindowsInkPhase::kMove));
            rawUp = raw.PointerReleasing(winrt::auto_revoke, callback(WindowsInkPhase::kUp));
            rawLost = raw.PointerLost(winrt::auto_revoke, callback(WindowsInkPhase::kCancel));
            if (board) {
                const auto commit = Make<InkCommitHandler>(composition);
                if (!commit) winrt::throw_hresult(E_OUTOFMEMORY);
                winrt::check_hresult(desktop->SetCommitRequestHandler(commit.Get()));
                if (!boardSynchronizer) {
                    boardSynchronizer = ink.ActivateCustomDrying();
                    ink.SetPredefinedConfiguration(Ink::InkPresenterPredefinedConfiguration::SimpleMultiplePointer);
                    wet = InkCore::CoreWetStrokeUpdateSource::Create(ink);
                }
                const auto filter = [box = box](const auto&, const auto& args) { filterTouchPreview(*box, args); };
                wetStart = wet.WetStrokeStarting(winrt::auto_revoke, filter);
                wetMove = wet.WetStrokeContinuing(winrt::auto_revoke, filter);
                wetStop = wet.WetStrokeStopping(winrt::auto_revoke, filter);
                const auto forget = [box = box](const auto&, const auto& args) {
                    std::lock_guard lock(box->mutex);
                    box->touchPreviews.erase(args.PointerId());
                };
                wetDone = wet.WetStrokeCompleted(winrt::auto_revoke, forget);
                wetCancel = wet.WetStrokeCanceled(winrt::auto_revoke, forget);
                collected = ink.StrokesCollected(winrt::auto_revoke, [this](const auto&, const auto&) {
                    if (!independent) requestBoardDry();
                });
                return;
            }
            const auto input = ink.StrokeInput();
            started = input.StrokeStarted(winrt::auto_revoke, [this](const auto&, const auto& args) {
                if (independent) return;
                const auto point = args.CurrentPoint();
                const bool pen = point.PointerDevice().PointerDeviceType() == PointerDeviceType::Pen;
                {
                    std::lock_guard lock(box->mutex);
                    if (!box->window) return;
                    box->contacts[point.PointerId()].push_back(pen);
                }
                contactStarted();
            });
            cancelled = input.StrokeCanceled(winrt::auto_revoke, [this](const auto&, const auto& args) {
                if (independent) return;
                {
                    std::lock_guard lock(box->mutex);
                    endContact(*box, args.CurrentPoint().PointerId());
                }
                contactEnded();
                resetVisibilityIfIdle();
            });
            collected = ink.StrokesCollected(winrt::auto_revoke, [this](const auto&, const auto& args) {
                if (independent) return;
                const auto releasedAt = GetTickCount64();
                const auto strokes = args.Strokes();
                std::vector<std::pair<std::uint32_t, AnnotationInkStroke>> completed;
                completed.reserve(strokes.Size());
                for (const auto& stroke : strokes) {
                    AnnotationInkStroke copy{stroke.Id(), false, {}};
                    const auto points = stroke.GetInkPoints();
                    copy.points.reserve(points.Size());
                    for (const auto& point : points) {
                        const auto position = point.Position();
                        copy.points.push_back({position.X, position.Y, point.Pressure(), point.TiltX(),
                                               point.TiltY(), point.Timestamp()});
                    }
                    completed.emplace_back(stroke.PointerId(), std::move(copy));
                }
                if (completed.empty()) return;
                std::vector<std::uint32_t> remove;
                {
                    std::lock_guard lock(box->mutex);
                    if (!box->window) return;
                    for (auto& [id, copy] : completed) {
                        // Both renderers share the annotation handoff namespace,
                        // including strokes retained across a brush change.
                        systemStrokes[copy.id] = ++box->nextAnnotation;
                        copy.id = box->nextAnnotation;
                        if (const auto found = box->contacts.find(id); found != box->contacts.end())
                            copy.pen = found->second.front();
                        if (!visible || (inkSettings.hideOnLift && !inkSettings.hideDelayMs))
                            remove.push_back(copy.id);
                        else if (inkSettings.hideOnLift)
                            clock.hold(copy.id, releasedAt, inkSettings.hideDelayMs);
                        box->completed.push_back(std::move(copy));
                        endContact(*box, id);
                    }
                    PostMessageW(box->window, kAnnotationInkReady, 0, 0);
                }
                // Keep all original stroke points, even for a tap that ended
                // before the preview became visible.
                contactEnded();
                if (inkSettings.hideOnLift && inkSettings.hideDelayMs) scheduleDeadline();
                std::sort(remove.begin(), remove.end());
                removeStrokes(remove);
            });
            winrt::check_hresult(composition->Commit());
        });
    }

    void requestBoardDry(std::uint64_t release = 0, std::uint64_t receivedMs = GetTickCount64()) {
        requestedRelease = release;
        boardReleasedAt = receivedMs;
        boardDryRequested = true;
        if (!boardDryActive) beginBoardDry();
    }

    void beginBoardDry() {
        boardDryRequested = false;
        boardDryActive = true;
        surfaceDry = requestedRelease != 0;
        try {
            if (surfaceDry) surfaceRelease = requestedRelease;
            else (void)boardSynchronizer.BeginDry();
        } catch (...) {
            boardDryActive = false;
            throw;
        }
        if (inkSettings.hideOnLift || !visible) {
            if (visible && inkSettings.hideDelayMs) {
                clock.hold(0, boardReleasedAt, inkSettings.hideDelayMs);
                scheduleDeadline();
            } else {
                finishBoardDry(0);
            }
            return;
        }
        std::lock_guard lock(box->mutex);
        if (!box->window) return;
        // An Up already in the input mailbox may still be waiting for a
        // preview frame. Only fence releases processed by this host.
        box->drying = {++nextDryBatch, surfaceDry ? surfaceRelease : box->lastRelease};
        PostMessageW(box->window, kAnnotationInkReady, 0, 0);
    }

    void finishBoardDry(std::uint64_t batch) {
        try {
            if (surfaceDry) surface->retire(surfaceRelease);
            else boardSynchronizer.EndDry();
        } catch (...) {
            std::lock_guard lock(box->mutex);
            box->finishQueued = false;
            throw;
        }
        boardDryActive = false;
        {
            std::lock_guard lock(box->mutex);
            if (box->drying.id == batch) box->drying = {};
            box->finishQueued = false;
        }
        // The independent surface commits its own retirement transaction.
        const auto committed = surfaceDry ? S_OK : composition->Commit();
        if (boardDryRequested) beginBoardDry();
        resetVisibilityIfIdle();
        winrt::check_hresult(committed);
    }

    bool ownsCom = false;
    std::shared_ptr<Mailbox> box;
    PTP_WORK displayWait = nullptr;
    PTP_TIMER timer = nullptr;
    const AnnotationInkPreview preview;
    AnnotationInkSettings settings;
    // Only the Ink thread reads or changes these values and interfaces.
    AnnotationInkSettings inkSettings;
    WindowsInkClock clock;
    bool visible = false;
    std::uint64_t boardReleasedAt = 0;
    ComPtr<IDCompositionTarget> target;
    std::map<std::uint32_t, std::uint32_t> systemStrokes;
    std::atomic<bool> independent{false}, previewFailed{false};
    bool surfaceDry = false;
    std::uint64_t requestedRelease = 0;
    std::uint64_t surfaceRelease = 0;
    std::uint64_t nextDryBatch = 0;
    bool boardDryActive = false;
    bool boardDryRequested = false;
    InkCore::CoreInkIndependentInputSource::PointerPressing_revoker rawPress;
    InkCore::CoreInkIndependentInputSource::PointerMoving_revoker rawMove;
    InkCore::CoreInkIndependentInputSource::PointerReleasing_revoker rawUp;
    InkCore::CoreInkIndependentInputSource::PointerLost_revoker rawLost;
    InkCore::CoreWetStrokeUpdateSource::WetStrokeStarting_revoker wetStart;
    InkCore::CoreWetStrokeUpdateSource::WetStrokeContinuing_revoker wetMove;
    InkCore::CoreWetStrokeUpdateSource::WetStrokeStopping_revoker wetStop;
    InkCore::CoreWetStrokeUpdateSource::WetStrokeCompleted_revoker wetDone;
    InkCore::CoreWetStrokeUpdateSource::WetStrokeCanceled_revoker wetCancel;
    Ink::InkStrokeInput::StrokeStarted_revoker started;
    Ink::InkStrokeInput::StrokeCanceled_revoker cancelled;
    Ink::InkPresenter::StrokesCollected_revoker collected;
};

AnnotationInkPresenter::AnnotationInkPresenter(HWND window, AnnotationInkPreview preview)
    : impl_(std::make_unique<Impl>(window, preview)) {}
AnnotationInkPresenter::~AnnotationInkPresenter() = default;

std::unique_ptr<AnnotationInkPresenter> AnnotationInkPresenter::create(
        HWND window, const AnnotationInkSettings& settings, AnnotationInkPreview preview, WindowsInkDevices devices) noexcept {
    try {
        auto presenter = std::unique_ptr<AnnotationInkPresenter>(new AnnotationInkPresenter(window, preview));
        if (presenter->impl_->initialize(devices) && presenter->configure(settings)) {
            presenter->impl_->reusable = presenter->impl_->owner != nullptr;
            return presenter;
        }
    } catch (...) {
    }
    return nullptr;
}

bool AnnotationInkPresenter::enabled() const noexcept { return impl_->settings.enabled; }
bool AnnotationInkPresenter::surfaceFailed() const noexcept {
    return impl_->previewFailed || impl_->surface->failed();
}

bool AnnotationInkPresenter::pauseIfIdle(bool requireDry) noexcept {
    if (!enabled() && !requireDry) return true;
    bool paused = false;
    if (!impl_->run([state = impl_.get(), &paused, requireDry] {
        state->flushPreview();
        {
            std::lock_guard lock(state->box->mutex);
            if (!state->box->contacts.empty()) return;
            if (requireDry && (!state->box->live.empty() || !state->box->completed.empty() ||
                state->boardDryActive || state->boardDryRequested || state->clock.next())) return;
        }
        state->ink.IsInputEnabled(false);
        paused = true;
    }) || !paused) return false;
    impl_->settings.enabled = false;
    return true;
}

bool AnnotationInkPresenter::configure(const AnnotationInkSettings& settings) noexcept {
    if (surfaceFailed()) return false;
    if (settings == impl_->settings) return true;
    if (!impl_->run([state = impl_.get(), settings] {
        state->flushPreview();
        if (settings.width && settings.height &&
            (settings.width != state->inkSettings.width || settings.height != state->inkSettings.height))
            winrt::check_hresult(state->desktop->SetSize(static_cast<float>(settings.width),
                                                         static_cast<float>(settings.height)));
        // Either renderer feeds the same input mailbox. Markers always use
        // the system presenter for their rotated, rectangular tips.
        const bool independent = !settings.rectangularTip && !settings.systemRoundInk;
        if (independent != state->independent) {
            state->ink.InputProcessingConfiguration().Mode(
                independent ? Ink::InkInputProcessingMode::None : Ink::InkInputProcessingMode::Inking);
            state->independent = independent;
        }
        if (independent && settings.enabled) state->surface->resize(settings);
        if (settings.enabled) {
            state->visible = !settings.showDelayMs;
            winrt::check_hresult(state->opacityVisual->SetOpacity(state->visible ? settings.opacity : kWaitingForInkOpacity));
        }
        // Refresh the system tip on renderer switches as well as brush and zoom changes.
        if (settings.enabled && !independent) {
            auto style = state->ink.CopyDefaultDrawingAttributes();
            style.Color(winrt::Windows::UI::Color{255, settings.r, settings.g, settings.b});
            style.DrawAsHighlighter(false);
            style.Size({settings.tipWidth, settings.tipHeight});
            style.PenTip(settings.rectangularTip ? Ink::PenTipShape::Rectangle : Ink::PenTipShape::Circle);
            const auto cos = std::cos(settings.angle), sin = std::sin(settings.angle);
            style.PenTipTransform({cos, sin, -sin, cos, 0, 0});
            style.IgnorePressure(!settings.pressure);
            style.IgnoreTilt(true);
            state->ink.UpdateDefaultDrawingAttributes(style);
        }
        state->inkSettings = settings;
        if (state->ink.IsInputEnabled() != settings.enabled)
            state->ink.IsInputEnabled(settings.enabled);
        winrt::check_hresult(state->composition->Commit());
    })) return false;
    impl_->settings = settings;
    return true;
}

std::size_t AnnotationInkPresenter::outstanding() const noexcept {
    std::lock_guard lock(impl_->box->mutex);
    return impl_->box->contacts.size() + impl_->box->completed.size();
}

std::deque<AnnotationInkStroke> AnnotationInkPresenter::takeCompleted() {
    std::deque<AnnotationInkStroke> completed;
    std::lock_guard lock(impl_->box->mutex);
    completed.swap(impl_->box->completed);
    return completed;
}

WindowsInkLiveBatch AnnotationInkPresenter::takeLive() {
    WindowsInkLiveBatch batch;
    std::lock_guard lock(impl_->box->mutex);
    batch.updates.swap(impl_->box->live);
    batch.drying = impl_->box->drying;
    return batch;
}

void AnnotationInkPresenter::allowTouchPreview(std::uint32_t pointer, std::uint64_t generation) noexcept {
    std::lock_guard lock(impl_->box->mutex);
    const auto found = impl_->box->touchPreviews.find(pointer);
    if (found == impl_->box->touchPreviews.end() || found->second.generation != generation ||
        found->second.admitted) return;
    found->second.admitted = true;
    if (impl_->independent && impl_->box->window) {
        // Reveal the stored prefix immediately, even if the finger stops.
        // This notification never enters the measured input stream.
        impl_->box->enqueuePreview({pointer, WindowsInkPhase::kMove, WindowsInkContactKind::kTouch, {}, generation},
                                   true, true);
    }
}

bool AnnotationInkPresenter::cancelLive() noexcept {
    if (!impl_->run([state = impl_.get()] {
        {
            // The capture being cancelled must not publish a synthetic Up.
            std::lock_guard lock(state->box->mutex);
            state->box->contacts.clear();
            state->box->frames.clear();
        }
        state->ink.IsInputEnabled(false);
        state->clock.cancelReveal();
        if (state->surface) state->surface->cancel();
        state->resetVisibilityIfIdle();
        std::lock_guard lock(state->box->mutex);
        state->box->touchPreviews.clear();
    })) return false;
    impl_->settings.enabled = false;
    return true;
}

std::uint64_t AnnotationInkPresenter::displayedThrough(std::uint64_t submittedGeneration) noexcept {
    auto& box = *impl_->box;
    std::lock_guard lock(box.mutex);
    if (submittedGeneration > box.displayedGeneration && !box.waitingForDisplay) {
        box.waitingForDisplay = submittedGeneration;
        SubmitThreadpoolWork(impl_->displayWait);
    }
    return box.displayedGeneration;
}

bool AnnotationInkPresenter::finishBoardDry(std::uint64_t batch) noexcept {
    auto& box = *impl_->box;
    {
        std::lock_guard lock(box.mutex);
        if (box.drying.id != batch || box.finishQueued) return true;
        box.finishQueued = true;
    }
    if (impl_->run([state = impl_.get(), batch] { state->finishBoardDry(batch); }, false)) return true;
    std::lock_guard lock(box.mutex);
    box.finishQueued = false;
    return false;
}

void AnnotationInkPresenter::retire(std::vector<std::uint32_t> ids) noexcept {
    if (ids.empty()) return;
    std::sort(ids.begin(), ids.end());
    (void)impl_->run([state = impl_.get(), ids = std::move(ids)] {
        // The owner can submit and acknowledge an annotation before its
        // queued Up reaches the overlay. Never paint it after retirement.
        state->flushPreview();
        for (const auto id : ids) state->clock.forget(id);
        state->removeStrokes(ids);
    }, false);
}

} // namespace canvas::sdk
