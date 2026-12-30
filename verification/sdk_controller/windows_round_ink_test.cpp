#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <dcomp.h>
#include <wrl/client.h>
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

void checkQueuedCuts(const Fixture& host, POINT origin) {
    const auto settled = [&](unsigned objects) {
        const auto state = host.state();
        return state.at("pending").at("intents").empty() && state.at("objects") == objects &&
               state.at("lastCommit").at("presentedGeneration") == state.at("generation");
    };
    std::uint64_t time = GetTickCount64() * 1000000ULL;
    const auto stroke = [&](int x, int y, int dx, int dy) {
        for (int i = 0; i < 9; ++i) {
            time += 8000000;
            const axiom_native_sample sample{2, 1, time, float(x + i * dx), float(y + i * dy),
                .5F, 0, 0, i == 0 ? 0U : i == 8 ? 2U : 1U, 2, 1, 0};
            require(axiom_native_input(host.token, host.generation, &sample, 1) == AXIOM_NATIVE_OK,
                    "accept every sample without an intervening frame");
        }
    };
    const auto red = [&](int x, int y) { return hasRedInk(origin.x + x, origin.y + y); };
    host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 7}});
    host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
    stroke(40, 100, 40, 0);
    host.waitFor([&] { return settled(1) && red(120, 100) && red(200, 100) && red(280, 100); },
                 "establish visible round ink before cutting");
    const auto before = host.state().at("generation").get<std::string>();
    host.request({{"command", "control"}, {"kind", "tool"}, {"value", 2}});
    host.request({{"command", "control"}, {"kind", "eraser"}, {"mode", 2}, {"diameter", 24}});
    for (int i = 0; i < 3; ++i) {
        stroke(120 + 80 * i, 60, 0, 10);
        const auto state = host.state();
        require(state.at("generation") == before && state.at("pending").at("intents").size() == unsigned(i + 1),
                "queue three cuts in order without publishing on Up");
    }
    host.request({{"command", "control"}, {"kind", "tool"}, {"value", 0}});
    stroke(40, 180, 40, 0);
    require(host.state().at("pending").at("intents").size() == 4, "queue writing immediately behind cuts");
    host.waitFor([&] {
        return settled(2) && !red(120, 100) && !red(200, 100) && !red(280, 100) &&
               red(160, 100) && red(200, 180);
    }, "present all cuts, the surviving ink and the next stroke");
    require(host.state().at("generation") == std::to_string(std::stoull(before) + 4),
            "publish one operation per contact");
    const auto history = [&](const char* kind) { host.request({{"command", "control"}, {"kind", kind}}); };
    history("undo");
    host.waitFor([&] { return settled(1) && !red(200, 180); }, "undo writing first");
    history("undo");
    host.waitFor([&] { return settled(1) && red(280, 100) && !red(200, 100); }, "undo only the last cut");
    history("redo");
    host.waitFor([&] { return settled(1) && !red(280, 100); }, "redo the last cut");
    for (int i = 0; i < 4; ++i) history("undo");
    host.waitFor([&] { return settled(0) && !red(160, 100); }, "restore the empty fixture");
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
    void send(int left, int right, int y, POINTER_FLAGS flags, unsigned count = 2) const {
        require(count == 1 || count == 2, "only one or two touches can be injected");
        POINTER_TYPE_INFO points[2]{};
        for (unsigned i = 0; i < count; ++i) {
            auto& point = points[i];
            point.type = point.touchInfo.pointerInfo.pointerType = PT_TOUCH;
            point.touchInfo.pointerInfo.pointerId = i;
            point.touchInfo.pointerInfo.pointerFlags = flags;
            point.touchInfo.pointerInfo.ptPixelLocation = {
                (i == 0 ? left : right) - GetSystemMetrics(SM_XVIRTUALSCREEN), y - GetSystemMetrics(SM_YVIRTUALSCREEN)};
        }
        require(InjectSyntheticPointerInput(device, points, count) != FALSE, "inject touch contacts");
    }
};

