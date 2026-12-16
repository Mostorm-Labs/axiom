#include "windows_ink_options.hpp"
#include "windows_ink_clock.hpp"
#include "windows_ink_prediction.hpp"
#include "windows_ink_queue.hpp"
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

void queuedPreview() {
    using namespace std::chrono_literals;
    WindowsInkPreviewQueue queue;
    queue.interval = 16ms;
    const auto start = WindowsInkPreviewQueue::Time{} + 1s;
    const auto sample = [](unsigned id, WindowsInkPhase phase, unsigned seq) {
        return WindowsInkUpdate{id, phase, WindowsInkContactKind::kPen,
                                {{float(seq), 10, .5f, 0, 0, seq * 1000ULL}}};
    };
    using Phase = WindowsInkPhase;
    check(queue.push(sample(1, Phase::kDown, 0), true, 0, start) == 0ms, "press immediately");
    check(!queue.push(sample(2, Phase::kDown, 1), true, 1, start + 1ms), "one immediate wake");
    auto rendering = queue.take(start + 1ms);
    check(queue.push(sample(1, Phase::kMove, 4), true, 4, start + 4ms) == 13ms, "pace moves from paint start");
    check(!queue.push(sample(2, Phase::kMove, 6), true, 6, start + 6ms), "share a frame");
    check(!queue.push(sample(1, Phase::kMove, 7), true, 7, start + 7ms), "do not postpone the frame");
    auto lift = sample(1, Phase::kUp, 8);
    lift.release = 42;
    check(queue.push(std::move(lift), true, 8, start + 8ms) == 0ms, "lift overtakes move timer");
    auto batch = queue.take(start + 8ms);
    check(rendering.size() == 2 && batch.size() == 2, "independent frame ownership and pointer grouping");
    const auto& first = batch[0].update;
    check(first.release == 42 && first.phase == Phase::kUp && first.points.size() == 3 &&
          first.points[0].x == 4 && first.points[1].x == 7 && first.points[2].x == 8 &&
          batch[1].update.pointer == 2, "preserve measured samples and the exact lift fence");
    check(queue.push(sample(2, Phase::kMove, 32), true, 32, start + 32ms) == 0ms, "idle motion has no extra delay");
    queue.clear();
    check(queue.take(start + 33ms).empty(), "no stale work after cancellation");
    WindowsInkUpdate touch{3, Phase::kMove, WindowsInkContactKind::kTouch, {{1, 1, .5f, 0, 0, 100}}, 5};
    queue.push(touch, false, 34, start + 34ms);
    touch.touchGeneration = 6;
    queue.push(touch, true, 35, start + 35ms);
    auto touches = queue.take(start + 36ms);
    check(touches.size() == 2 && !touches[0].admitted && touches[1].admitted, "never reveal another gesture");
    touch.points.push_back({10, 11, .5f, 0, 0, 200});
    check(queue.push(touch, false, 37, start + 37ms) == 15ms, "schedule a multi-sample move once");
    touch.points.clear();
    check(queue.push(touch, true, 38, start + 38ms, true) == 0ms, "admission wakes the hidden prefix");
    auto admitted = queue.take(start + 38ms);
    check(admitted.size() == 1 && admitted[0].admitted && admitted[0].update.points.size() == 2,
          "admission preserves the original samples without adding a point");
    queue.interval = 8ms;
    queue.push(sample(1, Phase::kDown, 41), true, 41, start + 41ms);
    queue.take(start + 41ms);
    check(queue.push(sample(1, Phase::kMove, 42), true, 42, start + 42ms) == 7ms, "respect refresh interval");
    check(queue.push(sample(1, Phase::kCancel, 43), true, 43, start + 43ms) == 0ms, "cancel preempts waiting");
    const auto cancelled = queue.take(start + 43ms);
    check(cancelled.size() == 1 && cancelled.front().update.phase == Phase::kCancel, "no delayed tail");
}

