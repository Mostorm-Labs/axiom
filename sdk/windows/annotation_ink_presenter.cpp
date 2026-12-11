#include "annotation_ink_presenter.hpp"

#include <dcomp.h>
#include <inkpresenterdesktop.h>
#include <wrl.h>
#include <winrt/Windows.Devices.Input.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Input.Inking.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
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

struct Mailbox {
    explicit Mailbox(HWND window) : window(window) {}

    std::mutex mutex;
    HWND window;
    std::map<std::uint32_t, std::deque<bool>> contacts;
    std::deque<AnnotationInkStroke> completed;
    std::deque<WindowsInkUpdate> live;
};

void endContact(Mailbox& box, std::uint32_t id) {
    const auto found = box.contacts.find(id);
    if (found == box.contacts.end()) return;
    found->second.pop_front();
    if (found->second.empty()) box.contacts.erase(found);
}

AnnotationInkPoint copyPoint(const PointerPoint& point) {
    const auto position = point.Position();
    const auto properties = point.Properties();
    return {position.X, position.Y, properties.Pressure(), properties.XTilt(),
            properties.YTilt(), point.Timestamp()};
}

void publishLive(Mailbox& box, const PointerEventArgs& args, WindowsInkPhase phase) {
    const auto current = args.CurrentPoint();
    const auto id = current.PointerId();
    WindowsInkUpdate update{id, phase, current.PointerDevice().PointerDeviceType() == PointerDeviceType::Pen, {}};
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
    if (!box.window) return;
    if (phase == WindowsInkPhase::kDown) {
        if (box.contacts.contains(id)) return;
        box.contacts[id].push_back(update.pen);
    } else if (!box.contacts.contains(id)) {
        return;
    }
    if (phase == WindowsInkPhase::kUp || phase == WindowsInkPhase::kCancel) endContact(box, id);
    const bool wake = box.live.empty();
    box.live.push_back(std::move(update));
    if (wake) PostMessageW(box.window, kAnnotationInkReady, 0, 0);
}

} // namespace

class AnnotationInkPresenter::Impl {
public:
    Impl(HWND window, AnnotationInkPreview preview) : box(std::make_shared<Mailbox>(window)), preview(preview) {}

    bool clearsOnRelease() const noexcept { return preview != AnnotationInkPreview::kBrushUntilPresented; }

    ~Impl() noexcept {
        {
            std::lock_guard lock(box->mutex);
            box->window = nullptr;
        }
        if (host) {
            (void)run([this] {
                started.revoke();
                continued.revoke();
                ended.revoke();
                cancelled.revoke();
                collected.revoke();
                if (ink) {
                    try { ink.IsInputEnabled(false); } catch (...) {}
                }
                if (desktop) {
                    if (preview == AnnotationInkPreview::kBoardBlue) (void)desktop->SetCommitRequestHandler(nullptr);
                    (void)desktop->SetRootVisual(nullptr, nullptr);
                }
                if (target) (void)target->SetRoot(nullptr);
                if (composition) (void)composition->Commit();
                ink = nullptr;
                desktop = nullptr;
                opacityVisual.Reset();
                target.Reset();
                composition.Reset();
            });
            host.Reset();
            // The final work item can signal before the Windows thread has
            // returned from Invoke. Keep COM alive until that thread exits.
            if (inkThread) waitForSignal(inkThread.get());
        }
        if (ownsCom) CoUninitialize();
    }

    template <typename Action>
    bool run(Action&& action, bool wait = true) noexcept {
        try {
            const auto work = Make<WorkItem>(std::forward<Action>(action), wait);
            if (!work || FAILED(host->QueueWorkItem(work.Get()))) return false;
            if (!wait) return true;
            waitForSignal(work->done);
            return SUCCEEDED(work->result.load());
        } catch (...) {
            return false;
        }
    }

