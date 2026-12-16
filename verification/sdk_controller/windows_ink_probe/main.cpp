// External Windows x64 consumer of the Axiom Native C ABI.
// No document model or ink rendering in this process outside axiom.dll.
#include "controls.hpp"

// clang-format off
#include <windows.h> // Required before the Win32 common control headers.
// clang-format on

#include <algorithm>
#include <axiom/native.h>
#include <commctrl.h>
#include <commdlg.h>
#include <iterator>
#include <map>
#include <objbase.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <windowsx.h>

namespace {
using namespace ink_probe;
using Text = std::wstring;

struct Pen {
    const wchar_t* title;
    const char* name;
    int revision;
    bool round() const {
        return std::string_view(name) == "round-regular" ||
               std::string_view(name) == "round-handdrawn";
    }
    bool laser() const {
        return std::string_view(name) == "laser-transient";
    }
};
constexpr Pen pens[] = {{L"定宽圆头笔", "round-regular", 2},
                        {L"压力圆头笔", "round-handdrawn", 6},
                        {L"钢笔", "fountain-pen-v1", 8},
                        {L"铅笔", "pencil-compact-v1", 3},
                        {L"马克笔", "marker-compact-v1", 4},
                        {L"荧光笔", "highlighter-compact-v1", 1},
                        {L"粉笔", "chalk-compact-v1", 5},
                        {L"蜡笔", "crayon-wax-v1", 8},
                        {L"水彩笔", "watercolor-lite-v1", 4},
                        {L"激光笔（仅常规）", "laser-transient", 2}};
inline Json choosePen(int n) {
    const auto& p = pens[n];
    return {{"command", "control"},
            {"kind", "preset"},
            {"profileId", p.name},
            {"revision", p.revision}};
}
inline Json inkColorAndWidth(int width) {
    return {{"command", "control"},
            {"kind", "ink"},
            {"size", width},
            {"color", {0.075, 0.11, 0.19, 1.0}}};
}

static Text wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1)
        return {};
    Text w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.pop_back();
    return w;
}
static std::string assetsDir() {
    Text exe(32768, 0);
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (!n || n >= exe.size())
        throw std::runtime_error("Cannot locate the application directory");
    exe.resize(n);
    exe.resize(exe.find_last_of(L"\\/") + 1);
    // ICU stays next to the executable. Use UTF-8 for the native SDK input.
    const int len =
        WideCharToMultiByte(CP_UTF8, 0, exe.data(), int(exe.size()), nullptr, 0, nullptr, nullptr);
    if (!len)
        throw std::runtime_error("Cannot encode the application directory");
    std::string path(len, 0);
    WideCharToMultiByte(
        CP_UTF8, 0, exe.data(), int(exe.size()), path.data(), len, nullptr, nullptr);
    return path;
}
static void ensure(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}

// The SDK owns the ink surface, active strokes and history. The window retains only
// the session token, view generation and input needed to forward or cancel contacts.
struct Host {
    HWND window_ = nullptr;
    std::string token_;
    std::uint64_t generation_ = 0;
    float dpr_ = 1;
    std::map<UINT, axiom_native_sample> contacts_;
    std::optional<axiom_native_sample> mouse_;
    bool trackingMouseLeave_ = false;