void configureIdleInk(const Fixture& host, const Json& settings) {
    // The last contact can be up while InkPresenter is still drying its batch.
    host.waitFor([&] {
        const auto result = host.reply({{"command", "windowsInkPreview"}, {"action", "configure"},
                                        {"settings", settings}});
        if (result.value("code", "") == "BUSY") return false;
        require(result.at("ok") && result.at("value").at("status") == "ready", "configure Windows Ink");
        return true;
    }, "InkPresenter becomes configurable after the previous gesture");
}

bool hasBluePreview(int x, int y) {
    const auto dc = GetDC(nullptr);
    const auto pixel = GetPixel(dc, x, y);
    ReleaseDC(nullptr, dc);
    // The translucent blue overlay can be over white or the red Axiom brush.
    return pixel != CLR_INVALID && GetBValue(pixel) > GetGValue(pixel) + 40;
}

void checkFingerInk(const Fixture& host, int x, int y) {
    Touch touch;
    require(touch.device != nullptr, "create the touch device");
    require(WindowFromPoint({x, y}) == host.canvas, "touch targets the RNW child window");
    configureIdleInk(host, {{"color", "#0866ff"}, {"opacity", 0.48}});
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    const auto finger = [&](int dx, POINTER_FLAGS flags) {
        touch.send(x + dx, 0, y, flags, 1);
        host.pump();
    };
    finger(0, contact | POINTER_FLAG_DOWN);
    // Cross a chunk boundary, then stop with the contact still down.
    for (int dx = 2; dx <= 192; dx += 2) finger(dx, contact | POINTER_FLAG_UPDATE);
    Sleep(60);
    host.pump();
    const auto live = host.state();
    const bool blue = hasBluePreview(x + 112, y) && hasBluePreview(x + 180, y);
    const bool stopped = !hasBluePreview(x + 204, y);
    finger(192, POINTER_FLAG_UP);
    require(live.at("activeContacts") == 1 && live.at("objects") == 0,
            "one uncommitted finger contact reaches the board");
    require(blue, "the configured blue Ink preview is visible during a finger stroke");
    require(stopped, "a stationary finger has no lingering predicted extension");
    host.waitFor([&] {
        return host.state().at("objects") == 1 && host.state().at("activeContacts") == 0 &&
               hasRedInk(x + 112, y) && !hasBluePreview(x + 112, y);
    }, "finger lift leaves one red Axiom stroke and no temporary Ink");
    host.request({{"command", "control"}, {"kind", "undo"}});
    host.waitFor([&] { return host.state().at("objects") == 0 && !hasRedInk(x + 112, y); },
                 "one undo removes the entire finger stroke");

    finger(0, contact | POINTER_FLAG_DOWN);
    for (int dx = 8; dx <= 192; dx += 8) finger(dx, contact | POINTER_FLAG_UPDATE);
    host.waitFor([&] { return hasBluePreview(x + 112, y); }, "the stroke is visible before cancellation");
    // Interrupt the stroke with a host surface change. The stale Up from
    // the original contact must not commit on the replacement surface.
    require(axiom_native_resize(host.token, host.generation, 400, 260, 1) == AXIOM_NATIVE_OK,
            "resize cancels the active native stroke");
    finger(192, POINTER_FLAG_UP);
    host.waitFor([&] {
        return host.state().at("activeContacts") == 0 && host.state().at("objects") == 0 &&
               !hasBluePreview(x + 112, y) && !hasRedInk(x + 112, y);
    }, "cancel removes the overlay and Skia preview without a commit");
}

