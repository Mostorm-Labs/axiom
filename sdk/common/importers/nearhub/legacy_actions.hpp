#pragma once

#include <array>
#include <string_view>

namespace canvas::sdk::nearhub {
// Index values are mirrored by each platform's public C/POD contract.
inline constexpr std::array<std::string_view, 9> kActions{
    "beginOnce", "beginSingle", "appendSingle", "finishSingle", "statusSingle", "cancel",
    "beginFragment", "appendFragment", "endFragment"};
}
