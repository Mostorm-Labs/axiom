#include "native_session.hpp"
#include "session.hpp"
#include <canvas/runtime/internal/runtime_composition_core.hpp>
#include <canvas/runtime/internal/runtime_platform_access.hpp>
#include <limits>
#include <stdexcept>
#include <thread>
#include <iostream>
#if defined(_WIN32)
#include "windows_surface.hpp"
#include <windows.h>
#include <cwchar>
#endif
using namespace canvas;
using namespace canvas::sdk;
namespace {
void expect(bool v,const char* message){if(!v)throw std::runtime_error(message);}
#if defined(_WIN32)
void checkWindowsCanvasResolution() {
 const auto window = CreateWindowExW(0, L"STATIC", L"Axiom native canvas test", WS_POPUP,
                                    0, 0, 3840, 2020, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
 expect(window != nullptr, "create a Windows canvas HWND");
 struct Window { HWND handle; ~Window() { DestroyWindow(handle); } } ownedWindow{window};
 const NativeView view{window, &ownedWindow, 1920, 1010, 2};
 Session session(makeWindowsNativePlatform(view, {}));
 const auto request = [&](std::string_view command) {
  const auto result = Json::parse(session.call(command));
  if (!result.value("ok", false)) throw std::runtime_error(result.dump());
  return result;
 };
 request(R"({"command":"open","documentId":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","builtinFonts":false})");
 const auto metrics = session.composition()->surfaceMetrics();
 expect(metrics && metrics->available, "bind the actual Windows render surfaces");
 expect(metrics->logicalWidth == 1920 && metrics->logicalHeight == 1010 && metrics->devicePixelRatio == 2,
        "keep the host logical viewport and DPI");
 if (metrics->width != 1920 || metrics->height != 1010) {
  throw std::runtime_error("expected a 1920x1010 render target, got " +
                           std::to_string(metrics->width) + "x" + std::to_string(metrics->height));
 }
 RECT preview{};
 EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM output) -> BOOL {
  wchar_t name[64]{};
  if (!GetClassNameW(candidate, name, 64) || std::wcscmp(name, L"AxiomD3D12PreviewOverlay") != 0) return TRUE;
  return !GetClientRect(candidate, reinterpret_cast<RECT*>(output));
 }, reinterpret_cast<LPARAM>(&preview));
 expect(preview.right == 3840 && preview.bottom == 2020, "present the preview across the full host canvas");
 const auto camera = request(R"({"command":"state"})").at("value").at("camera");
 expect(SetWindowPos(window, nullptr, 0, 0, 1280, 720, SWP_NOZORDER | SWP_NOACTIVATE), "resize the canvas HWND");
 request(R"({"command":"resize","width":640,"height":360,"dpr":2})");
 const auto resized = session.composition()->surfaceMetrics();
 expect(resized && resized->available && resized->width == 1280 && resized->height == 720,
        "render the smaller window at its native resolution");
 expect(request(R"({"command":"state"})").at("value").at("camera") == camera, "resize preserves the camera");
 request(R"({"command":"close"})");
}
#endif