void checkBrushFollow(const Fixture& host, int x, int y) {
    Touch touch;
    require(touch.device != nullptr, "create touch device for brush changes");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 6}});
    configureIdleInk(host, {{"color", "brush"}, {"opacity", "brush"}});
    auto draw = [&](int width, double opacity, double alpha) {
        // Use the Demo's read / patch / setBrushConfig path on the same preset.
        auto config = host.request({{"command", "readInkBrush"}}).at("value");
        config["size"] = width;
        config["opacity"] = opacity;
        config["color"] = {1, 0, 0, alpha};
        host.request({{"command", "control"}, {"kind", "inkBrush"}, {"value", config}});
        host.pump();
        touch.send(x, 0, y, contact | POINTER_FLAG_DOWN, 1);
        for (int dx = 8; dx <= 64; dx += 8) {
            touch.send(x + dx, 0, y, contact | POINTER_FLAG_UPDATE, 1);
            host.pump();
        }
        // Stop the SDK owner here. At x+160 only the independent Ink layer
        // can have drawn over the white board.
        for (int dx = 72; dx <= 208; dx += 8) {
            touch.send(x + dx, 0, y, contact | POINTER_FLAG_UPDATE, 1);
            Sleep(8);
        }
        DwmFlush();
        DwmFlush();
        const auto dc = GetDC(nullptr);
        const auto center = GetPixel(dc, x + 160, y);
        int measured = 0;
        for (int dy = -16; dy <= 16; ++dy) {
            const auto pixel = GetPixel(dc, x + 160, y + dy);
            if (GetRValue(pixel) > GetGValue(pixel) + 30) ++measured;
        }
        ReleaseDC(nullptr, dc);
        touch.send(x + 208, 0, y, POINTER_FLAG_UP, 1);
        std::cout << "Round pen size " << width << " measured " << measured << " px, alpha "
                  << opacity * alpha << " measured " << (255 - GetGValue(center)) / 255.0 << std::endl;
        require(std::abs(measured - width) <= 1, "the accelerated stroke follows a changed brush width");
        require(GetRValue(center) > 245 && std::abs(GetGValue(center) - 255 * (1 - opacity * alpha)) <= 5,
                "the accelerated stroke follows brush alpha times opacity");
        host.waitFor([&] { return host.state().at("objects") == 1 && host.state().at("activeContacts") == 0; },
                     "commit the measured stroke");
        host.request({{"command", "control"}, {"kind", "undo"}});
        host.waitFor([&] { return host.state().at("objects") == 0 && !hasRedInk(x + 160, y); },
                     "clear the measurement lane between strokes");
    };
    draw(4, 1, 1);
    draw(20, .5, 1);
    draw(12, .5, .5);
}

