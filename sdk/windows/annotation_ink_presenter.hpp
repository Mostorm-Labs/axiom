#pragma once

#include "windows_ink_queue.hpp"

#include <windows.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace canvas::sdk {

bool beginWindowsInkScope(std::uint64_t token);
bool endWindowsInkScope(std::uint64_t token, bool& busy) noexcept;

inline constexpr UINT kAnnotationInkReady = WM_APP + 0x51;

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
    bool systemRoundInk = false;
    std::uint32_t showDelayMs = 0, hideDelayMs = 0;
    bool hideOnLift = false;
    bool operator==(const AnnotationInkSettings&) const = default;
};

enum class AnnotationInkPreview { kCompletedStroke, kLiveBoard };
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
