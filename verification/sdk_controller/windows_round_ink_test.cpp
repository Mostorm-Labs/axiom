#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <axiom/native.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
using Json = nlohmann::json;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Fixture {
    HWND parent = nullptr, canvas = nullptr;
    char token[33]{};
    std::uint64_t generation = 0;

    ~Fixture() {
        if (generation) axiom_native_detach(token, generation);
        if (token[0]) axiom_native_close(token);
        if (parent) DestroyWindow(parent);
    }

    static LRESULT CALLBACK input(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Fixture*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Fixture*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self && self->generation &&
            (message == WM_POINTERDOWN || message == WM_POINTERUPDATE || message == WM_POINTERUP)) {
            const auto id = GET_POINTERID_WPARAM(w);
            POINTER_INFO point{};
            if (!GetPointerInfo(id, &point)) return 0;
            auto position = point.ptPixelLocation;
            ScreenToClient(window, &position);
            const bool pen = point.pointerType == PT_PEN;
            const axiom_native_sample sample{pen ? 3ULL : 2ULL, id, GetTickCount64() * 1000000ULL,
                static_cast<float>(position.x), static_cast<float>(position.y), .5F, 0, 0,
                message == WM_POINTERDOWN ? 0U : message == WM_POINTERUP ? 2U : 1U,
                pen ? 2U : 1U, pen ? 1U : 0U, 0};
            axiom_native_input(self->token, self->generation, &sample, 1);
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }

    Json reply(Json request) const {
        const auto json = request.dump();
        axiom_native_buffer output = 0;
        require(axiom_native_call(token, json.data(), json.size(), nullptr, 0, &output) == AXIOM_NATIVE_OK,
                "call the native SDK");
        struct Release { axiom_native_buffer output; ~Release() { axiom_native_buffer_release(output); } } release{output};
        std::size_t size = 0;
        require(axiom_native_buffer_copy(output, nullptr, 0, &size) == AXIOM_NATIVE_BUFFER_TOO_SMALL, "read reply size");
        std::string reply(size, '\0');
        require(axiom_native_buffer_copy(output, reply.data(), size, &size) == AXIOM_NATIVE_OK, "read reply");
        return Json::parse(reply);
    }

    Json request(Json request) const {
        auto result = reply(std::move(request));
        if (!result.at("ok").get<bool>()) throw std::runtime_error(result.dump());
        return result;
    }

    Json state() const { return request({{"command", "state"}}).at("value"); }

    void pump() const {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        require(axiom_native_frame(token, generation) == AXIOM_NATIVE_OK, "present the native SDK frame");
        DwmFlush();
    }

    template <class Predicate> void waitFor(Predicate ready, const char* message) const {
        const auto deadline = GetTickCount64() + 1200;
        do {
            pump();
            if (ready()) return;
            Sleep(10);
        } while (GetTickCount64() < deadline);
        throw std::runtime_error(message);
    }
};

struct Pen {
    HSYNTHETICPOINTERDEVICE device = CreateSyntheticPointerDevice(PT_PEN, 1, POINTER_FEEDBACK_NONE);
    ~Pen() { if (device) DestroySyntheticPointerDevice(device); }