    bool initialize(WindowsInkDevices inputDevices) {
        const auto comStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ownsCom = SUCCEEDED(comStatus);
        if (!ownsCom && comStatus != RPC_E_CHANGED_MODE) return false;
        if (FAILED(CoCreateInstance(__uuidof(InkDesktopHost), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&host)))) return false;
        return run([this, inputDevices] {
            inkThread.attach(OpenThread(SYNCHRONIZE, FALSE, GetCurrentThreadId()));
            if (!inkThread) winrt::throw_last_error();
            winrt::check_hresult(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&composition)));
            winrt::check_hresult(composition->CreateTargetForHwnd(box->window, TRUE, &target));
            ComPtr<IDCompositionVisual2> visual;
            winrt::check_hresult(composition->CreateVisual(&visual));
            // Apply the brush opacity to both live strokes and strokes awaiting
            // the canonical frame, since Windows Ink colors ignore alpha.
            ComPtr<IDCompositionVisual2> root;
            winrt::check_hresult(composition->CreateVisual(&root));
            winrt::check_hresult(root.As(&opacityVisual));
            winrt::check_hresult(root->AddVisual(visual.Get(), TRUE, nullptr));
            winrt::check_hresult(target->SetRoot(root.Get()));
            winrt::check_hresult(composition->Commit());
            winrt::check_hresult(host->CreateInkPresenter(winrt::guid_of<Ink::InkPresenter>(), winrt::put_abi(ink)));
            desktop = ink.as<IInkPresenterDesktop>();
            const bool board = preview == AnnotationInkPreview::kBoardBlue;
            winrt::check_hresult(desktop->SetRootVisual(visual.Get(), board ? composition.Get() : nullptr));
            ink.IsInputEnabled(false);
            auto devices = CoreInputDeviceTypes::Pen | CoreInputDeviceTypes::Mouse;
            if (inputDevices == WindowsInkDevices::kPenTouchAndMouse) devices |= CoreInputDeviceTypes::Touch;
            ink.InputDeviceTypes(devices);
            const auto input = ink.StrokeInput();
            if (board) {
                const auto commit = Make<InkCommitHandler>(composition);
                if (!commit) winrt::throw_hresult(E_OUTOFMEMORY);
                winrt::check_hresult(desktop->SetCommitRequestHandler(commit.Get()));
                const auto synchronizer = ink.ActivateCustomDrying();
                ink.SetPredefinedConfiguration(Ink::InkPresenterPredefinedConfiguration::SimpleMultiplePointer);
                started = input.StrokeStarted(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                    publishLive(*box, args, WindowsInkPhase::kDown);
                });
                continued = input.StrokeContinued(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                    publishLive(*box, args, WindowsInkPhase::kMove);
                });
                ended = input.StrokeEnded(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                    publishLive(*box, args, WindowsInkPhase::kUp);
                });
                cancelled = input.StrokeCanceled(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                    publishLive(*box, args, WindowsInkPhase::kCancel);
                });
                collected = ink.StrokesCollected(winrt::auto_revoke, [synchronizer, device = composition](
                                                    const auto&, const auto&) {
                    // Let Windows retire only the finished wet ink. Axiom already
                    // received the Down, Move and Up on its ordinary input path.
                    (void)synchronizer.BeginDry();
                    synchronizer.EndDry();
                    (void)device->Commit();
                });
                return;
            }
            started = input.StrokeStarted(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                const auto point = args.CurrentPoint();
                const bool pen = point.PointerDevice().PointerDeviceType() == PointerDeviceType::Pen;
                std::lock_guard lock(box->mutex);
                if (box->window) box->contacts[point.PointerId()].push_back(pen);
            });
            cancelled = input.StrokeCanceled(winrt::auto_revoke, [box = box](const auto&, const auto& args) {
                const auto id = args.CurrentPoint().PointerId();
                std::lock_guard lock(box->mutex);
                endContact(*box, id);
            });
            collected = ink.StrokesCollected(winrt::auto_revoke, [box = box, clear = clearsOnRelease(), device = composition](
                                                    const auto& presenter, const auto& args) {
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
                if (clear) {
                    // The contact visual ends on release. The copied points
                    // are ready for Axiom even if native presentation fails.
                    try {
                        presenter.StrokeContainer().Clear();
                        (void)device->Commit();
                    } catch (const winrt::hresult_error&) {
                    }
                }
                std::lock_guard lock(box->mutex);
                if (!box->window) return;
                for (auto& [id, copy] : completed) {
                    if (const auto found = box->contacts.find(id); found != box->contacts.end())
                        copy.pen = found->second.front();
                    box->completed.push_back(std::move(copy));
                    endContact(*box, id);
                }
                PostMessageW(box->window, kAnnotationInkReady, 0, 0);
            });
            winrt::check_hresult(composition->Commit());
        });
    }

    bool ownsCom = false;
    ComPtr<IInkDesktopHost> host;
    winrt::handle inkThread;
    std::shared_ptr<Mailbox> box;
    const AnnotationInkPreview preview;
    AnnotationInkSettings settings;
    // InkDesktopHost owns access to these interfaces.
    ComPtr<IDCompositionDesktopDevice> composition;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual3> opacityVisual;
    winrt::com_ptr<IInkPresenterDesktop> desktop;
    Ink::InkPresenter ink{nullptr};
    Ink::InkStrokeInput::StrokeStarted_revoker started;
    Ink::InkStrokeInput::StrokeContinued_revoker continued;
    Ink::InkStrokeInput::StrokeEnded_revoker ended;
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
        if (presenter->impl_->initialize(devices) && presenter->configure(settings)) return presenter;
    } catch (...) {
    }
    return nullptr;
}

