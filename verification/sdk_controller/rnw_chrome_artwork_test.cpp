#ifdef _WIN32
#define NOMINMAX
#include "../../sdk/react-native/windows/AxiomWindowRegions.h"
#endif
#include "../../demos/react-native/hosts/windows/AxiomChromeArtwork.h"

#undef NDEBUG
#include <array>
#include <cassert>

int main() {
  using namespace MostormAxiom::chrome;
  constexpr int width = 120, height = 72;
  std::array<std::uint32_t, width * height> pixels{};
  const Panel panel{15.25f, 13.25f, 88.0f, 38.0f, 19.0f, 0x18191D, 0x32353D};
  paintPanel(pixels, width, height, panel, 1.0f);

  const auto pixel = [&](int x, int y) { return pixels[y * width + x]; };
  const auto alpha = [&](int x, int y) { return pixel(x, y) >> 24; };
  assert(alpha(0, 0) == 0);
  assert(alpha(59, 32) == 0); // The RNW controls beneath the shell stay visible.
  assert(alpha(59, 18) == 0);
  assert(alpha(59, 15) == 255); // The inner edge covers the Win32 cutout seam.
  assert(alpha(59, 13) > 128 && alpha(59, 13) < 255); // Fractional edge coverage.
  assert(alpha(21, 18) > 128 && alpha(21, 18) < 255); // The curved corner is also antialiased.
  assert(alpha(59, 52) > alpha(59, 59));
  assert(alpha(59, 59) > 0); // A soft shadow falls below the panel.

  for (const auto value : pixels) {
    const auto opacity = value >> 24;
    assert(((value >> 16) & 255) <= opacity);
    assert(((value >> 8) & 255) <= opacity);
    assert((value & 255) <= opacity);
  }

  for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
    const Panel pill{20.25f * scale, 12.25f * scale, 179 * scale, 42 * scale, 999, panel.fill, panel.border};
    constexpr int viewportWidth = 440, viewportHeight = 130;
    std::array<std::uint32_t, viewportWidth * viewportHeight> artwork{};
    paintPanel(artwork, viewportWidth, viewportHeight, pill, scale);
#ifdef _WIN32
    const HRGN cutout = MostormAxiom::createWindowCutout(
        {pill.x, pill.y, pill.width, pill.height, pill.radius, 0, 0}, cutoutInset);
    assert(cutout);
#endif
    for (int y = 0; y < viewportHeight; ++y) {
      for (int x = 0; x < viewportWidth; ++x) {
        const float distance = roundedDistance(pill, radiusOf(pill), x + 0.5f, y + 0.5f);
        const auto opacity = artwork[y * viewportWidth + x] >> 24;
        if (distance < -cutoutInset - 2) assert(opacity == 0);
        if (distance >= -cutoutInset && distance <= -0.5f) assert(opacity == 255);
#ifdef _WIN32
        if (distance <= -0.5f && opacity < 255) assert(PtInRegion(cutout, x, y));
        if (distance > -0.5f) assert(!PtInRegion(cutout, x, y));
#endif
      }
    }
#ifdef _WIN32
    DeleteObject(cutout);
#endif
  }
}
