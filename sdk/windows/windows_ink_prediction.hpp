#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace canvas::sdk {

// A short visual lead for the Windows overlay only. Input, gesture admission,
// brush geometry, and the final stroke always use measured coordinates.
class WindowsInkPrediction {
public:
    struct Offset { float x, y; };

    void sample(float x, float y, std::uint64_t us) noexcept {
        offset_.reset();
        const float dx = x - lastX_, dy = y - lastY_;
        const auto dt = us > lastUs_ ? us - lastUs_ : 0;
        const bool consecutive = lastUs_ && dt >= 500 && dt <= 32000;
        lastX_ = x;
        lastY_ = y;
        lastUs_ = us;
        const auto length = std::hypot(dx, dy);
        if (!consecutive || length < 0.5f || !std::isfinite(length)) {
            speed_ = 0;
            return;
        }
        const float speed = length * 1000.f / static_cast<float>(dt);
        const float ux = dx / length, uy = dy / length;
        if (speed_ > 0) {
            // Reduce the lead on deceleration. Never carry it through a turn.
            const float alignment = std::clamp((ux * ux_ + uy * uy_ - 0.5f) * 2, 0.f, 1.f);
            const float lead = std::min({48.f, 16.f * std::min(speed, speed_), 4.f * length}) * alignment;
            if (lead > 1.f) offset_ = Offset{ux * lead, uy * lead};
        }
        speed_ = speed;
        ux_ = ux;
        uy_ = uy;
    }

    [[nodiscard]] std::optional<Offset> offset() const noexcept { return offset_; }

private:
    std::uint64_t lastUs_ = 0;
    float lastX_ = 0, lastY_ = 0, ux_ = 0, uy_ = 0, speed_ = 0;
    std::optional<Offset> offset_;
};

} // namespace canvas::sdk
