#pragma once
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <string>

namespace ink_probe {
using Json = nlohmann::json;

inline Json previewRead() {
    return {{"command", "windowsInkPreview"}, {"action", "read"}};
}
inline Json previewPatch(const Json& patch) {
    return {{"command", "windowsInkPreview"}, {"action", "configure"}, {"settings", patch}};
}

// UI units are percentages and milliseconds. Keep the last custom paint while following the pen.
struct Options {
    bool enabled = true, all = false, usePenColor = false, usePenAlpha = false, onLift = false;
    bool roundSkiaPreview = true;
    bool systemRoundInk = false;
    unsigned rgb = 0x0866FF;
    int alpha = 60, show = 0, hold = 80;
    Json json() const {
        char hex[12]{};
        std::snprintf(hex, sizeof(hex), "#%06x", rgb & 0xffffffu);
        return {{"enabled", enabled}, {"roundSkiaPreview", roundSkiaPreview},
                {"roundComposition", systemRoundInk ? "inkPresenter" : "direct2d"},
                {"brushMode", all ? "allInk" : "round"},
                {"color", usePenColor ? "brush" : hex},
                {"opacity", usePenAlpha ? Json("brush") : Json(alpha / 100.)},
                {"showDelayMs", show},
                {"hideAfter", onLift ? "lift" : "presented"},
                {"hideDelayMs", hold}};
    }
    void accept(const Json& value) {
        enabled = value.at("enabled").get<bool>();
        roundSkiaPreview = value.value("roundSkiaPreview", true);
        systemRoundInk = value.value("roundComposition", "direct2d") == "inkPresenter";
        all = value.at("brushMode") == "allInk";
        onLift = value.at("hideAfter") == "lift";
        const std::string color = value.at("color");
        usePenColor = color == "brush";
        usePenAlpha = value.at("opacity") == "brush";
        if (!usePenColor)
            rgb = std::stoul(color.substr(1), nullptr, 16);
        if (!usePenAlpha)
            alpha = int(std::lround(value.at("opacity").get<double>() * 100));
        show = value.at("showDelayMs").get<int>();
        hold = value.at("hideDelayMs").get<int>();
    }
    static Options defaults() {
        Options o;
        o.usePenColor = o.usePenAlpha = true;
        o.hold = 0;
        return o;
    }
};

inline Json startup() {
    return {{"windowsRoundInk", true},
            {"builtinFonts", false},
            {"permission", "localSingleUser"},
            {"windowsInkPreview", Options{}.json()}};
}

} // namespace ink_probe
