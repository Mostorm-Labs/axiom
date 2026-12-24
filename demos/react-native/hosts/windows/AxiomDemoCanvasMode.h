#pragma once

#include <NativeModules.h>
#include <optional>
#include <imm.h>
#pragma comment(lib, "imm32.lib")

// The editor uses a WinUI focus scope and a separate ink HWND. During manual
// canvas-only mode, intercept only restore gestures in this app's own UI queue
// before either surface can turn the top-edge tap into ink.
namespace AxiomDemo {
using namespace winrt::Microsoft::ReactNative;

class CanvasMode {
 public:
  explicit CanvasMode(HWND root) noexcept { owner_ = root; }
  ~CanvasMode() noexcept { release(); owner_ = nullptr; }
  CanvasMode(const CanvasMode&) = delete;

  static int arm() noexcept {
    release();
    if (!owner_ || GetWindowThreadProcessId(owner_, nullptr) != GetCurrentThreadId()) return 0;
    hook_ = SetWindowsHookExW(WH_GETMESSAGE, restoreMessage, nullptr, GetCurrentThreadId());
    if (!hook_) return 0;
    if (serial_ >= 0x7ffffffe) serial_ = 0;
    return ++serial_;
  }

  static void watch(int serial, ReactPromise<void> promise) noexcept {
    if (serial != serial_ || !hook_ || observer_) { promise.Resolve(); return; }
    observer_.emplace(promise);
  }

  static void cancel(int serial) noexcept {
    if (serial == serial_) release();
  }

 private:
  inline static thread_local HWND owner_{};
  inline static thread_local HHOOK hook_{};
  inline static thread_local int serial_{};
  inline static thread_local std::optional<ReactPromise<void>> observer_{};

  static void release() noexcept {
    if (hook_) UnhookWindowsHookEx(hook_);
    hook_ = nullptr;
    if (observer_) {
      auto promise = *observer_;
      observer_.reset();
      promise.Resolve();
    }
  }

  static bool restore(const MSG& msg) noexcept {
    // InputSiteWindowClass can be the keyboard target even when the main
    // window is not the foreground HWND. The hook belongs only to this
    // window's thread. No input from another thread is eligible.
    if (!owner_ || !msg.hwnd || GetWindowThreadProcessId(msg.hwnd, nullptr) != GetCurrentThreadId()) return false;
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
      if (msg.lParam & (1L << 30)) return false;
      const auto ime = ImmGetContext(msg.hwnd);
      if (!ime) return true;
      const bool composing = ImmGetCompositionStringW(ime, GCS_COMPSTR, nullptr, 0) > 0;
      ImmReleaseContext(msg.hwnd, ime);
      return !composing;
    }
    if (msg.message != WM_POINTERDOWN && msg.message != WM_LBUTTONDOWN) return false;
    POINT at{static_cast<short>(LOWORD(msg.lParam)), static_cast<short>(HIWORD(msg.lParam))};
    if (msg.message == WM_POINTERDOWN) {
      POINTER_INPUT_TYPE type{};
      if (!GetPointerType(GET_POINTERID_WPARAM(msg.wParam), &type) || (type != PT_TOUCH && type != PT_MOUSE)) return false;
    } else if (!ClientToScreen(msg.hwnd, &at)) return false;
    RECT client{};
    if (!GetClientRect(owner_, &client) || !ScreenToClient(owner_, &at)) return false;
    const auto dpi = static_cast<int>(GetDpiForWindow(owner_));
    return at.y >= 0 && at.y < MulDiv(20, dpi, 96) && std::abs(at.x - client.right / 2) < MulDiv(120, dpi, 96);
  }

  static LRESULT CALLBACK restoreMessage(int code, WPARAM action, LPARAM data) noexcept {
    if (code == HC_ACTION && action == PM_REMOVE && data) {
      auto& msg = *reinterpret_cast<MSG*>(data);
      if (restore(msg)) {
        msg.message = WM_NULL;
        msg.wParam = msg.lParam = 0;
        release();
      }
    }
    return CallNextHookEx(nullptr, code, action, data);
  }
};

REACT_MODULE(AxiomCanvasMode)
struct AxiomCanvasMode {
  ReactContext context;
  REACT_INIT(initialize)
  void initialize(const ReactContext& value) noexcept { context = value; }
  REACT_METHOD(arm)
  void arm(ReactPromise<int> result) noexcept {
    context.UIDispatcher().Post([result] { result.Resolve(CanvasMode::arm()); });
  }
  REACT_METHOD(waitForRestore)
  void waitForRestore(int serial, ReactPromise<void> restored) noexcept {
    context.UIDispatcher().Post([serial, restored] { CanvasMode::watch(serial, restored); });
  }
  REACT_METHOD(cancel)
  void cancel(int serial) noexcept {
    context.UIDispatcher().Post([serial] { CanvasMode::cancel(serial); });
  }
};
} // namespace AxiomDemo
