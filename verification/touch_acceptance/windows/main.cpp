#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <axiom/axiom.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <utility>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {
using Json=axiom::Json;
enum : int { kPreset=100,kApply,kDefaults,kSeed,kUndo,kRedo,kSave,kReopen,kPen,kPalm,kGroup,kRound,kSw,kSh,kPw,kPh,kSize,kMove,kStatus,kInfo };
constexpr UINT kPoll=1;
const std::array<const char*,7> groups{"unmarked","fine-pen","thick-pen","index","thumb","palm","fist"};
struct Raw { int width=0,height=0;bool available=false;std::string group,round; };
struct App {
 HWND window{},host{},canvas{},status{},info{},pen{},palm{},group{},round{};
 std::array<HWND,6> numbers{};std::unique_ptr<axiom::Runtime> runtime;
 std::filesystem::path dir;std::map<UINT32,Raw> raw;std::map<std::string,std::pair<std::string,std::string>> contactGroups;std::string build,pending;bool poll=false,closing=false;
};
std::string text(HWND w) {const int n=GetWindowTextLengthW(w);std::wstring v(static_cast<std::size_t>(n)+1,L'\0');GetWindowTextW(w,v.data(),n+1);v.resize(static_cast<std::size_t>(n));int bytes=WideCharToMultiByte(CP_UTF8,0,v.data(),n,nullptr,0,nullptr,nullptr);std::string out(static_cast<std::size_t>(bytes),'\0');if(bytes)WideCharToMultiByte(CP_UTF8,0,v.data(),n,out.data(),bytes,nullptr,nullptr);return out;}
std::wstring wide(const std::string& s){int n=MultiByteToWideChar(CP_UTF8,0,s.data(),static_cast<int>(s.size()),nullptr,0);std::wstring out(static_cast<std::size_t>(n),L'\0');if(n)MultiByteToWideChar(CP_UTF8,0,s.data(),static_cast<int>(s.size()),out.data(),n);return out;}
void status(App& a,const std::string& s){SetWindowTextW(a.status,wide(s).c_str());}
std::string group(const App& a){const auto n=SendMessageW(a.group,CB_GETCURSEL,0,0);return n>=0 && static_cast<std::size_t>(n)<groups.size()?groups[static_cast<std::size_t>(n)]:"unmarked";}
void log(App& a,Json j){j["group"]=group(a);j["round"]=text(a.round);j["tickMs"]=GetTickCount64();std::ofstream f(a.dir/L"data"/L"native-events.jsonl",std::ios::app|std::ios::binary);f<<j.dump()<<'\n';}
HWND control(App& a,const wchar_t* cls,const wchar_t* label,DWORD style,int id,int x,int y,int w,int h) {
 const int dpi=static_cast<int>(GetDpiForWindow(a.window));const auto scaled=[dpi](int value){return MulDiv(value,dpi,96);};
 return CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|style,scaled(x),scaled(y),scaled(w),scaled(h),a.window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
}
void setFont(HWND w){static HFONT f=CreateFontW(-MulDiv(15,static_cast<int>(GetDpiForWindow(w)),72),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(f),TRUE);}
void combo(HWND w,std::initializer_list<const wchar_t*> values){for(auto v:values)SendMessageW(w,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(v));SendMessageW(w,CB_SETCURSEL,0,0);}
float number(HWND w){const auto s=text(w);std::size_t end=0;const auto v=std::stof(s,&end);if(end!=s.size()||!std::isfinite(v)||v<=0)throw std::runtime_error("参数必须是大于零的有限数值");return v;}
Json policy(App& a){return {{"penFingerMode",SendMessageW(a.pen,CB_GETCURSEL,0,0)==1?"separated":"unified"},
 {"palmMode",std::array<const char*,3>{"off","reject","smartEraser"}[static_cast<std::size_t>((std::max)(LRESULT{0},SendMessageW(a.palm,CB_GETCURSEL,0,0)))]},
 {"stylusThreshold",{{"width",number(a.numbers[0])},{"height",number(a.numbers[1])}}},
 {"palmThreshold",{{"width",number(a.numbers[2])},{"height",number(a.numbers[3])}}},
 {"palmEraser",{{"size",number(a.numbers[4])},{"minMoveDistance",number(a.numbers[5])}}}};}
