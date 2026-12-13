#pragma once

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
        const axiom_options options{sizeof(axiom_options), AXIOM_ABI_VERSION, parent, assets, startup, nullptr, 0,
                                    nullptr, nullptr, nullptr};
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

void useContrastPreview(const Runtime& board) {
    const auto changed = board.call({{"command", "windowsInkPreview"}, {"action", "configure"},
        {"settings", {{"color", "#006eff"}, {"opacity", .5}}}}).at("value");
    require(changed.at("status") == "ready" && changed.at("settings").at("color") == "#006eff" &&
            changed.at("settings").at("opacity") == .5, "explicit calibration settings are honored");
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

} // namespace
