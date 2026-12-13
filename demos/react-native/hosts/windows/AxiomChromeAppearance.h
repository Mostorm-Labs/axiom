#pragma once

#include "AxiomChromeArtwork.h"
#include <windows.h>
#include <commctrl.h>
#include <cstring>
#include <memory>
#include <new>

namespace MostormAxiom {

// A display-only, alpha-blended shell above both the RNW chrome and the canvas.
// The native preview uses this owner property to keep temporary ink below it.
class AxiomChromeAppearance {
 public:
  ~AxiomChromeAppearance() { reset(); }

  bool update(HWND canvas, int width, int height, float dpr, std::span<const chrome::Panel> panels) noexcept {
    const auto footprint = static_cast<std::uint64_t>(width) * height;
    if (panels.empty() || width <= 0 || height <= 0 || footprint > 32U * 1024U * 1024U || !ensureWindow(canvas)) {
      hide();
      return false;
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    HDC dc = bitmap ? CreateCompatibleDC(nullptr) : nullptr;
    const auto previous = dc ? SelectObject(dc, bitmap) : nullptr;
    bool painted = false;
    if (previous && previous != HGDI_ERROR) {
      auto pixels = std::span(static_cast<std::uint32_t*>(data), static_cast<std::size_t>(footprint));
      std::fill(pixels.begin(), pixels.end(), 0U);
      for (const auto& panel : panels) chrome::paintPanel(pixels, width, height, panel, dpr);

      POINT origin{}, source{};
      SIZE size{width, height};
      BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
      painted = ClientToScreen(canvas_, &origin) &&
          UpdateLayeredWindow(window_, nullptr, &origin, &size, dc, &source, 0, &blend, ULW_ALPHA);
      SelectObject(dc, previous);
    }
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);

    if (!painted || !SetPropW(canvas_, overlayProperty, window_)) {
      hide();
      return false;
    }
    visible_ = true;
    reposition(true);
    return true;
  }

  void reposition(bool raise = false) noexcept {
    if (!visible_ || !window_ || !owner_) return;
    if (!IsWindowVisible(owner_) || IsIconic(owner_)) {
      ShowWindow(window_, SW_HIDE);
      return;
    }
    POINT origin{};
    if (ClientToScreen(canvas_, &origin)) {
      const UINT flags = SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW | (raise ? 0 : SWP_NOZORDER);
      SetWindowPos(window_, HWND_TOP, origin.x, origin.y, 0, 0, flags);
    }
  }

  void reset() noexcept {
    hide();
    if (owner_) RemoveWindowSubclass(owner_, ownerProc, reinterpret_cast<UINT_PTR>(this));
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
    window_ = owner_ = canvas_ = nullptr;
  }

 private:
  static constexpr wchar_t windowClass[] = L"AxiomRnwChromeAppearance";
  static constexpr wchar_t overlayProperty[] = L"Axiom.RnwChromeAppearance";

  static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(window, message, wParam, lParam);
  }

  static LRESULT CALLBACK ownerProc(HWND owner, UINT message, WPARAM wParam, LPARAM lParam,
                                   UINT_PTR id, DWORD_PTR) noexcept {
    auto* appearance = reinterpret_cast<AxiomChromeAppearance*>(id);
    if (message == WM_WINDOWPOSCHANGED) appearance->reposition();
    if (message == WM_NCDESTROY) {
      appearance->hide();
      appearance->owner_ = nullptr;
      RemoveWindowSubclass(owner, ownerProc, id);
    }
    return DefSubclassProc(owner, message, wParam, lParam);
  }

  bool ensureWindow(HWND canvas) noexcept {
    if (window_) return true;
    const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(canvas, GWLP_HINSTANCE));
    const WNDCLASSW klass{0, proc, 0, 0, instance, nullptr, nullptr, nullptr, nullptr, windowClass};
    if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    owner_ = GetAncestor(canvas, GA_ROOT);
    if (!owner_) return false;
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                             windowClass, L"", WS_POPUP, 0, 0, 0, 0, owner_, nullptr, instance, nullptr);
    if (!window_ || !SetWindowSubclass(owner_, ownerProc, reinterpret_cast<UINT_PTR>(this), 0)) {
      reset();
      return false;
    }
    canvas_ = canvas;
    return true;
  }

  void hide() noexcept {
    if (visible_ && canvas_) RemovePropW(canvas_, overlayProperty);
    if (visible_ && window_) ShowWindow(window_, SW_HIDE);
    visible_ = false;
  }

  HWND canvas_ = nullptr, owner_ = nullptr, window_ = nullptr;
  bool visible_ = false;
};

}  // namespace MostormAxiom