void showPolicy(App& a,const Json& p){SendMessageW(a.pen,CB_SETCURSEL,p.at("penFingerMode")=="separated"?1:0,0);const auto m=p.at("palmMode").get<std::string>();SendMessageW(a.palm,CB_SETCURSEL,m=="reject"?1:m=="smartEraser"?2:0,0);
 const std::array<double,6> v{p.at("stylusThreshold").at("width"),p.at("stylusThreshold").at("height"),p.at("palmThreshold").at("width"),p.at("palmThreshold").at("height"),p.at("palmEraser").at("size"),p.at("palmEraser").at("minMoveDistance")};for(std::size_t i=0;i<v.size();++i)SetWindowTextW(a.numbers[i],std::to_wstring(v[i]).c_str());}
LRESULT CALLBACK canvasProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){auto& a=*reinterpret_cast<App*>(data);if(m==WM_POINTERDOWN||m==WM_POINTERUPDATE||m==WM_POINTERUP){const UINT32 id=GET_POINTERID_WPARAM(wp);POINTER_TOUCH_INFO touch{};auto& r=a.raw[id];if(m==WM_POINTERDOWN){r.group=group(a);r.round=text(a.round);}if(GetPointerTouchInfo(id,&touch)){const RECT box=touch.rcContact;r.width=box.right-box.left;r.height=box.bottom-box.top;r.available=(touch.touchMask&TOUCH_MASK_CONTACTAREA)!=0&&r.width>0&&r.height>0;log(a,{{"kind","platform-input"},{"pointer",id},{"message",m},{"rawWidth",r.width},{"rawHeight",r.height},{"rawUnit","physical-screen-px"},{"rawAvailable",r.available},{"contactGroup",r.group},{"contactRound",r.round}});}if(m==WM_POINTERUP)a.raw.erase(id);}return DefSubclassProc(w,m,wp,lp);}
void resize(App& a){if(!a.runtime)return;RECT r{};GetClientRect(a.window,&r);const int dpi=static_cast<int>(GetDpiForWindow(a.window));const auto px=[dpi](int value){return MulDiv(value,dpi,96);};const int width=(std::max)(px(320),static_cast<int>(r.right)-px(390)),height=(std::max)(px(200),static_cast<int>(r.bottom)-px(165));MoveWindow(a.host,px(8),px(158),width-px(16),height-px(8),TRUE);MoveWindow(a.info,width,px(158),px(380),height-px(8),TRUE);const float dpr=static_cast<float>(dpi)/96.0F;a.runtime->resize(static_cast<float>(width-px(16))/dpr,static_cast<float>(height-px(8))/dpr,dpr);}
void createRuntime(App& a,const Json* restore=nullptr){axiom::Options options{a.host};options.assetRoot=(a.dir/L"assets").wstring();if(restore){options.open={{"documentId",restore->at("documentId")},{"restore",restore->at("metadata")}};options.snapshot=restore->at("bytes").get<std::vector<std::uint8_t>>();}a.runtime=std::make_unique<axiom::Runtime>(std::move(options));a.canvas=static_cast<HWND>(a.runtime->window());SetWindowSubclass(a.canvas,canvasProc,1,reinterpret_cast<DWORD_PTR>(&a));resize(a);a.runtime->permission(1);const auto info=a.runtime->buildInfo();a.build="SDK "+info.value("sdkVersion",std::string{})+" / "+info.value("sourceRevision",std::string{});log(a,{{"kind","build"},{"info",info}});}
void destroyRuntime(App& a){if(!a.runtime)return;if(!a.runtime->close())throw std::runtime_error("画布仍忙，请抬起全部触点后重试");a.runtime.reset();a.canvas=nullptr;a.raw.clear();a.contactGroups.clear();}
void seed(App& a){destroyRuntime(a);createRuntime(a);const std::array<Json,3> colors{Json::array({.08,.12,.18,1}),Json::array({.08,.25,.75,1}),Json::array({.15,.48,.28,1})};for(std::size_t i=0;i<colors.size();++i){const auto y=140.0+38*i;a.runtime->invoke("submitStroke",{{"brush",{{"size",14},{"color",colors[i]},{"pressureSource",1}}},{"samples",Json::array({{{"x",50},{"y",y},{"tMs",0}},{{"x",550},{"y",y},{"tMs",32}}})}});}a.runtime->invoke("createShape",{{"kind","rectangle"},{"bounds",{{"x",650},{"y",60},{"width",90},{"height",70}}}});a.runtime->ink();showPolicy(a,a.runtime->getTouchPolicy());status(a,"样例就绪：旧笔迹与图形已放置，下方可书写");log(a,{{"kind","seed"},{"state",a.runtime->state()}});}
Json capture(App& a){const auto state=a.runtime->state();if(state.at("activeContacts").get<unsigned>()!=0)throw std::runtime_error("请先抬起所有触点");const auto snap=a.runtime->snapshot({{"generation",state.at("generation")},{"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}}});return {{"documentId",state.at("documentId")},{"metadata",{{"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}},{"checkpointDigest",snap.value.at("checkpointDigest")},{"resourceBinding","1"}}},{"bytes",snap.bytes},{"objects",state.at("objects")}};}
void save(App& a){auto j=capture(a);std::ofstream f(a.dir/L"data"/L"native-snapshot.json",std::ios::binary|std::ios::trunc);if(!f)throw std::runtime_error("无法保存快照");f<<j.dump();if(!f)throw std::runtime_error("保存快照失败");log(a,{{"kind","saved"},{"objects",j.at("objects")}});status(a,"快照已保存至本地");}
void reopen(App& a){save(a);std::ifstream f(a.dir/L"data"/L"native-snapshot.json",std::ios::binary);const auto saved=Json::parse(f);const auto p=a.runtime->getTouchPolicy();destroyRuntime(a);createRuntime(a,&saved);a.runtime->setTouchPolicy(p);const auto now=a.runtime->state().at("objects");if(now!=saved.at("objects"))throw std::runtime_error("重开后对象数不一致");showPolicy(a,p);log(a,{{"kind","reopened"},{"objects",now}});status(a,"已保存并重开，画面对象数一致");}
void poll(App& a){if(!a.runtime)return;auto facts=a.runtime->invoke("__touchAcceptance").value.at("value");std::map<std::string,bool> active;for(auto& c:facts["contacts"]){const auto id=c.at("pointer").get<std::string>();active[id]=true;auto [it,inserted]=a.contactGroups.try_emplace(id,group(a),text(a.round));(void)inserted;c["contactGroup"]=it->second.first;c["contactRound"]=it->second.second;}std::erase_if(a.contactGroups,[&](const auto& item){return !active.contains(item.first);});std::ostringstream s;
 s<<a.build<<"\r\nRuntime 书写数 "<<facts.at("writers")<<"  擦除数 "<<facts.at("erasers")<<"\r\n";
 for(const auto& c:facts.at("contacts")){s<<"Runtime ID "<<c.at("pointer").get<std::string>()<<" 分类 "<<(c.at("classification").is_null()?"待稳定":c.at("classification").get<std::string>())<<" 动作 "<<c.at("action").get<std::string>()<<"\r\n归一化 "<<(c.at("geometryAvailable").get<bool>()?c.at("width").dump():"未知")<<" x "<<(c.at("geometryAvailable").get<bool>()?c.at("height").dump():"未知")<<" 屏幕逻辑像素，有效 "<<(c.at("geometryAvailable").get<bool>()?"是":"否")<<"\r\n";}
 if(facts.at("contacts").empty())s<<"无活动 Runtime 触点\r\n";
 for(const auto& [id,r]:a.raw)s<<"系统 ID "<<id<<" 原始 "<<r.width<<" x "<<r.height<<" 物理屏幕像素，有效 "<<(r.available?"是":"否")<<" 组 "<<r.group<<"\r\n";
 s<<"未收到的原始值显示为未知；系统 ID 与 Runtime ID 分开记录。\r\n\r\n操作：单笔、单指平移、双指缩放、双笔；切换六种组合并轻放掌根。\r\n一笔写时掌擦旧笔，第二笔落下停擦；第二笔抬起但手掌不抬时不得恢复。手掌抬起重触后可再次擦。\r\n分别撤销/重做，保存重开并核对画面。\r\n";
 SetWindowTextW(a.info,wide(s.str()).c_str());static std::string previous;const auto now=facts.dump();if(now!=previous){previous=now;log(a,{{"kind","runtime-state"},{"value",facts}});}}

