#pragma once
#include "canvas/interaction/touch_policy.hpp"
#include <unordered_map>
#include <vector>

namespace canvas::interaction {
struct StabilizedTouch final {
  input::PointerSample sample{};
  bool classified = false;
  TouchContactKind kind = TouchContactKind::kOther;
  TouchPolicy policy{};
};

// Buffers only the initial measured samples of opted-in touch contacts. The
// returned observations retain their original identities and order; callers
// dispatch them through the existing gesture/tool owners exactly once.
class TouchStabilizer final {
 public:
  [[nodiscard]] std::vector<StabilizedTouch> submit(const input::PointerSample&, const TouchPolicy&);
  void cancel(const input::PointerKey& key) noexcept { pending_.erase(key); }
  void reset() noexcept { pending_.clear(); }
#if defined(AXIOM_TOUCH_ACCEPTANCE_DIAGNOSTICS)
  [[nodiscard]] std::vector<input::PointerSample> diagnosticPending() const {
    std::vector<input::PointerSample> result;result.reserve(pending_.size());
    for(const auto& [key,value]:pending_) {(void)key;if(!value.samples.empty())result.push_back(value.samples.back());}
    return result;
  }
#endif
 private:
  struct Candidate final {
    TouchPolicy policy{};
    TouchContactKind kind = TouchContactKind::kFinger;
    unsigned consecutive = 0;
    bool ready = false;
    std::vector<input::PointerSample> samples;
  };
  std::unordered_map<input::PointerKey, Candidate, input::PointerKeyHash> pending_;
};
}  // namespace canvas::interaction