    bool send(int x, int y, POINTER_FLAGS flags) const {
        POINTER_TYPE_INFO point{};
        point.type = point.penInfo.pointerInfo.pointerType = PT_PEN;
        point.penInfo.pointerInfo.pointerFlags = flags;
        point.penInfo.pointerInfo.ptPixelLocation = {x - GetSystemMetrics(SM_XVIRTUALSCREEN),
                                                    y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
        point.penInfo.penMask = PEN_MASK_PRESSURE;
        point.penInfo.pressure = 512;
        return InjectSyntheticPointerInput(device, &point, 1) != FALSE;
    }
};

bool hasRedInk(int x, int y) {
    const auto dc = GetDC(nullptr);
    const auto pixel = GetPixel(dc, x, y);
    ReleaseDC(nullptr, dc);
    return pixel != CLR_INVALID && GetRValue(pixel) > GetGValue(pixel) + 55 &&
           GetRValue(pixel) > GetBValue(pixel) + 55;
}

void checkNativeStroke(const Fixture& host, const Pen& pen, int x, int y) {
    require(WindowFromPoint({x, y}) == host.canvas, "pen input targets the SDK child HWND");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    require(pen.send(x, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE), "hover over the child HWND");
    host.pump();
    require(pen.send(x, y, contact | POINTER_FLAG_DOWN), "press the round pen");
    host.pump();

    bool followed = false, stayedVisible = false;
    std::thread writer([&] {
        for (int dx = 8; dx <= 152; dx += 8) {
            if (!pen.send(x + dx, y, contact | POINTER_FLAG_UPDATE)) return;
            Sleep(8);
        }
        const auto deadline = GetTickCount64() + 650;
        do {
            DwmFlush();
            if ((followed = hasRedInk(x + 108, y))) break;
            Sleep(8);
        } while (GetTickCount64() < deadline);
        if (!pen.send(x + 152, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UP) ||
            !pen.send(x + 152, y, POINTER_FLAG_UPDATE)) return;
        for (int frame = 0; frame < 5; ++frame) {
            Sleep(20);
            DwmFlush();
            if (!hasRedInk(x + 108, y)) return;
        }
        stayedVisible = true;
    });
    writer.join();
    require(followed, "Windows Ink follows the round pen while the SDK owner thread is blocked");
    require(stayedVisible && host.state().at("objects") == 0, "released ink stays visible before the Axiom commit");
    host.waitFor([&] { return host.state().at("objects") == 1 && hasRedInk(x + 108, y); },
                 "the released stroke is committed once");
    host.request({{"command", "control"}, {"kind", "undo"}});
    host.waitFor([&] { return host.state().at("objects") == 0 && !hasRedInk(x + 108, y); },
                 "undo removes the full stroke and its temporary ink");
}

struct Touch {
    HSYNTHETICPOINTERDEVICE device = CreateSyntheticPointerDevice(PT_TOUCH, 2, POINTER_FEEDBACK_NONE);
    ~Touch() { if (device) DestroySyntheticPointerDevice(device); }
    void send(int left, int right, int y, POINTER_FLAGS flags) const {
        POINTER_TYPE_INFO points[2]{};
        for (unsigned i = 0; i < 2; ++i) {
            auto& point = points[i];
            point.type = point.touchInfo.pointerInfo.pointerType = PT_TOUCH;
            point.touchInfo.pointerInfo.pointerId = i;
            point.touchInfo.pointerInfo.pointerFlags = flags;
            point.touchInfo.pointerInfo.ptPixelLocation = {
                (i == 0 ? left : right) - GetSystemMetrics(SM_XVIRTUALSCREEN), y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
        }
        require(InjectSyntheticPointerInput(device, points, 2) != FALSE, "inject two touch contacts");
    }
};

void checkTouchNavigation(const Fixture& host, int x, int y) {
    Touch touch;
    require(touch.device != nullptr, "create the touch device");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    const auto before = host.state().at("camera").at("scale").get<double>();
    touch.send(x + 45, x + 125, y, contact | POINTER_FLAG_DOWN);
    host.waitFor([&] { return host.state().at("activeContacts") == 2; }, "both fingers reach Axiom");
    touch.send(x + 20, x + 170, y, contact | POINTER_FLAG_UPDATE);
    host.waitFor([&] { return host.state().at("camera").at("scale").get<double>() > before * 1.5; },
                 "pinching still zooms the RNW-style canvas");
    touch.send(x + 20, x + 170, y, POINTER_FLAG_UP);
    host.waitFor([&] { return host.state().at("activeContacts") == 0 && host.state().at("objects") == 0; },
                 "the touch gesture finishes without drawing");
}

void checkPencilFallback(const Fixture& host, const Pen& pen, int x, int y) {
    host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "pencil-compact-v1"}, {"revision", 2}});
    host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    require(pen.send(x, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE), "hover with the pencil selected");
    host.pump();
    require(pen.send(x, y, contact | POINTER_FLAG_DOWN), "press the pencil");
    host.pump();
    bool moved = false, nativeInkAppeared = false;
    std::thread writer([&] {
        for (int dx = 8; dx <= 152; dx += 8) {
            if (!pen.send(x + dx, y, contact | POINTER_FLAG_UPDATE)) return;
            Sleep(8);
        }
        moved = true;
        DwmFlush();
        nativeInkAppeared = hasRedInk(x + 108, y);
    });
    writer.join();
    host.pump();
    require(pen.send(x + 152, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UP), "release the pencil");
    require(pen.send(x + 152, y, POINTER_FLAG_UPDATE), "put the pencil out of range");
    host.waitFor([&] { return host.state().at("objects") == 1; }, "the fallback pencil still commits");
    require(moved && !nativeInkAppeared, "the textured pencil keeps its Skia preview");
}

