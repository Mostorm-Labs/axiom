#pragma once
#include "canvas/text/text_layout.hpp"
#include "canvas/foundation/board_color_mode.hpp"
#include <memory>
class SkCanvas;
namespace canvas::render {
// Private Skia consumer ownership; no font handles cross Scene/Text contracts.
class SkiaTextResources final {
 public:
    SkiaTextResources();
    ~SkiaTextResources();
    void draw(SkCanvas&, const text::TextLayoutSnapshot&,
              foundation::BoardColorMode = foundation::BoardColorMode::kLight);
    void drawSectionTitle(SkCanvas&, const text::TextLayoutSnapshot&, float width, float height,
                          foundation::BoardColorMode = foundation::BoardColorMode::kLight);
 private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
