#pragma once

#include "AxiomChromeAppearance.h"
#include "AxiomDemoIconSource.h"
#include "AxiomSelectionPopup.h"
#include <NativeModules.h>
#include <array>

namespace MostormAxiom {

// Presence means that this build registers the native portal and paints its own panel edges.
REACT_MODULE(AxiomDemoWindowHost, L"AxiomDemoWindowHost")
struct AxiomDemoWindowHost {
  REACT_CONSTANT(version)
  int version = 1;
};

struct AxiomWindowHost {
  static void registerComponents(const winrt::Microsoft::ReactNative::IReactPackageBuilder& builder) noexcept {
    RegisterAxiomSelectionPopup(builder);
    builder.as<winrt::Microsoft::ReactNative::IReactPackageBuilderFabric>()
        .AddUriImageProvider(winrt::make<AxiomDemoIconSource>());
  }

  float update(HWND canvas, int width, int height, float dpr, std::span<const WindowRegion> regions) noexcept {
    std::array<chrome::Panel, 32> panels{};
    if (regions.size() > panels.size()) {
      reset();
      return 0;
    }
    const auto rgb = [](float value) { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 16777215.0f)); };
    for (std::size_t i = 0; i < regions.size(); ++i) {
      const auto& r = regions[i];
      panels[i] = {r.x, r.y, r.width, r.height, r.radius, rgb(r.hostValue1), rgb(r.hostValue2)};
    }
    return appearance.update(canvas, width, height, dpr, {panels.data(), regions.size()})
        ? chrome::cutoutInset : 0.0f;
  }

  void reposition() noexcept { appearance.reposition(); }
  void reset() noexcept { appearance.reset(); }

 private:
  AxiomChromeAppearance appearance;
};
}  // namespace MostormAxiom
