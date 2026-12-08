#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <axiom/axiom.hpp>
#include <dwmapi.h>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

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

void expectBlueBeforeAxiomFrame(int x, int y) {
    const auto deadline = GetTickCount64() + 700;
    do {
        // Give the compositor time without dispatching the Axiom window's frame timer.
        DwmFlush();
        const auto pixel = desktopPixel(x, y);
        if (pixel != CLR_INVALID && GetBValue(pixel) > 110 && GetRValue(pixel) < 60) return;
        Sleep(10);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("the Windows preview paints a blue trail before an Axiom frame");
}
} // namespace

int main() {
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
        axiom::Runtime runtime({backdrop.handle, {},
                                {{"builtinFonts", false}, {"windowsAnnotationOverlay", true}, {"windowsAnnotationNativeInk", true}}});
        const auto canvas = static_cast<HWND>(runtime.window());
        const auto version = checked(runtime, {{"command", "version"}});
        require(version.at("features").value("windowsAnnotationOverlay", 0) == 1, "SDK advertises the annotation overlay");
        const auto nativeInk = version.at("features").value("windowsAnnotationNativeInk", -1);
        require(nativeInk == 0 || nativeInk == 1, "an opted-in session reports whether native ink is available");
        require((GetWindowLongPtrW(canvas, GWL_STYLE) & (WS_POPUP | WS_CHILD | WS_VISIBLE)) == WS_POPUP,
                "canvas begins as a hidden top-level popup");
        require(GetWindow(canvas, GW_OWNER) == backdrop.handle, "SDK uses the supplied owner");
        require((GetWindowLongPtrW(canvas, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0, "canvas uses composition transparency");

        ShowWindow(backdrop.handle, SW_SHOWNA);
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

        control(runtime, {{"kind", "eraser"}, {"mode", 1}});
        draw(runtime, 5, 40, scale);
        require(objects(runtime) == 2, "object eraser removes a whole stroke");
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
        if (checked(runtime, {{"command", "version"}}).at("features").at("windowsAnnotationNativeInk") == 1)
            expectBlueBeforeAxiomFrame(x + 65, y + 80);
        require(objects(runtime) == 0, "drawing previews do not create document objects");
        SendMessageW(canvas, WM_LBUTTONUP, 0, MAKELPARAM(155, 80));
        require(objects(runtime) == 1, "Windows input commits exactly one stroke");
        expectCompositedPixel(runtime, x + 65, y + 80, [](COLORREF pixel) {
            return GetRValue(pixel) > GetGValue(pixel) + 20 && GetRValue(pixel) > GetBValue(pixel) + 20;
        }, "only red ink remains after the commit", 1500);
        control(runtime, {{"kind", "clearCanvas"}});
        expectPixel(runtime, x + 65, y + 80, false);

        SendMessageW(canvas, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(25, 118));
        SendMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(105, 118));
        SendMessageW(canvas, WM_CANCELMODE, 0, 0);
        require(objects(runtime) == 0, "cancelling native input leaves the document unchanged");
        expectPixel(runtime, x + 70, y + 118, false);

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
        require(ordinary.close(), "close ordinary runtime");
        std::cout << "Annotation overlay, drawing handoff, cancellation, object eraser, and clear/undo/redo passed. "
                  << "Native ink capability: " << nativeInk << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