bool AnnotationInkPresenter::enabled() const noexcept { return impl_->settings.enabled; }

bool AnnotationInkPresenter::retainsUntilPresented() const noexcept { return !impl_->clearsOnRelease(); }

bool AnnotationInkPresenter::pauseIfIdle() noexcept {
    if (!enabled()) return true;
    bool paused = false;
    if (!impl_->run([state = impl_.get(), &paused] {
        {
            std::lock_guard lock(state->box->mutex);
            if (!state->box->contacts.empty()) return;
        }
        state->ink.IsInputEnabled(false);
        paused = true;
    }) || !paused) return false;
    impl_->settings.enabled = false;
    return true;
}

bool AnnotationInkPresenter::configure(const AnnotationInkSettings& settings) noexcept {
    if (settings == impl_->settings) return true;
    if (!impl_->run([state = impl_.get(), settings] {
        if (settings.width && settings.height)
            winrt::check_hresult(state->desktop->SetSize(static_cast<float>(settings.width),
                                                         static_cast<float>(settings.height)));
        if (settings.enabled) {
            auto style = state->ink.CopyDefaultDrawingAttributes();
            const bool board = state->preview == AnnotationInkPreview::kBoardBlue;
            const bool blue = board || state->preview == AnnotationInkPreview::kBlueUntilRelease;
            const winrt::Windows::UI::Color color = blue
                ? winrt::Windows::UI::Color{255, 0, 110, 255}
                : winrt::Windows::UI::Color{255, settings.r, settings.g, settings.b};
            style.Color(color);
            const auto opacity = board ? 0.5F : (blue ? 0.65F : settings.opacity);
            winrt::check_hresult(state->opacityVisual->SetOpacity(opacity));
            style.DrawAsHighlighter(false);
            style.Size({settings.tipWidth, settings.tipHeight});
            style.PenTip(settings.rectangularTip ? Ink::PenTipShape::Rectangle : Ink::PenTipShape::Circle);
            const auto cos = std::cos(settings.angle), sin = std::sin(settings.angle);
            style.PenTipTransform({cos, sin, -sin, cos, 0, 0});
            style.IgnorePressure(!settings.pressure);
            style.IgnoreTilt(true);
            state->ink.UpdateDefaultDrawingAttributes(style);
        }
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

std::deque<WindowsInkUpdate> AnnotationInkPresenter::takeLive() {
    std::deque<WindowsInkUpdate> updates;
    std::lock_guard lock(impl_->box->mutex);
    updates.swap(impl_->box->live);
    return updates;
}

bool AnnotationInkPresenter::cancelLive() noexcept {
    if (!impl_->run([state = impl_.get()] {
        {
            // The capture being cancelled must not publish a synthetic Up.
            std::lock_guard lock(state->box->mutex);
            state->box->contacts.clear();
        }
        state->ink.IsInputEnabled(false);
    })) return false;
    impl_->settings.enabled = false;
    return true;
}

void AnnotationInkPresenter::retire(std::vector<std::uint32_t> ids) noexcept {
    if (ids.empty() || impl_->clearsOnRelease()) return;
    std::sort(ids.begin(), ids.end());
    (void)impl_->run([state = impl_.get(), ids = std::move(ids)] {
        const auto container = state->ink.StrokeContainer();
        for (const auto& stroke : container.GetStrokes())
            stroke.Selected(std::binary_search(ids.begin(), ids.end(), stroke.Id()));
        container.DeleteSelected();
        winrt::check_hresult(state->composition->Commit());
    }, false);
}

} // namespace canvas::sdk
