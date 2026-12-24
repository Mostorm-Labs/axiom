#pragma once
#include <windows.h>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace AxiomDemoLive {
struct LoopbackConfig {
  unsigned short port;
  std::string credential;
};

// Only the task launcher supplies these to this process. Do not expose them
// in preferences or in command arguments.
inline const std::optional<LoopbackConfig>& loopbackConfig() {
  static const auto config = []() -> std::optional<LoopbackConfig> {
    char port[6]{}, token[65]{};
    const auto digits = GetEnvironmentVariableA("AXIOM_RNW_LIVE_PORT", port, sizeof(port));
    if (digits == 0 || digits >= sizeof(port) || std::string_view(port).find_first_not_of("0123456789") != std::string_view::npos ||
        GetEnvironmentVariableA("AXIOM_LIVE_TOKEN", token, sizeof(token)) != 64 ||
        std::string_view(token).find_first_not_of("0123456789abcdef") != std::string_view::npos) return std::nullopt;
    const unsigned long value = std::strtoul(port, nullptr, 10);
    if (!value || value > 65535) return std::nullopt;
    SetEnvironmentVariableA("AXIOM_LIVE_TOKEN", nullptr);
    return LoopbackConfig{static_cast<unsigned short>(value), token};
  }();
  return config;
}
}