    Json request(const Json& command) {
        auto bytes = command.dump();
        axiom_native_buffer out = 0;
        ensure(axiom_native_call(token_.c_str(), bytes.data(), bytes.size(), nullptr, 0, &out) ==
                   AXIOM_NATIVE_OK,
               "NATIVE_CALL_FAILED");
        struct Release {
            axiom_native_buffer out;
            ~Release() {
                axiom_native_buffer_release(out);
            }
        } release{out};
        size_t size = 0;
        ensure(axiom_native_buffer_copy(out, nullptr, 0, &size) == AXIOM_NATIVE_BUFFER_TOO_SMALL &&
                   size > 0 && size < 8 * 1024 * 1024,
               "INVALID_REPLY");
        std::string result(size, '\0');
        ensure(axiom_native_buffer_copy(out, result.data(), size, &size) == AXIOM_NATIVE_OK,
               "COPY_FAILED");
        auto value = Json::parse(result);
        if (!value.at("ok").get<bool>())
            throw std::runtime_error(value.value("code", "REJECTED"));
        return value;
    }
    void start() {
        auto path = assetsDir();
        ensure(axiom_native_initialize(path.data(), path.size()) == AXIOM_NATIVE_OK, "NATIVE_INIT");
        const auto config = startup().dump();
        char id[33]{};
        ensure(axiom_native_create(config.data(), config.size(), nullptr, 0, id) == AXIOM_NATIVE_OK,
               "NATIVE_CREATE");
        token_ = id;
        RECT rc{};
        GetClientRect(window_, &rc);
        axiom_native_view view{sizeof(view),
                               AXIOM_NATIVE_ABI_VERSION,
                               window_,
                               this,
                               rc.right / dpr_,
                               rc.bottom / dpr_,
                               dpr_};
        ensure(axiom_native_attach(id, &view, &generation_) == AXIOM_NATIVE_OK,
               "NATIVE_ATTACH / Direct3D 12");
        const auto build = request({{"command", "version"}});
        ensure(build.at("features").value("windowsInkPreview", 0) == 1,
               "WINDOWS_INK_PREVIEW_UNSUPPORTED");
        const auto title = L"Axiom · Windows Ink 试写   /   " +
                           wide(build.at("sdkVersion").get<std::string>()) + L"   /   " +
                           wide(build.at("sourceRevision").get<std::string>().substr(0, 9));
        SetWindowTextW(GetParent(window_), title.c_str());
    }
    bool close() {
        if (token_.empty())
            return true;
        cancelInput();
        if (generation_ && axiom_native_detach(token_.c_str(), generation_) != AXIOM_NATIVE_OK)
            return false;
        generation_ = 0;
        if (axiom_native_close(token_.c_str()) != AXIOM_NATIVE_OK)
            return false;
        token_.clear();
        return true;
    }
    // Match sdk/react-native/windows/AxiomCanvasView.h. The SDK subclasses
    // this HWND and consumes accelerated pen/mouse events before this proc.
    void hover(float x, float y) noexcept {
        if (generation_)
            axiom_native_hover(token_.c_str(), generation_, x, y);
    }

    static bool promotedMouse() noexcept {
        return (GetMessageExtraInfo() & 0xFFFFFF80) == 0xFF515700;
    }

    static std::uint64_t timestamp(const POINTER_INFO& info) noexcept {
        static const auto frequency = [] {
            LARGE_INTEGER value{};
            QueryPerformanceFrequency(&value);
            return value.QuadPart;
        }();
        return info.PerformanceCount && frequency > 0
                   ? static_cast<std::uint64_t>(static_cast<long double>(info.PerformanceCount) *
                                                1e9L / frequency)
                   : GetTickCount64() * 1000000ULL;
    }

    bool submit(const axiom_native_sample* points, std::size_t count) noexcept {
        return generation_ &&
               axiom_native_input(token_.c_str(), generation_, points, count) == AXIOM_NATIVE_OK;
    }

    void cancel(axiom_native_sample point) noexcept {
        point.phase = 3;
        point.timestamp_ns =
            std::max<std::uint64_t>(point.timestamp_ns + 1, GetTickCount64() * 1000000ULL);
        submit(&point, 1);
    }

    void pointer(UINT message, UINT id) {
        const auto prior = contacts_.find(id);
        if (message == WM_POINTERCAPTURECHANGED) {
            if (prior != contacts_.end()) {
                cancel(prior->second);
                contacts_.erase(prior);
            }
            return;
        }
        const bool down = message == WM_POINTERDOWN, up = message == WM_POINTERUP;
        if (!down && prior == contacts_.end())
            return;
        POINTER_INFO info{};
        if (!GetPointerInfo(id, &info) ||
            (info.pointerType != PT_PEN && info.pointerType != PT_TOUCH))
            return;
        if (info.pointerFlags & POINTER_FLAG_CANCELED) {
            if (prior != contacts_.end()) {
                cancel(prior->second);
                contacts_.erase(prior);
            }
            return;
        }
        const bool pen = info.pointerType == PT_PEN;
        std::vector<axiom_native_sample> samples;
        const auto append = [&](const POINTER_INFO& point,
                                float pressure,
                                bool hasPressure,
                                unsigned phase,
                                bool historical) {
            auto time = timestamp(point);
            if (prior != contacts_.end() && time <= prior->second.timestamp_ns) {
                if (phase == 1)
                    return;
                time = prior->second.timestamp_ns + 1;
            }
            POINT local = point.ptPixelLocation;
            ScreenToClient(window_, &local);
            samples.push_back({pen ? 3ULL : 2ULL,
                               id,
                               time,
                               local.x / dpr_,
                               local.y / dpr_,
                               pressure,
                               0,
                               0,
                               phase,
                               pen ? 2U : 1U,
                               (hasPressure ? 1U : 0U) | (historical ? 8U : 0U),
                               0});
        };
        if (pen) {
            const auto appendPen =
                [&](const POINTER_PEN_INFO& point, unsigned phase, bool historical) {
                    append(point.pointerInfo,
                           point.pressure / 1024.0F,
                           (point.penMask & PEN_MASK_PRESSURE) != 0,
                           phase,
                           historical);
                };
            UINT32 count = 0;
            if (!down)
                GetPointerPenInfoHistory(id, &count, nullptr);
            if (count > 1 && count <= 4096) {
                std::vector<POINTER_PEN_INFO> history(count);
                if (GetPointerPenInfoHistory(id, &count, history.data())) {
                    for (auto i = count; i > 1; --i)
                        appendPen(history[i - 1], 1, true);
                    if (count)
                        appendPen(history.front(), up ? 2U : 1U, false);
                }
            }
            if (samples.empty()) {
                POINTER_PEN_INFO point{};
                if (GetPointerPenInfo(id, &point))
                    appendPen(point, down ? 0U : up ? 2U : 1U, false);
                else
                    append(info, 0, false, down ? 0U : up ? 2U : 1U, false);
            }
        } else
            append(info, 0, false, down ? 0U : up ? 2U : 1U, false);
        if (samples.empty())
            return;
        const bool accepted = submit(samples.data(), samples.size());
        if (up)
            contacts_.erase(id);
        else if (accepted)
            contacts_.insert_or_assign(id, samples.back());
    }

