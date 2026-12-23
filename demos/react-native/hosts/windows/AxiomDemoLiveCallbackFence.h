#pragma once
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>

namespace AxiomDemoLive {
// Callback contexts keep the session alive until the platform confirms that
// the corresponding handle has emitted its final callback.
class CallbackFence final {
 public:
  void add() {std::lock_guard<std::mutex> lock(mutex_);++pending_;}
  bool release() {
    {std::lock_guard<std::mutex> lock(mutex_);if (!pending_) return false;--pending_;}
    changed_.notify_all();return true;
  }
  bool wait(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock,timeout,[this]{return pending_ == 0;});
  }
 private:
  std::mutex mutex_;std::condition_variable changed_;size_t pending_ = 0;
};
}