void act(App& a,int id){switch(id){case kPreset:SendMessageW(a.pen,CB_SETCURSEL,1,0);SendMessageW(a.palm,CB_SETCURSEL,2,0);[[fallthrough]];case kApply:{const auto p=a.runtime->setTouchPolicy(policy(a));showPolicy(a,p);log(a,{{"kind","policy"},{"value",p}});status(a,"参数已应用到新触点");break;}case kDefaults:showPolicy(a,a.runtime->resetTouchPolicy());status(a,"已恢复统一 + 关闭");break;case kSeed:seed(a);break;case kUndo:a.runtime->undo();break;case kRedo:a.runtime->redo();break;case kSave:save(a);break;case kReopen:reopen(a);break;}}
LRESULT CALLBACK windowProc(HWND w,UINT m,WPARAM wp,LPARAM lp){auto* a=reinterpret_cast<App*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){a=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(a));}if(a){if(m==WM_COMMAND&&HIWORD(wp)==BN_CLICKED){a->pending=std::to_string(LOWORD(wp));return 0;}if(m==WM_SIZE){a->pending="resize";return 0;}if(m==WM_TIMER){a->poll=true;return 0;}if(m==WM_CLOSE){a->closing=true;PostQuitMessage(0);return 0;}}return DefWindowProcW(w,m,wp,lp);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR command,int){
 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);App a;wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);a.dir=std::filesystem::path(exe).parent_path();std::filesystem::create_directories(a.dir/L"data");
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=windowProc;cls.lpszClassName=L"AxiomTouchAcceptance";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);if(!RegisterClassW(&cls))return 2;
 a.window=CreateWindowW(cls.lpszClassName,L"Axiom 触控验收 · Windows 原生",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1500,950,nullptr,nullptr,instance,&a);if(!a.window)return 2;
 auto button=[&](int id,const wchar_t* name,int x){setFont(control(a,L"BUTTON",name,BS_PUSHBUTTON,id,x,8,105,40));};button(kPreset,L"分离+智能",8);button(kApply,L"应用参数",118);button(kDefaults,L"恢复默认",228);button(kSeed,L"恢复样例",338);button(kUndo,L"撤销",448);button(kRedo,L"重做",558);button(kSave,L"保存",668);button(kReopen,L"保存后重开",778);
 a.pen=control(a,L"COMBOBOX",L"",CBS_DROPDOWNLIST,kPen,8,54,110,240);combo(a.pen,{L"统一",L"分离"});a.palm=control(a,L"COMBOBOX",L"",CBS_DROPDOWNLIST,kPalm,125,54,135,240);combo(a.palm,{L"关闭",L"防误触",L"智能板擦"});setFont(a.pen);setFont(a.palm);
 const std::array<const wchar_t*,6> labels{L"细笔宽",L"细笔高",L"手掌宽",L"手掌高",L"板擦尺寸",L"最小位移"};const std::array<const wchar_t*,6> defaults{L"4",L"4",L"24",L"16",L"80",L"12"};for(std::size_t i=0;i<labels.size();++i){int x=270+static_cast<int>(i)*155;setFont(control(a,L"STATIC",labels[i],0,0,x,54,80,25));a.numbers[i]=control(a,L"EDIT",defaults[i],WS_BORDER|ES_AUTOHSCROLL,kSw+static_cast<int>(i),x+75,52,70,30);setFont(a.numbers[i]);}
 a.group=control(a,L"COMBOBOX",L"",CBS_DROPDOWNLIST,kGroup,8,92,140,260);combo(a.group,{L"未标记",L"细笔",L"粗笔",L"食指",L"拇指",L"掌根",L"拳头"});setFont(control(a,L"STATIC",L"轮次",0,0,160,96,40,22));a.round=control(a,L"EDIT",L"1",WS_BORDER|ES_AUTOHSCROLL,kRound,205,90,55,30);setFont(a.group);setFont(a.round);a.status=control(a,L"STATIC",L"正在创建",0,kStatus,275,95,1000,25);setFont(a.status);a.host=control(a,L"STATIC",L"",WS_CLIPCHILDREN,0,8,158,900,600);a.info=control(a,L"EDIT",L"",WS_BORDER|ES_MULTILINE|ES_READONLY|WS_VSCROLL,kInfo,920,158,380,600);setFont(a.info);SetTimer(a.window,kPoll,100,nullptr);
 try{seed(a);if(command&&wcsstr(command,L"--smoke")){act(a,kPreset);if(a.runtime->getTouchPolicy().at("palmMode")!="smartEraser")throw std::runtime_error("smoke policy");act(a,kUndo);act(a,kRedo);reopen(a);poll(a);log(a,{{"kind","smoke-ok"},{"input","programmatic"}});destroyRuntime(a);DestroyWindow(a.window);return 0;}ShowWindow(a.window,SW_SHOWMAXIMIZED);MSG m;while(GetMessageW(&m,nullptr,0,0)>0){TranslateMessage(&m);DispatchMessageW(&m);try{if(!a.pending.empty()){auto value=std::exchange(a.pending,std::string{});if(value=="resize")resize(a);else act(a,std::stoi(value));}if(std::exchange(a.poll,false))poll(a);}catch(const std::exception& e){status(a,e.what());log(a,{{"kind","error"},{"message",e.what()}});}}destroyRuntime(a);return 0;}catch(const std::exception& e){log(a,{{"kind","startup-error"},{"message",e.what()}});return 1;}
}
