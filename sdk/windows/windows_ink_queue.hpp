#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace canvas::sdk {

struct AnnotationInkPoint {
    float x, y, pressure, tiltX, tiltY;
    std::uint64_t timestampUs;
    float touchWidth = 0, touchHeight = 0, touchOrientation = 0;
    bool touchGeometryAvailable = false;
};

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

// Owned by the input mailbox. Only preview copies are batched. The host
// takes the entire deque before touching the graphics device.
class WindowsInkPreviewQueue {
public:
    using Time = std::chrono::steady_clock::time_point;
    using Duration = Time::duration;
    struct Entry {
        WindowsInkUpdate update;
        bool admitted;
        std::uint64_t receivedMs;
    };

    Duration interval = std::chrono::microseconds(16667);

    // Return a delay only when the caller must arm or expedite the one-shot
    // wake. A continuous stream must never postpone an already scheduled move.
    std::optional<Duration> push(WindowsInkUpdate update, bool admitted, std::uint64_t receivedMs, Time now,
                                 bool expedite = false) {
        const bool urgent = expedite || update.phase != WindowsInkPhase::kMove;
        const bool first = entries_.empty();
        append(std::move(update), admitted, receivedMs);
        if (immediate_) return std::nullopt;
        if (urgent || now >= next_) {
            immediate_ = true;
            return Duration::zero();
        }
        if (first) return next_ - now;
        return std::nullopt;
    }

    std::deque<Entry> take(Time now) {
        std::deque<Entry> batch;
        if (!entries_.empty()) next_ = now + interval;
        immediate_ = false;
        batch.swap(entries_);
        return batch;
    }

    void clear() {
        entries_.clear();
        next_ = {};
        immediate_ = false;
    }

private:
    void append(WindowsInkUpdate update, bool admitted, std::uint64_t receivedMs) {
        // Coalesce interleaved moves per contact, without crossing a press
        // or release. A terminal update consumes its own pending tail.
        if (update.phase != WindowsInkPhase::kDown) {
            for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
                auto& pending = it->update;
                if (pending.phase != WindowsInkPhase::kMove) break;
                if (pending.pointer != update.pointer) continue;
                if (pending.touchGeneration != update.touchGeneration || pending.kind != update.kind) break;
                pending.points.insert(pending.points.end(), update.points.begin(), update.points.end());
                pending.phase = update.phase;
                pending.release = update.release;
                it->admitted |= admitted;
                it->receivedMs = receivedMs;
                return;
            }
        }
        entries_.push_back({std::move(update), admitted, receivedMs});
    }

    std::deque<Entry> entries_;
    Time next_{};
    bool immediate_ = false;
};

} // namespace canvas::sdk
