#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace canvas::sdk {

// Polled by the HWND owner only while the presenter is missing and input
// is idle. A permanently unsupported device pays for three attempts at most.
class WindowsInkRetry {
  public:
    bool due(std::uint64_t now) noexcept {
        if (attempts_ == 3) return false;
        if (!next_) next_ = now + 250;
        if (now < *next_) return false;
        next_ = now + (++attempts_ == 1 ? 1000 : 3000);
        return true;
    }
    void reset() noexcept { next_.reset(); attempts_ = 0; }

  private:
    std::optional<std::uint64_t> next_;
    unsigned attempts_ = 0;
};

// The Ink thread owns this clock. The HWND thread can be busy rendering or
// committing a stroke when a display or lift deadline expires.
class WindowsInkClock {
  public:
    void begin(std::uint64_t now, std::uint32_t delay) noexcept { revealAt_ = now + delay; }
    bool waitingToShow() const noexcept { return revealAt_.has_value(); }
    void cancelReveal() noexcept { revealAt_.reset(); }
    bool reveal(std::uint64_t now) noexcept {
        if (!revealAt_ || now < *revealAt_) return false;
        revealAt_.reset();
        return true;
    }

    void hold(std::uint32_t id, std::uint64_t now, std::uint32_t delay) {
        lifts_[id] = now + delay;
    }
    void forget(std::uint32_t id) { lifts_.erase(id); }
    std::vector<std::uint32_t> takeDue(std::uint64_t now) {
        std::vector<std::uint32_t> result;
        for (auto it = lifts_.begin(); it != lifts_.end();) {
            if (it->second <= now) {
                result.push_back(it->first);
                it = lifts_.erase(it);
            } else ++it;
        }
        return result;
    }
    std::optional<std::uint64_t> next() const noexcept {
        auto deadline = revealAt_;
        for (const auto& entry : lifts_)
            if (!deadline || entry.second < *deadline) deadline = entry.second;
        return deadline;
    }
    std::optional<std::int64_t> relativeDueTime100ns(std::uint64_t now,
            std::optional<std::uint64_t> tipExpiry = std::nullopt) const noexcept {
        auto deadline = next();
        if (tipExpiry && (!deadline || *tipExpiry < *deadline)) deadline = tipExpiry;
        if (!deadline) return std::nullopt;
        // SetThreadpoolTimer interprets nonnegative FILETIME values as absolute time.
        if (*deadline <= now) return -1;
        return -static_cast<std::int64_t>(*deadline - now) * 10000;
    }

  private:
    std::optional<std::uint64_t> revealAt_;
    std::map<std::uint32_t, std::uint64_t> lifts_;
};

// A held preview begins counting only after DwmFlush confirms its generation.
inline bool inkPresentationComplete(std::uint64_t generation, std::uint64_t displayed,
                                    std::uint64_t now, std::uint32_t hold,
                                    std::optional<std::uint64_t>& deadline) noexcept {
    if (!generation) return true;
    if (generation > displayed) return false;
    if (!deadline) deadline = now + hold;
    return now >= *deadline;
}

} // namespace canvas::sdk