    void cancelInput() noexcept {
        if (mouse_) {
            cancel(*mouse_);
            mouse_.reset();
        }
        for (const auto& [id, point] : contacts_) {
            (void)id;
            cancel(point);
        }
        contacts_.clear();
    }

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Host*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Host*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self) {
            try {
                if (message == WM_TIMER) {
                    if (self->generation_ &&
                        axiom_native_frame(self->token_.c_str(), self->generation_) !=
                            AXIOM_NATIVE_OK)
                        PostMessageW(GetParent(window), WM_APP + 1, 0, 0);
                    return 0;
                }
                if (message == WM_ERASEBKGND)
                    return 1;
                if (message == WM_MOUSELEAVE) {
                    self->trackingMouseLeave_ = false;
                    self->hover(-1, -1);
                    return 0;
                }
                if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE ||
                    message == WM_POINTERUP || message == WM_POINTERCAPTURECHANGED) {
                    self->pointer(message, GET_POINTERID_WPARAM(w));
                    return 0;
                }
                if (message == WM_LBUTTONDOWN || message == WM_MOUSEMOVE ||
                    message == WM_LBUTTONUP) {
                    // Promoted WM_POINTER mouse packets are not a second input sequence.
                    if (promotedMouse())
                        return 0;
                    if (message == WM_MOUSEMOVE && !(w & MK_LBUTTON)) {
                        if (!(w & (MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2))) {
                            if (!self->trackingMouseLeave_) {
                                TRACKMOUSEEVENT tracking{
                                    sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
                                self->trackingMouseLeave_ = TrackMouseEvent(&tracking) != FALSE;
                            }
                            self->hover(GET_X_LPARAM(l) / self->dpr_, GET_Y_LPARAM(l) / self->dpr_);
                        }
                        return 0;
                    }
                    if (message != WM_LBUTTONDOWN && !self->mouse_)
                        return 0;
                    axiom_native_sample s{1,
                                          1,
                                          GetTickCount64() * 1000000,
                                          GET_X_LPARAM(l) / self->dpr_,
                                          GET_Y_LPARAM(l) / self->dpr_,
                                          0,
                                          0,
                                          0,
                                          message == WM_LBUTTONDOWN ? 0U
                                          : message == WM_LBUTTONUP ? 2U
                                                                    : 1U,
                                          0,
                                          0,
                                          0};
                    if (self->submit(&s, 1) && message != WM_LBUTTONUP) {
                        self->mouse_ = s;
                        if (message == WM_LBUTTONDOWN)
                            SetCapture(window);
                    }
                    if (message == WM_LBUTTONUP) {
                        self->mouse_.reset();
                        if (GetCapture() == window)
                            ReleaseCapture();
                    }
                    return 0;
                }
                if (message == WM_KILLFOCUS)
                    self->hover(-1, -1);
                if (message == WM_CAPTURECHANGED && self->mouse_) {
                    self->cancel(*self->mouse_);
                    self->mouse_.reset();
                }
                if (message == WM_CANCELMODE)
                    self->cancelInput();
            } catch (...) {
                return 0;
            }
        }
        return DefWindowProcW(window, message, w, l);
    }
};

