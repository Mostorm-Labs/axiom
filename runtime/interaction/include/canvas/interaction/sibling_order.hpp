#pragma once

#include "canvas/semantic/order_key.hpp"

#include <algorithm>

namespace canvas::interaction {
// The cursor is the last key of this parent, including earlier items of a batch.
// Keep four counter bytes after any legacy 0xff prefix when space permits.
// Truncating the suffix on carry would discard almost the entire key space.
inline bool nextSiblingOrderKey(std::vector<std::uint8_t>& key) {
    constexpr auto limit = semantic::OrderKey::kMaxSize;
    if (key.size() > limit) return false;
    if (key.empty()) {
        key.push_back(128);
        return true;
    }
    const auto first = std::find_if(key.begin(), key.end(), [](auto byte) { return byte != 255; });
    const auto prefix = static_cast<std::size_t>(first - key.begin());
    if (prefix == limit) return false;
    const auto width = std::min(limit, prefix + 4);
    if (key.size() < width) {
        key.resize(width, 0);
        key.back() = 1;
        return true;
    }

    // The prefix check guarantees a non-0xff byte. A final zero is forbidden.
    auto digit = key.rbegin();
    while (*digit == 255) {
        *digit = 0;
        ++digit;
    }
    ++(*digit);
    if (key.back() == 0) key.back() = 1;
    return true;
}
inline bool previousSiblingOrderKey(std::vector<std::uint8_t>& key) {
    std::vector<std::uint8_t> previous;
    for (const auto byte:key) {
        if (byte>0) {
            previous.push_back(static_cast<std::uint8_t>(byte/2));
            if (previous.back()==0) previous.push_back(128);
            if (previous.size()>semantic::OrderKey::kMaxSize) return false;
            key=std::move(previous);return true;
        }
        previous.push_back(0);
    }
    return false;
}
} // namespace canvas::interaction
