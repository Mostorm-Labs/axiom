#pragma once

#include "AxiomChromeArtwork.h"
#include <windows.h>
#include <commctrl.h>
#include <span>
#include <cstring>

namespace MostormAxiom {

// A presentation-only window. The input region is managed on the canvas HWND.
class AxiomChromeOverlay {
 public:
  ~AxiomChromeOverlay() { reset(); }

  bool show(HWND canvas, RECT bounds, std::span<const std::uint32_t> pixels) noexcept {
    if (!ensureWindow(canvas)) return false;
    const auto width = bounds.right - bounds.left;
    const auto height = bounds.bottom - bounds.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* data = nullptr;
    const auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    const auto dc = bitmap ? CreateCompatibleDC(nullptr) : nullptr;
    const auto previous = dc ? SelectObject(dc, bitmap) : nullptr;
    bool painted = false;
    if (previous && previous != HGDI_ERROR) {
      std::memcpy(data, pixels.data(), pixels.size_bytes());
      POINT origin{bounds.left, bounds.top}, source{};
      SIZE size{width, height};
      BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
      painted = ClientToScreen(canvas_, &origin) &&
          UpdateLayeredWindow(window_, nullptr, &origin, &size, dc, &source, 0, &blend, ULW_ALPHA);
      SelectObject(dc, previous);
    }
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    if (!painted) { hide(); return false; }
    offset_ = {bounds.left, bounds.top};
    visible_ = true;
    reposition(true);
    return true;
  }

  void reposition(bool raise = false) noexcept {
    if (!visible_ || !window_ || !owner_) return;
    if (!IsWindowVisible(canvas_) || !IsWindowVisible(owner_) || IsIconic(owner_)) {
      ShowWindow(window_, SW_HIDE);
      return;
    }
    POINT origin = offset_;
    if (ClientToScreen(canvas_, &origin)) {
      SetWindowPos(window_, HWND_TOP, origin.x, origin.y, 0, 0,
          SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW | (raise ? 0 : SWP_NOZORDER));
    }
  }

  void hide() noexcept {
    if (visible_ && window_) ShowWindow(window_, SW_HIDE);
    visible_ = false;
  }

  void reset() noexcept {
    hide();
    if (owner_) RemoveWindowSubclass(owner_, observeOwner, reinterpret_cast<UINT_PTR>(this));
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
    window_ = owner_ = canvas_ = nullptr;
  }

 private:
  static LRESULT CALLBACK message(HWND window, UINT msg, WPARAM w, LPARAM l) noexcept {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(window, msg, w, l);
  }

  static LRESULT CALLBACK observeOwner(HWND window, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) noexcept {
    auto& self = *reinterpret_cast<AxiomChromeOverlay*>(id);
    if (msg == WM_WINDOWPOSCHANGED) self.reposition();
    if (msg == WM_NCDESTROY) {
      self.hide();
      self.owner_ = nullptr;
      RemoveWindowSubclass(window, observeOwner, id);
    }
    return DefSubclassProc(window, msg, w, l);
  }

  bool ensureWindow(HWND canvas) noexcept {
    if (window_ && canvas_ == canvas) return true;
    reset();
    constexpr auto name = L"AxiomRnwChromeOverlay";
    const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(canvas, GWLP_HINSTANCE));
    const WNDCLASSW klass{0, message, 0, 0, instance, nullptr, nullptr, nullptr, nullptr, name};
    if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    owner_ = GetAncestor(canvas, GA_ROOT);
    if (!owner_) return false;
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        name, L"", WS_POPUP, 0, 0, 0, 0, owner_, nullptr, instance, nullptr);
    if (!window_ || !SetWindowSubclass(owner_, observeOwner, reinterpret_cast<UINT_PTR>(this), 0)) {
      reset();
      return false;
    }
    canvas_ = canvas;
    return true;
  }

  HWND canvas_ = nullptr, owner_ = nullptr, window_ = nullptr;
  POINT offset_{};
  bool visible_ = false;
};

}  // namespace MostormAxiom
