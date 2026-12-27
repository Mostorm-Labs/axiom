#pragma once
#include "canvas/semantic/property_value.hpp"
#include "canvas/semantic/semantic_id.hpp"
#include <cstdint>
#include <optional>
namespace canvas::semantic {

struct TextStyle final {
    std::optional<ResourceId> font_resource_id;
    double font_size = 0.0;
    std::uint32_t weight = 0;
    bool italic = false;
    bool underline = false;
    ColorValue color{};
    bool strikethrough = false;

    bool operator==(const TextStyle&) const = default;
};

} // namespace canvas::semantic
