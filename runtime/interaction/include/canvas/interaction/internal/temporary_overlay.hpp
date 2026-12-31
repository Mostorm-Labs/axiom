#pragma once

#include "canvas/foundation/object_id.hpp"

#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace canvas::interaction {

// Private viewport state. This is neither document state nor editing chrome.
struct OverlayPoint final { double x = 0, y = 0; };
struct OverlayBounds final { double left = 0, top = 0, right = 0, bottom = 0; };
struct OverlayCursor final { OverlayPoint position; };
struct OverlayHighlight final { std::vector<foundation::ObjectId> ids; };
struct OverlayRange final { OverlayBounds bounds; };
struct OverlayValue final {
  std::string id;
  std::uint32_t color = 0;
  std::optional<std::string> label;
  std::variant<OverlayCursor, OverlayHighlight, OverlayRange> content;
};

enum class OverlayResult { accepted, invalid, inactive };

class TemporaryOverlays final {
 public:
  using LayerId = std::uint64_t;
  static constexpr std::size_t kMaxLayers = 64;
  static constexpr std::size_t kMaxMarks = 1024;
  static constexpr std::size_t kMaxObjects = 256;
  static constexpr std::size_t kMaxIdBytes = 256;
  static constexpr std::size_t kMaxLabelBytes = 4096;

  struct Layer final {
    bool visible = true;
    std::map<std::string, OverlayValue> marks;
  };

  // IDs are never reused, including after a document transition.
  [[nodiscard]] std::optional<LayerId> createLayer() {
    if (layers_.size() >= kMaxLayers || next_ == 0) return std::nullopt;
    const auto id = next_++;
    layers_.emplace(id, Layer{});
    return id;
  }

  [[nodiscard]] OverlayResult set(LayerId id, OverlayValue value) {
    const auto layer = layers_.find(id);
    if (layer == layers_.end()) return OverlayResult::inactive;
    if (!valid(value)) return OverlayResult::invalid;
    auto& marks = layer->second.marks;
    const auto old = marks.find(value.id);
    if (old == marks.end() && marks.size() >= kMaxMarks) return OverlayResult::invalid;
    if (old == marks.end()) {
      const auto key = value.id;
      marks.emplace(key, std::move(value));
    } else {
      old->second = std::move(value);
    }
    return OverlayResult::accepted;
  }

  [[nodiscard]] OverlayResult remove(LayerId id, const std::string& mark) {
    const auto layer = layers_.find(id);
    if (layer == layers_.end()) return OverlayResult::inactive;
    if (mark.empty() || mark.size() > kMaxIdBytes) return OverlayResult::invalid;
    layer->second.marks.erase(mark);
    return OverlayResult::accepted;
  }
  [[nodiscard]] OverlayResult clear(LayerId id) {
    const auto layer = layers_.find(id);
    if (layer == layers_.end()) return OverlayResult::inactive;
    layer->second.marks.clear();
    return OverlayResult::accepted;
  }
  [[nodiscard]] OverlayResult setVisible(LayerId id, bool visible) {
    const auto layer = layers_.find(id);
    if (layer == layers_.end()) return OverlayResult::inactive;
    layer->second.visible = visible;
    return OverlayResult::accepted;
  }
  void dispose(LayerId id) { layers_.erase(id); }
  void invalidateDocument() { layers_.clear(); }
  [[nodiscard]] const std::map<LayerId, Layer>& layers() const noexcept { return layers_; }

 private:
  static bool finite(OverlayPoint p) { return std::isfinite(p.x) && std::isfinite(p.y); }
  static bool valid(const OverlayValue& value) {
    if (value.id.empty() || value.id.size() > kMaxIdBytes ||
        (value.label && value.label->size() > kMaxLabelBytes) || value.color > 0xffffff)
      return false;
    if (const auto* cursor = std::get_if<OverlayCursor>(&value.content))
      return finite(cursor->position);
    if (const auto* highlight = std::get_if<OverlayHighlight>(&value.content)) {
      if (highlight->ids.empty() || highlight->ids.size() > kMaxObjects) return false;
      for (auto id : highlight->ids) if (id.isZero()) return false;
      return true;
    }
    const auto bounds = std::get<OverlayRange>(value.content).bounds;
    return finite({bounds.left, bounds.top}) && finite({bounds.right, bounds.bottom}) &&
        bounds.left <= bounds.right && bounds.top <= bounds.bottom;
  }

  LayerId next_ = 1;
  std::map<LayerId, Layer> layers_;
};
} // namespace canvas::interaction
