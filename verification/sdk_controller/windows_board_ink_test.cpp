#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>

#include <axiom/api.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <initializer_list>
#include <thread>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using Json = nlohmann::json;

void require(bool yes, const char* reason) {
    if (!yes) throw std::runtime_error(reason);
}

struct Window {
    HWND handle = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"Axiom board ink test", WS_POPUP | WS_VISIBLE,
                                   80, 100, 720, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ~Window() { if (handle) DestroyWindow(handle); }
};

struct Runtime {
    axiom_runtime handle{};
    Runtime(HWND parent, const wchar_t* assets,
            const char* startup = R"({"documentId":"0102030405060708090a0b0c0d0e0f10"})") {
        const axiom_options options{sizeof(axiom_options), AXIOM_ABI_VERSION, parent, assets, startup};
        require(axiom_create(&options, &handle, nullptr) == AXIOM_OK, "open an ordinary child canvas with Windows Ink");
    }
    ~Runtime() { if (handle) (void)axiom_abandon(handle); }
    Json call(Json request) const {
        const auto input = request.dump();
        axiom_buffer output{};
        require(axiom_call(handle, input.data(), input.size(), nullptr, 0, &output, nullptr) == AXIOM_OK, "call SDK");
        size_t size{};
        require(axiom_buffer_size(output, &size) == AXIOM_OK, "size SDK reply");
        std::string buffer(size, '\0');
        const auto status = axiom_buffer_copy(output, buffer.data(), size, nullptr);
        (void)axiom_buffer_release(output);
        require(status == AXIOM_OK, "copy SDK reply");
        auto result = Json::parse(buffer);
        if (!result.at("ok")) throw std::runtime_error(result.dump());
        return result;
    }
    void select(const std::string& profile) const {
        const auto presets = call({{"command", "presets"}});
        int revision = 0;
        for (const auto& preset : presets.at("value")) {
            if (preset.at("profileId") == profile) revision = (std::max)(revision, preset.at("revision").get<int>());
        }
        require(revision > 0, "SDK supplies the selected brush preset");
        call({{"command", "control"}, {"kind", "preset"}, {"profileId", profile}, {"revision", revision}});
        call({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 24}});
    }
};

