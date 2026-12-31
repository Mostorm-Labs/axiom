#pragma once
#include <cstdint>
#include "canvas/input/pointer_sample.hpp"

namespace canvas::interaction {
enum class PenFingerMode : std::uint8_t { kUnified, kSeparated };
enum class PalmMode : std::uint8_t { kOff, kReject, kSmartEraser };
struct TouchPolicy final {
  PenFingerMode penFingerMode = PenFingerMode::kUnified;
  PalmMode palmMode = PalmMode::kOff;
  float stylusWidth = 4.0F, stylusHeight = 4.0F;
  float palmWidth = 24.0F, palmHeight = 16.0F;
  float eraserSize = 80.0F, minMoveDistance = 12.0F;
};
enum class TouchContactKind : std::uint8_t { kOther, kPen, kFinger, kPalm };
// Dimensions use screen logical pixels and are consulted only when the adapter
// explicitly marks them as measured. A platform pen always wins over geometry.
[[nodiscard]] TouchContactKind classifyTouchContact(const input::PointerSample&, const TouchPolicy&) noexcept;
}  // namespace canvas::interaction
