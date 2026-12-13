#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <span>

namespace MostormAxiom {

// Private Fabric geometry. Keep the two trailing host values opaque to the canvas.
struct WindowRegion {
  float x, y, width, height, radius, hostValue1, hostValue2;
};

inline HRGN createWindowCutout(const WindowRegion& panel, float inset) noexcept {
  const float left = panel.x + inset, top = panel.y + inset;
  const float right = panel.x + panel.width - inset, bottom = panel.y + panel.height - inset;
  const float radius = std::max(0.0f, std::clamp(panel.radius, 0.0f, std::min(panel.width, panel.height) / 2.0f) - inset);
  const auto firstPixel = [](float edge) { return static_cast<LONG>(std::ceil(edge - 0.5f)); };
  const auto pastLastPixel = [](float edge) { return static_cast<LONG>(std::floor(edge - 0.5f)) + 1; };
  const LONG firstRow = firstPixel(top), endRow = pastLastPixel(bottom);
  if (left >= right || firstRow >= endRow) return CreateRectRgn(0, 0, 0, 0);

  constexpr auto headerSize = offsetof(RGNDATA, Buffer);
  const auto capacity = headerSize + static_cast<std::size_t>(endRow - firstRow) * sizeof(RECT);
  auto storage = std::unique_ptr<std::byte[]>(new (std::nothrow) std::byte[capacity]);
  if (!storage) return nullptr;
  RGNDATAHEADER header{sizeof(RGNDATAHEADER), RDH_RECTANGLES, 0, 0,
                       {firstPixel(left), firstRow, pastLastPixel(right), endRow}};

  // Sample the rounded rectangle at pixel centers. GDI's rounded region rounds its lower and right arcs differently.
  for (LONG y = firstRow; y < endRow; ++y) {
    const float centerY = static_cast<float>(y) + 0.5f;
    const float dy = std::max({0.0f, top + radius - centerY, centerY - (bottom - radius)});
    const float offset = radius - std::sqrt(std::max(0.0f, radius * radius - dy * dy));
    const RECT row{firstPixel(left + offset), y, pastLastPixel(right - offset), y + 1};
    if (row.left >= row.right) continue;
    std::memcpy(storage.get() + headerSize + header.nRgnSize, &row, sizeof(row));
    ++header.nCount;
    header.nRgnSize += sizeof(row);
  }
  if (!header.nCount) return CreateRectRgn(0, 0, 0, 0);
  std::memcpy(storage.get(), &header, sizeof(header));
  return ExtCreateRegion(nullptr, static_cast<DWORD>(headerSize) + header.nRgnSize,
                         reinterpret_cast<const RGNDATA*>(storage.get()));
}

}  // namespace MostormAxiom