struct Pen {
    Pen(const Pen&) = delete;
    Pen& operator=(const Pen&) = delete;
    explicit Pen(UINT id) : id(id) {
        require(device != nullptr, "create a synthetic Windows digitizer pen");
    }
    ~Pen() { DestroySyntheticPointerDevice(device); }
    void send(POINT position, POINTER_FLAGS flags) const {
        POINTER_TYPE_INFO input{};
        input.type = PT_PEN;
        auto& pen = input.penInfo;
        pen.pointerInfo.pointerType = PT_PEN;
        pen.pointerInfo.pointerId = id;
        pen.pointerInfo.ptPixelLocation = {position.x - GetSystemMetrics(SM_XVIRTUALSCREEN),
                                           position.y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
        pen.pointerInfo.pointerFlags = flags;
        pen.penMask = PEN_MASK_PRESSURE;
        pen.pressure = (flags & POINTER_FLAG_INCONTACT) ? 650 : 0;
        if (!InjectSyntheticPointerInput(device, &input, 1))
            throw std::runtime_error("inject pen " + std::to_string(id) + " error " + std::to_string(GetLastError()));
        Sleep(15);
    }
    void down(POINT position) const {
        send(position, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE);
        send(position, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
    }
    void move(POINT position) const {
        send(position, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
    }
    void up(POINT position) const { send(position, POINTER_FLAG_UP | POINTER_FLAG_INRANGE); }
    UINT id;
    HSYNTHETICPOINTERDEVICE device = CreateSyntheticPointerDevice(PT_PEN, 1, POINTER_FEEDBACK_NONE);
};

COLORREF color(POINT point) {
    auto dc = GetDC(nullptr);
    const auto value = GetPixel(dc, point.x, point.y);
    ReleaseDC(nullptr, dc);
    return value;
}

void pump() {
    MSG message{};
    // Continuous synthetic input can keep the queue nonempty. Give pixel
    // sampling a turn even while other contacts are writing.
    for (int i = 0; i < 16 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i)
        DispatchMessageW(&message);
}

template<class Condition>
void waitFor(const char* reason, Condition condition, bool dispatch = true) {
    const auto deadline = GetTickCount64() + 2000;
    do {
        if (dispatch) pump();
        DwmFlush();
        if (condition()) return;
        Sleep(15);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error(reason);
}

bool wetOnWhite(COLORREF pixel) {
    return abs(GetRValue(pixel) - 128) < 12 && abs(GetGValue(pixel) - 182) < 12 && GetBValue(pixel) > 240;
}
bool wetOnRed(COLORREF pixel) {
    return abs(GetRValue(pixel) - 128) < 20 && GetGValue(pixel) < 175 &&
           GetBValue(pixel) > 100 && GetBValue(pixel) < 225;
}
bool hasWindowsInk(COLORREF pixel) { return wetOnWhite(pixel) || wetOnRed(pixel); }
bool dryRed(COLORREF pixel) {
    return GetRValue(pixel) > 215 && GetRValue(pixel) > GetGValue(pixel) + 30 && GetRValue(pixel) > GetBValue(pixel) + 40;
}

void verifyDefaults(const wchar_t* assets) {
    Window parent;
    require(parent.handle, "create ordinary Win32 parent");
    const Json expected = {{"brushMode", "round"}, {"color", "brush"}, {"opacity", "brush"},
                           {"enabled", true}, {"hideAfter", "presented"}, {"hideDelayMs", 0}, {"showDelayMs", 0}};
    const Json read = {{"command", "windowsInkPreview"}, {"action", "read"}};
    {
        Runtime board(parent.handle, assets);
        const auto features = board.call({{"command", "version"}}).at("features");
        require(features.value("windowsBoardInkPreview", 0) == 1 && features.value("windowsInkPreview", 0) == 1,
                "documentId alone enables the Windows Ink board host");
        const auto initial = board.call(read).at("value");
        require(initial.at("status") == "ready" && initial.at("settings") == expected,
                "ordinary child HWND follows the round pen by default");
        board.select("round-regular");
        board.call({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, .5}}, {"size", 12}});
        board.call({{"command", "frame"}, {"force", true}});
        SetForegroundWindow(parent.handle);
        void* child{};
        require(axiom_window(board.handle, &child) == AXIOM_OK, "get child for default preview");
        POINT p{140, 150};
        ClientToScreen(static_cast<HWND>(child), &p);
        waitFor("default canvas receives input", [&] { return WindowFromPoint(p) == child; });
        Pen pen(1);
        pen.down(p);
        for (int step = 1; step <= 16; ++step) pen.move({p.x + step * 10, p.y});
        waitFor("without owner frames the Windows preview follows red at half opacity", [&] {
            const auto pixel = color({p.x + 80, p.y});
            return GetRValue(pixel) > 235 && abs(GetGValue(pixel) - 128) < 15 && abs(GetBValue(pixel) - 128) < 15;
        }, false);
        pen.up({p.x + 160, p.y});
        pen.send({p.x + 160, p.y}, POINTER_FLAG_UPDATE);
        waitFor("default stroke commits once", [&] {
            return board.call({{"command", "state"}}).at("value").at("objects") == 1;
        });
    }
    {
        Runtime board(parent.handle, assets, R"({"windowsInkPreview":{"enabled":false}})");
        struct Observer {
            axiom_runtime runtime;
            int calls = 0;
            Json value;
        } observer{board.handle, 0, nullptr};
        axiom_subscription subscription{};
        const auto receive = [](void* context, uint32_t kind, const char* data, size_t size, const uint8_t*, size_t count) -> int {
            auto& sink = *static_cast<Observer*>(context);
            if (kind != AXIOM_EVENT_INK_PREVIEW || count || axiom_dispatch_events(sink.runtime) != AXIOM_REENTRANT)
                return AXIOM_INTERNAL_ERROR;
            sink.value = Json::parse(data, data + size);
            return ++sink.calls == 1 ? AXIOM_BUSY : AXIOM_OK;
        };
        require(board.call({{"command", "version"}}).at("features").value("windowsInkPreviewEvents", 0) == 1,
                "preview event capability");
        require(axiom_subscribe(board.handle, AXIOM_EVENT_INK_PREVIEW, receive, &observer, &subscription) == AXIOM_OK &&
                subscription && !observer.calls, "only dispatch can call the preview listener");
        const auto disabled = board.call(read).at("value");
        require(axiom_dispatch_events(board.handle) == AXIOM_BUSY && axiom_dispatch_events(board.handle) == AXIOM_OK &&
                axiom_dispatch_events(board.handle) == AXIOM_OK && observer.calls == 2 && observer.value == disabled &&
                disabled.at("recoveryCount") == 0, "retry, reentry guard and deduplication");
        auto off = expected;
        off["enabled"] = false;
        require(disabled.at("status") == "disabled" && disabled.at("settings") == off,
                "disable acceleration at creation with a single setting");
        const auto enabled = board.call({{"command", "windowsInkPreview"}, {"action", "configure"},
                                         {"settings", {{"enabled", true}}}}).at("value");
        require(enabled.at("status") == "ready" && enabled.at("settings") == expected,
                "re-enable the same session with the SDK defaults");
        require(axiom_dispatch_events(board.handle) == AXIOM_OK && observer.calls == 3 && observer.value == enabled &&
                enabled.at("recoveryCount") == 0, "configure callback without an edit");
        require(axiom_unsubscribe(board.handle, subscription) == AXIOM_OK, "unsubscribe preview");
        board.call({{"command", "windowsInkPreview"}, {"action", "configure"}, {"settings", {{"enabled", false}}}});
        require(axiom_dispatch_events(board.handle) == AXIOM_OK && observer.calls == 3, "no events after unsubscribe");
    }
    {
        Runtime board(parent.handle, assets, R"({"windowsBoardInkPreview":true,"windowsInkReleaseHoldMs":80})");
        auto held = expected;
        held["hideDelayMs"] = 80;
        require(board.call(read).at("value").at("settings") == held,
                "the legacy enable switch does not select blue and an explicit hold still applies");
    }
    std::cout << "Board defaults, brush color and opacity, disable, re-enable and explicit hold passed.\n";
}

void useContrastPreview(const Runtime& board) {
    const auto changed = board.call({{"command", "windowsInkPreview"}, {"action", "configure"},
        {"settings", {{"color", "#006eff"}, {"opacity", .5}}}}).at("value");
    require(changed.at("status") == "ready" && changed.at("settings").at("color") == "#006eff" &&
            changed.at("settings").at("opacity") == .5, "explicit calibration settings are honored");
}

void verifyPens(const wchar_t* assets) {
    Window parent;
    Runtime board(parent.handle, assets);
    useContrastPreview(board);
    void* child{};
    require(axiom_window(board.handle, &child) == AXIOM_OK, "get the SDK-owned child HWND");
    const auto hwnd = static_cast<HWND>(child);
    require(GetParent(hwnd) == parent.handle && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD),
            "ink board retains the normal child window");
    ShowWindow(parent.handle, SW_SHOW);
    SetForegroundWindow(parent.handle);
    SetFocus(hwnd);
    board.select("round-handdrawn");
    board.call({{"command", "frame"}, {"force", true}});
    const auto at = [hwnd](long x, long y) {
        POINT point{x, y};
        ClientToScreen(hwnd, &point);
        return point;
    };
    const std::array lanes{85L, 170L, 260L, 345L};
    const auto colorsMatch = [&](auto expected) {
        for (std::size_t i = 0; i < lanes.size(); ++i) {
            if (!expected(i, color(at(300, lanes[i])))) return false;
        }
        return true;
    };
    const auto objects = [&] { return board.call({{"command", "state"}}).at("value").at("objects").get<int>(); };
    waitFor("initial canvas is visible", [&] { return color(at(300, lanes[0])) == RGB(255,255,255); });

    std::array<Pen, 4> pens{Pen(1), Pen(2), Pen(3), Pen(4)};
    constexpr long extendedEnd = 570;
    const auto tail = at(535, lanes[0]);
    std::atomic<bool> extendFirst{};
    std::atomic<std::size_t> release{};
    std::atomic<std::size_t> released{};
    std::atomic<bool> injectionFailed{};
    std::exception_ptr injectionError;
    // Keep each contact down while the fixture observes the compositor and while
    // it checks that a different contact committed exactly once.
    std::jthread writer([&](std::stop_token stop) {
        try {
            for (std::size_t i = 0; i < pens.size(); ++i) pens[i].down(at(140, lanes[i]));
            for (long x = 168; x <= 490 && !stop.stop_requested(); x += 20) {
                for (std::size_t i = 0; i < pens.size(); ++i) pens[i].move(at(x, lanes[i]));
            }
            std::size_t done = 0;
            long firstEnd = 490;
            for (long shift = 0; !stop.stop_requested() && done < pens.size(); shift = 1 - shift) {
                if (done < release.load()) {
                    const auto end = at(done == 0 ? extendedEnd : 490, lanes[done]);
                    pens[done].up(end);
                    pens[done].send(end, POINTER_FLAG_UPDATE);
                    released.store(++done);
                }
                if (done == 0 && extendFirst.load()) firstEnd = (std::min)(firstEnd + 10, extendedEnd);
                for (std::size_t i = done; i < pens.size(); ++i) {
                    const long end = i == 0 ? firstEnd : 490;
                    pens[i].move(at(end + shift, lanes[i]));
                }
            }
        } catch (...) {
            injectionError = std::current_exception();
            injectionFailed.store(true);
        }
    });
    const auto injectionOk = [&] {
        if (injectionFailed.load()) std::rethrow_exception(injectionError);
    };
    waitFor("four 50% blue strokes on the independent Ink thread", [&] {
        injectionOk();
        return colorsMatch([](auto, auto pixel) { return wetOnWhite(pixel); });
    }, false);
    std::cout << "Four pens paint in blue with the SDK owner paused.\n";
    waitFor("Axiom draws the same four live strokes under Windows Ink", [&] {
        injectionOk();
        return objects() == 0 && colorsMatch([](auto, auto pixel) { return wetOnRed(pixel); });
    });
    std::cout << "Axiom previews the same four contacts while Windows Ink is visible.\n";

    extendFirst.store(true);
    waitFor("the first pen paints a tail while the SDK owner is paused", [&] {
        injectionOk();
        return wetOnWhite(color(tail));
    }, false);
    std::size_t previouslyLifted = 0;
    for (const std::size_t lifted : {1U, 3U, 4U}) {
        release.store(lifted);
        waitFor("digitizer delivered pen up", [&] {
            injectionOk();
            return released.load() >= lifted;
        }, false);
        // Keep Axiom paused across several compositor frames after Up.
        for (int frame = 0; frame < 4; ++frame) {
            DwmFlush();
            if (lifted == 1) {
                // The newest part of the first stroke exists only in Windows Ink.
                require(wetOnWhite(color(tail)), "pen up exposed a blank tail before Axiom presented it");
            }
            for (std::size_t i = previouslyLifted; i < lifted; ++i) {
                require(hasWindowsInk(color(at(300, lanes[i]))), "a released pen retired while the SDK owner was paused");
            }
        }
        const auto visuals = [&] {
            injectionOk();
            // The new canonical frame can replace Axiom's transient red
            // preview before the other pens send their next visible move.
            return colorsMatch([&](auto i, auto pixel) { return i < lifted ? dryRed(pixel) : hasWindowsInk(pixel); });
        };
        waitFor("lift commits and retires only the presented pens", [&] {
            const auto tailColor = color(tail);
            require(wetOnWhite(tailColor) || wetOnRed(tailColor) || dryRed(tailColor),
                    "blank pixel during the Windows Ink to Axiom handoff");
            return objects() == static_cast<int>(lifted) && dryRed(tailColor) && visuals();
        });
        previouslyLifted = lifted;
    }
    writer.join();
    std::cout << "Pen-up kept the unpresented tail visible. Four pens committed once, including two releases before one Axiom frame.\n";

    const auto verifyAxiomBrush = [&](const char* profile, UINT id, long lane, int expectedObjects) {
        board.select(profile);
        Pen pen(id);
        pen.down(at(140, lane));
        pump();
        for (long x = 160; x <= 450; x += 15) pen.move(at(x, lane));
        DwmFlush();
        if (color(at(300, lane)) != RGB(255,255,255))
            throw std::runtime_error(std::string(profile) + " drew a preview with Axiom paused");
        pen.up(at(450, lane));
        pen.send(at(450, lane), POINTER_FLAG_UPDATE);
        waitFor("unaccelerated brush still commits once", [&] { return objects() == expectedObjects; });
    };
    verifyAxiomBrush("fountain-pen-v1", 5, 400, 5);
    verifyAxiomBrush("pencil-compact-v1", 6, 450, 6);
    std::cout << "Fountain pen and pencil use Axiom input and each commit once.\n";
    const auto changed = board.call({{"command", "windowsInkPreview"}, {"action", "configure"},
        {"settings", {{"color", "brush"}, {"opacity", .25}, {"brushMode", "allInk"}, {"hideDelayMs", 40}}}});
    require(changed.at("value").at("settings").at("hideAfter") == "presented" && objects() == 6,
            "updating the board preview preserves handoff policy and document content");

    require(axiom_close(board.handle) == AXIOM_OK, "close board after the input handoff");
    board.handle = 0;
}
struct TouchContact {
    UINT id;
    POINT location;
    POINTER_FLAGS flags;
};

void touch(std::initializer_list<TouchContact> contacts, bool dispatch = true) {
    std::array<POINTER_TOUCH_INFO, 4> frame{};
    std::size_t i = 0;
    for (const auto& contact : contacts) {
        auto& value = frame.at(i++);
        const auto p = contact.location;
        value.pointerInfo.pointerType = PT_TOUCH;
        value.pointerInfo.pointerId = contact.id;
        value.pointerInfo.ptPixelLocation = p;
        value.pointerInfo.pointerFlags = contact.flags;
        value.touchMask = TOUCH_MASK_CONTACTAREA;
        value.rcContact = {p.x - 3, p.y - 3, p.x + 3, p.y + 3};
    }
    if (!InjectTouchInput(static_cast<UINT32>(contacts.size()), frame.data()))
        throw std::runtime_error("inject touch frame error " + std::to_string(GetLastError()));
    Sleep(18);
    if (dispatch) pump();
}

void verifyTouch(const wchar_t* assets) {
    Window parent;
    Runtime board(parent.handle, assets);
    useContrastPreview(board);
    void* child{};
    require(axiom_window(board.handle, &child) == AXIOM_OK, "get touch canvas HWND");
    const auto hwnd = static_cast<HWND>(child);
    SetForegroundWindow(parent.handle);
    SetFocus(hwnd);
    board.select("round-handdrawn");
    board.call({{"command", "frame"}, {"force", true}});
    const auto at = [hwnd](long x, long y) {
        POINT p{x, y};
        ClientToScreen(hwnd, &p);
        return p;
    };
    const auto state = [&] { return board.call({{"command", "state"}}).at("value"); };
    const auto objects = [&] { return state().at("objects").get<int>(); };
    constexpr auto down = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    constexpr auto move = POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    constexpr auto up = POINTER_FLAG_UP;
    waitFor("touch hit test reaches the canvas", [&] { return WindowFromPoint(at(275, 220)) == hwnd; });
    // Let the separate InkDesktopHost register its input hit area after the HWND is visible.
    for (int i = 0; i < 6; ++i) {
        DwmFlush();
        Sleep(20);
        pump();
    }
    require(InitializeTouchInjection(4, TOUCH_FEEDBACK_NONE), "initialize touch digitizer");

    const auto previousScale = state().at("camera").at("scale").get<double>();
    touch({{0, at(275, 220), down}, {1, at(445, 220), down}});
    for (long step = 1; step <= 14; ++step) {
        const auto spread = 5 * step;
        touch({{0, at(275 - spread, 220), move}, {1, at(445 + spread, 220), move}});
        DwmFlush();
        require(color(at(250, 220)) == RGB(255,255,255) && color(at(470, 220)) == RGB(255,255,255),
                "a two-finger gesture must not display blue ink");
    }
    touch({{0, at(205, 220), up}, {1, at(515, 220), up}});
    waitFor("two fingers still zoom through the Axiom gesture path", [&] {
        return state().at("camera").at("scale").get<double>() > previousScale * 1.2 && objects() == 0;
    });
    std::cout << "Two fingers zoom without drawing or committing a stroke.\n";

    const auto single = at(260, 110);
    touch({{0, at(140, 110), down}});
    for (long x = 150; x <= 320; x += 10) touch({{0, at(x, 110), move}});
    try {
        waitFor("finger stroke admitted by Axiom is visible in Windows Ink", [&] {
            touch({{0, at(320, 110), move}});
            return objects() == 0 && hasWindowsInk(color(single));
        });
    } catch (...) {
        std::cerr << "Touch preview pixel " << color(single) << ", objects " << objects() << '\n';
        touch({{0, at(320, 110), up}});
        throw;
    }

    // Keep the digitizer active on another thread while the SDK owner is paused.
    constexpr long firstEnd = 610;
    const auto extension = at(550, 110);
    require(color(extension) == RGB(255,255,255), "touch extension starts on the blank canvas");
    std::atomic<bool> touchInjectionFailed{};
    std::exception_ptr touchInjectionError;
    {
        std::jthread extensionWriter([&](std::stop_token stop) {
            try {
                for (long x = 330; x <= firstEnd && !stop.stop_requested(); x += 10)
                    touch({{0, at(x, 110), move}}, false);
                while (!stop.stop_requested()) touch({{0, at(firstEnd, 110), move}}, false);
            } catch (...) {
                touchInjectionError = std::current_exception();
                touchInjectionFailed.store(true);
            }
        });
        try {
            waitFor("admitted touch continues painting with the SDK owner paused", [&] {
                if (touchInjectionFailed.load()) std::rethrow_exception(touchInjectionError);
                return hasWindowsInk(color(extension));
            }, false);
        } catch (...) {
            std::cerr << "Touch while owner paused, previous " << color(single)
                      << ", expected extension " << color(extension) << '\n';
            throw;
        }
        waitFor("touch digitizer reaches its final hold position", [&] {
            if (touchInjectionFailed.load()) std::rethrow_exception(touchInjectionError);
            return hasWindowsInk(color(at(firstEnd - 8, 110)));
        }, false);
    }
    std::cout << "Admitted touch continues painting with the SDK owner paused.\n";
    pump();

    // With the first touch classified as ink, Axiom admits additional fingers
    // as concurrent strokes rather than starting a pinch.
    touch({{0, at(firstEnd, 110), move}, {1, at(140, 240), down}, {2, at(140, 365), down}});
    for (long x = 150; x <= 440; x += 10) {
        touch({{0, at(firstEnd + (x / 10) % 2, 110), move}, {1, at(x, 240), move}, {2, at(x, 365), move}});
    }
    const auto second = at(260, 240), third = at(260, 365);
    waitFor("all three finger strokes display the Windows Ink preview", [&] {
        touch({{0, at(firstEnd, 110), move}, {1, at(440, 240), move}, {2, at(440, 365), move}});
        return objects() == 0 && hasWindowsInk(color(single)) && hasWindowsInk(color(second)) && hasWindowsInk(color(third));
    });
    touch({{0, at(firstEnd, 110), up}, {1, at(440, 240), move}, {2, at(440, 365), move}});
    waitFor("one finger lifts while the other two remain live", [&] {
        touch({{1, at(440, 240), move}, {2, at(440, 365), move}});
        return objects() == 1 && dryRed(color(single)) && hasWindowsInk(color(second)) && hasWindowsInk(color(third));
    });
    touch({{1, at(440, 240), up}, {2, at(441, 365), move}});
    waitFor("second finger lifts while the last remains live", [&] {
        touch({{2, at(441, 365), move}});
        return objects() == 2 && dryRed(color(second)) && hasWindowsInk(color(third));
    });
    touch({{2, at(441, 365), up}});
    waitFor("all finger strokes commit once", [&] {
        return objects() == 3 && dryRed(color(third));
    });
    std::cout << "Three finger strokes preview and commit independently.\n";
    require(axiom_close(board.handle) == AXIOM_OK, "close touch canvas");
    board.handle = 0;
}
} // namespace

int wmain(int argc, wchar_t* argv[]) {
    try {
        require(argc == 2, "provide the installed SDK assets directory");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        verifyDefaults(argv[1]);
        verifyPens(argv[1]);
        verifyTouch(argv[1]);
        std::cout << "Windows Ink and Axiom concurrent preview, multi-contact lifetimes, touch gestures, and brush gating passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