enum ID {
    Ink = 100,
    PenChoice,
    Thickness,
    BrushMode,
    UseColor,
    Swatch,
    UseOpacity,
    Opacity,
    ShowTime,
    Trigger,
    HoldTime,
    Default,
    Contrast,
    Undo,
    Redo,
    Banner,
    Detail,
    Count,
    ThicknessVal,
    AlphaVal,
    ShowVal,
    HoldVal,
    MaxId
};
constexpr int panelWidth = 326, header = 58, panelHeight = 638;
constexpr auto cls = L"AxiomInkLab";
constexpr auto canvasCls = L"AxiomInkSurface";
struct Row {
    HWND handle;
    int id, x, y, w, h, font;
};
struct Lab {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND root = nullptr, panel = nullptr;
    Host host;
    Options options;
    std::string status;
    int pen = 0, width = 14, dpi = 96, offset = 0;
    bool changing = false, closing = false, ready = false;
    HWND ui[MaxId + 1]{};
    HFONT fonts[4]{};
    HBRUSH paper = CreateSolidBrush(RGB(255, 255, 255)),
           backing = CreateSolidBrush(RGB(239, 243, 248));
    COLORREF savedColors[16]{};
    std::vector<Row> rows;

    int px(int v) const {
        return MulDiv(v, dpi, 96);
    }
    ~Lab() {
        DeleteObject(backing);
        DeleteObject(paper);
        for (auto f : fonts)
            if (f)
                DeleteObject(f);
    }
    void setFonts() {
        HFONT old[4]{};
        for (int i = 0; i < 4; i++) {
            old[i] = fonts[i];
            fonts[i] = CreateFontW(-px(i == 1   ? 20
                                       : i == 2 ? 13
                                                : 15),
                                   0,
                                   0,
                                   0,
                                   i == 1 || i == 3 ? FW_SEMIBOLD : FW_NORMAL,
                                   0,
                                   0,
                                   0,
                                   DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY,
                                   DEFAULT_PITCH,
                                   L"Microsoft YaHei UI");
        }
        for (auto& row : rows)
            SendMessageW(row.handle, WM_SETFONT, (WPARAM)fonts[row.font], TRUE);
        for (auto f : old)
            if (f)
                DeleteObject(f);
    }
    HWND add(int id,
             LPCWSTR type,
             LPCWSTR title,
             DWORD style,
             int x,
             int y,
             int w,
             int h,
             int font = 0,
             bool top = false) {
        HWND view = CreateWindowExW(0,
                                    type,
                                    title,
                                    style | WS_VISIBLE | WS_CHILD | WS_CLIPSIBLINGS,
                                    0,
                                    0,
                                    1,
                                    1,
                                    top ? root : panel,
                                    reinterpret_cast<HMENU>(INT_PTR(id)),
                                    instance,
                                    nullptr);
        ensure(view, "CONTROL_CREATE");
        if (id)
            ui[id] = view;
        rows.push_back({view, id, x, y, w, h, font});
        return view;
    }
    void label(LPCWSTR text, int x, int y, int w, int id = 0, int font = 0) {
        add(id,
            L"STATIC",
            text,
            SS_CENTERIMAGE | SS_NOPREFIX | (id ? SS_RIGHT : SS_LEFT),
            x,
            y,
            w,
            24,
            font);
    }
    void button(int id, LPCWSTR title, int x, int y, int w, bool top = false) {
        add(id, L"BUTTON", title, BS_PUSHBUTTON | WS_TABSTOP, x, y, w, 32, 0, top);
    }
    void check(int id, LPCWSTR title, int x, int y, int w) {
        add(id, L"BUTTON", title, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, w, 24);
    }
    void range(int id, int low, int high, int y) {
        auto view =
            add(id, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 14, y, 284, 28);
        SendMessageW(view, TBM_SETRANGE, TRUE, MAKELPARAM(low, high));
        SendMessageW(view, TBM_SETPAGESIZE, 0, high >= 100 ? 10 : 2);
    }
    void combo(int id, int y, std::initializer_list<LPCWSTR> entries) {
        auto view =
            add(id, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 19, y, 273, 320);
        for (auto t : entries)
            SendMessageW(view, CB_ADDSTRING, 0, (LPARAM)t);
    }
    void build() {
        host.window_ = CreateWindowExW(0,
                                       canvasCls,
                                       L"",
                                       WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                       0,
                                       0,
                                       1,
                                       1,
                                       root,
                                       nullptr,
                                       instance,
                                       &host);
        panel = CreateWindowExW(WS_EX_CONTROLPARENT,
                                cls,
                                L"",
                                WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_VSCROLL,
                                0,
                                0,
                                1,
                                1,
                                root,
                                nullptr,
                                instance,
                                this);
        ensure(panel && host.window_, "CANVAS_CREATE");
        add(0, L"STATIC", L"Axiom", SS_CENTERIMAGE, 20, 11, 80, 36, 1, true);
        add(Banner,
            L"STATIC",
            L"正在启动 Windows Ink…",
            SS_CENTERIMAGE | SS_ENDELLIPSIS,
            103,
            5,
            365,
            25,
            3,
            true);
        add(Detail, L"STATIC", L"", SS_CENTERIMAGE | SS_ENDELLIPSIS, 103, 28, 365, 24, 2, true);
        add(Count, L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE, -308, 14, 115, 30, 2, true);
        button(Undo, L"撤销", -177, 13, 76, true);
        button(Redo, L"重做", -93, 13, 76, true);
        label(L"试写笔刷", 19, 13, 210, 0, 3);
        combo(PenChoice, 44, {});
        for (const auto& p : pens)
            SendMessageW(ui[PenChoice], CB_ADDSTRING, 0, (LPARAM)p.title);
        label(L"笔宽", 19, 80, 158);
        label(L"", 185, 80, 105, ThicknessVal, 3);
        range(Thickness, 1, 36, 106);
        check(Ink, L"启用 Windows Ink 加速", 19, 150, 270);
        label(L"适用笔型", 19, 184, 240, 0, 3);
        combo(BrushMode, 212, {L"仅圆头笔", L"全部书写笔刷（激光笔除外）"});
        label(L"预览颜色", 19, 251, 120, 0, 3);
        check(UseColor, L"跟随笔刷", 19, 281, 122);
        add(Swatch, L"BUTTON", L"选择颜色", BS_OWNERDRAW | WS_TABSTOP, 148, 275, 144, 34);
        label(L"预览不透明度", 19, 321, 139, 0, 3);
        check(UseOpacity, L"跟随", 157, 321, 75);
        label(L"", 230, 321, 60, AlphaVal);
        range(Opacity, 0, 100, 347);
        label(L"落笔后显示延时", 19, 388, 170, 0, 3);
        label(L"", 190, 388, 100, ShowVal);
        range(ShowTime, 0, 1000, 414);
        label(L"隐藏时机", 19, 452, 200, 0, 3);
        combo(Trigger, 480, {L"正式画面接手后", L"抬笔后"});
        label(L"隐藏前停留", 19, 519, 164, 0, 3);
        label(L"", 190, 519, 100, HoldVal);
        range(HoldTime, 0, 1000, 545);
        button(Contrast, L"蓝色对比", 19, 588, 130);
        button(Default, L"SDK 默认", 160, 588, 132);
        dpi = int(GetDpiForWindow(root));
        setFonts();
        place();
    }
    void placeRows() {
        RECT c{};
        GetClientRect(root, &c);
        for (const auto& row : rows) {
            const bool top = GetParent(row.handle) == root;
            const int x = px(row.x) + (row.x < 0 ? c.right : 0);
            const int w =
                row.id == Banner || row.id == Detail ? int(c.right) - x - px(320) : px(row.w);
            MoveWindow(
                row.handle, x, px(row.y) - (top ? 0 : offset), std::max(w, 1), px(row.h), TRUE);
        }
        InvalidateRect(panel, nullptr, TRUE);
    }
    void scroll(int pos) {
        SetScrollPos(panel, SB_VERT, pos, TRUE);
        offset = GetScrollPos(panel, SB_VERT);
        placeRows();
    }
    void place() {
        if (!panel || !host.window_ || IsIconic(root))
            return;
        RECT rc{};
        GetClientRect(root, &rc);
        const int h = std::max(1, int(rc.bottom) - px(header));
        const int w = std::max(1, int(rc.right) - px(panelWidth) - px(1));
        MoveWindow(panel, w + px(1), px(header), px(panelWidth), h, TRUE);
        SCROLLINFO scrollInfo{sizeof(SCROLLINFO),
                              SIF_RANGE | SIF_PAGE | SIF_POS,
                              0,
                              px(panelHeight) - 1,
                              UINT(h),
                              offset,
                              0};
        SetScrollInfo(panel, SB_VERT, &scrollInfo, TRUE);
        offset = GetScrollPos(panel, SB_VERT);
        placeRows();
        RECT old{};
        GetClientRect(host.window_, &old);
        const float ratio = dpi / 96.f;
        const bool resize = w != old.right || h != old.bottom || ratio != host.dpr_;
        if (resize && ready)
            host.cancelInput();
        MoveWindow(host.window_, 0, px(header), w, h, TRUE);
        host.dpr_ = ratio;
        if (ready && resize) {
            ensure(axiom_native_resize(
                       host.token_.c_str(), host.generation_, w / ratio, h / ratio, ratio) ==
                       AXIOM_NATIVE_OK,
                   "CANVAS_RESIZE");
            readPreview();
        }
        InvalidateRect(root, nullptr, TRUE);
    }

