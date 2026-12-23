#pragma once
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace AxiomDemoLive {
// Each callback carries the epoch issued at connect. Invalidating an epoch is
// synchronous; native socket shutdown and outstanding callbacks may finish later.
class ChannelState final {
 public:
  static constexpr size_t maxMessage = 12u * 1024u * 1024u;
  static constexpr size_t maxQueuedBytes = 12u * 1024u * 1024u;
  static constexpr size_t maxQueuedMessages = 32;
  enum class Phase { stopped, connecting, open, closing };
  enum class Receive { accepted, stale, overflow };

  std::optional<uint64_t> begin() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_ != Phase::stopped || epoch_ == (std::numeric_limits<uint64_t>::max)()) return std::nullopt;
    ++epoch_; phase_ = Phase::connecting; return epoch_;
  }
  bool connected(uint64_t epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ != Phase::connecting) return false;
    phase_ = Phase::open; return true;
  }
  Receive receive(uint64_t epoch, std::string message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ != Phase::open) return Receive::stale;
    if (message.size() > maxMessage || queue_.size() >= maxQueuedMessages || message.size() > maxQueuedBytes - queuedBytes_) {
      phase_ = Phase::closing; queue_.clear(); queuedBytes_ = 0; return Receive::overflow;
    }
    queuedBytes_ += message.size(); queue_.push_back(std::move(message)); return Receive::accepted;
  }
  std::optional<std::string> next(uint64_t epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ != Phase::open || queue_.empty()) return std::nullopt;
    auto result = std::move(queue_.front()); queue_.pop_front(); queuedBytes_ -= result.size(); return result;
  }
  bool beginSend(uint64_t epoch, size_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ != Phase::open || sending_ || bytes > maxMessage) return false;
    sending_ = true; return true;
  }
  bool endSend(uint64_t epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ != Phase::open || !sending_) return false;
    sending_ = false; return true;
  }
  // Stop invalidates all in-flight operations before the native socket is closed.
  // The owner must not begin another session until the old native resources close.
  void stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_ == Phase::stopped || phase_ == Phase::closing) return;
    phase_ = Phase::closing; queue_.clear(); queuedBytes_ = 0; sending_ = false;
  }
  bool closed(uint64_t epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch != epoch_ || phase_ == Phase::stopped) return false;
    phase_ = Phase::stopped; queue_.clear(); queuedBytes_ = 0; sending_ = false; return true;
  }
  Phase phase() const {std::lock_guard<std::mutex> lock(mutex_); return phase_;}
 private:
  mutable std::mutex mutex_;
  Phase phase_ = Phase::stopped;
  uint64_t epoch_ = 0;
  bool sending_ = false;
  size_t queuedBytes_ = 0;
  std::deque<std::string> queue_;
};
}
