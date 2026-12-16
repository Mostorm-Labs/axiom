#pragma once

#include "../common/ink_preview_style.hpp"
#include <nlohmann/json.hpp>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace canvas::sdk {

enum class WindowsInkBrushes { kRoundPresets, kRoundAndMarker, kAllInk };

struct WindowsInkOptions {
    static constexpr std::uint32_t kMaxDelayMs = 1000;
    bool enabled = true;
    // Only round presets may omit the regular preview under a live Windows layer.
    bool roundSkiaPreview = true;
    bool systemRoundInk = false;
    WindowsInkBrushes brushes = WindowsInkBrushes::kRoundPresets;
    std::optional<std::uint32_t> rgb;
    std::optional<double> opacity;
    std::uint32_t showDelayMs = 0;
    bool hideOnLift = false;
    std::uint32_t hideDelayMs = 0;
    bool operator==(const WindowsInkOptions&) const = default;

    bool allows(std::string_view profile, foundation::InkFamily family) const noexcept {
        using Family = foundation::InkFamily;
        const auto kind = inkPreviewKind(profile, family);
        if (!enabled || opacity == 0.0 || kind == InkPreviewKind::excluded) return false;
        if (brushes == WindowsInkBrushes::kAllInk) return true;
        if (brushes == WindowsInkBrushes::kRoundAndMarker)
            return family == Family::kRound || family == Family::kMarker;
        return kind == InkPreviewKind::round;
    }

    bool ownsRoundPreview(std::string_view profile, foundation::InkFamily family) const noexcept {
        return !roundSkiaPreview && allows(profile, family) && inkPreviewKind(profile, family) == InkPreviewKind::round;
    }

    std::optional<WindowsInkOptions> patched(const nlohmann::json& patch) const {
        if (!patch.is_object()) return std::nullopt;
        WindowsInkOptions next = *this;
        for (const auto& [key, value] : patch.items()) {
            if (key == "enabled" && value.is_boolean()) {
                next.enabled = value.get<bool>();
            } else if (key == "roundSkiaPreview" && value.is_boolean()) {
                next.roundSkiaPreview = value.get<bool>();
            } else if (key == "roundComposition") {
                if (value == "direct2d") next.systemRoundInk = false;
                else if (value == "inkPresenter") next.systemRoundInk = true;
                else return std::nullopt;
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
                if (!value.is_number_integer() || value.get<std::uint64_t>() > kMaxDelayMs) return std::nullopt;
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
        return {{"enabled", enabled}, {"roundSkiaPreview", roundSkiaPreview},
                {"roundComposition", systemRoundInk ? "inkPresenter" : "direct2d"},
                {"brushMode", mode}, {"color", color},
                {"opacity", opacity ? nlohmann::json(*opacity) : nlohmann::json("brush")},
                {"showDelayMs", showDelayMs}, {"hideAfter", hideOnLift ? "lift" : "presented"},
                {"hideDelayMs", hideDelayMs}};
    }
};

// Owner-thread telemetry survives presenter replacement and does not depend on
// whether a consumer happened to sample the interval between two frames.
class WindowsInkAvailability {
public:
    void failed() noexcept { recovering_ = true; }
    void restored() noexcept {
        if (recovering_ && recoveries_ != UINT32_MAX) ++recoveries_;
        recovering_ = false;
    }
    nlohmann::json snapshot(const WindowsInkOptions& options, bool ready) const {
        const auto status = !options.enabled ? "disabled" : ready ? "ready" : "unavailable";
        return {{"settings", options.json()}, {"status", status}, {"recoveryCount", recoveries_},
                {"reason", options.enabled && !ready ? nlohmann::json("presenterUnavailable") : nlohmann::json(nullptr)}};
    }
private:
    bool recovering_ = false;
    std::uint32_t recoveries_ = 0;
};

} // namespace canvas::sdk
