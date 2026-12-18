#pragma once

#include "annotation_ink_presenter.hpp"
#include "windows_ink_prediction.hpp"

#include <d2d1_1.h>
#include <dcomp.h>
#include <wrl.h>

#include <array>
#include <atomic>
#include <mutex>
#include <optional>

namespace canvas::sdk {

// Independent input and InkDesktopHost work (tip expiry and handoff) can
// overlap. This surface owns only the overlay. Runtime input is queued first.
class WindowsInkSurface {
public:
    WindowsInkSurface(IDCompositionDesktopDevice*, IDCompositionVisual2* root);
    ~WindowsInkSurface();
    void resize(const AnnotationInkSettings&);
    void update(const WindowsInkUpdate&, bool admitted, const AnnotationInkSettings&,
                std::uint64_t receivedMs = GetTickCount64());
    void retire(std::uint64_t throughRelease);
    void retireAnnotations(const std::vector<std::uint32_t>& ids);
    bool empty() const noexcept { std::lock_guard lock(mutex_); return strokes_.empty(); }
    bool failed() const noexcept { return failed_.load(); }
    void cancel();
    std::optional<std::uint64_t> deadline() const noexcept;
    void expire(std::uint64_t now);

private:
    struct Point { D2D1_POINT_2F position; float radius; };

    // Skip distant stretches of a long stroke when repainting a changed tip.
    struct Chunk {
        RECT bounds{};
        std::array<Point, 64> points;
        std::size_t count = 0;
    };
    struct Stroke {
        std::uint32_t id;
        D2D1_COLOR_F color;
        std::deque<Chunk> chunks;
        RECT bounds{};
        WindowsInkPrediction predictor;
        std::optional<Point> tip;
        std::uint64_t expires = 0;
        std::uint64_t release = 0;
        bool visible = false;

        const Point& last() const;
        bool append(Point);
        void removeTip(RECT& dirty);
        void draw(ID2D1DeviceContext*, ID2D1SolidColorBrush*, const RECT&) const;
    };

    // A mutation and the corresponding BeginDraw/EndDraw/Commit are one
    // transaction. Never acquire a mailbox lock while holding this lock.
    mutable std::mutex mutex_;
    Microsoft::WRL::ComPtr<IDCompositionDesktopDevice> device_;
    Microsoft::WRL::ComPtr<IDCompositionSurfaceFactory> factory_;
    Microsoft::WRL::ComPtr<IDCompositionVisual2> visual_;
    Microsoft::WRL::ComPtr<IDCompositionSurface> surface_;
    RECT viewport_{};
    std::atomic<bool> failed_{false};
    std::deque<Stroke> strokes_;

    static void include(RECT&, const Point&);
    void paint(RECT) noexcept;
    void drawRegion(RECT, bool initialize);
    template<class Released> void removeReleased(Released);
};

} // namespace canvas::sdk
