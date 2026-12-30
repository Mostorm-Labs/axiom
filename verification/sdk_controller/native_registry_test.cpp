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
 NativeSessions sessions([](const NativeView& attached) { return makeWindowsNativePlatform(attached, {}); });
 const auto token = sessions.create(R"({"documentId":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","builtinFonts":false,"permission":"localSingleUser"})", {});
 const auto generation = sessions.attach(token, view);
 expect(generation != 0, "bind the actual Windows render surfaces");
 const auto call = [&](const Json& command) { return Json::parse(sessions.call(token, command.dump(), {})); };
 const auto request = [&](const Json& command) {
  const auto result = call(command);
  if (!result.value("ok", false)) throw std::runtime_error(result.dump());
  return result.at("value");
 };
 const auto readResolution = [&] { return request({{"command", "windowsCanvasResolution"}, {"action", "read"}}); };
 const auto policy = request({{"command", "diagnostics"}, {"action", "readCacheProfile"}});
 constexpr auto mib = 1024U * 1024U;
 expect(policy.at("profile") == "default" && policy.at("limits") ==
        Json{{"optionalBytes", 512*mib}, {"sharedBytes", 1536*mib}, {"entryBytes", 64*mib}},
        "Windows must use the shared renderer policy");
 const auto resolution = readResolution();
 expect(resolution.at("limit") == 1080 && resolution.at("renderWidth") == 1920 && resolution.at("renderHeight") == 1010,
        "default to a 1920x1010 render target");
 expect(resolution.at("windowWidth") == 3840 && resolution.at("windowHeight") == 2020,
        "keep the host size independent of the render target");
 const auto state = [&] { return request({{"command", "state"}}); };
 const auto before = state();
 const auto setResolution = [&](int limit, std::uint64_t attachment) {
  return call({{"command", "windowsCanvasResolution"}, {"action", "set"},
               {"limit", limit}, {"attachment", std::to_string(attachment)}});
 };
 expect(setResolution(-1, generation).at("code") == "INVALID_ARGUMENT", "reject an invalid limit");
 expect(setResolution(720, generation + 1).at("code") == "STALE_ATTACHMENT", "reject an old view's request");
 input::PlatformPointerSample sample;
 sample.source = 1;
 sample.pointer = 1;
 sample.timestampNs = 1000;
 sample.x = 30;
 sample.y = 40;
 sample.phase = input::PointerPhase::kDown;
 expect(sessions.input(token, generation, {{sample}}), "start a contact");
 expect(setResolution(720, generation).at("code") == "BUSY", "preserve an active contact");
 sample.timestampNs = 2000;
 sample.phase = input::PointerPhase::kCancel;
 expect(sessions.input(token, generation, {{sample}}), "finish the contact");
 expect(setResolution(720, generation).value("ok", false), "change the attached surface resolution");
 const auto lower = readResolution();
 expect(lower.at("renderWidth") == 1280 && lower.at("renderHeight") == 673,
        "scale both axes within the 720p limit");
 expect(state().at("surface") == before.at("surface") && state().at("camera") == before.at("camera") &&
        state().at("lastCommit").at("ordinal") == before.at("lastCommit").at("ordinal"),
        "changing resolution preserves logical viewport, camera and history");
 RECT preview{};
 EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM output) -> BOOL {
  wchar_t name[64]{};
  if (!GetClassNameW(candidate, name, 64) || std::wcscmp(name, L"AxiomD3D12PreviewOverlay") != 0) return TRUE;
  return !GetClientRect(candidate, reinterpret_cast<RECT*>(output));
 }, reinterpret_cast<LPARAM>(&preview));
 expect(preview.right == 3840 && preview.bottom == 2020, "present the preview across the full host canvas");
 expect(setResolution(0, generation).value("ok", false), "restore native pixels");
 expect(readResolution().at("renderWidth") == 3840 && readResolution().at("renderHeight") == 2020,
        "native mode uses the full host area");
 expect(setResolution(1080, generation).value("ok", false), "return to the default limit");
 expect(SetWindowPos(window, nullptr, 0, 0, 1280, 720, SWP_NOZORDER | SWP_NOACTIVATE), "resize the canvas HWND");
 expect(sessions.resize(token, generation, 640, 360, 2), "resize the attached logical view");
 const auto resized = readResolution();
 expect(resized.at("limit") == 1080 && resized.at("renderWidth") == 1280 && resized.at("renderHeight") == 720,
        "keep the chosen ceiling and use native resolution below it");
 expect(state().at("camera") == before.at("camera"), "resize preserves the camera");
 expect(sessions.close(token), "close the native test session");
}
#endif