void checkTouchNavigation(const Fixture& host, int x, int y) {
    Touch touch;
    require(touch.device != nullptr, "create the touch device");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    const auto before = host.state().at("camera").at("scale").get<double>();
    touch.send(x + 45, x + 125, y, contact | POINTER_FLAG_DOWN);
    host.waitFor([&] { return host.state().at("activeContacts") == 2; }, "both fingers reach Axiom");
    for (int step = 1; step <= 10; ++step) {
        touch.send(x + 45 - 2 * step, x + 125 + 5 * step, y, contact | POINTER_FLAG_UPDATE);
        host.pump();
        require(!hasBluePreview(x + 35, y) && !hasBluePreview(x + 145, y), "pinching never marks the board blue");
    }
    host.waitFor([&] { return host.state().at("camera").at("scale").get<double>() > before * 1.5; },
                 "pinching still zooms the RNW-style canvas");
    touch.send(x + 25, x + 175, y, POINTER_FLAG_UP);
    host.waitFor([&] { return host.state().at("activeContacts") == 0 && host.state().at("objects") == 0; },
                 "the touch gesture finishes without drawing");
    configureIdleInk(host, {{"color", "brush"}, {"opacity", "brush"}});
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
    // Re-enabling the presenter after Skia fallback updates its hit area asynchronously.
    host.pump();
    require(WindowFromPoint({x, y}) == host.canvas, "the configured pencil targets the child HWND");
    constexpr auto contact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    require(pen.send(x, y, POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE), "hover the pencil");
    host.pump();
    const auto down = GetTickCount64();
    require(pen.send(x, y, contact | POINTER_FLAG_DOWN), "touch down with the pencil");
    host.waitFor([&] { return host.state().at("activeContacts") == 1; },
                 "the configured pencil is in contact before testing its preview delay");
    const auto blue = [&] {
        const auto dc = GetDC(nullptr);
        const auto pixel = GetPixel(dc, x + 40, y);
        ReleaseDC(nullptr, dc);
        return pixel != CLR_INVALID && GetBValue(pixel) > GetRValue(pixel) + 40 &&
               GetRValue(pixel) > 55 && GetRValue(pixel) < 215;
    };
    // Multiple synthetic input calls can span the whole 200 ms delay on a
    // loaded desktop. Cross the sample point without sleeping between calls.
    for (int dx : {25, 60, 100}) {
        require(pen.send(x + dx, y, contact | POINTER_FLAG_UPDATE), "move the configured pencil");
    }
    DwmFlush();
    require(GetTickCount64() - down < 200, "sample the preview before its configured deadline");
    require(!blue(), "delay Windows Ink without dropping the beginning of the stroke");
    require(configure({{"enabled", false}}).value("code", "") == "BUSY", "a live gesture keeps its settings");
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

static void checkInkRecovery(const Fixture& host, const axiom_native_view& view) {
    // The normal Skia target remains usable if another visual temporarily
    // owns the topmost slot on this child HWND.
    Microsoft::WRL::ComPtr<IDCompositionDesktopDevice> blocker;
    Microsoft::WRL::ComPtr<IDCompositionTarget> topmost;
    require(SUCCEEDED(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&blocker))) &&
            SUCCEEDED(blocker->CreateTargetForHwnd(host.canvas, TRUE, &topmost)), "reserve the Ink target");
    std::uint64_t generation{};
    require(axiom_native_attach(host.token, &view, &generation) == AXIOM_NATIVE_OK,
            "the board attaches even if Ink is unavailable");
    const auto preview = [&] {
        return host.request({{"command", "windowsInkPreview"}, {"action", "read"}}).at("value");
    };
    require(preview().at("status") == "unavailable", "target conflict uses fallback");
    host.request({{"command", "control"}, {"kind", "zoom"}, {"x", 100}, {"y", 100}, {"scale", 0.3297}});
    const auto camera = host.state().at("camera");
    const auto count = host.state().at("objects");
    const auto configuration = host.request({{"command", "windowsInkPreview"}, {"action", "configure"},
        {"settings", {{"color", "#0866ff"}, {"opacity", 0.48}}}}).at("value").at("settings");
    const auto frame = [&] {
        require(axiom_native_frame(host.token, generation) == AXIOM_NATIVE_OK, "existing attachment stays valid");
    };
    frame();
    topmost.Reset();
    blocker.Reset();
    const auto contact = [&](std::uint32_t phase) {
        axiom_native_sample event{2, 42, GetTickCount64() * 1000000, 50.f, 80.f, .5F, 0, 0,
                                  phase, 2, 1, 0};
        require(axiom_native_input(host.token, generation, &event, 1) == AXIOM_NATIVE_OK,
                "the fallback contact keeps ownership");
    };
    contact(0);
    Sleep(300);
    frame();
    require(preview().at("status") == "unavailable", "recovery waits for a fallback stroke to end");
    contact(3);
    const auto deadline = GetTickCount64() + 1800;
    do {
        frame();
        if (preview().at("status") == "ready") break;
        Sleep(16);
    } while (GetTickCount64() < deadline);
    require(preview().at("status") == "ready" && preview().at("settings") == configuration,
            "the same board regains Ink and its overrides without resizing");
    require(host.state().at("camera") == camera && host.state().at("objects") == count,
            "recovery preserves camera and content");
    require(axiom_native_detach(host.token, generation) == AXIOM_NATIVE_OK, "detach recovered board");
}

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
        constexpr std::string_view options = "{}";
        require(axiom_native_create(options.data(), options.size(), nullptr, 0, host.token) == AXIOM_NATIVE_OK,
                "create the native SDK session");
        const axiom_native_view view{sizeof(view), AXIOM_NATIVE_ABI_VERSION, host.canvas, &host, 400, 260, 1};
        require(axiom_native_attach(host.token, &view, &host.generation) == AXIOM_NATIVE_OK, "attach to the child HWND");
        require(host.request({{"command", "version"}}).at("features").value("windowsRoundInk", 0) == 1,
                "the native SDK initializes Windows Ink for the child HWND without a host opt-in");
        const auto startup = host.request({{"command", "windowsInkPreview"}, {"action", "read"}}).at("value");
        require(startup.at("status") == "ready" && startup.at("settings") == Json{
                {"enabled", true}, {"brushMode", "round"}, {"color", "brush"}, {"opacity", "brush"},
                {"showDelayMs", 0}, {"hideAfter", "presented"}, {"hideDelayMs", 0},
                {"roundSkiaPreview", true}, {"roundComposition", "direct2d"}},
                "the native defaults match the ordinary board and annotation");
        const auto before = host.request({{"command", "windowsCanvasResolution"}, {"action", "read"}}).at("value");
        const auto resized = host.request({{"command", "windowsCanvasResolution"}, {"action", "set"},
            {"attachment", before.at("attachment")}, {"limit", 240}}).at("value");
        require(resized.at("renderWidth") == 369 && resized.at("renderHeight") == 240,
                "the Skia targets use the lower resolution on the same HWND");
        require(host.request({{"command", "version"}}).at("features").value("windowsRoundInk", 0) == 1,
                "the resolution switch keeps Windows Ink available");
        POINT cutOrigin{};
        ClientToScreen(host.canvas, &cutOrigin);
        checkQueuedCuts(host, cutOrigin);
        host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-regular"}, {"revision", 2}});
        host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
        host.pump();

        POINT origin{};
        ClientToScreen(host.canvas, &origin);
        const auto x = origin.x + 35, y = origin.y + 95;
        Pen pen;
        require(pen.device != nullptr, "create a synthetic pen");
        checkNativeStroke(host, pen, x, y);
        checkBrushFollow(host, x, y);
        host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}, {"opacity", 1}});
        configureIdleInk(host, {{"roundSkiaPreview", false}});
        checkFingerInk(host, x, y);
        checkTouchNavigation(host, x, y + 54);

        // Switch the live overlay in both directions on one attachment. Keep
        // Skia off so a missing system stroke cannot be masked by Axiom.
        host.request({{"command", "control"}, {"kind", "zoom"}, {"x", 100}, {"y", 100}, {"scale", 1}});
        const auto preview = [&] {
            return host.request({{"command", "windowsInkPreview"}, {"action", "read"}}).at("value").at("settings");
        };
        const auto direct = preview();
        configureIdleInk(host, {{"roundComposition", "inkPresenter"}});
        auto system = direct;
        system["roundComposition"] = "inkPresenter";
        require(preview() == system && system.at("roundSkiaPreview") == false, "only the round renderer changes");
        checkNativeStroke(host, pen, x, y);
        checkFingerInk(host, x, y);
        checkTouchNavigation(host, x, y + 54);
        configureIdleInk(host, {{"roundComposition", "direct2d"}});
        require(preview() == direct, "restore Direct2D with the same ink settings");
        checkNativeStroke(host, pen, x, y);
        const auto oldGeneration = host.generation;
        require(axiom_native_detach(host.token, oldGeneration) == AXIOM_NATIVE_OK, "detach the ink presenter and canvas");
        host.generation = 0;
        checkInkRecovery(host, view);
        require(axiom_native_attach(host.token, &view, &host.generation) == AXIOM_NATIVE_OK &&
                host.generation != oldGeneration, "reattach on the same native session");
        configureIdleInk(host, {{"color", "brush"}, {"opacity", "brush"}});
        host.request({{"command", "control"}, {"kind", "zoom"}, {"x", 100}, {"y", 100}, {"scale", 1}});
        require(axiom_native_frame(host.token, oldGeneration) == AXIOM_NATIVE_REJECTED, "reject the stale attachment");
        host.request({{"command", "control"}, {"kind", "preset"}, {"profileId", "round-handdrawn"}, {"revision", 6}});
        host.request({{"command", "control"}, {"kind", "ink"}, {"color", {1, 0, 0, 1}}, {"size", 14}});
        host.pump();
        configureIdleInk(host, {{"roundSkiaPreview", false}, {"hideAfter", "presented"}, {"hideDelayMs", 250}});
        checkNativeStroke(host, pen, x, y + 96);
        configureIdleInk(host, {{"hideDelayMs", 0}});
        checkPencilFallback(host, pen, x, y);
        checkConfiguredPreview(host, pen, x, y + 52);
        std::cout << "RNW-style round pens, blue finger preview, ink handoff, undo, touch zoom, reattach, and pencil fallback passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