    void text(int id, const Text& value) {
        SetWindowTextW(ui[id], value.c_str());
    }
    void note(const Text& message) {
        text(Detail, message);
    }
    int pos(int id) const {
        return int(SendMessageW(ui[id], TBM_GETPOS, 0, 0));
    }
    void setPos(int id, int p) {
        SendMessageW(ui[id], TBM_SETPOS, TRUE, p);
    }
    bool checked(int id) const {
        return SendMessageW(ui[id], BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    void tick(int id, bool on) {
        SendMessageW(ui[id], BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    int index(int id) const {
        return int(SendMessageW(ui[id], CB_GETCURSEL, 0, 0));
    }
    void select(int id, int i) {
        SendMessageW(ui[id], CB_SETCURSEL, i, 0);
    }
    void readouts() {
        text(ThicknessVal, std::to_wstring(pos(Thickness)));
        text(AlphaVal, options.usePenAlpha ? L"自动" : std::to_wstring(pos(Opacity)) + L"%");
        text(ShowVal, std::to_wstring(pos(ShowTime)) + L" ms");
        text(HoldVal, std::to_wstring(pos(HoldTime)) + L" ms");
    }
    void refresh() {
        changing = true;
        select(PenChoice, pen);
        setPos(Thickness, width);
        tick(Ink, options.enabled);
        select(BrushMode, options.all ? 1 : 0);
        tick(UseColor, options.usePenColor);
        tick(UseOpacity, options.usePenAlpha);
        setPos(Opacity, options.alpha);
        EnableWindow(ui[Opacity], !options.usePenAlpha);
        setPos(ShowTime, options.show);
        select(Trigger, options.onLift ? 1 : 0);
        setPos(HoldTime, options.hold);
        InvalidateRect(ui[Swatch], nullptr, TRUE);
        readouts();
        changing = false;
        if (!options.enabled) {
            text(Banner, L"常规绘制   /   加速已关闭");
            note(L"启用 Windows Ink 后对比同一支笔。");
        } else if (status != "ready") {
            text(Banner, L"常规绘制   /   Windows Ink 不可用");
            note(L"请在支持 Windows Ink 的本地桌面上测试。");
        } else if (pens[pen].laser() || (!options.all && !pens[pen].round())) {
            text(Banner, L"常规绘制   /   当前笔刷未加速");
            note(!pens[pen].laser() ? L"将适用笔型改为「全部书写笔刷」可对比。"
                                    : L"激光笔保留原有瞬态效果。");
        } else if (!options.usePenAlpha && !options.alpha) {
            text(Banner, L"常规绘制   /   预览不透明度为零");
            note(L"提高不透明度以显示加速预览。");
        } else {
            text(Banner, L"Windows Ink   ·   已就绪");
            note(Text(L"触笔或鼠标试写   /   ") + (options.onLift ? L"抬笔后" : L"正式画面接手后") +
                 (options.hold ? L"停留 " + std::to_wstring(options.hold) + L" ms"
                               : Text(L"立即隐藏")));
        }
    }
    void readPreview() {
        const auto data = host.request(previewRead()).at("value");
        options.accept(data.at("settings"));
        status = data.at("status").get<std::string>();
        refresh();
    }
    void configure(const Options& opt) {
        auto reply = host.request(previewPatch(opt.json())).at("value");
        options = opt;
        options.accept(reply.at("settings"));
        status = reply.at("status").get<std::string>();
        refresh();
    }
    void updatePen(int next, int size) {
        if (next < 0 || next >= int(std::size(pens)))
            return;
        if (!ready || next != pen) {
            host.request(choosePen(next));
            pen = next;
        }
        host.request(inkColorAndWidth(size));
        width = size;
        refresh();
    }
    void count() {
        const auto data = host.request({{"command", "state"}}).at("value");
        const auto objects = data.at("objects").get<unsigned>();
        text(Count, std::to_wstring(objects) + L" 个对象");
        EnableWindow(ui[Undo], data.at("canUndo").get<bool>());
        EnableWindow(ui[Redo], data.at("canRedo").get<bool>());
    }
    void changed(int id) {
        if (!ready || changing || closing)
            return;
        if (id == Undo || id == Redo) {
            host.request({{"command", "control"}, {"kind", id == Undo ? "undo" : "redo"}});
            count();
            refresh();
            return;
        }
        if (id == PenChoice || id == Thickness) {
            updatePen(index(PenChoice), pos(Thickness));
            return;
        }
        Options next = options;
        switch (id) {
        case Ink:
            next.enabled = checked(id);
            break;
        case BrushMode:
            next.all = index(id) == 1;
            break;
        case Trigger:
            next.onLift = index(id) == 1;
            break;
        case UseColor:
            next.usePenColor = checked(id);
            break;
        case UseOpacity:
            next.usePenAlpha = checked(id);
            break;
        case Opacity:
            next.alpha = pos(id);
            break;
        case ShowTime:
            next.show = pos(id);
            break;
        case HoldTime:
            next.hold = pos(id);
            break;
        case Default:
            next = Options::defaults();
            break;
        case Contrast:
            next = Options{};
            next.all = !pens[pen].round() && !pens[pen].laser();
            break;
        case Swatch: {
            CHOOSECOLORW cc{};
            cc.lStructSize = sizeof(cc);
            cc.hwndOwner = root;
            cc.Flags = CC_FULLOPEN | CC_RGBINIT;
            cc.lpCustColors = savedColors;
            cc.rgbResult =
                RGB((options.rgb >> 16) & 255, (options.rgb >> 8) & 255, options.rgb & 255);
            if (!ChooseColorW(&cc))
                return;
            next.rgb = (unsigned(GetRValue(cc.rgbResult)) << 16) |
                       (unsigned(GetGValue(cc.rgbResult)) << 8) | GetBValue(cc.rgbResult);
            next.usePenColor = false;
            break;
        }
        default:
            return;
        }
        configure(next);
    }
    void drawSwatch(DRAWITEMSTRUCT* draw) {
        const auto dc = draw->hDC;
        auto rc = draw->rcItem;
        auto old = SelectObject(dc, fonts[0]);
        FillRect(dc, &rc, paper);
        FrameRect(dc, &rc, GetSysColorBrush(COLOR_3DSHADOW));
        const auto rgb = options.usePenColor ? 0x131c30 : options.rgb;
        auto color = CreateSolidBrush(RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255));
        RECT chip{px(9), px(8), px(34), rc.bottom - px(8)};
        FillRect(dc, &chip, color);
        DeleteObject(color);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(30, 43, 64));
        wchar_t hex[14]{};
        swprintf(hex, 14, L"#%06X", rgb);
        rc.left = px(41);
        DrawTextW(dc,
                  options.usePenColor ? L"自定义…" : hex,
                  -1,
                  &rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (draw->itemState & ODS_FOCUS)
            DrawFocusRect(dc, &rc);
        SelectObject(dc, old);
    }
    void launch() {
        build();
        host.start();
        readPreview();
        updatePen(0, 14);
        count();
        ready = true;
        ensure(SetTimer(host.window_, 1, 16, nullptr) != 0, "FRAME_TIMER");
        SetTimer(root, 2, 500, nullptr);
    }
    void stop() {
        if (closing)
            return;
        closing = true;
        KillTimer(root, 2);
        KillTimer(host.window_, 1);
        if (!host.close()) {
            closing = false;
            note(L"请抬笔后再次关闭。");
            if (host.generation_)
                SetTimer(host.window_, 1, 16, nullptr);
            SetTimer(root, 2, 500, nullptr);
            return;
        }
        ready = false;
        DestroyWindow(root);
    }

    LRESULT message(HWND h, UINT msg, WPARAM w, LPARAM l) {
        const bool main = h == root;
        switch (msg) {
        case WM_CLOSE:
            if (main) {
                stop();
                return 0;
            }
            break;
        case WM_DESTROY:
            if (main)
                PostQuitMessage(0);
            return 0;
        case WM_ACTIVATEAPP:
            if (!w && ready)
                host.cancelInput();
            break;
        case WM_GETMINMAXINFO:
            if (main) {
                auto* info = reinterpret_cast<MINMAXINFO*>(l);
                info->ptMinTrackSize.x = px(760);
                info->ptMinTrackSize.y = px(440);
                return 0;
            }
            break;
        case WM_SIZE:
            if (main && w != SIZE_MINIMIZED)
                place();
            return 0;
        case WM_DPICHANGED:
            if (main) {
                dpi = HIWORD(w);
                const auto* target = reinterpret_cast<const RECT*>(l);
                setFonts();
                SetWindowPos(root,
                             nullptr,
                             target->left,
                             target->top,
                             target->right - target->left,
                             target->bottom - target->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                place();
                return 0;
            }
            break;
        case WM_DRAWITEM:
            if (w == Swatch) {
                drawSwatch(reinterpret_cast<DRAWITEMSTRUCT*>(l));
                return TRUE;
            }
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            auto dc = (HDC)w;
            auto view = (HWND)l;
            SetTextColor(dc,
                         view == ui[Banner]                        ? RGB(25, 85, 198)
                         : view == ui[Detail] || view == ui[Count] ? RGB(77, 96, 122)
                                                                   : RGB(23, 38, 68));
            SetBkMode(dc, TRANSPARENT);
            SetBkColor(dc, RGB(255, 255, 255));
            return (LRESULT)paper;
        }
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(h, &rc);
            FillRect((HDC)w, &rc, main ? backing : paper);
            if (main) {
                rc.bottom = px(header) - 1;
                FillRect((HDC)w, &rc, paper);
            } else {
                for (int y : {140, 378}) {
                    RECT bar{px(19), px(y) - offset, px(292), px(y) - offset + 1};
                    FillRect((HDC)w, &bar, backing);
                }
            }
            return TRUE;
        }
        case WM_COMMAND: {
            int id = LOWORD(w);
            const bool combo = id == PenChoice || id == BrushMode || id == Trigger;
            if (HIWORD(w) == (combo ? CBN_SELCHANGE : BN_CLICKED))
                changed(id);
            return 0;
        }
        case WM_HSCROLL:
            if (l && !changing) {
                readouts();
                if (LOWORD(w) != TB_THUMBTRACK && LOWORD(w) != TB_THUMBPOSITION)
                    changed(GetDlgCtrlID((HWND)l));
                return 0;
            }
            break;
        case WM_VSCROLL:
            if (!main) {
                SCROLLINFO si{sizeof(SCROLLINFO), SIF_ALL, 0, 0, 0, 0, 0};
                GetScrollInfo(panel, SB_VERT, &si);
                int value = si.nPos;
                switch (LOWORD(w)) {
                case SB_LINEDOWN:
                    value += px(32);
                    break;
                case SB_LINEUP:
                    value -= px(32);
                    break;
                case SB_PAGEDOWN:
                    value += si.nPage;
                    break;
                case SB_PAGEUP:
                    value -= si.nPage;
                    break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION:
                    value = si.nTrackPos;
                    break;
                default:
                    return 0;
                }
                scroll(value);
                return 0;
            }
            break;
        case WM_MOUSEWHEEL:
            if (panel) {
                scroll(offset - MulDiv(GET_WHEEL_DELTA_WPARAM(w), px(50), WHEEL_DELTA));
                return 0;
            }
            break;
        case WM_TIMER:
            if (ready && !closing && w == 2 && host.generation_)
                count();
            return 0;
        case WM_APP + 1:
            if (ready)
                note(L"SDK 帧处理异常，请重试。");
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        auto self = reinterpret_cast<Lab*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Lab*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            if (!self->root)
                self->root = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self)
            return DefWindowProcW(h, msg, w, l);
        try {
            return self->message(h, msg, w, l);
        } catch (const std::exception& ex) {
            if (self->ready) {
                try {
                    self->readPreview();
                } catch (...) {
                    self->refresh();
                }
                self->note(std::string(ex.what()) == "BUSY" ? Text(L"笔迹交接中，请抬笔后重试。")
                                                            : L"操作失败  " + wide(ex.what()));
            }
            return 0;
        }
    }
    int run() {
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        ensure(InitCommonControlsEx(&controls) != 0, "COMMON_CONTROLS");
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = instance;
        wc.lpfnWndProc = proc;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.lpszClassName = cls;
        wc.hbrBackground = paper;
        wc.style = CS_HREDRAW | CS_VREDRAW;
        ensure(RegisterClassExW(&wc) != 0, "REGISTER_WINDOW");
        wc.lpfnWndProc = Host::proc;
        wc.lpszClassName = canvasCls;
        wc.hbrBackground = nullptr;
        wc.style = 0;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        ensure(RegisterClassExW(&wc) != 0, "REGISTER_CANVAS");
        dpi = GetDpiForSystem();
        RECT area{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        int w = std::min(px(1270), int(area.right - area.left));
        int h = std::min(px(815), int(area.bottom - area.top));
        ensure(CreateWindowExW(0,
                               cls,
                               L"Axiom · Windows Ink 试写",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                               area.left + (area.right - area.left - w) / 2,
                               area.top + (area.bottom - area.top - h) / 2,
                               w,
                               h,
                               nullptr,
                               nullptr,
                               instance,
                               this) != nullptr,
               "CREATE_WINDOW");
        ShowWindow(root, SW_SHOWNORMAL);
        launch();
        UpdateWindow(root);
        MSG m{};
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (m.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
                (m.wParam == 'Z' || m.wParam == 'Y')) {
                int id = m.wParam == 'Y' || (GetKeyState(VK_SHIFT) & 0x8000) ? Redo : Undo;
                if (IsWindowEnabled(ui[id]))
                    SendMessageW(root, WM_COMMAND, id, 0);
                continue;
            }
            if (m.message == WM_KEYDOWN && m.wParam == VK_TAB && IsDialogMessageW(root, &m))
                continue;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        return 0;
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto initialized =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int result = 1;
    {
        Lab app;
        try {
            result = app.run();
        } catch (const std::exception& ex) {
            app.host.close();
            auto error = L"无法启动试写画板。\n\n" + wide(ex.what()) +
                         L"\n\n请完整解压到本地目录，检查 Windows x64 和 Direct3D 12 支持。";
            MessageBoxW(app.root, error.c_str(), L"Axiom · Windows Ink", MB_ICONERROR | MB_OK);
            if (app.root && IsWindow(app.root))
                DestroyWindow(app.root);
        }
    }
    if (SUCCEEDED(initialized))
        CoUninitialize();
    return result;
}
