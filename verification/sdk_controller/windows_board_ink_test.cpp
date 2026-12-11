#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>

#include <axiom/api.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <exception>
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
    Runtime(HWND parent, const wchar_t* assets) {
        const axiom_options options{sizeof(axiom_options), AXIOM_ABI_VERSION, parent, assets,
            R"({"windowsBoardInkPreview":true,"builtinFonts":false})"};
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
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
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
bool dryRed(COLORREF pixel) {
    return GetRValue(pixel) > 215 && GetRValue(pixel) > GetGValue(pixel) + 30 && GetRValue(pixel) > GetBValue(pixel) + 40;
}

void verify(const wchar_t* assets) {
    Window parent;
    require(parent.handle, "create ordinary Win32 parent");
    Runtime board(parent.handle, assets);
    const auto features = board.call({{"command", "version"}}).at("features");
    require(features.value("windowsBoardInkPreview", 0) == 1, "ordinary HWND initializes Windows Ink preview");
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
    const auto sampleA = at(300, 130), sampleB = at(300, 290);
    const auto objects = [&] { return board.call({{"command", "state"}}).at("value").at("objects").get<int>(); };
    waitFor("initial canvas is visible", [&] { return color(sampleA) == RGB(255,255,255); });

    Pen first(1), second(2);
    std::atomic<unsigned> release{};
    std::atomic<bool> injectionFailed{};
    std::exception_ptr injectionError;
    // Continue reporting both physical contacts even while the fixture's SDK
    // owner is blocked. An idle synthetic digitizer can time out and lift.
    std::jthread writer([&](std::stop_token stop) {
        try {
            first.down(at(140, 130));
            second.down(at(140, 290));
            for (long x = 168; x <= 490 && !stop.stop_requested(); x += 20) {
                first.move(at(x, 130));
                second.move(at(x, 290));
            }
            bool firstUp = false;
            for (long shift = 0; !stop.stop_requested(); shift = 1 - shift) {
                const auto requested = release.load();
                if (!firstUp && requested >= 1) {
                    first.up(at(490, 130));
                    first.send(at(490, 130), POINTER_FLAG_UPDATE);
                    firstUp = true;
                }
                if (requested >= 2) {
                    second.up(at(540, 290));
                    second.send(at(540, 290), POINTER_FLAG_UPDATE);
                    return;
                }
                if (!firstUp) first.move(at(490 + shift, 130));
                second.move(at((firstUp ? 540 : 490) + shift, 290));
            }
        } catch (...) {
            injectionError = std::current_exception();
            injectionFailed.store(true);
        }
    });
    const auto injectionOk = [&] {
        if (injectionFailed.load()) std::rethrow_exception(injectionError);
    };
    try {
        waitFor("both 50% blue strokes are visible with the SDK owner paused", [&] {
            injectionOk();
            return wetOnWhite(color(sampleA)) && wetOnWhite(color(sampleB));
        }, false);
    } catch (...) {
        std::cerr << "blue probe pixels " << color(sampleA) << ", " << color(sampleB) << '\n';
        throw;
    }
    std::cout << "Both pens paint in blue with the SDK owner paused.\n";
    try {
        waitFor("Axiom draws on both live paths underneath Windows Ink", [&] {
            injectionOk();
            return objects() == 0 && wetOnRed(color(sampleA)) && wetOnRed(color(sampleB));
        });
    } catch (...) {
        std::cerr << "composited pixels " << color(sampleA) << ", " << color(sampleB) << '\n';
        std::cerr << board.call({{"command", "state"}}).at("value").dump() << '\n';
        throw;
    }
    std::cout << "Axiom previews both contacts while Windows Ink is visible.\n";
    release.store(1);
    try {
        waitFor("first release clears just its preview, before SDK service", [&] {
            injectionOk();
            return dryRed(color(sampleA)) && wetOnRed(color(sampleB));
        }, false);
    } catch (...) {
        std::cerr << "first release pixels " << color(sampleA) << ", " << color(sampleB) << '\n';
        throw;
    }
    waitFor("first release committed one object, second remains live", [&] {
        injectionOk();
        return objects() == 1 && dryRed(color(sampleA)) && wetOnRed(color(sampleB));
    });
    release.store(2);
    waitFor("second release commits one more object", [&] {
        injectionOk();
        return objects() == 2 && dryRed(color(sampleA)) && dryRed(color(sampleB));
    });
    writer.join();

    std::cout << "Each released pen cleared and committed independently.\n";

    board.select("fountain-pen-v1");
    Pen third(3);
    const auto fountain = at(300, 210);
    third.down(at(140, 210));
    pump();
    for (long x = 160; x <= 450; x += 15) third.move(at(x, 210));
    try {
        waitFor("fountain pen has a blue preview", [&] { return wetOnWhite(color(fountain)); }, false);
    } catch (...) {
        std::cerr << "fountain pixel " << color(fountain) << '\n';
        std::cerr << board.call({{"command", "readInkBrush"}}).dump() << '\n';
        std::cerr << board.call({{"command", "version"}}).at("features").dump() << '\n';
        throw;
    }
    third.up(at(450, 210));
    third.send(at(450, 210), POINTER_FLAG_UPDATE);
    waitFor("fountain pen commits once", [&] { return objects() == 3; });

    board.select("pencil-compact-v1");
    Pen fourth(4);
    const auto pencil = at(300, 365);
    fourth.down(at(140, 365));
    pump();
    for (long x = 160; x <= 450; x += 15) fourth.move(at(x, 365));
    DwmFlush();
    require(color(pencil) == RGB(255,255,255), "pencil stays on the regular Axiom input path");
    fourth.up(at(450, 365));
    fourth.send(at(450, 365), POINTER_FLAG_UPDATE);
    waitFor("pencil still commits", [&] { return objects() == 4; });

    require(axiom_close(board.handle) == AXIOM_OK, "close board after the input handoff");
    board.handle = 0;
}
} // namespace

int wmain(int argc, wchar_t* argv[]) {
    try {
        require(argc == 2, "provide the installed SDK assets directory");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        verify(argv[1]);
        std::cout << "Windows Ink and Axiom concurrent preview, two pen lifetimes, one commit per stroke, and brush gating passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