void checkConfiguredPreview(const Fixture& host, const Pen& pen, int x, int y) {
    const auto configure = [&](Json settings) {
        return host.reply({{"command", "windowsInkPreview"}, {"action", "configure"},
                           {"settings", std::move(settings)}});
    };
    const auto read = [&] {
        return host.request({{"command", "windowsInkPreview"}, {"action", "read"}}).at("value");
    };
    const auto initial = read();
    require(initial.at("status") == "ready" && initial.at("settings").at("brushMode") == "round",
            "round pens are the default");
    require(configure({{"enabled", false}, {"opacity", 1.1}}).at("code") == "INVALID_ARGUMENT" &&
            read() == initial, "reject an invalid patch atomically");
    const auto before = host.state().at("lastCommit");
    const auto settings = configure({{"brushMode", "allInk"}, {"color", "#0000ff"}, {"opacity", 0.5},
                                     {"showDelayMs", 200}, {"hideAfter", "lift"}, {"hideDelayMs", 180}});
    require(settings.at("ok") && read() == settings.at("value") && host.state().at("lastCommit") == before,
            "changing a preview does not commit a document edit");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    require(pen.send(x, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE), "hover the pencil");
    host.pump();
    require(pen.send(x, y, contact | POINTER_FLAG_DOWN), "touch down with the pencil");
    host.pump();
    const auto blue = [&] {
        const auto dc = GetDC(nullptr);
        const auto pixel = GetPixel(dc, x + 40, y);
        ReleaseDC(nullptr, dc);
        return pixel != CLR_INVALID && GetBValue(pixel) > GetRValue(pixel) + 40 &&
               GetRValue(pixel) > 55 && GetRValue(pixel) < 215;
    };
    for (int dx = 10; dx <= 100; dx += 10) {
        require(pen.send(x + dx, y, contact | POINTER_FLAG_UPDATE), "move the configured pencil");
        Sleep(5);
    }
    DwmFlush();
    require(!blue(), "delay Windows Ink without dropping the beginning of the stroke");
    require(configure({{"enabled", false}}).at("code") == "BUSY", "a live gesture keeps its settings");
    Sleep(230);
    DwmFlush();
    require(blue(), "the delayed translucent preview appears while the owner is paused");
    require(pen.send(x + 100, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UP) &&
            pen.send(x + 100, y, POINTER_FLAG_UPDATE), "lift the pencil");
    Sleep(45);
    DwmFlush();
    require(blue(), "keep the released preview through the lift hold");
    Sleep(240);
    DwmFlush();
    require(!blue(), "the lift deadline is independent of the owner frame");
    host.waitFor([&] { return host.state().at("objects") == 2; }, "commit the full pencil stroke once");
    host.request({{"command", "control"}, {"kind", "undo"}});
    host.waitFor([&] { return host.state().at("objects") == 1; }, "undo just the latest pencil stroke");
    require(configure({{"enabled", false}}).at("value").at("status") == "disabled",
            "disable the native overlay without replacing the document");
    require(configure({{"enabled", true}}).at("value") == settings.at("value"), "preserve settings on re-enable");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2, "pass the installed native SDK assets directory");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        require(axiom_native_initialize(argv[1], std::char_traits<char>::length(argv[1])) == AXIOM_NATIVE_OK,
                "initialize the native SDK");
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.lpfnWndProc = Fixture::input;
        cls.lpszClassName = L"AxiomNativeInkChildFixture";
        require(RegisterClassW(&cls) != 0, "register the RNW-style input window");
        Fixture host;
        host.parent = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"Axiom native ink test", WS_POPUP | WS_VISIBLE,
                                      260, 100, 460, 300, nullptr, nullptr, instance, nullptr);
        require(host.parent != nullptr, "create the parent window");
        host.canvas = CreateWindowExW(0, cls.lpszClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                      12, 16, 400, 260, host.parent, nullptr, instance, &host);
        require(host.canvas != nullptr, "create the SDK child HWND");
        constexpr std::string_view options = R"({"builtinFonts":false,"windowsRoundInk":true})";
        require(axiom_native_create(options.data(), options.size(), nullptr, 0, host.token) == AXIOM_NATIVE_OK,
                "create the native SDK session");
        const axiom_native_view view{sizeof(view), AXIOM_NATIVE_ABI_VERSION, host.canvas, &host, 400, 260, 1};
        require(axiom_native_attach(host.token, &view, &host.generation) == AXIOM_NATIVE_OK, "attach to the child HWND");
        require(host.request({{"command", "version"}}).at("features").value("windowsRoundInk", 0) == 1,
                "the native SDK initializes Windows Ink for the child HWND");
        const auto before = host.request({{"command", "windowsCanvasResolution"}, {"action", "read"}}).at("value");
        const auto resized = host.request({{"command", "windowsCanvasResolution"}, {"action", "set"},
            {"attachment", before.at("attachment")}, {"limit", 240}}).at("value");
        require(resized.at("renderWidth") == 369 && resized.at("renderHeight") == 240,
                "the Skia targets use the lower resolution on the same HWND");
        require(host.request({{"command", "version"}}).at("features").value("windowsRoundInk", 0) == 1,
                "the resolution switch keeps Windows Ink available");
        host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-regular"}, {"revision", 2}});
        host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
        host.pump();

        POINT origin{};
        ClientToScreen(host.canvas, &origin);
        const auto x = origin.x + 35, y = origin.y + 95;
        Pen pen;
        require(pen.device != nullptr, "create a synthetic pen");
        checkNativeStroke(host, pen, x, y);
        checkTouchNavigation(host, x, y + 54);

        const auto oldGeneration = host.generation;
        require(axiom_native_detach(host.token, oldGeneration) == AXIOM_NATIVE_OK, "detach the ink presenter and canvas");
        require(axiom_native_attach(host.token, &view, &host.generation) == AXIOM_NATIVE_OK &&
                host.generation != oldGeneration, "reattach on the same native session");
        require(axiom_native_frame(host.token, oldGeneration) == AXIOM_NATIVE_REJECTED, "reject the stale attachment");
        host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 6}});
        host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
        checkNativeStroke(host, pen, x, y + 96);
        checkPencilFallback(host, pen, x, y);
        checkConfiguredPreview(host, pen, x, y + 52);
        std::cout << "RNW-style round pens, ink handoff, undo, touch zoom, reattach, and pencil fallback passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
