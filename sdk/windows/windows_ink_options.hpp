#pragma once

#include <canvas/runtime/ink_brush.hpp>
#include <nlohmann/json.hpp>

#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace canvas::sdk {

enum class WindowsInkBrushes { kRoundPresets, kRoundAndMarker, kAllInk };

struct WindowsInkOptions {
    bool enabled = true;
    WindowsInkBrushes brushes = WindowsInkBrushes::kRoundPresets;
    std::optional<std::uint32_t> rgb;
    std::optional<double> opacity;
    std::uint32_t showDelayMs = 0;
    bool hideOnLift = false;
    std::uint32_t hideDelayMs = 0;
    bool operator==(const WindowsInkOptions&) const = default;

    bool allows(std::string_view profile, foundation::InkFamily family) const noexcept {
        using Family = foundation::InkFamily;
        if (!enabled || opacity == 0.0 || family == Family::kLaser || profile == "laser-transient") return false;
        if (brushes == WindowsInkBrushes::kAllInk) return true;
        if (brushes == WindowsInkBrushes::kRoundAndMarker)
            return family == Family::kRound || family == Family::kMarker;
        return family == Family::kRound && (profile == "round-regular" || profile == "round-handdrawn");
    }

    std::optional<WindowsInkOptions> patched(const nlohmann::json& patch) const {
        if (!patch.is_object()) return std::nullopt;
        WindowsInkOptions next = *this;
        for (const auto& [key, value] : patch.items()) {
            if (key == "enabled" && value.is_boolean()) {
                next.enabled = value.get<bool>();
            } else if (key == "brushMode") {
                if (value == "round") next.brushes = WindowsInkBrushes::kRoundPresets;
                else if (value == "allInk") next.brushes = WindowsInkBrushes::kAllInk;
                else if (value == "roundAndMarker") next.brushes = WindowsInkBrushes::kRoundAndMarker;
                else return std::nullopt;
            } else if (key == "color" && value.is_string()) {
                const auto& color = value.get_ref<const std::string&>();
                if (color == "brush") {
                    next.rgb.reset();
                } else {
                    if (color.size() != 7 || color.front() != '#') return std::nullopt;
                    std::uint32_t rgbValue = 0;
                    const auto end = color.data() + color.size();
                    const auto parsed = std::from_chars(color.data() + 1, end, rgbValue, 16);
                    if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
                    next.rgb = rgbValue;
                }
            } else if (key == "opacity") {
                if (value == "brush") next.opacity.reset();
                else {
                    if (!value.is_number()) return std::nullopt;
                    const auto alpha = value.get<double>();
                    if (!std::isfinite(alpha) || alpha < 0 || alpha > 1) return std::nullopt;
                    next.opacity = alpha;
                }
            } else if (key == "showDelayMs" || key == "hideDelayMs") {
                if (!value.is_number_integer() || value.get<std::uint64_t>() > 250) return std::nullopt;
                const auto delay = value.get<std::uint32_t>();
                if (key == "showDelayMs") next.showDelayMs = delay;
                else next.hideDelayMs = delay;
            } else if (key == "hideAfter" && (value == "lift" || value == "presented")) {
                next.hideOnLift = value == "lift";
            } else {
                return std::nullopt;
            }
        }
        return next;
    }

    nlohmann::json json() const {
        std::string color = "brush";
        if (rgb) {
            color = "#000000";
            for (unsigned i = 0; i < 6; ++i) color[6 - i] = "0123456789abcdef"[(*rgb >> (4 * i)) & 15];
        }
        const auto mode = brushes == WindowsInkBrushes::kRoundPresets ? "round" :
                          brushes == WindowsInkBrushes::kAllInk ? "allInk" : "roundAndMarker";
        return {{"enabled", enabled}, {"brushMode", mode}, {"color", color},
                {"opacity", opacity ? nlohmann::json(*opacity) : nlohmann::json("brush")},
                {"showDelayMs", showDelayMs}, {"hideAfter", hideOnLift ? "lift" : "presented"},
                {"hideDelayMs", hideDelayMs}};
    }
};

} // namespace canvas::sdk
