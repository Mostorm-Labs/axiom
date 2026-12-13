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
    float touchWidth = 0, touchHeight = 0, touchOrientation = 0;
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
    std::uint32_t showDelayMs = 0, hideDelayMs = 0;
    bool hideOnLift = false;
    bool operator==(const AnnotationInkSettings&) const = default;
};

enum class AnnotationInkPreview { kCompletedStroke, kLiveBoard };
enum class WindowsInkPhase : std::uint8_t { kDown, kMove, kUp, kCancel };

enum class WindowsInkContactKind { kMouse, kPen, kTouch };

struct WindowsInkUpdate {
    std::uint32_t pointer;
    WindowsInkPhase phase;
    WindowsInkContactKind kind;
    std::vector<AnnotationInkPoint> points;
    std::uint64_t touchGeneration = 0;
    std::uint64_t release = 0;
};

struct WindowsInkDryBatch {
    std::uint64_t id = 0;
    std::uint64_t throughRelease = 0;
};

struct WindowsInkLiveBatch {
    std::deque<WindowsInkUpdate> updates;
    WindowsInkDryBatch drying;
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
    bool surfaceFailed() const noexcept;
    bool pauseIfIdle(bool requireDry = false) noexcept;
    bool configure(const AnnotationInkSettings&) noexcept;
    std::size_t outstanding() const noexcept;
    std::deque<AnnotationInkStroke> takeCompleted();
    WindowsInkLiveBatch takeLive();
    void allowTouchPreview(std::uint32_t pointer, std::uint64_t generation) noexcept;
    bool cancelLive() noexcept;
    // Start a compositor wait for the submitted generation and return the
    // latest generation already confirmed by the background worker.
    std::uint64_t displayedThrough(std::uint64_t submittedGeneration) noexcept;
    bool finishBoardDry(std::uint64_t batch) noexcept;
    void retire(std::vector<std::uint32_t> ids) noexcept;

private:
    AnnotationInkPresenter(HWND, AnnotationInkPreview);
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace canvas::sdk