class Platform final: public NativeSessionPlatform {
 runtime::RuntimeComposition* owner_=nullptr;
public:
 Json open(runtime::RuntimeComposition& owner,const Json&)override{owner_=&owner;return {{"ok",owner.bindSurface(256,256)}};}
 bool attach(const NativeView&)override{return owner_&&runtime::RuntimePlatformAccess::core(*owner_).rebindSurface();}
 bool detach()override{return owner_&&runtime::RuntimePlatformAccess::core(*owner_).loseSurface();}
 bool resize(float,float,float)override{return true;}
 bool lose()override{return true;}
 static inline bool sawCoverage = false;
 Json frame(bool)override{
  sawCoverage = roundInkCovered;
  return {{"ok",owner_&&owner_->ownerPump()}};
 }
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
 {
  const auto token = sessions.create(R"({"builtinFonts":false})", {});
  expect(sessions.attach(token, view) != 0, "mount a non-Ink platform");
  const auto read = sessions.call(token, R"({"command":"windowsInkPreview","action":"read"})", {});
  expect(Json::parse(read).at("code") == "UNSUPPORTED", "preserve unsupported Windows preview capability");
  expect(sessions.close(token), "close non-Ink session");
 }
 constexpr auto readCache=R"({"command":"diagnostics","action":"readCacheProfile"})";
 constexpr auto readUsage=R"({"command":"diagnostics","action":"readCacheUsage"})";
 const Json allProfiles={"low","medium","high","higher","extreme","maximum","ultra","unlimited"};
 const Json cacheOptions=Json::parse(R"({"builtinFonts":false})");
 const auto limits=[](std::uint32_t optional,std::uint32_t shared,std::uint32_t entry){
  constexpr auto mib=1024U*1024U;
  return Json{{"optionalBytes",optional*mib},{"sharedBytes",shared*mib},{"entryBytes",entry*mib}};
 };
 const Json expected={
  {"low",limits(32,96,8)},{"medium",limits(128,256,32)},{"high",limits(256,512,64)},
  {"higher",limits(384,768,96)},{"extreme",limits(512,1024,128)},
  {"maximum",limits(768,1536,192)},{"ultra",limits(1024,2048,256)},
  {"unlimited",{{"optionalBytes",nullptr},{"sharedBytes",nullptr},{"entryBytes",nullptr}}},
 };
 for(const auto& [profile,limits]:expected.items()){
  auto options=cacheOptions;
  options["diagnostics"]={{"cacheProfile",profile}};
  const auto session=sessions.create(options.dump(),{});
  expect(Json::parse(sessions.call(session,readCache,{})).at("code")=="NOT_ATTACHED","cache state waits for attachment");
  expect(Json::parse(sessions.call(session,readUsage,{})).at("code")=="NOT_ATTACHED","usage waits for attachment");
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
 expect(defaults.at("profile")=="default"&&defaults.at("limits")==limits(512,1536,64),
        "native sessions must use the shared defaults");
 {
  const auto state=Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("value");
  Json metadata={{"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}}};
  auto command=metadata;
  command["command"]="snapshot";
  command["generation"]=state.at("generation");
  std::string bytes;
  const auto captured=Json::parse(sessions.call(token,command.dump(),{},&bytes));
  expect(captured.value("ok",false)&&!bytes.empty(),"capture native cache fixture");
  metadata["checkpointDigest"]=captured.at("checkpointDigest");
  metadata["resourceBinding"]="1";
  Json restore={{"documentId",state.at("documentId")},{"restore",metadata},{"builtinFonts",false}};
  const std::span<const std::uint8_t> snapshot{reinterpret_cast<const std::uint8_t*>(bytes.data()),bytes.size()};
  for (const bool explicitlyLow : {false,true}) {
   if (explicitlyLow) restore["diagnostics"]={{"cacheProfile","low"}};
   const auto restored=sessions.createHeadless(restore.dump(),snapshot,120,80);
   const auto cache=Json::parse(sessions.call(restored,readCache,{})).at("value");
   expect(cache.at("profile")== (explicitlyLow?"low":"default") &&
          cache.at("limits")== (explicitlyLow?expected.at("low"):defaults.at("limits")),
          "headless snapshot restore must honor the destination policy");
   expect(sessions.close(restored),"close restored session");
  }
 }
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
 {
  // The Android acceleration layer follows the displayed brush, independently of the Skia debug tint.
  const auto call = [&](const char* request) {
   expect(Json::parse(sessions.call(token, request, {})).at("ok"), "configure round ink feedback");
  };
  call(R"({"command":"control","kind":"preset","profileId":"round-regular","revision":2})");
  call(R"({"command":"control","kind":"ink","color":[0.125,0.25,0.375,0.5],"opacity":0.5,"size":8})");
  call(R"({"command":"diagnostics","action":"setInkPreviewColor","color":[1,0,0,1]})");
  const auto readPaint = [&](std::uint64_t time) {
   auto pen = sample;
   pen.capabilities.tool = input::PointerTool::kPen;
   pen.timestampNs = time;
   pen.phase = input::PointerPhase::kDown;
   AndroidInkFeedback feedback;
   feedback.readStyle = true;
   expect(sessions.input(token, next, {{pen}}, &feedback) && feedback.admitted && feedback.kind == 1,
          "round pen supplies platform feedback");
   expect(sessions.frame(token, next, nullptr, pen.source, pen.pointer) && Platform::sawCoverage,
          "only the admitted round contact may skip a preview");
   expect(sessions.frame(token, next) && !Platform::sawCoverage, "lost acceleration restores the next frame");
   expect(sessions.frame(token, next, nullptr, pen.source, pen.pointer+1) && !Platform::sawCoverage,
          "a foreign pointer never suppresses preview work");
   expect(!sessions.frame(token, first, nullptr, pen.source, pen.pointer), "reject stale coverage attachment");
   pen.timestampNs++;
   pen.phase = input::PointerPhase::kCancel;
   expect(sessions.input(token, next, {{pen}}), "cancel feedback probe");
   expect(sessions.frame(token, next, nullptr, pen.source, pen.pointer) && !Platform::sawCoverage,
          "cancellation clears preview coverage");
   return feedback.color;
  };
  const auto light = readPaint(2100);
  expect(light == std::array<float,4>{.125f,.25f,.375f,.25f}, "use brush paint and effective opacity");
  call(R"({"command":"boardColorMode","action":"set","mode":"dark"})");
  expect(readPaint(2200) == std::array<float,4>{.625f,.75f,.875f,.25f}, "display dark ink without changing alpha");
  call(R"({"command":"boardColorMode","action":"set","mode":"light"})");
  expect(readPaint(2300) == light, "restore authored ink after a mode change");
  call(R"({"command":"diagnostics","action":"setInkPreviewColor","color":null})");
 }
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
 const auto usage=Json::parse(sessions.call(token,readUsage,{}));
 expect(usage.value("ok",false),"cache usage available on normal native transport");
 const auto bytes=usage.at("value");
 for (const auto* key : {"canonicalBytes", "previewBytes"}) {
  const auto& count=bytes.at(key).get_ref<const std::string&>();
  expect(!count.empty() && count.find_first_not_of("0123456789")==std::string::npos,
         "usage reports exact decimal bytes");
 }
 expect(readState().at("lastCommit")==before.at("lastCommit"),"reading cache usage leaves the last commit unchanged");
 expect(!sessions.hover(token,first,104,49),"stale hover generation");
 expect(!sessions.hover(std::string(32,'f'),next,104,49),"unknown hover session");
 expect(!sessions.hover(token,next,std::numeric_limits<float>::infinity(),49),"nonfinite hover coordinates");
 bool foreignHover=true;std::thread hoverThread([&]{foreignHover=sessions.hover(token,next,104,49);});hoverThread.join();
 expect(!foreignHover,"hover must run on the owner thread");
 expect(sessions.hover(token,next,104,49),"host hover admission");
 const auto after=readState();
 expect(after.at("generation")==before.at("generation")&&after.at("objects")==1&&after.at("activeContacts")==0,
  "hover leaves the document and contacts unchanged");
 std::uint32_t cursor=99;
 expect(sessions.hover(token,next,-1,-1,&cursor)&&cursor==0,"host hover leave resets cursor");
 expect(Json::parse(sessions.call(token,R"({"command":"close"})",{})).at("code")=="HOST_ONLY","explicit close lane");
 expect(sessions.close(token),"close");expect(!sessions.close(token),"closed token");
 expect(Json::parse(sessions.call(token,R"({"command":"state"})",{})).at("code")=="INVALID_SESSION","late command");
 std::cout<<"Native session real Runtime ownership/token/thread/detach/remount PASS\n";
}
