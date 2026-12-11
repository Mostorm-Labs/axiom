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
    float tipWidth = 1, tipHeight = 1, angle = 0, opacity = 1;
    std::uint8_t r = 0, g = 0, b = 0;
    bool enabled = false, rectangularTip = false, pressure = false;
    bool operator==(const AnnotationInkSettings&) const = default;
};

enum class AnnotationInkPreview { kBrushUntilPresented, kBrushUntilRelease, kBlueUntilRelease, kBoardBlue };
enum class WindowsInkPhase : std::uint8_t { kDown, kMove, kUp, kCancel };

struct WindowsInkUpdate {
    std::uint32_t pointer;
    WindowsInkPhase phase;
    bool pen;
    std::vector<AnnotationInkPoint> points;
};
enum class WindowsInkDevices { kPenAndMouse, kPenTouchAndMouse };

// The HWND owner calls this adapter. Windows owns live input and composition
// on its InkDesktopHost. The board mode also publishes live samples to the HWND mailbox.
class AnnotationInkPresenter {
public:
    static std::unique_ptr<AnnotationInkPresenter> create(HWND, const AnnotationInkSettings&, AnnotationInkPreview,
        WindowsInkDevices = WindowsInkDevices::kPenTouchAndMouse) noexcept;
    ~AnnotationInkPresenter();

    bool enabled() const noexcept;
    bool retainsUntilPresented() const noexcept;
    bool pauseIfIdle() noexcept;
    bool configure(const AnnotationInkSettings&) noexcept;
    std::size_t outstanding() const noexcept;
    std::deque<AnnotationInkStroke> takeCompleted();
    std::deque<WindowsInkUpdate> takeLive();
    bool cancelLive() noexcept;
    void retire(std::vector<std::uint32_t> ids) noexcept;

private:
    AnnotationInkPresenter(HWND, AnnotationInkPreview);
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace canvas::sdk
