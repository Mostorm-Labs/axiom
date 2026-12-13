#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <axiom/axiom.hpp>
#include <dwmapi.h>

#include <cmath>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
using axiom::Json;
constexpr auto source = 0x100000001ULL;
constexpr auto backdropColor = RGB(48, 53, 63);

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Json checked(axiom::Runtime& runtime, const Json& request) {
    auto args = request;
    auto command = args.at("command").get<std::string>();
    args.erase("command");
    return runtime.invoke(command, args).value;
}

void control(axiom::Runtime& runtime, Json payload) {
    payload["command"] = "control";
    require(!checked(runtime, payload).contains("pendingToken"), "control must be applied");
}

unsigned objects(axiom::Runtime& runtime) {
    return checked(runtime, {{"command", "state"}}).at("value").at("objects");
}

void draw(axiom::Runtime& runtime, unsigned serial, float y, float scale) {
    axiom_sample sample{};
    sample.source = source;
    sample.pointer = 0x100000000ULL + serial;
    sample.sequence = serial * 4;
    // The native input router expects the same monotonic epoch as its own collector.
    sample.timestamp_ns = GetTickCount64() * 1000000ULL;
    sample.x = 24 / scale;
    sample.y = y / scale;
    axiom_contact contact{};
    require(axiom_input_begin(runtime.handle(), &sample, 1, &contact) == AXIOM_OK, "contact down");
    if (serial == 1) {
        bool busy = false;
        try {
            runtime.invoke("control", {{"kind", "clearCanvas"}});
        } catch (const axiom::Error& error) {
            busy = error.status == AXIOM_BUSY;
        }
        require(busy, "clear waits for an active contact");
    }
    for (const auto x : {80.0F, 140.0F}) {
        sample.phase = x == 80 ? 1 : 2;
        sample.x = x / scale;
        ++sample.sequence;
        sample.timestamp_ns += 1000000;
        require(axiom_input_submit(runtime.handle(), &contact, &sample, 1) == AXIOM_OK, "contact move/up");
    }
}

struct Window {
    HWND handle = nullptr;
    ~Window() { if (handle) DestroyWindow(handle); }
};

void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    DwmFlush();
}

COLORREF desktopPixel(int x, int y) {
    const auto dc = GetDC(nullptr);
    const auto pixel = GetPixel(dc, x, y);
    ReleaseDC(nullptr, dc);
    return pixel;
}

