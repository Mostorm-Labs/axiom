#pragma once

#include <windows.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace canvas::sdk {

inline constexpr UINT kAnnotationInkReady = WM_APP + 0x51;

struct AnnotationInkPoint {
    float x, y, pressure, tiltX, tiltY;
    std::uint64_t timestampUs;
};

struct AnnotationInkStroke {
    std::uint32_t id;
    bool pen;
    std::vector<AnnotationInkPoint> points;
};

struct AnnotationInkSettings {
    std::uint32_t width = 0, height = 0;
    float tipWidth = 1, tipHeight = 1, angle = 0;
    std::uint8_t r = 0, g = 0, b = 0;
    bool enabled = false, marker = false, translucent = false, pressure = false;
    bool operator==(const AnnotationInkSettings&) const = default;
};

// The HWND owner calls this adapter. Windows owns live input and composition
// on its InkDesktopHost. Only completed strokes cross into the HWND mailbox.
class AnnotationInkPresenter {
public:
    static std::unique_ptr<AnnotationInkPresenter> create(HWND, const AnnotationInkSettings&,
                                                         bool bluePreview) noexcept;
    ~AnnotationInkPresenter();

    bool enabled() const noexcept;
    bool pauseIfIdle() noexcept;
    bool configure(const AnnotationInkSettings&) noexcept;
    std::size_t outstanding() const noexcept;
    std::deque<AnnotationInkStroke> takeCompleted();
    void retire(std::vector<std::uint32_t> ids) noexcept;

private:
    AnnotationInkPresenter(HWND, bool bluePreview);
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace canvas::sdk
