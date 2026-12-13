#pragma once
#include "AxiomWindowRegions.h"
#include <winrt/Microsoft.ReactNative.h>

// Internal build composition only. No DLL exports or cross-module callbacks.
#if defined(AXIOM_RNW_CUSTOM_WINDOW_HOST)
#include <AxiomCustomWindowHost.h>
#else
namespace MostormAxiom {
struct AxiomWindowHost {
  static void registerComponents(const winrt::Microsoft::ReactNative::IReactPackageBuilder&) noexcept {}
  float update(HWND, int, int, float, std::span<const WindowRegion>) noexcept { return 0; }
  void reposition() noexcept {}
  void reset() noexcept {}
};
}  // namespace MostormAxiom
#endif