template <typename Matches>
void expectCompositedPixel(axiom::Runtime& runtime, int x, int y, Matches matches,
                           const char* failure, DWORD waitMs) {
    const auto deadline = GetTickCount64() + waitMs;
    COLORREF pixel = CLR_INVALID;
    do {
        checked(runtime, {{"command", "frame"}, {"force", true}});
        pump();
        pixel = desktopPixel(x, y);
        if (pixel != CLR_INVALID && matches(pixel)) return;
        Sleep(15);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error(std::string(failure) + " at " + std::to_string(x) + "," +
                             std::to_string(y) + " sampled COLORREF " + std::to_string(pixel));
}

void expectPixel(axiom::Runtime& runtime, int x, int y, bool hasInk, DWORD waitMs = 1000) {
    expectCompositedPixel(runtime, x, y, [hasInk](COLORREF pixel) {
        return (pixel != backdropColor) == hasInk;
    }, hasInk ? "visible ink pixel" : "backdrop revealed through canvas", waitMs);
}

void expectSurface(axiom::Runtime& runtime, float width, float height) {
    const auto surface = runtime.state().at("surface");
    require(surface.at("available") && std::abs(surface.at("width").get<float>() - width) < 0.01F &&
            std::abs(surface.at("height").get<float>() - height) < 0.01F,
            "annotation surface keeps its pixel-to-document mapping across display changes");
}

bool isBrightBlue(COLORREF pixel) {
    return GetBValue(pixel) >= 175 && GetBValue(pixel) < 250 && GetGValue(pixel) >= 88 &&
        GetBValue(pixel) > GetGValue(pixel) + 42 && GetRValue(pixel) > 0 && GetRValue(pixel) < 48;
}

void expectBlueBeforeAxiomFrame(int x, int y, int farX) {
    const auto deadline = GetTickCount64() + 700;
    do {
        // Give the compositor time without dispatching the Axiom window's frame timer.
        DwmFlush();
        if (isBrightBlue(desktopPixel(x, y)) && isBrightBlue(desktopPixel(farX, y))) return;
        Sleep(10);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("the Windows preview paints a translucent bright blue trail before an Axiom frame");
}

struct WindowsInput {
    explicit WindowsInput(POINTER_INPUT_TYPE type = PT_TOUCH, UINT32 contacts = 2)
        : device(CreateSyntheticPointerDevice(type, contacts, POINTER_FEEDBACK_NONE)) {}
    ~WindowsInput() { if (device) DestroySyntheticPointerDevice(device); }

    HSYNTHETICPOINTERDEVICE device;

    void send(std::initializer_list<POINTER_TYPE_INFO> points) const {
        require(InjectSyntheticPointerInput(device, points.begin(), static_cast<UINT32>(points.size())),
                "inject Windows pointer input into the fixture");
        pump();
    }
};

POINTER_TYPE_INFO touchPoint(UINT id, int x, int y, POINTER_FLAGS flags) {
    POINTER_TYPE_INFO point{};
    point.type = PT_TOUCH;
    point.touchInfo.pointerInfo.pointerType = PT_TOUCH;
    point.touchInfo.pointerInfo.pointerId = id;
    point.touchInfo.pointerInfo.pointerFlags = flags;
    point.touchInfo.pointerInfo.ptPixelLocation = {
        x - GetSystemMetrics(SM_XVIRTUALSCREEN), y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
    return point;
}

POINTER_TYPE_INFO penPoint(int x, int y, POINTER_FLAGS flags) {
    POINTER_TYPE_INFO point{};
    point.type = PT_PEN;
    auto& pen = point.penInfo;
    pen.pointerInfo.pointerType = PT_PEN;
    pen.pointerInfo.pointerFlags = flags;
    pen.pointerInfo.ptPixelLocation = {x - GetSystemMetrics(SM_XVIRTUALSCREEN), y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
    pen.penMask = PEN_MASK_PRESSURE;
    pen.pressure = 512;
    return point;
}

template <typename Predicate>
void expectAfterMessages(Predicate matches, const char* failure) {
    const auto deadline = GetTickCount64() + 1200;
    do {
        pump();
        if (matches()) return;
        Sleep(10);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error(failure);
}

void verifyTouchInput(axiom::Runtime& runtime, HWND canvas, int x, int y, float scale, bool delegatedInk) {
    WindowsInput touch;
    require(touch.device != nullptr, "create an interactive Windows touch fixture");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    const int edge = static_cast<int>(std::lround(8 * scale));
    for (int stroke = 0; stroke < 3; ++stroke) {
        const int row = y + 45 + stroke * 45;
        require(WindowFromPoint({x + 32, row}) == canvas && WindowFromPoint({x + 200, row}) == canvas,
                "touch must land on this test's canvas");
        touch.send({touchPoint(0, x + 32, row, POINTER_FLAG_DOWN | contact)});
        expectAfterMessages([&] { return runtime.state().at("activeContacts") == 1; },
                            "Windows touch contact arrives before movement");
        for (const auto tip : {95, 168}) {
            touch.send({touchPoint(0, x + tip - 12, row, POINTER_FLAG_UPDATE | contact)});
            touch.send({touchPoint(0, x + tip, row, POINTER_FLAG_UPDATE | contact)});
            if (delegatedInk)
                expectAfterMessages([&] { return isBrightBlue(desktopPixel(x + tip - 5, row + edge)); },
                                    "native blue preview follows each confirmed touch stroke");
        }
        touch.send({touchPoint(0, x + 200, row, POINTER_FLAG_UP)});
        expectAfterMessages([&] { return objects(runtime) == static_cast<unsigned>(stroke + 1); },
                            "each touch stroke commits exactly once");
        if (delegatedInk)
            expectAfterMessages([&] { return !isBrightBlue(desktopPixel(x + 163, row + edge)); },
                                "committed touch strokes clear the native preview");
    }

    control(runtime, {{"kind", "clearCanvas"}});
    expectPixel(runtime, x + 90, y + 90, false);
    const auto fixedCamera = runtime.state().at("camera");
    const int row = y + 175;
    require(WindowFromPoint({x + 24, row}) == canvas && WindowFromPoint({x + 191, row}) == canvas,
            "both touches must land on this test's canvas");
    touch.send({touchPoint(0, x + 55, row, POINTER_FLAG_DOWN | contact),
                touchPoint(1, x + 145, row, POINTER_FLAG_DOWN | contact)});
    expectAfterMessages([&] { return runtime.state().at("activeContacts") == 2; },
                        "both touch contacts arrive for the pinch");
    touch.send({touchPoint(0, x + 70, row - 15, POINTER_FLAG_UPDATE | contact),
                touchPoint(1, x + 160, row - 15, POINTER_FLAG_UPDATE | contact)});
    require(runtime.state().at("camera") == fixedCamera, "dragging with two touches leaves the annotation camera fixed");
    touch.send({touchPoint(0, x + 24, row - 15, POINTER_FLAG_UPDATE | contact),
                touchPoint(1, x + 191, row - 15, POINTER_FLAG_UPDATE | contact)});
    require(runtime.state().at("camera") == fixedCamera, "pinching leaves the annotation camera fixed");
    touch.send({touchPoint(0, x + 24, row - 15, POINTER_FLAG_UP), touchPoint(1, x + 191, row - 15, POINTER_FLAG_UP)});
    expectAfterMessages([&] { return runtime.state().at("activeContacts") == 0 && objects(runtime) == 2; },
                        "the two touch contacts complete their brush strokes");
}

void verifyInkPresenter(HWND backdrop, int x, int y, bool bluePreview, bool brushUntilRelease) {
    for (const auto& options : {
             Json{{"windowsAnnotationInkPresenter", true}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", 1}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", true},
                  {"windowsAnnotationNativeInk", true}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", false},
                  {"windowsAnnotationInkPresenterBluePreview", true}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", true},
                  {"windowsAnnotationInkPresenterBluePreview", 1}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", false},
                  {"windowsAnnotationInkPresenterClearOnRelease", true}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsBoardInkPreview", true}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsInkPreview", {{"enabled", 1}}}},
             Json{{"windowsAnnotationOverlay", true}, {"windowsAnnotationInkPresenter", true},
                  {"windowsAnnotationInkPresenterClearOnRelease", 1}}}) {
        bool rejected = false;
        try {
            axiom::Runtime invalid({backdrop, {}, options});
        } catch (const axiom::Error& error) {
            rejected = error.status == AXIOM_REJECTED && std::string(error.what()).find("INVALID_ARGUMENT") != std::string::npos;
        }
        require(rejected, "InkPresenter requires the overlay and exclusive Boolean opt-in");
    }
    Json options = {{"windowsAnnotationOverlay", true}};
    if (bluePreview) options["windowsAnnotationInkPresenterBluePreview"] = true;
    if (brushUntilRelease) options["windowsAnnotationInkPresenterClearOnRelease"] = true;
    const bool clearsOnRelease = bluePreview || brushUntilRelease;
    axiom::Runtime runtime({backdrop, {}, options});
    require(checked(runtime, {{"command", "version"}}).at("features").value("windowsAnnotationInkPresenter", 0) == 1,
            "annotation session initializes Windows InkPresenter");
    const auto preview = runtime.readWindowsInkPreview();
    const auto& settings = preview.at("settings");
    if (!clearsOnRelease) {
        require(settings == Json{{"enabled", true}, {"brushMode", "round"}, {"color", "brush"},
                                 {"opacity", "brush"}, {"showDelayMs", 0}, {"hideAfter", "presented"},
                                 {"hideDelayMs", 0}}, "overlay alone selects the product defaults");
    }
    require(preview.at("status") == "ready" && settings.at("enabled") &&
            settings.at("hideAfter") == (clearsOnRelease ? "lift" : "presented") &&
            settings.at("color") == (bluePreview ? "#006eff" : "brush") &&
            settings.at("brushMode") == (clearsOnRelease ? "roundAndMarker" : "round"),
            "preserve annotation preview policy across the three host modes");
    const auto canvas = static_cast<HWND>(runtime.window());
    ShowWindow(backdrop, SW_SHOW);
    SetWindowPos(canvas, HWND_TOPMOST, x, y, 260, 220, SWP_SHOWWINDOW);
    SetForegroundWindow(canvas);
    // Match the round pen selected by the WPF annotation toolbar at startup.
    control(runtime, {{"kind", "preset"}, {"profileId", "round-regular"}, {"revision", 2}});
    const Json inkColor = bluePreview ? Json::array({0.86, 0.12, 0.09, 1.0})
                                      : Json::array({0.02, 0.46, 1.0, 1.0});
    control(runtime, {{"kind", "ink"}, {"color", inkColor}, {"size", 12}});
    expectPixel(runtime, x + 90, y + 52, false);

    WindowsInput touch;
    require(touch.device != nullptr, "create Windows Ink touch input");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    const auto isBlue = [bluePreview](COLORREF pixel) {
        return pixel != CLR_INVALID && GetBValue(pixel) > GetRValue(pixel) + 40 &&
               GetBValue(pixel) > GetGValue(pixel) + 35 &&
               (!bluePreview || (GetRValue(pixel) >= 6 && GetBValue(pixel) < 235));
    };
    const auto expectCommittedInk = [&](int row) {
        expectCompositedPixel(runtime, x + 105, row, [bluePreview](COLORREF pixel) {
            return pixel != backdropColor && (!bluePreview || GetRValue(pixel) > GetBValue(pixel) + 50);
        }, "the selected brush color is visible in the committed stroke", 1000);
    };
    const auto injectTouch = [&](int px, int py, POINTER_FLAGS flags) {
        const auto point = touchPoint(0, px, py, flags);
        return InjectSyntheticPointerInput(touch.device, &point, 1) != FALSE;
    };
    const auto moveTouch = [&](int row) {
        for (int tip = 48; tip <= 176; tip += 8) {
            if (!injectTouch(x + tip, row, POINTER_FLAG_UPDATE | contact)) return false;
            Sleep(8);
        }
        return true;
    };
    const auto waitForBlueWithoutOwner = [&](int row) {
        const auto deadline = GetTickCount64() + 900;
        do {
            DwmFlush();
            if (isBlue(desktopPixel(x + 154, row))) return true;
            Sleep(8);
        } while (GetTickCount64() < deadline);
        return false;
    };
    for (int stroke = 0; stroke != 3; ++stroke) {
        const int row = y + 52 + stroke * 45;
        require(WindowFromPoint({x + 45, row}) == canvas, "ink targets the SDK canvas");
        touch.send({touchPoint(0, x + 40, row, POINTER_FLAG_DOWN | contact)});
        expectAfterMessages([&] { return runtime.state().at("activeContacts") == 1; },
                            "Windows Ink reports its active stroke");
        bool busy = false;
        try {
            runtime.invoke("control", {{"kind", "clearCanvas"}});
        } catch (const axiom::Error& error) {
            busy = error.status == AXIOM_BUSY;
        }
        require(busy, "clear waits until Windows Ink lifts");

        // Join without dispatching owner window messages or calling frame.
        // The injected movement must still render in the native compositor.
        bool followed = false;
        std::thread writer([&] { followed = moveTouch(row) && waitForBlueWithoutOwner(row); });
        writer.join();
        require(followed, bluePreview ? "translucent blue follows input with a red brush selected and the Axiom owner blocked"
                                      : "Windows Ink follows input while the Axiom owner is blocked");
        require(objects(runtime) == static_cast<unsigned>(stroke), "wet ink has no canonical object");
        touch.send({touchPoint(0, x + 194, row, POINTER_FLAG_UP)});
        expectAfterMessages([&] { return objects(runtime) == static_cast<unsigned>(stroke + 1); },
                            "Windows Ink hands each completed stroke to Axiom exactly once");
        expectCommittedInk(row);
    }

    control(runtime, {{"kind", "undo"}});
    require(objects(runtime) == 2, "undo removes the latest Windows stroke from Axiom");
    expectPixel(runtime, x + 105, y + 142, false);
    control(runtime, {{"kind", "clearCanvas"}});
    require(objects(runtime) == 0, "clear removes the committed strokes");
    expectPixel(runtime, x + 105, y + 52, false);
    expectPixel(runtime, x + 105, y + 97, false);

    const auto first = y + 52;
    const auto next = y + 97;
    touch.send({touchPoint(0, x + 40, first, POINTER_FLAG_DOWN | contact)});
    expectAfterMessages([&] { return runtime.state().at("activeContacts") == 1; }, "start the rapid pair");
    bool firstCleared = false, firstRetained = false, nextFollowed = false;
    std::thread rapidPair([&] {
        if (!moveTouch(first) || !waitForBlueWithoutOwner(first) ||
            !injectTouch(x + 194, first, POINTER_FLAG_UP)) return;
        if (clearsOnRelease) {
            const auto deadline = GetTickCount64() + 900;
            do {
                DwmFlush();
                firstCleared = desktopPixel(x + 154, first) == backdropColor;
                if (firstCleared) break;
                Sleep(8);
            } while (GetTickCount64() < deadline);
        } else {
            Sleep(30);
        }
        if (!injectTouch(x + 40, next, POINTER_FLAG_DOWN | contact) || !moveTouch(next)) return;
        nextFollowed = waitForBlueWithoutOwner(next);
        firstRetained = isBlue(desktopPixel(x + 154, first));
    });
    rapidPair.join();
    require(nextFollowed, "the next stroke starts and follows before Axiom processes the previous Up");
    if (clearsOnRelease) {
        require(firstCleared && !firstRetained, "Windows removes the released stroke while Axiom is blocked");
    } else {
        require(firstRetained, "the finished Windows stroke stays visible before canonical presentation");
    }
    require(objects(runtime) == 0, "both Windows strokes render without an Axiom commit");
    touch.send({touchPoint(0, x + 194, next, POINTER_FLAG_UP)});
    expectAfterMessages([&] { return objects(runtime) == 2; }, "a rapid pair commits in order without loss");
    control(runtime, {{"kind", "undo"}});
    expectPixel(runtime, x + 105, next, false);
    expectCommittedInk(first);

    control(runtime, {{"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 6}});
    control(runtime, {{"kind", "ink"}, {"color", inkColor}, {"size", 12}});
    WindowsInput pen(PT_PEN, 1);
    require(pen.device != nullptr, "create synthetic Windows pen");
    const int penRow = y + 173;
    pen.send({penPoint(x + 40, penRow, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE)});
    pen.send({penPoint(x + 40, penRow, POINTER_FLAG_DOWN | contact)});
    expectAfterMessages([&] { return runtime.state().at("activeContacts") == 1; }, "Windows Ink receives pen down");
    bool penFollowed = false;
    std::thread penWriter([&] {
        for (int tip = 48; tip <= 176; tip += 8) {
            const auto point = penPoint(x + tip, penRow, POINTER_FLAG_UPDATE | contact);
            if (!InjectSyntheticPointerInput(pen.device, &point, 1)) return;
            Sleep(8);
        }
        penFollowed = waitForBlueWithoutOwner(penRow);
    });
    penWriter.join();
    require(penFollowed && objects(runtime) == 1, "pen preview also runs independently of Axiom");
    pen.send({penPoint(x + 194, penRow, POINTER_FLAG_UP | POINTER_FLAG_INRANGE)});
    pen.send({penPoint(x + 194, penRow, POINTER_FLAG_UPDATE)});
    expectAfterMessages([&] { return objects(runtime) == 2; }, "commit the pen stroke after a brush change");
    expectCommittedInk(penRow);
    require(runtime.close(), "close an InkPresenter overlay");
    std::cout << (clearsOnRelease ? "Windows Ink followed and cleared on release while Axiom was blocked. "
                                 : "Windows Ink followed with the Axiom owner blocked. ")
              << "Consecutive strokes, canonical color, undo, and clear passed.\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto monitor = MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO info{sizeof(info)};
        require(GetMonitorInfoW(monitor, &info), "find primary monitor");
        const int x = info.rcWork.left + 60;
        const int y = info.rcWork.top + 60;
        WNDCLASSW fixtureClass{};
        fixtureClass.hInstance = GetModuleHandleW(nullptr);
        fixtureClass.lpszClassName = L"AxiomAnnotationIntegrationFixture";
        fixtureClass.lpfnWndProc = DefWindowProcW;
        fixtureClass.hbrBackground = CreateSolidBrush(backdropColor);
        require(RegisterClassW(&fixtureClass), "register controlled backdrop");
        // Windows owns the class background brush until the test process exits.
        Window backdrop{CreateWindowExW(WS_EX_TOOLWINDOW, fixtureClass.lpszClassName, L"", WS_POPUP,
                                        x, y, 260, 220, nullptr, nullptr, fixtureClass.hInstance, nullptr)};
        require(backdrop.handle != nullptr, "create controlled backdrop");
        const std::string_view mode = argc == 2 ? argv[1] : "";
        if (mode == "--ink-presenter" || mode == "--blue-ink-preview" || mode == "--brush-until-release") {
            verifyInkPresenter(backdrop.handle, x, y, mode == "--blue-ink-preview", mode == "--brush-until-release");
            return 0;
        }
        bool invalidType = false;
        try {
            axiom::Runtime invalid({backdrop.handle, {}, {{"builtinFonts", false}, {"windowsAnnotationOverlay", 1}}});
        } catch (const axiom::Error& error) {
            invalidType = error.status == AXIOM_REJECTED && std::string(error.what()).find("INVALID_ARGUMENT") != std::string::npos;
        }
        require(invalidType, "overlay setting requires a Boolean");
        for (const auto& settings : {
                 Json{{"builtinFonts", false}, {"windowsAnnotationOverlay", true}, {"windowsAnnotationNativeInk", 1}},
                 Json{{"builtinFonts", false}, {"windowsAnnotationNativeInk", true}}}) {
            bool rejected = false;
            try {
                axiom::Runtime invalid({backdrop.handle, {}, settings});
            } catch (const axiom::Error& error) {
                rejected = error.status == AXIOM_REJECTED && std::string(error.what()).find("INVALID_ARGUMENT") != std::string::npos;
            }
            require(rejected, "native ink requires a Boolean and an annotation overlay");
        }
        {
            axiom::Runtime disabled({backdrop.handle, {}, {{"windowsAnnotationOverlay", true},
                {"windowsInkPreview", {{"enabled", false}}}}});
            require(disabled.readWindowsInkPreview().at("status") == "disabled",
                    "explicit preview disable applies to annotation");
            require(disabled.configureWindowsInkPreview({{"enabled", true}}).at("status") == "ready",
                    "re-enable annotation without replacing the host");
            require(disabled.close(), "close re-enabled annotation");
        }
        axiom::Runtime runtime({backdrop.handle, {},
                                {{"builtinFonts", false}, {"windowsAnnotationOverlay", true}, {"windowsAnnotationNativeInk", true}}});
        const auto canvas = static_cast<HWND>(runtime.window());
        const auto version = checked(runtime, {{"command", "version"}});
        require(version.at("features").value("windowsAnnotationOverlay", 0) == 1, "SDK advertises the annotation overlay");
        const auto nativeInk = version.at("features").value("windowsAnnotationNativeInk", -1);
        require(!version.at("features").contains("windowsAnnotationInkPresenter"),
                "the delegated comparison never enables a second ink presenter");
        require(nativeInk == 0 || nativeInk == 1, "an opted-in session reports whether native ink is available");
        require((GetWindowLongPtrW(canvas, GWL_STYLE) & (WS_POPUP | WS_CHILD | WS_VISIBLE)) == WS_POPUP,
                "canvas begins as a hidden top-level popup");
        require(GetWindow(canvas, GW_OWNER) == backdrop.handle, "SDK uses the supplied owner");
        require((GetWindowLongPtrW(canvas, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0, "canvas uses composition transparency");

        require(SetWindowPos(backdrop.handle, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE),
                "show controlled backdrop");
        UpdateWindow(backdrop.handle);
        pump();
        const auto empty = desktopPixel(x + 210, y + 170);
        require(empty == backdropColor, "verify the controlled backdrop color");
        require(SetWindowPos(canvas, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE),
                "show controlled overlay");
        require(axiom_input_source(runtime.handle(), source, 1) == AXIOM_OK, "register test pen source");
        expectPixel(runtime, x + 210, y + 170, false);
        require(WindowFromPoint({x + 210, y + 170}) == canvas, "transparent area still receives input");

        const float scale = static_cast<float>(GetDpiForWindow(canvas)) / 96.0F;
        control(runtime, {{"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 6}});
        control(runtime, {{"kind", "ink"}, {"color", {0.9, 0.2, 0.15, 1.0}}});
        draw(runtime, 1, 40, scale);
        expectPixel(runtime, x + 80, y + 40, true);
        expectPixel(runtime, x + 210, y + 170, false);

        for (const auto dpi : {120, 144, 192, 288}) {
            RECT suggested{x, y, x + 390, y + 330};
            SendMessageW(canvas, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
            expectSurface(runtime, 260 / scale, 220 / scale);
            expectPixel(runtime, x + 80, y + 40, true);
        }
        require(SetWindowPos(canvas, nullptr, 0, 0, 180, 140, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
                "simulate a smaller display surface");
        expectSurface(runtime, 180 / scale, 140 / scale);
        expectPixel(runtime, x + 80, y + 40, true);
        require(SetWindowPos(canvas, nullptr, 0, 0, 260, 220, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
                "restore the original display surface");
        expectSurface(runtime, 260 / scale, 220 / scale);

        control(runtime, {{"kind", "preset"}, {"profileId", "fountain-pen-v1"}, {"revision", 8}});
        draw(runtime, 2, 95, scale);
        control(runtime, {{"kind", "preset"}, {"profileId", "highlighter-compact-v1"}, {"revision", 1}});
        draw(runtime, 3, 148, scale);
        control(runtime, {{"kind", "preset"}, {"profileId", "laser-transient"}, {"revision", 2}});
        draw(runtime, 4, 175, scale);
        require(objects(runtime) == 3, "three ink objects and a transient laser");
        expectPixel(runtime, x + 76, y + 175, true);
        expectPixel(runtime, x + 76, y + 175, false, 2200);

        // Keep the eraser inside one fixture lane even on a high-DPI display.
        control(runtime, {{"kind", "eraser"}, {"mode", 1}, {"diameter", 12.0F / scale}});
        draw(runtime, 5, 40, scale);
        expectAfterMessages([&] { return objects(runtime) == 2; }, "object eraser removes a whole stroke");
        control(runtime, {{"kind", "undo"}});
        require(objects(runtime) == 3, "undo restores the erased stroke");
        control(runtime, {{"kind", "clearCanvas"}});
        require(objects(runtime) == 0, "clear removes all ink objects");
        expectPixel(runtime, x + 80, y + 40, false);
        control(runtime, {{"kind", "clearCanvas"}});
        control(runtime, {{"kind", "undo"}});
        require(objects(runtime) == 3, "one undo restores the full canvas even after clearing twice");
        control(runtime, {{"kind", "redo"}});
        require(objects(runtime) == 0, "redo clears the canvas again");

        control(runtime, {{"kind", "preset"}, {"profileId", "fountain-pen-v1"}, {"revision", 8}});
        control(runtime, {{"kind", "ink"}, {"color", {1.0, 0.0, 0.0, 1.0}}});
        SendMessageW(canvas, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(25, 80));
        SendMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(80, 80));
        SendMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(140, 80));
        const int trailEdgeY = y + 80 + static_cast<int>(std::lround(9 * scale));
        if (nativeInk == 1)
            expectBlueBeforeAxiomFrame(x + 65, trailEdgeY, x + 115);
        require(objects(runtime) == 0, "drawing previews do not create document objects");
        SendMessageW(canvas, WM_LBUTTONUP, 0, MAKELPARAM(155, 80));
        require(objects(runtime) == 1, "Windows input commits exactly one stroke");
        expectCompositedPixel(runtime, x + 65, y + 80, [](COLORREF pixel) {
            return GetRValue(pixel) > GetGValue(pixel) + 20 && GetRValue(pixel) > GetBValue(pixel) + 20;
        }, "only red ink remains after the commit", 1500);
        if (nativeInk == 1)
            expectCompositedPixel(runtime, x + 65, trailEdgeY, [](COLORREF pixel) { return !isBrightBlue(pixel); },
                "the enlarged trail clears when the committed stroke takes over", 1500);
        control(runtime, {{"kind", "clearCanvas"}});
        expectPixel(runtime, x + 65, y + 80, false);

        SendMessageW(canvas, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(25, 118));
        SendMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(105, 118));
        SendMessageW(canvas, WM_CANCELMODE, 0, 0);
        require(objects(runtime) == 0, "cancelling native input leaves the document unchanged");
        expectPixel(runtime, x + 70, y + 118, false);

        verifyTouchInput(runtime, canvas, x, y, scale, nativeInk == 1);
        const auto fixedCamera = runtime.state().at("camera");
        for (const auto& navigation : {
                 Json{{"kind", "pan"}, {"x", 30}, {"y", -20}},
                 Json{{"kind", "zoom"}, {"x", 60}, {"y", 50}, {"scale", 2}},
                 Json{{"kind", "fit"}}, Json{{"kind", "tool"}, {"value", 3}}}) {
            bool rejected = false;
            try {
                runtime.invoke("control", navigation);
            } catch (const axiom::Error& error) {
                rejected = error.status == AXIOM_REJECTED && std::string(error.what()) == "UNSUPPORTED";
            }
            require(rejected && runtime.state().at("camera") == fixedCamera,
                    "annotation controls reject camera navigation");
        }
        SendMessageW(canvas, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA), MAKELPARAM(x + 80, y + 80));
        SendMessageW(canvas, WM_MOUSEHWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(x + 80, y + 80));
        require(runtime.state().at("camera") == fixedCamera, "mouse wheel input leaves the annotation camera fixed");

        ShowWindow(canvas, SW_HIDE);
        for (const auto size : {SIZE{1280, 720}, SIZE{1920, 1080}, SIZE{2560, 1440}, SIZE{3840, 2160}}) {
            require(SetWindowPos(canvas, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
                    "resize the hidden canvas to a display resolution");
            expectSurface(runtime, size.cx / scale, size.cy / scale);
        }
        runtime.resize(400, 300, 2.0F);
        expectSurface(runtime, 800 / scale, 600 / scale);
        require(runtime.close(), "close overlay runtime");

        axiom::Runtime ordinary({backdrop.handle, {}, {{"builtinFonts", false}}});
        require((GetWindowLongPtrW(static_cast<HWND>(ordinary.window()), GWL_STYLE) & WS_CHILD) != 0,
                "regular SDK sessions still use an embedded child");
        bool rejected = false;
        try {
            ordinary.invoke("control", {{"kind", "clearCanvas"}});
        } catch (const axiom::Error& error) {
            rejected = error.status == AXIOM_REJECTED && std::string(error.what()) == "UNSUPPORTED";
        }
        require(rejected, "clear canvas is scoped to the overlay");
        control(ordinary, {{"kind", "pan"}, {"x", 30}, {"y", -20}});
        require(ordinary.state().at("camera").at("x") != 0, "ordinary canvases can still pan");
        control(ordinary, {{"kind", "zoom"}, {"x", 60}, {"y", 50}, {"scale", 2}});
        require(ordinary.state().at("camera").at("scale") == 2, "ordinary canvases can still zoom");
        require(ordinary.close(), "close ordinary runtime");
        std::cout << "Fixed annotation viewport, drawing handoff, cancellation, object eraser, and clear/undo/redo passed. "
                  << "Native ink capability: " << nativeInk << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
