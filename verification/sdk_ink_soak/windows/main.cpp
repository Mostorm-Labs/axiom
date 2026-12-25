// Standalone consumer of the installed SDK. Synthetic input is restricted to this foreground canvas.
#include "../../sdk_controller/windows_board_ink_fixture.hpp"
#include <psapi.h>
#include <tlhelp32.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

namespace {
using Ms = ULONGLONG;
constexpr POINTER_FLAGS down = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
constexpr POINTER_FLAGS move = POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
constexpr POINTER_FLAGS up = POINTER_FLAG_UP;
const Json previewRead = {{"command", "windowsInkPreview"}, {"action", "read"}};

unsigned threadCount() {
    const auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    require(snap != INVALID_HANDLE_VALUE, "thread snapshot");
    THREADENTRY32 item{};
    item.dwSize = sizeof(item);
    unsigned count = 0;
    if (Thread32First(snap, &item)) {
        do {
            if (item.th32OwnerProcessID == GetCurrentProcessId()) ++count;
        } while (Thread32Next(snap, &item));
    }
    CloseHandle(snap);
    require(count > 0, "thread count");
    return count;
}

Ms fileTime(FILETIME t) { return (Ms(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

// Optional WDDM counter. A missing GPU instance is not a zero-byte sample.
struct GpuMemory {
    PDH_HQUERY query{};
    PDH_HCOUNTER counter{};
    GpuMemory() {
        if (PdhOpenQueryW(nullptr,0,&query) == ERROR_SUCCESS &&
            PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage",0,&counter) != ERROR_SUCCESS)
            counter = nullptr;
    }
    ~GpuMemory() { if (query) PdhCloseQuery(query); }
    void add(Json& record) const {
        if (!counter || PdhCollectQueryData(query) != ERROR_SUCCESS) return;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter,PDH_FMT_LARGE,&bytes,&count,nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return;
        std::vector<BYTE> data(bytes);
        auto entries = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(data.data());
        if (PdhGetFormattedCounterArrayW(counter,PDH_FMT_LARGE,&bytes,&count,entries) != ERROR_SUCCESS) return;
        const auto prefix = L"pid_" + std::to_wstring(GetCurrentProcessId()) + L"_";
        Ms total = 0;
        bool found = false;
        for (DWORD i=0;i<count;++i) {
            const auto& v = entries[i].FmtValue;
            if (!std::wstring_view(entries[i].szName).starts_with(prefix) || v.largeValue < 0 ||
                (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA)) continue;
            found = true;
            total += v.largeValue;
        }
        if (found) record["dedicatedKB"] = total / 1024;
    }
};

// Optional, explicitly selected mouse run. Never move the real pointer in the
// default pen/touch workload. Release our own synthetic press on exceptions.
struct Mouse {
    bool pressed = false;
    static bool button(DWORD flags) {
        INPUT event{};
        event.type = INPUT_MOUSE;
        event.mi.dwFlags = flags;
        return SendInput(1, &event, sizeof(INPUT)) == 1;
    }
    ~Mouse() { if (pressed) button(MOUSEEVENTF_LEFTUP); }
    void send(POINT point, HWND target, DWORD flags = 0) {
        require(WindowFromPoint(point) == target && GetForegroundWindow() == GetAncestor(target,GA_ROOT),
                "mouse target left foreground");
        if (flags != MOUSEEVENTF_LEFTUP) {
            // Warping the cursor does not send moves to the independent Ink
            // source. Target the pixel centre on the whole virtual desktop.
            INPUT event{};
            event.type = INPUT_MOUSE;
            event.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE |
                               MOUSEEVENTF_VIRTUALDESK | MOUSEEVENTF_MOVE_NOCOALESCE;
            const auto absolute = [](LONG pixel, int origin, int extent) {
                require(extent > 0 && pixel >= origin && pixel < origin + extent, "mouse outside desktop");
                return static_cast<LONG>((pixel - origin + .5) * 65536 / extent);
            };
            event.mi.dx = absolute(point.x, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN));
            event.mi.dy = absolute(point.y, GetSystemMetrics(SM_YVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
            require(SendInput(1,&event,sizeof(event)) == 1, "inject mouse move");
        }
        POINT cursor{};
        require(GetCursorPos(&cursor) && cursor.x == point.x && cursor.y == point.y &&
                WindowFromPoint(cursor) == target, "mouse left probe");
        if (flags == MOUSEEVENTF_LEFTDOWN)
            require(!(GetAsyncKeyState(VK_LBUTTON)&0x8000), "physical button held");
        if (flags) {
            require(button(flags), "mouse button injection");
            pressed = flags == MOUSEEVENTF_LEFTDOWN;
        }
        Sleep(16);
    }
};

struct Probe {
    GpuMemory gpu;
    int sessionEpoch = 0;
    bool previewEvents = false;
#if defined(AXIOM_SOAK_PREVIEW_EVENTS)
    axiom_subscription watch{};
    Json notification;
    static int receive(void* self, uint32_t kind, const char* bytes, size_t length,
                       const uint8_t*, size_t count) noexcept {
        if (kind != AXIOM_EVENT_INK_PREVIEW || count || !bytes) return AXIOM_INVALID_ARGUMENT;
        try {
            // Borrowed for this callback only. Logging and SDK calls stay outside the callback.
            static_cast<Probe*>(self)->notification=Json::parse(bytes,bytes+length);
            return AXIOM_OK;
        } catch (...) { return AXIOM_INTERNAL_ERROR; }
    }
#endif
    void watchPreview() {
        ++sessionEpoch;
#if defined(AXIOM_SOAK_PREVIEW_EVENTS)
        if (previewEvents) {
            require(axiom_subscribe(board->handle,AXIOM_EVENT_INK_PREVIEW,receive,this,&watch)==AXIOM_OK,
                    "subscribe Windows Ink");
            dispatchPreview();
        }
#endif
    }
    void dispatchPreview() {
#if defined(AXIOM_SOAK_PREVIEW_EVENTS)
        if (!watch) return;
        require(axiom_dispatch_events(board->handle)==AXIOM_OK,"dispatch Windows Ink");
        if (notification.is_null()) return;
        Json value=std::exchange(notification,Json{});
        emit("inkStatus", {{"epoch",sessionEpoch},{"status",value.at("status")},
             {"reason",value.at("reason")},{"recoveryCount",value.at("recoveryCount")},
             {"enabled",value.at("settings").at("enabled")}});
#endif
    }
    std::ofstream log;
    Window parent;
    std::unique_ptr<Runtime> board;
    HWND child{};
    bool overlay = false;
    std::vector<std::string> phases;
    std::string phase = "startup", action, input;
    bool paper = false;
    LONG offsetX = 0, offsetY = 0;
    Ms steadyAfter = 0;
    int seconds, index = 0, iteration = 0, contrastCount = 0;
    Ms start = GetTickCount64(), sampled = 0, touchAfter = 0;
    std::unique_ptr<Pen> pen, secondPen;
    Mouse mouse;

    Probe(wchar_t** args) : log(std::filesystem::path(args[1]), std::ios::binary),
                            input(std::filesystem::path(args[4]).string()), seconds(std::stoi(args[2])) {
        require(log.is_open() && parent.handle, "open probe log and window");
        require(seconds >= 10 && seconds <= 86400, "invalid duration");
        require(input == "touch" || input == "pen" || input == "both" || input == "mouse", "unknown input");
        std::istringstream list(std::filesystem::path(args[3]).string());
        std::string name;
        while (std::getline(list, name, ',')) phases.push_back(name);
        require(!phases.empty(), "empty scenario");
        require(input != "mouse" || (phases.size()==1 && phases.front()=="continuous"), "mouse is continuous-only");
        SetWindowTextW(parent.handle, L"Axiom Ink Soak - Esc to stop");
        paper = phases == std::vector<std::string>{"plain","dots","grid"};
        if (paper) {
            RECT area{};
            require(SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0), "read primary work area");
            const auto width = area.right-area.left, height = area.bottom-area.top;
            require(width >= 720 && height >= 480, "primary work area too small");
            require(SetWindowPos(parent.handle,HWND_TOPMOST,area.left,area.top,width,height,SWP_SHOWWINDOW),
                    "size background test canvas");
            offsetX = (width-720)/2;
            offsetY = (height-480)/2;
        }
        SetForegroundWindow(parent.handle);
    }

    Ms elapsed() const { return GetTickCount64() - start; }
    void emit(const char* kind, Json value) {
        value.update({{"kind", kind}, {"t", elapsed()}, {"phase", phase}});
        log << value.dump() << '\n' << std::flush;
        require(log.good(), "write evidence");
    }
    Json state() const { return board->call({{"command", "state"}}).at("value"); }
    std::string status() const { return board->call(previewRead).at("value").at("status").get<std::string>(); }
    void frame() const { board->call({{"command", "frame"}, {"force", true}}); }
    void control(const char* kind, Json args = Json::object()) const {
        args.update({{"command", "control"}, {"kind", kind}});
        board->call(args);
    }
    void settings(Json args) const {
        board->call({{"command","windowsInkPreview"}, {"action","configure"}, {"settings",args}});
    }
    void awake() const {
        require(!(GetAsyncKeyState(VK_ESCAPE) & 0x8000), "Esc pressed");
        auto foreground = GetForegroundWindow();
        require(IsWindow(child) && (foreground == parent.handle || (overlay && foreground == child)),
                "probe lost foreground");
    }
    POINT at(long x, long y) const {
        awake();
        POINT p{x+offsetX,y+offsetY};
        require(ClientToScreen(child,&p) && WindowFromPoint(p) == child, "target outside test canvas");
        return p;
    }
    void settle(int ms) const {
        const auto until = GetTickCount64() + ms;
        do { pump(); Sleep(5); } while (GetTickCount64() < until);
    }
    void prepareTouch() const {
        // Tool edits pause and re-enable InkPresenter. Allow the input visual
        // to participate in hit testing before Windows routes a fresh Down.
        pump();
        require(SUCCEEDED(DwmFlush()), "compose input target");
        // The synthetic devices share Windows pen/touch arbitration. Separate
        // a new finger gesture from the last pen leaving range, never retry it.
        const auto now = GetTickCount64();
        if (now < touchAfter) settle(static_cast<int>(touchAfter-now));
    }
    void open(bool annotation = false) {
        // DLL and ICU data are shipped in the probe's working directory.
        const auto assets = std::filesystem::current_path().wstring();
        overlay = annotation;
        if (annotation) board = std::make_unique<Runtime>(parent.handle, assets.c_str(),
                                                        R"({"windowsAnnotationOverlay":true})");
        else board = std::make_unique<Runtime>(parent.handle, assets.c_str());
        void* target{};
        require(axiom_window(board->handle, &target) == AXIOM_OK && target, "no SDK child window");
        child = static_cast<HWND>(target);
        if (annotation) {
            require(SetWindowPos(child,HWND_TOPMOST,80,100,720,480,SWP_SHOWWINDOW|SWP_NOACTIVATE),
                    "show bounded annotation overlay");
        }
        SetFocus(child);
        frame();
        settle(180);
        at(360,240);
        const auto value = board->call(previewRead).at("value");
        const Json defaults = {{"enabled",true},{"roundSkiaPreview",true},{"roundComposition","direct2d"},
                               {"brushMode","round"},{"color","brush"},{"opacity","brush"},
                               {"hideAfter","presented"},{"hideDelayMs",0},{"showDelayMs",0}};
        require(value.at("status") == "ready" && value.at("settings") == defaults, "Windows Ink defaults or readiness");
        const auto s = state();
        require(s.at("objects") == 0 && !s.at("canUndo").get<bool>(), "non-empty new session");
    }
    void close() {
        const auto handle = board->handle;
#if defined(AXIOM_SOAK_PREVIEW_EVENTS)
        if (watch) {
            dispatchPreview();
            require(axiom_unsubscribe(handle,watch)==AXIOM_OK,"unsubscribe Windows Ink");
            watch=0;
        }
#endif
        waitFor("close timed out", [&] {
            const auto code = axiom_close(handle);
            require(code == AXIOM_OK || code == AXIOM_BUSY, "close rejected");
            return code == AXIOM_OK;
        });
        board->handle = 0;
        void* stale{};
        require(axiom_window(handle,&stale) == AXIOM_INVALID_HANDLE, "closed handle usable");
        board.reset();
        child = nullptr;
    }
    void sample() {
        const auto process = GetCurrentProcess();
        PROCESS_MEMORY_COUNTERS_EX mem{};
        DWORD handles = 0;
        FILETIME created{}, exited{}, kernel{}, user{};
        require(GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),sizeof(mem))
                && GetProcessHandleCount(process,&handles)
                && GetProcessTimes(process,&created,&exited,&kernel,&user), "read process counters");
        Json sample = {{"memoryKB",mem.PrivateUsage / 1024},{"handles",handles},{"threads",threadCount()},
                       {"cpuMs",(fileTime(kernel)+fileTime(user))/10000},{"status",status()}};
        gpu.add(sample);
        emit("sample",sample);
        sampled = elapsed();
    }
    void recover() {
        if (status() == "ready") return;
        const auto since = elapsed();
        emit("waiting", {{"status",status()}});
        waitFor("Windows Ink unavailable for two seconds", [&] { return status() == "ready"; });
        emit("recovery", {{"ms",elapsed()-since}});
    }

    void lifecycle() {
        const auto before = state();
        if (action == "reopen" || action == "annotation") {
            close();
            open();
            watchPreview();
        } else {
            if (action == "background") {
                // Only minimize this test child. Keep the foreground guard on the parent.
                ShowWindow(child, SW_SHOWMINNOACTIVE);
                require(IsIconic(child), "minimize test canvas");
                settle(300);
                awake();
                ShowWindow(child, SW_RESTORE);
                require(!IsIconic(child), "restore test canvas");
                SetFocus(child);
            } else {
                const auto dpr = GetDpiForWindow(child)/96.0;
                board->call({{"command","lose"}});
                settle(100);
                board->call({{"command","resize"},{"width",720/dpr},{"height",480/dpr},{"dpr",dpr}});
            }
            frame();
            settle(150);
            recover();
            const auto after = state();
            require(after.at("surface").at("available").get<bool>(), "surface not recovered");
            for (const auto key : {"documentId","generation","objects","canUndo","camera"})
                require(after.at(key) == before.at(key), "rebind changed board state");
        }
        emit("lifecycle", {{"action",action},{"status",status()}});
    }

    void pinch(const Json& initial, std::vector<double>* updateMs = nullptr) {
        prepareTouch();
        touch({{0,at(275,220),down},{1,at(445,220),down}});
        for (int n = 1; n <= 14; ++n) {
            const auto begin = std::chrono::steady_clock::now();
            touch({{0,at(275-n*5,220+n*2),move},{1,at(445+n*5,220+n*2),move}});
            if (updateMs) {
                require(SUCCEEDED(DwmFlush()), "compose navigation update");
                updateMs->push_back(std::chrono::duration<double,std::milli>(
                    std::chrono::steady_clock::now()-begin).count());
            } else {
                require(color(at(275-n*5,220+n*2)) == RGB(255,255,255), "ink during pinch");
            }
        }
        touch({{0,at(205,248),up},{1,at(515,248),up}});
        waitFor("pinch did not zoom", [&] {
            const auto s = state();
            require(initial.at("generation") == s.at("generation"), "pinch drew ink");
            return s.at("activeContacts") == 0 && s.at("camera").at("scale").get<double>() >
                   initial.at("camera").at("scale").get<double>() * 1.2;
        });
    }

    void restore(const Json& original) {
        control("zoom", {{"x",0},{"y",0},{"scale",original.at("scale")}});
        const auto current = state().at("camera");
        control("pan", {{"x",current.at("x").get<double>()-original.at("x").get<double>()},
                        {"y",current.at("y").get<double>()-original.at("y").get<double>()}});
        const auto restored = state().at("camera");
        require(restored.at("scale")==original.at("scale") &&
                std::abs(restored.at("x").get<double>()-original.at("x").get<double>())<0.001 &&
                std::abs(restored.at("y").get<double>()-original.at("y").get<double>())<0.001,
                "camera drift after pinch");
    }

    bool mouseWave() const { return input == "mouse" && action == "line"; }

    POINT point(double t) const {
        double x = 140 + t*400, y = 240;
        if (action == "curve" || mouseWave()) y += 90*std::sin(6.2831853*t);
        if (action == "circle") {
            x = 360 + 125*std::cos(6.2831853*t);
            y += 125*std::sin(6.2831853*t);
        }
        if (action == "zigzag") y += 80*(2*std::abs(std::fmod(t*8,2)-1)-1);
        if (action == "short") x = 310 + 27*t;
        if (action == "tap") x = 310;
        return at(std::lround(x),std::lround(y));
    }

    void erase(int before) {
        control("tool", {{"value",2}});
        control("eraser", {{"mode",1},{"diameter",24}});
        prepareTouch();
        touch({{0,at(340,205),down}});
        for (int i=1;i<=8;++i) touch({{0,at(340,205+10*i),move}});
        touch({{0,at(340,285),up}});
        waitFor("eraser missed", [&] { return state().at("objects") == before; });
        control("undo");
        require(state().at("objects") == before + 1, "erase undo");
        control("tool", {{"value",0}});
    }

    void nextAction() {
        const auto cycle = Ms(std::min(seconds,600))*1000;
        auto next = phases.at((elapsed()%cycle)*phases.size()/cycle);
        if (phase != next) {
            phase = next;
            iteration = 0;
            emit("phase", {{"name",phase}});
        }
        action = phase;
        if (phase == "switch") action = std::array{"marker","off","cancel","eraser"}[iteration%4];
        if (phase == "lifecycle") action = std::array{"reattach","reopen","background","annotation"}[iteration%4];
        if (phase == "continuous") action = std::array{"curve","circle","zigzag"}[iteration%3];
        if (phase == "short" && iteration%2) action = "tap";
        if (phase == "continuous" ? index%16 == 0 : iteration%9 == 8 || index == 0)
            action = "line";
        ++iteration;
    }

    void checkWidth(POINT center, int tint, double scale) {
        const double expected = (12 + 6*tint) * scale * GetDpiForWindow(child)/96.0;
        const int radius = static_cast<int>(std::ceil(expected/2.0))+5;
        const auto dc = GetDC(nullptr);
        require(dc != nullptr, "sample accelerated stroke");
        // A separate screen read per pixel can outlast a stationary injected
        // touch. Snapshot the same column in one transfer while the owner is paused.
        const int height = 2*radius + 1;
        const auto column = CreateCompatibleDC(dc);
        const auto bitmap = CreateCompatibleBitmap(dc, 1, height);
        const auto previous = column && bitmap ? SelectObject(column, bitmap) : nullptr;
        bool valid = previous && BitBlt(column, 0, 0, 1, height, dc, center.x, center.y-radius, SRCCOPY);
        ReleaseDC(nullptr,dc);
        int width = 0;
        for (int y=0; valid && y<height; ++y) {
            const auto pixel = GetPixel(column,0,y);
            valid = pixel != CLR_INVALID;
            const int channels[]{GetRValue(pixel),GetGValue(pixel),GetBValue(pixel)};
            if (channels[tint] > channels[(tint+1)%3] + 30) ++width;
        }
        if (previous) SelectObject(column, previous);
        if (bitmap) DeleteObject(bitmap);
        if (column) DeleteDC(column);
        require(valid, "sample accelerated stroke column");
        emit("width", {{"index",index+1},{"width",width},{"expectedWidth",expected}});
        require(std::abs(width-expected) <= 3, "independent Windows Ink width");
    }

    void writeStroke() {
        const auto operationStart = elapsed();
        recover();
        if (action == "annotation") {
            close();
            open(true);
            watchPreview();
        }
        const bool contrast = action == "line";
        const bool style = action == "style";
        const bool negative = action == "marker" || action == "off";
        const bool probe = contrast || style || negative;
        const bool concurrent = action == "concurrent";
        const bool finger = input == "touch" || (input == "both" && (contrast ? (contrastCount++ % 2) : index%2));
        const int expected = action == "cancel" ? 0 : concurrent ? 2 : 1;
        const int tint = style ? iteration % 3 : 0;
        const double alpha = 1.0 - tint * .2;
        if (!paper) {
            control("tool",{{"value",0}});
            board->select(action == "marker" ? "marker-compact-v1" : "round-handdrawn");
        }
        if (style) {
            control("ink", {{"color",{int(tint==0),int(tint==1),int(tint==2),1}},
                             {"size",12+6*tint},{"opacity",alpha}});
        }
        if (contrast && !paper) useContrastPreview(*board);
        if (action == "off") settings({{"enabled",false}});
        require(status() == (action == "off" ? "disabled" : "ready"), "unexpected configured preview status");
        frame();
        const auto initial = state();
        const int before = initial.at("objects");
        require(initial.at("activeContacts") == 0, "stranded contact");
        if (action == "navigation") {
            waitFor("stale ink before pinch", [&] { return color(at(340,240)) == RGB(255,255,255); });
            pinch(initial);
        }
        // Pause the owner only for the final part of sampled lines. A new
        // pixel past the paused frontier must belong to Windows Ink.
        const POINT test = mouseWave() ? point(.75) : at(440,240);
        COLORREF paperPixel = CLR_INVALID;
        if (probe && paper) {
            waitFor("previous stroke still in probe lane", [&] {
                paperPixel = color(test);
                return paperPixel != CLR_INVALID && !dryRed(paperPixel) && !wetOnWhite(paperPixel);
            });
        } else if (probe) {
            waitFor("expected blank probe lane", [&] { return color(test) == RGB(255,255,255); });
        }
        if (input == "mouse") mouse.send(point(0),child,MOUSEEVENTF_LEFTDOWN);
        else if (finger) {
            prepareTouch();
            touch({{0,point(0),down}});
        } else pen->down(point(0));
        const int steps = action == "tap" ? 0 : action == "short" ? 2 : 20;
        for (int i=1;i<=steps;++i) {
            const bool dispatch = !probe || i<=8;
            const auto p = point(double(i)/steps);
            if (concurrent && i>=8) {
                const auto other = at(140+(i-8)*30,350);
                if (finger) touch({{0,p,move},{1,other,i==8 ? down : move}});
                else {
                    pen->move(p);
                    if (i==8) secondPen->down(other);
                    else secondPen->move(other);
                }
            } else if (finger) touch({{0,p,move}},dispatch);
            else if (input == "mouse") mouse.send(p,child);
            else pen->move(p);
            if (!finger && dispatch) pump();
        }

        const auto wetPixel = [&](COLORREF pixel) {
            if (!paper) return wetOnWhite(pixel);
            return std::abs(int(GetRValue(pixel))-GetRValue(paperPixel)/2) < 12 &&
                std::abs(int(GetGValue(pixel))-(GetGValue(paperPixel)+110)/2) < 12 &&
                std::abs(int(GetBValue(pixel))-(GetBValue(paperPixel)+255)/2) < 12;
        };
        auto preview = "unchecked";
        if (probe) {
            if (negative) {
                for (int i=0;i<4;++i) {
                    DwmFlush();
                    require(color(test) == RGB(255,255,255), "unexpected independent preview");
                }
                preview = "absent";
            } else {
                waitFor("independent Windows Ink preview absent or wrong style", [&] {
                    const auto pixel = color(test);
                    if (contrast) return wetPixel(pixel) && (!mouseWave() || hasWindowsInk(color(point(.25))));
                    const int channels[]{GetRValue(pixel),GetGValue(pixel),GetBValue(pixel)};
                    for (int c=0;c<3;++c)
                        if (std::abs(channels[c]-(c==tint ? 255 : 255*(1-alpha)))>16) return false;
                    return true;
                },false);
                if (style) checkWidth(test,tint,initial.at("camera").at("scale").get<double>());
                preview = "seen";
            }
        }
        const Ms lifted = elapsed();
        const POINTER_FLAGS terminal = expected ? up : up | POINTER_FLAG_CANCELED;
        const auto end = point(1);
        if (!expected) {
            require(state().at("activeContacts") == 1, "missing contact before cancel");
            // Synthetic pen Up can reach InkPresenter as an ordinary release
            // even with POINTER_FLAG_CANCELED. Cancel the active gesture through
            // the canvas HWND first, then release the synthetic device as usual.
            if (!finger) SendMessageW(child, WM_CANCELMODE, 0, 0);
        }
        if (input == "mouse") mouse.send(end,child,MOUSEEVENTF_LEFTUP);
        else if (finger) {
            if (concurrent) touch({{0,end,up},{1,at(500,350),up}});
            else touch({{0,end,terminal}},false);
        } else {
            pen->send(end,terminal | POINTER_FLAG_INRANGE);
            pen->send(end,POINTER_FLAG_UPDATE);
            if (concurrent) {
                secondPen->up(at(500,350));
                secondPen->send(at(500,350),POINTER_FLAG_UPDATE);
            }
            touchAfter = GetTickCount64() + 500;
        }
        if (contrast) {
            DwmFlush();
            const auto pixel = color(test);
            require(hasWindowsInk(pixel) || (paper && wetPixel(pixel)), "Ink retired before owner presentation");
        }
        Ms commit = 0;
        waitFor("stroke commit and presentation", [&] {
            const auto s = state();
            require(s.at("objects") <= before+expected, "duplicate commit");
            if (s.at("objects") != before+expected || s.at("activeContacts") != 0) return false;
            if (!commit) commit = elapsed()-lifted;
            if (!expected) {
                require(s.at("generation") == initial.at("generation"), "cancel mutated document");
                return true;
            }
            return s.at("generation") == s.at("lastCommit").at("presentedGeneration");
        });
        const auto presented = elapsed()-lifted;
        if (contrast) {
            waitFor("Windows Ink did not retire over committed ink", [&] {
                return dryRed(color(test)) && (!mouseWave() || dryRed(color(point(.25))));
            });
            if (mouseWave()) {
                require(color(at(440,240)) == RGB(255,255,255) && color(at(240,240)) == RGB(255,255,255),
                        "mouse wave flattened into a chord");
            }
            if (!paper) settings({{"color","brush"},{"opacity","brush"}});
        }
        settle(50);
        require(state().at("objects") == before+expected, "late duplicate");
        if (action == "eraser") erase(before);
        if (action == "reattach" || action == "background") lifecycle();
        if (action == "navigation") restore(initial.at("camera"));
        const auto undo = phase != "continuous" ? expected : before+expected >= 16 ? before+expected : 0;
        for (int n=1;n<=undo;++n) {
            control("undo");
            require(state().at("objects") == before+expected-n,"undo count");
        }
        if (input == "mouse" && undo) {
            waitFor("mouse wave remained after undo", [&] {
                return color(at(440,150)) == RGB(255,255,255) && color(at(240,330)) == RGB(255,255,255);
            });
        }
        if (action == "history") {
            control("redo");
            require(state().at("objects") == before+1,"redo count");
            control("undo");
            require(state().at("objects") == before,"restore count");
        }
        if (action != "off") recover();
        dispatchPreview();
        emit("op", {{"beginMs",operationStart},{"index",++index},{"action",action},{"strokes",expected},{"input",finger ? "touch" : input == "mouse" ? "mouse" : "pen"},
             {"preview",preview},{"commitMs",commit},{"presentMs",presented},{"status",status()}});
        if (action == "off") settings({{"enabled",true}});
        if (action == "reopen" || action == "annotation") lifecycle();
    }

    Json paperPixels() const {
        constexpr int side = 96;
        const auto origin = at(32,32);
        at(32+side-1,32+side-1);
        const auto screen = GetDC(nullptr);
        require(screen != nullptr, "acquire screen for paper proof");
        const auto copy = CreateCompatibleDC(screen);
        const auto bitmap = CreateCompatibleBitmap(screen,side,side);
        const auto previous = copy && bitmap ? SelectObject(copy,bitmap) : nullptr;
        const bool selected = previous && previous != HGDI_ERROR;
        bool valid = selected && BitBlt(copy,0,0,side,side,screen,origin.x,origin.y,SRCCOPY);
        ReleaseDC(nullptr,screen);
        std::array<int,side> rows{}, columns{};
        int marks = 0, base = 0;
        for (int y=0; valid && y<side; ++y) {
            for (int x=0; x<side; ++x) {
                const auto pixel = GetPixel(copy,x,y);
                valid = pixel != CLR_INVALID;
                if (!valid) break;
                if (pixel == RGB(248,249,251)) ++base;
                if (GetRValue(pixel) < 244 && GetGValue(pixel) < 247 && GetBValue(pixel) < 251) {
                    ++marks;
                    ++rows[y];
                    ++columns[x];
                }
            }
        }
        if (selected) SelectObject(copy,previous);
        if (bitmap) DeleteObject(bitmap);
        if (copy) DeleteDC(copy);
        require(valid, "read background pixels");
        return {{"pixels",side*side},{"basePixels",base},{"patternPixels",marks},
                {"horizontal",*std::max_element(rows.begin(),rows.end())},
                {"vertical",*std::max_element(columns.begin(),columns.end())}};
    }

    void configurePaper() {
        const Json args = {{"mode",phase},{"color",{248/255.,249/255.,251/255.,1.}},
                           {"patternColor",{217/255.,222/255.,231/255.,1.}}};
        control("background",{{"value",args}});
        frame();
        settle(300);
        const auto current = state();
        const auto background = board->call({{"command","background"}}).at("value");
        require(background.at("mode") == phase && current.at("objects") == 0 &&
                current.at("lastCommit").at("presentedGeneration") == current.at("generation"),
                "background not committed and presented on empty board");
        const auto pixels = paperPixels();
        const int marks = pixels.at("patternPixels");
        const int horizontal = pixels.at("horizontal"), vertical = pixels.at("vertical");
        const auto modeMatches = phase == "plain" ? marks == 0 :
            phase == "dots" ? marks > 0 && horizontal < 48 && vertical < 48 : horizontal >= 72 && vertical >= 72;
        emit("paper", {{"background",background},{"pixels",pixels},{"documentId",current.at("documentId")},
                       {"generation",current.at("generation")},{"camera",current.at("camera")}});
        require(modeMatches && pixels.at("basePixels").get<int>() > 96*96/2,
                "screen pattern or base color does not match SDK background mode");
        steadyAfter = elapsed() + 750;
    }

    void paperNavigation() {
        const auto operationStart = elapsed();
        const auto initial = state();
        std::vector<double> updateMs;
        pinch(initial,&updateMs);
        const auto pinched = state().at("camera");
        const auto& original = initial.at("camera");
        require(std::abs(pinched.at("x").get<double>()-original.at("x").get<double>()) > 0.001 ||
                std::abs(pinched.at("y").get<double>()-original.at("y").get<double>()) > 0.001,
                "two-finger pan did not move camera");
        const auto gesture = elapsed()-operationStart;
        restore(original);
        require(SUCCEEDED(DwmFlush()), "compose restored camera");
        dispatchPreview();
        emit("op", {{"beginMs",operationStart},{"index",++index},{"action",action},{"strokes",0},
                    {"input","touch"},{"preview","unchecked"},{"status",status()},
                    {"gestureMs",gesture},{"updateMs",updateMs},{"camera",pinched}});
    }

    void runPaper() {
        for (size_t i=0; i<phases.size(); ++i) {
            phase = phases[i];
            configurePaper();
            const auto deadline = Ms(seconds)*1000*(i+1)/phases.size();
            emit("phase", {{"name",phase},{"steadyAfter",steadyAfter},{"steadyUntil",deadline}});
            for (iteration=0; elapsed()<deadline; ++iteration) {
                awake();
                action = std::array{"line","line","curve","curve","paperNavigation"}[iteration%5];
                if (action == "paperNavigation") paperNavigation();
                else writeStroke();
                if (elapsed()-sampled>=5000) sample();
            }
            emit("paperEnd", {{"name",phase}});
        }
    }

    void run() {
        require(SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED),
                "keep test desktop awake");
        if (input != "mouse") require(InitializeTouchInjection(4, TOUCH_FEEDBACK_NONE),"initialize touch injection");
        if (input == "pen" || input == "both") {
            pen = std::make_unique<Pen>(1);
            secondPen = std::make_unique<Pen>(2);
        }
        open();
        if (paper) {
            // Keep the calibration fixed through navigation and all background modes.
            control("tool",{{"value",0}});
            board->select("round-handdrawn");
            useContrastPreview(*board);
        }
        const auto version = board->call({{"command","version"}});
#if defined(AXIOM_SOAK_PREVIEW_EVENTS)
        previewEvents = version.at("features").value("windowsInkPreviewEvents",0)==1;
#endif
        start = GetTickCount64();
#if defined(AXIOM_SOAK_INK_SCOPE)
        constexpr bool scoped = true;
#else
        constexpr bool scoped = false;
#endif
        emit("start", {{"sdk",version.at("sdkVersion")},{"revision",version.at("sourceRevision")},
            {"dirty",version.at("dirty")},{"device","Win32 HWND"},{"mode","windows"},{"pid",GetCurrentProcessId()},
            {"status",status()},{"seconds",seconds},{"previewEvents",previewEvents},{"inkScope",scoped}});
        if (paper) {
            RECT rect{};
            require(GetClientRect(child,&rect), "read canvas dimensions");
            DEVMODEW display{};
            display.dmSize = sizeof(display);
            require(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&display), "read display mode");
            emit("display", {{"width",display.dmPelsWidth},{"height",display.dmPelsHeight},
                 {"hz",display.dmDisplayFrequency},{"canvasWidth",rect.right},{"canvasHeight",rect.bottom},
                 {"dpi",GetDpiForWindow(child)}});
        }
        watchPreview();
        sample();
        if (paper) runPaper();
        else while (elapsed()<Ms(seconds)*1000) {
            awake();
            nextAction();
            writeStroke();
            if (elapsed()-sampled>=5000) sample();
        }
        require(state().at("activeContacts") == 0,"stranded contact at finish");
        sample();
        close();
        emit("finish", {{"operations",index}});
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc==5, "use run.py with the interactive Windows desktop");
        require(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2), "per-monitor DPI awareness");
#if defined(AXIOM_SOAK_INK_SCOPE)
        struct Scope {
            axiom_windows_ink_scope id{};
            ~Scope() { if (id) (void)axiom_windows_ink_end(id); }
        } scope;
        require(axiom_windows_ink_begin(&scope.id) == AXIOM_OK, "begin Windows Ink scope");
#endif
        Probe probe(argv);
        try {
            probe.run();
#if defined(AXIOM_SOAK_INK_SCOPE)
            require(axiom_windows_ink_end(scope.id) == AXIOM_OK, "end Windows Ink scope");
            scope.id = 0;
#endif
        } catch (const std::exception& e) {
            probe.emit("error", {{"message",e.what()},{"action",probe.action},{"index",probe.index}});
            throw;
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
