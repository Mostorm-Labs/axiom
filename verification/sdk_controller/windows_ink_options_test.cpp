#include "windows_ink_options.hpp"
#include "windows_ink_clock.hpp"
#include "windows_ink_prediction.hpp"
#include "windows_ink_probe/controls.hpp"

#include <iostream>
#include <stdexcept>

using namespace canvas::sdk;
using Json = nlohmann::json;
using canvas::foundation::InkFamily;

namespace {
void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

void optionsAndBrushes() {
    const WindowsInkOptions defaults;
    check(defaults.json() == Json{{"enabled",true},{"brushMode","round"},{"color","brush"},{"opacity","brush"},
                                  {"showDelayMs",0},{"hideAfter","presented"},{"hideDelayMs",0}},
          "use the same default paint and timing as the Android adapter");
    check(defaults.allows("round-regular", InkFamily::kRound) &&
          !defaults.allows("fountain-pen-v1", InkFamily::kRound) &&
          !defaults.allows("round-regular", InkFamily::kMarker), "match both preset and family");
    canvas::foundation::InkBrushConfig brush;
    brush.size = 12;
    brush.color = {0.2,0.25,0.4,0.5};
    brush.opacity = 0.5;
    const auto paint = inkPreviewPaint(brush, 1.5, canvas::foundation::BoardColorMode::kLight);
    check(paint.width == 18 && paint.color[0] == .2 && paint.color[3] == .25,
          "use logical width and combined alpha before platform scaling");
    const auto dark = inkPreviewPaint(brush, 1.5, canvas::foundation::BoardColorMode::kDark);
    check(dark.width == paint.width && dark.color[0] != paint.color[0] && dark.color[3] == paint.color[3],
          "apply the same board color transform on both platforms");
    check(defaults.allows("round-handdrawn", InkFamily::kRound), "allow the hand-drawn round preset");
    check(!defaults.allows("pencil-compact-v1", InkFamily::kRound), "pencil shares a family but is not a round preset");
    const auto configured = defaults.patched({
        {"brushMode", "allInk"}, {"color", "#0866Ff"}, {"opacity", .48}, {"showDelayMs", 40},
        {"hideAfter", "lift"}, {"hideDelayMs", 120},
    });
    check(configured && configured->allows("pencil-compact-v1", InkFamily::kRound), "allow a graphite pencil");
    check(configured->allows("watercolor", InkFamily::kWatercolor), "allow a material brush");
    check(!configured->allows("laser-transient", InkFamily::kLaser), "exclude the transient laser");
    check(configured->rgb == 0x0866ff && configured->opacity == .48, "independent RGB and opacity");
    check(configured->patched({{"color", "brush"}})->opacity == .48, "partial update preserves opacity");
    const auto clear = configured->patched({{"color", "brush"}, {"opacity", "brush"}});
    check(clear && !clear->rgb && !clear->opacity, "restore brush paint");
    check(clear->json().at("showDelayMs") == 40 && clear->json().at("hideDelayMs") == 120,
          "preserve both timing controls");
    check(!clear->patched({{"enabled", false}})->allows("round-regular", InkFamily::kRound), "disable the overlay");
    check(!clear->patched({{"opacity", 0}})->allows("round-regular", InkFamily::kRound), "zero opacity uses normal input");
    for (const auto& invalid : std::vector<Json>{
             nullptr, Json::array(), {{"enabled", 1}}, {{"brushMode", "laser"}}, {{"color", "red"}},
             {{"color", "#12345g"}}, {{"opacity", 1.01}}, {{"opacity", nullptr}}, {{"opacity", -0.2}},
             {{"showDelayMs", -1}}, {{"showDelayMs", 1.5}}, {{"hideDelayMs", 251}}, {{"hideAfter", "commit"}},
             {{"showDelayMs", 4294967296ULL}}, {{"color", "#000000"}, {"unknown", 1}}}) {
        check(!configured->patched(invalid), "reject invalid settings as a unit");
    }
    check(configured->rgb == 0x0866ff, "validation must leave the previous settings intact");
}

void probeSettings() {
    const auto initial = WindowsInkOptions{}.patched(ink_probe::startup().at("windowsInkPreview"));
    check(initial && initial->rgb == 0x0866ff && initial->opacity == .6 &&
              initial->hideDelayMs == 80 && !initial->hideOnLift,
          "the standalone probe starts with a visible contrast preset");
    check(ink_probe::Options::defaults().json() == WindowsInkOptions{}.json(),
          "the probe reset should match RNW startup defaults");
    ink_probe::Options custom;
    custom.all = custom.onLift = true;
    custom.show = 250;
    custom.hold = 0;
    custom.alpha = 37;
    custom.rgb = 0x0012ab;
    const auto request = ink_probe::previewPatch(custom.json());
    check(request.at("command") == "windowsInkPreview" && request.at("action") == "configure",
          "use the same command as RNW");
    const auto configured = initial->patched(request.at("settings"));
    check(configured && configured->hideOnLift && configured->opacity == .37 &&
              configured->showDelayMs == 250 && configured->rgb == 0x0012ab,
          "convert percentages and preserve leading zeroes in custom colors");
    ink_probe::Options readback;
    readback.accept(configured->json());
    check(readback.json() == custom.json(), "probe controls round-trip through SDK settings");
}

void tipPrediction() {
    WindowsInkPrediction tip;
    tip.sample(0, 0, 1000);
    check(!tip.offset(), "a tap must not predict");
    tip.sample(8, 0, 6000);
    tip.sample(16, 0, 11000);
    const auto forward = tip.offset();
    check(forward && forward->x > 16 && forward->x <= 27 && forward->y == 0,
          "advance a steady 1600 px/s stroke by at most one 60Hz frame");
    tip.sample(16, 8, 16000);
    check(!tip.offset(), "stop predicting at a sharp corner");
    tip.sample(16, -2, 21000);
    check(!tip.offset(), "reverse direction without leaving a predicted tail");
    tip.sample(16, -2, 29000);
    check(!tip.offset(), "a stationary contact must not drift");
    tip.sample(1000, 20, 90000);
    check(!tip.offset(), "a long event gap resets prediction");
    tip.sample(1100, 20, 98000);
    tip.sample(1200, 20, 106000);
    check(tip.offset() && tip.offset()->x <= 48, "fast strokes have a bounded lead");
    tip.sample(1201, 20, 106000);
    check(!tip.offset(), "duplicate timestamps never cause a speed spike");
}

void visibility() {
    WindowsInkRetry retry;
    check(!retry.due(1) && !retry.due(100) && retry.due(251), "defer the first retry");
    check(!retry.due(252) && retry.due(1251) && retry.due(4251) && !retry.due(50000),
          "bound retry cost while Ink is unavailable");
    retry.reset();
    check(!retry.due(50001) && retry.due(50251), "a later outage has its own retry budget");
    WindowsInkClock timer;
    check(timer.relativeDueTime100ns(100, 132) == -320000,
          "a stationary predicted tip expires without another input event");
    timer.begin(100, 12);
    check(timer.relativeDueTime100ns(100, 132) == -120000, "a tip expiry never postpones a pending reveal");
    timer.cancelReveal();
    check(!timer.relativeDueTime100ns(100), "no deadline disarms the thread pool timer");
    timer.begin(100, 50);
    check(timer.relativeDueTime100ns(110) == -400000, "Windows relative due time uses negative 100 ns units");
    check(timer.relativeDueTime100ns(150) == -1 && timer.relativeDueTime100ns(151) == -1,
          "a due or overdue deadline remains relative without unsigned wrap");
    check(!timer.reveal(149), "respect delayed display");
    check(timer.reveal(150) && !timer.reveal(171), "display once at the deadline");
    timer.hold(9, 175, 80);
    timer.hold(10, 200, 80);
    check(timer.relativeDueTime100ns(200) == -550000, "schedule the first outstanding lift");
    check(timer.next() == 255 && timer.takeDue(254).empty(), "earliest held stroke stays visible");
    check(timer.takeDue(255) == std::vector<std::uint32_t>{9}, "only retire the first stroke");
    check(timer.takeDue(280) == std::vector<std::uint32_t>{10}, "retire the later stroke independently");
    timer.begin(300, 90);
    timer.cancelReveal();
    check(!timer.reveal(400) && !timer.next(), "fast tap or cancelled stroke never flashes later");
    timer.begin(401, 20);
    check(!timer.reveal(403) && timer.reveal(421), "an old timer cannot reveal a new stroke early");
    std::optional<std::uint64_t> deadline;
    check(!inkPresentationComplete(7, 6, 200, 10, deadline) && !deadline, "do not consume the hold before composition");
    check(!inkPresentationComplete(7, 7, 500, 10, deadline), "start the hold on the visible frame");
    check(inkPresentationComplete(7, 8, 510, 10, deadline), "further frames do not reset the hold");
    deadline = 0;
    check(inkPresentationComplete(7, 7, 501, 100, deadline), "undo can end a composed hold");
}
}

int main() {
    WindowsInkAvailability health;
    WindowsInkOptions options;
    const auto initial = health.snapshot(options, true);
    check(initial.at("status") == "ready" && initial.at("reason").is_null() &&
          initial.at("recoveryCount") == 0, "initialization is not recovery");
    health.failed();
    health.failed();
    check(health.snapshot(options, false).at("reason") == "presenterUnavailable", "explain fallback");
    health.restored();
    health.restored();
    check(health.snapshot(options, true).at("recoveryCount") == 1, "count each outage once");
    health.failed();
    health.restored();
    options.enabled = false;
    const auto disabled = health.snapshot(options, true);
    check(disabled.at("status") == "disabled" && disabled.at("reason").is_null() &&
          disabled.at("recoveryCount") == 2, "preserve recovery between dispatches without counting opt-out");
    optionsAndBrushes();
    probeSettings();
    visibility();
    tipPrediction();
    std::cout << "Windows ink options, brush gating and preview timing passed.\n";
}
