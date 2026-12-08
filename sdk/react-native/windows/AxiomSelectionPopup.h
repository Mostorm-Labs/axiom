#pragma once

#include "AxiomSelectionPopup.g.h"

#include <ComponentView.Experimental.interop.h>
#include <commctrl.h>
#include <winrt/Microsoft.ReactNative.Composition.Input.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.interop.h>
#include <winrt/Windows.System.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace MostormAxiom {
namespace RN = winrt::Microsoft::ReactNative;
namespace Content = winrt::Microsoft::UI::Content;

struct SelectionPopupLayout : winrt::implements<SelectionPopupLayout, RN::Composition::IPortalStateData> {
    SelectionPopupLayout(float width, float height, float scale) : scale_(scale) {
        constraints_.MinimumSize = {0, 0};
        constraints_.MaximumSize = {width, height};
        constraints_.LayoutDirection = RN::LayoutDirection::Undefined;
    }
    RN::LayoutConstraints LayoutConstraints() const noexcept { return constraints_; }
    float PointScaleFactor() const noexcept { return scale_; }

private:
    RN::LayoutConstraints constraints_{};
    float scale_;
};

class AxiomSelectionPopup : public winrt::implements<AxiomSelectionPopup, winrt::Windows::Foundation::IInspectable>,
                                  public BaseAxiomSelectionPopup<AxiomSelectionPopup> {
public:
    ~AxiomSelectionPopup() { close(); }

    void InitializePortal(const RN::Composition::PortalComponentView& view) {
        view_ = winrt::make_weak(view);
        view.Mounted([](const auto&, const auto& sender) {
            auto& popup = *sender.UserData().template as<AxiomSelectionPopup>();
            popup.mounted_ = true;
            popup.queueUpdate();
        });
        view.Unmounted([](const auto&, const auto& sender) {
            auto& popup = *sender.UserData().template as<AxiomSelectionPopup>();
            popup.mounted_ = false;
            popup.hide();
        });
        view.ContentRoot().KeyDown([weak = get_weak()](const auto&, const auto& args) {
            if (auto self = weak.get(); self && args.Key() == winrt::Windows::System::VirtualKey::Escape &&
                self->dismiss()) args.Handled(true);
        });
    }

    void UpdateProps(const RN::ComponentView& view, const winrt::com_ptr<AxiomSelectionPopupProps>& props,
                     const winrt::com_ptr<AxiomSelectionPopupProps>& previous) noexcept override {
        BaseAxiomSelectionPopup<AxiomSelectionPopup>::UpdateProps(view, props, previous);
        if (!props || !props->shown.value_or(false)) hide();
        queueUpdate();
    }

    void UpdateState(const RN::ComponentView&, const RN::IComponentState& state) noexcept override {
        state_ = state;
        queueUpdate();
    }

    void MountChildComponentView(const RN::ComponentView&, const RN::MountChildComponentViewArgs& args) noexcept override {
        child_ = winrt::make_weak(args.Child());
        childLayout_ = args.Child().LayoutMetricsChanged(winrt::auto_revoke,
            [weak = get_weak()](const auto&, const auto&) {
                if (auto self = weak.get()) self->queueUpdate();
            });
        queueUpdate();
    }

    void UnmountChildComponentView(const RN::ComponentView&, const RN::UnmountChildComponentViewArgs&) noexcept override {
        childLayout_.revoke();
        child_ = {};
        hide();
    }

    void HandleFocusTriggerCommand(int32_t tag) noexcept override {
        try {
            const auto view = view_.get();
            if (!view || !bridge_ || !bridge_.IsVisible() || !popup_ || GetCapture()) return;
            const auto foreground = GetForegroundWindow();
            if (foreground != owner_ && GetWindow(foreground, GW_OWNER) != owner_) return;
            if (const auto trigger = childWithTag(view.ContentRoot(), tag)) {
                // RNW skips an island focus request when the trigger is already its focused component.
                SetActiveWindow(popup_);
                winrt::Microsoft::UI::Input::InputFocusController::GetForIsland(window_.ReactNativeIsland().Island()).TrySetFocus();
                trigger.TryFocus(RN::FocusState::Keyboard);
            }
        } catch (...) {}
    }

private:
    static bool trace() noexcept {
        static const bool enabled = GetEnvironmentVariableW(L"AXIOM_RNW_TRACE_INPUT", nullptr, 0) != 0;
        return enabled;
    }

    winrt::weak_ref<RN::Composition::PortalComponentView> view_;
    winrt::weak_ref<RN::ComponentView> child_;
    RN::ComponentView::LayoutMetricsChanged_revoker childLayout_;
    RN::IComponentState state_{nullptr};
    Content::DesktopPopupSiteBridge bridge_{nullptr};
    RN::ReactNativeWindow window_{nullptr};
    HWND anchor_ = nullptr, owner_ = nullptr, popup_ = nullptr;
    UINT ownerDpi_ = 0;
    float constrainedWidth_ = 0, constrainedHeight_ = 0, scale_ = 0;
    float measuredWidth_ = 0, measuredHeight_ = 0;
    int clipWidth_ = 0, clipHeight_ = 0, clipRadius_ = 0;
    bool mounted_ = false, updateQueued_ = false;

    static RN::ComponentView childWithTag(const RN::ComponentView& view, int32_t tag) {
        if (view.Tag() == tag) return view;
        for (const auto& child : view.Children()) {
            if (auto match = childWithTag(child, tag)) return match;
        }
        return nullptr;
    }

    void queueUpdate() noexcept {
        if (updateQueued_) return;
        if (auto view = view_.get()) {
            updateQueued_ = true;
            view.ReactContext().UIDispatcher().Post([weak = get_weak()] {
                if (auto self = weak.get()) {
                    self->updateQueued_ = false;
                    try {
                        self->update();
                    } catch (const winrt::hresult_error& error) {
                        if (trace()) std::fprintf(stderr, "RNW popup error %08lx %ls\n",
                            static_cast<unsigned long>(error.code()), error.message().c_str());
                        self->hide();
                    } catch (...) {
                        self->hide();
                    }
                }
            });
        }
    }

    void update() {
        const auto view = view_.get();
        const auto& props = Props();
        if (!view || !mounted_ || !props || !state_) return;
        const auto parent = view.Parent();
        if (!parent) return;
        anchor_ = parent.as<::Microsoft::ReactNative::Composition::Experimental::IComponentViewInterop>()
            ->GetHwndForParenting();
        if (!anchor_) return;
        const auto owner = GetAncestor(anchor_, GA_ROOT);
        if (!owner) return;
        if (owner != owner_) {
            if (owner_) RemoveWindowSubclass(owner_, ownerMessage, reinterpret_cast<UINT_PTR>(this));
            if (!SetWindowSubclass(owner, ownerMessage, reinterpret_cast<UINT_PTR>(this),
                                   reinterpret_cast<DWORD_PTR>(this))) return;
            owner_ = owner;
            ownerDpi_ = 0;
        }
        const auto dpi = GetDpiForWindow(owner_);
        if (!dpi || !std::isfinite(props->maxContentWidth) || !std::isfinite(props->maxContentHeight)) return;
        const auto scale = dpi / 96.0f;
        if (ownerDpi_ != dpi && !IsIconic(owner_)) {
            if (ownerDpi_) arrangeOwner(parent, scale);
            ownerDpi_ = dpi;
        }
        if (scale != scale_ || props->maxContentWidth != constrainedWidth_ || props->maxContentHeight != constrainedHeight_) {
            scale_ = scale;
            constrainedWidth_ = props->maxContentWidth;
            constrainedHeight_ = props->maxContentHeight;
            state_.UpdateState(winrt::make<SelectionPopupLayout>(constrainedWidth_, constrainedHeight_, scale));
        }
        const auto child = child_.get();
        if (!child) return;
        const auto frame = child.LayoutMetrics().Frame;
        // RNW lays out the portal subtree separately from the surface's onLayout events.
        if (const auto emitter = EventEmitter(); props->onPopupLayout && emitter &&
            (frame.Width != measuredWidth_ || frame.Height != measuredHeight_)) {
            measuredWidth_ = frame.Width;
            measuredHeight_ = frame.Height;
            emitter->onPopupLayout({frame.Width, frame.Height});
        }
        if (!props->shown.value_or(false) || !std::isfinite(props->anchorX) || !std::isfinite(props->anchorY)) {
            hide();
            return;
        }
        if (frame.Width <= 0 || frame.Height <= 0) return;
        ensureWindow(view, parent);
        const auto pixels = [scale](float value) { return static_cast<int>(std::lround(value * scale)); };
        const int width = std::max(1, static_cast<int>(std::ceil(frame.Width * scale)));
        const int height = std::max(1, static_cast<int>(std::ceil(frame.Height * scale)));
        POINT origin{pixels(props->anchorX), pixels(props->anchorY)};
        if (!ClientToScreen(anchor_, &origin)) return;
        if (props->anchorBottom.value_or(false)) origin.y -= height;
        RECT current{};
        if (!GetWindowRect(popup_, &current) || current.left != origin.x || current.top != origin.y ||
            current.right != origin.x + width || current.bottom != origin.y + height) {
            SetWindowPos(popup_, nullptr, origin.x, origin.y, width, height,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
            if (trace()) std::fprintf(stderr, "RNW popup hwnd=%p dpi=%u x=%ld y=%ld width=%d height=%d\n",
                                     popup_, dpi, origin.x, origin.y, width, height);
        }
        window_.ReactNativeIsland().ScaleFactor(scale);
        clip(width, height, std::clamp(pixels(props->cornerRadius.value_or(0)), 0, std::min(width, height) / 2));
        if (!bridge_.IsVisible()) bridge_.Show();
    }

    void arrangeOwner(const RN::ComponentView& parent, float scale) {
        RECT client{};
        if (!GetClientRect(owner_, &client) || client.right <= 0 || client.bottom <= 0) return;
        // RNW can retain the constraints calculated before AppWindow receives the new monitor DPI.
        const auto island = parent.as<RN::Composition::ComponentView>().Root().ReactNativeIsland();
        RN::LayoutConstraints constraints{};
        constraints.MinimumSize = constraints.MaximumSize = {client.right / scale, client.bottom / scale};
        constraints.LayoutDirection = RN::LayoutDirection::Undefined;
        island.ScaleFactor(scale);
        island.Arrange(constraints, {0, 0});
    }

    void ensureWindow(const RN::Composition::PortalComponentView& view, const RN::ComponentView& parent) {
        if (popup_) return;
        const auto island = parent.as<RN::Composition::ComponentView>().Root().ReactNativeIsland().Island();
        bridge_ = Content::DesktopPopupSiteBridge::Create(island);
        window_ = RN::ReactNativeWindow::CreateFromContentSiteBridgeAndIsland(bridge_, RN::ReactNativeIsland::CreatePortal(view));
        window_.ResizePolicy(RN::ContentSizePolicy::None);
        auto presenter = winrt::Microsoft::UI::Windowing::OverlappedPresenter::Create();
        presenter.SetBorderAndTitleBar(false, false);
        presenter.IsResizable(false);
        presenter.IsMaximizable(false);
        presenter.IsMinimizable(false);
        auto app = window_.AppWindow();
        app.SetPresenter(presenter);
        app.IsShownInSwitchers(false);
        app.Title(winrt::to_hstring(Props()->windowTitle));
        popup_ = winrt::Microsoft::UI::GetWindowFromWindowId(bridge_.WindowId());
        SetWindowLongPtrW(popup_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner_));
        SetWindowLongPtrW(popup_, GWL_EXSTYLE, GetWindowLongPtrW(popup_, GWL_EXSTYLE) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
        SetWindowSubclass(popup_, popupMessage, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));
        SetWindowPos(popup_, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER);
    }

    void clip(int width, int height, int radius) noexcept {
        if (clipWidth_ == width && clipHeight_ == height && clipRadius_ == radius) return;
        auto region = radius ? CreateRoundRectRgn(0, 0, width + 1, height + 1, radius * 2, radius * 2)
                             : CreateRectRgn(0, 0, width, height);
        if (!region) return;
        if (SetWindowRgn(popup_, region, TRUE)) {
            clipWidth_ = width;
            clipHeight_ = height;
            clipRadius_ = radius;
        } else DeleteObject(region);
    }

    bool dismiss() noexcept {
        if (!Props() || !Props()->shown.value_or(false) || !Props()->dismissOnEscape.value_or(false)) return false;
        if (const auto emitter = EventEmitter()) emitter->onPopupEscape({});
        return true;
    }

    void hide() noexcept {
        try { if (bridge_ && bridge_.IsVisible()) bridge_.Hide(); } catch (...) {}
    }

    void close() noexcept {
        hide();
        if (owner_) RemoveWindowSubclass(owner_, ownerMessage, reinterpret_cast<UINT_PTR>(this));
        if (popup_) RemoveWindowSubclass(popup_, popupMessage, reinterpret_cast<UINT_PTR>(this));
        window_ = nullptr;
        bridge_ = nullptr;
    }

    static LRESULT CALLBACK popupMessage(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) noexcept {
        auto& self = *reinterpret_cast<AxiomSelectionPopup*>(data);
        // AppWindow still reserves a resize inset after hiding its border and title bar.
        if (message == WM_NCCALCSIZE) return 0;
        if (message == WM_KEYDOWN && w == VK_ESCAPE && self.dismiss()) return 0;
        if (message == WM_DPICHANGED) self.queueUpdate();
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, popupMessage, id);
            self.popup_ = nullptr;
        }
        return DefSubclassProc(hwnd, message, w, l);
    }

    static LRESULT CALLBACK ownerMessage(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) noexcept {
        auto& self = *reinterpret_cast<AxiomSelectionPopup*>(data);
        if (message == WM_WINDOWPOSCHANGED || message == WM_DPICHANGED) self.queueUpdate();
        if (message == WM_KEYDOWN && w == VK_ESCAPE && self.dismiss()) return 0;
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, ownerMessage, id);
            self.owner_ = nullptr;
        }
        return DefSubclassProc(hwnd, message, w, l);
    }
};

inline void RegisterAxiomSelectionPopup(const RN::IReactPackageBuilder& builder) noexcept {
    RegisterAxiomSelectionPopupNativeComponent<AxiomSelectionPopup>(builder,
        [](const RN::Composition::IReactCompositionViewComponentBuilder& component) {
            component.SetPortalComponentViewInitializer([](const RN::Composition::PortalComponentView& view) {
                auto popup = winrt::make_self<AxiomSelectionPopup>();
                popup->InitializePortal(view);
                view.UserData(*popup);
            });
        });
}
} // namespace MostormAxiom
