#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace MostormAxiom::chrome {

struct Panel {
  float x, y, width, height, radius;
  std::uint32_t fill, border;
  bool operator==(const Panel&) const = default;
};

// The input region ends inside the opaque edge. The artwork covers its seam.
inline constexpr float cutoutInset = 2.0f;

inline float radiusOf(const Panel& panel) noexcept {
  return std::clamp(panel.radius, 0.0f, std::min(panel.width, panel.height) / 2.0f);
}

inline float roundedDistance(const Panel& panel, float radius, float x, float y) noexcept {
  const float dx = std::abs(x - panel.x - panel.width / 2) - (panel.width / 2 - radius);
  const float dy = std::abs(y - panel.y - panel.height / 2) - (panel.height / 2 - radius);
  if (dx <= 0 || dy <= 0) return std::max(dx, dy) - radius;
  return std::sqrt(dx * dx + dy * dy) - radius;
}

// Premultiplied BGRA for UpdateLayeredWindow. Contributions are disjoint area
// coverages, so the fill and stroke share the same antialiased outer edge.
inline void blendPixel(std::uint32_t& pixel, std::uint32_t color, float coverage,
                       std::uint32_t edgeColor = 0, float edgeCoverage = 0) noexcept {
  const float opacity = coverage + edgeCoverage;
  const float remaining = 1 - opacity;
  std::uint32_t result = static_cast<std::uint32_t>(std::lround(255 * opacity + (pixel >> 24) * remaining)) << 24;
  for (unsigned shift : {0U, 8U, 16U}) {
    const float channel = ((color >> shift) & 255) * coverage + ((edgeColor >> shift) & 255) * edgeCoverage
                        + ((pixel >> shift) & 255) * remaining;
    result |= static_cast<std::uint32_t>(std::lround(channel)) << shift;
  }
  pixel = result;
}

inline void paintPanel(std::span<std::uint32_t> pixels, int width, int height,
                       const Panel& panel, float dpr) noexcept {
  const float radius = radiusOf(panel);
  const float spread = 9 * dpr;
  const float drop = 2 * dpr;
  const float stroke = dpr;
  const int left = std::max(0, static_cast<int>(std::floor(panel.x - spread)));
  const int top = std::max(0, static_cast<int>(std::floor(panel.y - spread)));
  const int right = std::min(width, static_cast<int>(std::ceil(panel.x + panel.width + spread)));
  const int bottom = std::min(height, static_cast<int>(std::ceil(panel.y + panel.height + drop + spread)));

  for (int y = top; y < bottom; ++y) {
    for (int x = left; x < right; ++x) {
      const float sampleX = static_cast<float>(x) + 0.5f, sampleY = static_cast<float>(y) + 0.5f;
      const float distance = roundedDistance(panel, radius, sampleX, sampleY);
      auto& pixel = pixels[static_cast<std::size_t>(y) * width + x];
      if (distance < -cutoutInset - 2) {
        pixel = 0;
        continue;
      }
      const float cover = std::clamp(0.5f - distance, 0.0f, 1.0f);
      if (cover < 1) {
        const float fromShadow = roundedDistance(panel, radius, sampleX, sampleY - drop);
        const float weight = std::clamp(1 - fromShadow / spread, 0.0f, 1.0f);
        blendPixel(pixel, 0x182031, 0.12f * weight * weight * weight);
      }
      if (cover > 0) {
        const float band = std::clamp(distance + cutoutInset + 2, 0.0f, 1.0f);
        const float fill = std::clamp(0.5f - stroke - distance, 0.0f, cover);
        blendPixel(pixel, panel.fill, band * fill, panel.border, band * (cover - fill));
      }
    }
  }
}

}  // namespace MostormAxiom::chrome