void optionsAndBrushes() {
    const WindowsInkOptions defaults;
    check(defaults.json() == Json{{"enabled",true},{"roundSkiaPreview",true},{"roundComposition","direct2d"},{"brushMode","round"},{"color","brush"},{"opacity","brush"},
                                  {"showDelayMs",0},{"hideAfter","presented"},{"hideDelayMs",0}},
          "use the same default paint and timing as the Android adapter");
    const auto system = defaults.patched({{"roundComposition", "inkPresenter"}, {"roundSkiaPreview", false},
                                          {"hideDelayMs", 250}});
    check(system && system->json().at("roundComposition") == "inkPresenter" &&
          system->patched({{"enabled", false}})->json().at("roundComposition") == "inkPresenter",
          "system composition survives partial updates");
    const auto only = defaults.patched({{"roundSkiaPreview", false}, {"hideDelayMs", 250}});
    check(system->patched({{"roundComposition", "direct2d"}}) == only,
          "restoring Direct2D preserves Skia preview and hold time");
    check(only && only->json().at("roundSkiaPreview") == false && only->hideDelayMs == 250,
          "disable only the duplicate preview and keep the platform handoff");
    check(only->allows("round-regular", InkFamily::kRound) &&
          only->patched({{"enabled", false}})->json().at("roundSkiaPreview") == false &&
          only->patched({{"roundSkiaPreview", true}})->roundSkiaPreview,
          "changing acceleration or paint preserves the independent preview option");
    const auto all = only->patched({{"brushMode", "allInk"}});
    check(!defaults.ownsRoundPreview("round-regular", InkFamily::kRound) &&
          all->ownsRoundPreview("round-regular", InkFamily::kRound) &&
          all->ownsRoundPreview("round-handdrawn", InkFamily::kRound) &&
          !all->ownsRoundPreview("fountain-pen-v1", InkFamily::kRound) &&
          !all->ownsRoundPreview("pencil-compact-v1", InkFamily::kRound) &&
          !all->ownsRoundPreview("marker-compact-v1", InkFamily::kMarker) &&
          !all->patched({{"enabled", false}})->ownsRoundPreview("round-regular", InkFamily::kRound) &&
          !all->patched({{"opacity", 0}})->ownsRoundPreview("round-regular", InkFamily::kRound),
          "allInk never opts other brushes out of their regular preview");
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
    for (int ms : {0, 251, 623, 1000}) {
        const auto timing = clear->patched({{"showDelayMs", ms}, {"hideDelayMs", ms}});
        check(timing && timing->json().at("showDelayMs") == ms && timing->json().at("hideDelayMs") == ms &&
                  timing->hideOnLift == clear->hideOnLift, "round-trip native timing without changing the trigger");
    }
    check(!clear->patched({{"enabled", false}})->allows("round-regular", InkFamily::kRound), "disable the overlay");
    check(!clear->patched({{"opacity", 0}})->allows("round-regular", InkFamily::kRound), "zero opacity uses normal input");
    for (const auto& invalid : std::vector<Json>{
             {{"roundComposition", "auto"}}, {{"roundComposition", false}}, {{"roundComposition", nullptr}},
             nullptr, Json::array(), {{"enabled", 1}}, {{"roundSkiaPreview", 0}}, {{"roundSkiaPreview", nullptr}}, {{"brushMode", "laser"}}, {{"color", "red"}},
             {{"color", "#12345g"}}, {{"opacity", 1.01}}, {{"opacity", nullptr}}, {{"opacity", -0.2}},
             {{"showDelayMs", -1}}, {{"showDelayMs", 1.5}}, {{"showDelayMs", 1001}}, {{"hideDelayMs", 1001}},
             {{"hideDelayMs", -1}}, {{"hideDelayMs", .5}}, {{"hideAfter", "commit"}},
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
    custom.all = custom.onLift = custom.systemRoundInk = true;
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
    timer.begin(500, 1000);
    check(!timer.reveal(1499) && timer.reveal(1500), "one-second reveal");
    timer.hold(11, 1500, 1000);
    check(timer.takeDue(2499).empty() && timer.takeDue(2500) == std::vector<std::uint32_t>{11},
          "one-second lift hold");
    std::optional<std::uint64_t> deadline;
    check(!inkPresentationComplete(6, 6, 500, 1000, deadline) &&
          !inkPresentationComplete(6, 6, 1499, 1000, deadline) &&
          inkPresentationComplete(6, 6, 1500, 1000, deadline), "one-second composition hold");
    deadline.reset();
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
    queuedPreview();
    std::cout << "Windows ink options, brush gating and preview timing passed.\n";
}