class Platform final: public NativeSessionPlatform {
 runtime::RuntimeComposition* owner_=nullptr;
public:
 Json open(runtime::RuntimeComposition& owner,const Json&)override{owner_=&owner;return {{"ok",owner.bindSurface(256,256)}};}
 bool attach(const NativeView&)override{return owner_&&runtime::RuntimePlatformAccess::core(*owner_).rebindSurface();}
 bool detach()override{return owner_&&runtime::RuntimePlatformAccess::core(*owner_).loseSurface();}
 bool loadFonts()override{return true;}
 bool resize(float,float,float)override{return true;}
 bool lose()override{return true;}
 Json frame(bool)override{return {{"ok",owner_&&owner_->ownerPump()}};}
 bool shutdown()override{return true;}
 void release()noexcept override{owner_=nullptr;}
 std::uint64_t nowNs()const noexcept override{return 1000000000;}
};
}
int main(){
#if defined(_WIN32)
 try { checkWindowsCanvasResolution(); }
 catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
#endif
 NativeSessions sessions([](const NativeView&){return std::make_unique<Platform>();});
 const NativeView view{reinterpret_cast<void*>(1),reinterpret_cast<void*>(3),256,256,1};
 constexpr auto readCache=R"({"command":"diagnostics","action":"readCacheProfile"})";
 const Json allProfiles={"low","medium","high","unlimited"};
 const Json cacheOptions=Json::parse(R"({"builtinFonts":false})");
 const auto limits=[](std::uint32_t optional,std::uint32_t shared,std::uint32_t entry){
  constexpr auto mib=1024U*1024U;
  return Json{{"optionalBytes",optional*mib},{"sharedBytes",shared*mib},{"entryBytes",entry*mib}};
 };
 const Json expected={
  {"low",limits(32,96,8)},{"medium",limits(128,256,32)},{"high",limits(256,512,64)},
  {"unlimited",{{"optionalBytes",nullptr},{"sharedBytes",nullptr},{"entryBytes",nullptr}}},
 };
 for(const auto& [profile,limits]:expected.items()){
  auto options=cacheOptions;
  options["diagnostics"]={{"cacheProfile",profile}};
  const auto session=sessions.create(options.dump(),{});
  expect(Json::parse(sessions.call(session,readCache,{})).at("code")=="NOT_ATTACHED","cache state waits for attachment");
  const auto generation=sessions.attach(session,view);
  expect(generation!=0,"attach with requested cache profile");
  const auto reply=Json::parse(sessions.call(session,readCache,{}));
  expect(reply.value("ok",false),"cache diagnostics available on normal native transport");
  const auto state=reply.at("value");
  expect(state.at("profile")==profile&&state.at("limits")==limits&&
         state.at("supportedProfiles")==allProfiles,"effective cache configuration");
  expect(sessions.detach(session,generation)&&sessions.attach(session,view)>generation,"cache session remount");
  expect(Json::parse(sessions.call(session,readCache,{})).at("value")==state,"same budget after remount");
  expect(sessions.close(session),"close cache session");
 }
 for(const Json& invalid : {Json("unknown"),Json(4),Json(nullptr)}){
  auto options=cacheOptions;
  options["diagnostics"]={{"cacheProfile",invalid}};
  bool rejected=false;
  try { (void)sessions.create(options.dump(),{}); }
  catch(const std::invalid_argument&) { rejected=true; }
  expect(rejected,"invalid cache profile is rejected before attachment");
 }
 const auto token=sessions.create(R"({"documentId":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","builtinFonts":false,"permission":"localSingleUser"})",{});
 expect(token.size()==32,"opaque session token");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("code")=="NOT_ATTACHED","detached admission");
 const auto first=sessions.attach(token,NativeView{reinterpret_cast<void*>(1),reinterpret_cast<void*>(3),256,256,1});
 expect(first!=0,"initial native attachment");
 const auto defaults=Json::parse(sessions.call(token,readCache,{})).at("value");
 expect(defaults.at("profile")=="default"&&defaults.at("limits").at("sharedBytes").get<std::size_t>()>0,
        "omitted profile reports platform default");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("value").at("documentId")==std::string(32,'a'),"real document owner");
 expect(sessions.attach(token,NativeView{reinterpret_cast<void*>(2),reinterpret_cast<void*>(4),256,256,1})==0,"single view binding");
 input::PlatformPointerBatch down;input::PlatformPointerSample sample;
 sample.source=1;sample.pointer=7;sample.timestampNs=1000;sample.x=30;sample.y=30;sample.phase=input::PointerPhase::kDown;down.samples.push_back(sample);
 expect(sessions.input(token,first,down),"native pointer admission");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("value").at("activeContacts")==1,"native contact tracked by Session admission");
 sample.phase=input::PointerPhase::kCancel;sample.timestampNs=2000;down.samples={sample};
 expect(sessions.input(token,first,down),"native pointer cancellation");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("value").at("activeContacts")==0,"native terminal contact retired");
 std::string foreign;std::thread thread([&]{foreign=sessions.call(token,R"({"command":"state"})",{});});thread.join();expect(Json::parse(foreign).at("code")=="WRONG_THREAD","owner thread");
 expect(!sessions.detach(token,first+1),"stale detach");
 expect(sessions.detach(token,first),"detach");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("code")=="NOT_ATTACHED","no commands without view");
 const auto next=sessions.attach(token,NativeView{reinterpret_cast<void*>(2),reinterpret_cast<void*>(4),256,256,1});expect(next>first,"remount generation");
 expect(!sessions.frame(token,first),"stale frame");
 expect(Json::parse(sessions.call(token,R"({"command":"control","kind":"preset","profileId":"crayon-wax-v1","revision":3})",{})).at("ok"),"shared Runtime control");
 expect(Json::parse(sessions.call(token,R"({"command":"pointer","source":1,"pointer":1,"timestampNs":1,"phase":0,"x":40,"y":40})",{})).at("code")=="HOST_ONLY","no JS input shortcut");
 expect(Json::parse(sessions.call(token,R"({"command":"hover","x":40,"y":40})",{})).at("code")=="HOST_ONLY","no JS hover shortcut");
 const auto shape=R"({"command":"control","kind":"shape","value":0})";
 expect(Json::parse(sessions.call(token,shape,{})).at("ok"),"select native rectangle tool");
 sample.phase=input::PointerPhase::kDown;sample.x=24;sample.y=45;sample.timestampNs=3000;down.samples={sample};
 expect(sessions.input(token,next,down),"start first rectangle");
 sample.phase=input::PointerPhase::kMove;sample.x=84;sample.y=97;sample.timestampNs=4000;down.samples={sample};
 expect(sessions.input(token,next,down),"size first rectangle");
 sample.phase=input::PointerPhase::kUp;sample.timestampNs=5000;down.samples={sample};
 expect(sessions.input(token,next,down),"commit first rectangle");
 expect(Json::parse(sessions.call(token,shape,{})).at("ok"),"reselect native rectangle tool");
 const auto readState=[&]{return Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("value");};
 const auto before=readState();
 expect(before.at("objects")==1,"one committed shape before hover");
 expect(!sessions.hover(token,first,104,49),"stale hover generation");
 expect(!sessions.hover(std::string(32,'f'),next,104,49),"unknown hover session");
 expect(!sessions.hover(token,next,std::numeric_limits<float>::infinity(),49),"nonfinite hover coordinates");
 bool foreignHover=true;std::thread hoverThread([&]{foreignHover=sessions.hover(token,next,104,49);});hoverThread.join();
 expect(!foreignHover,"hover must run on the owner thread");
 expect(sessions.hover(token,next,104,49),"host hover admission");
 const auto after=readState();
 expect(after.at("generation")==before.at("generation")&&after.at("objects")==1&&after.at("activeContacts")==0,
  "hover leaves the document and contacts unchanged");
 expect(sessions.hover(token,next,-1,-1),"host hover leave admission");
 expect(Json::parse(sessions.call(token,R"({"command":"close"})",{})).at("code")=="HOST_ONLY","explicit close lane");
 expect(sessions.close(token),"close");expect(!sessions.close(token),"closed token");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("code")=="INVALID_SESSION","late command");
 std::cout<<"Native session real Runtime ownership/token/thread/detach/remount PASS\n";
}
