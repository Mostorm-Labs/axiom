#include "native_session.hpp"
#include "ink_preview_style.hpp"
#if defined(_WIN32)
#include "windows_ink_options.hpp"
#endif
#include <canvas/runtime/internal/runtime_platform_access.hpp>
#include <canvas/runtime/internal/runtime_composition_core.hpp>
#include <random>
#include <limits>
#include <cmath>
#include <chrono>

namespace canvas::sdk {
namespace {
bool validRenderLimit(const Json& value) {
 return value.is_number_integer() && (value == 0 || (value >= 240 && value <= 4320));
}
std::string error(const char* code){return Json{{"ok",false},{"code",code}}.dump();}
bool validDimensions(float w,float h,float dpr){return std::isfinite(w)&&std::isfinite(h)&&std::isfinite(dpr)&&w>0&&h>0&&dpr>0&&w*dpr<=16384&&h*dpr<=16384;}
bool valid(const NativeView& v){return v.canonical&&v.preview&&v.canonical!=v.preview&&validDimensions(v.width,v.height,v.dpr);}
// A logical CPU-only target. Image export uses the Runtime's production raster
// renderer; no presentation or platform display receipt is synthesized here.
class HeadlessPlatform final : public NativeSessionPlatform {
 runtime::RuntimeComposition* owner_=nullptr;
 std::uint32_t width_,height_;
public:
 HeadlessPlatform(std::uint32_t w,std::uint32_t h):width_(w),height_(h){}
 Json open(runtime::RuntimeComposition& owner,const Json&) override {owner_=&owner;return {{"ok",owner.bindSurface(width_,height_)}};}
 bool attach(const NativeView&) override {return false;}
 bool detach() override {return false;}
 bool resize(float,float,float) override {return false;}
 bool lose() override {return false;}
 Json frame(bool) override {return {{"ok",owner_&&runtime::RuntimePlatformAccess::core(*owner_).headlessOwnerPump()}};}
 bool shutdown() override {return true;}
 void release() noexcept override {owner_=nullptr;}
 std::uint64_t nowNs() const noexcept override {return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
};
std::string opaque(){std::random_device random;std::string s;constexpr char hex[]="0123456789abcdef";for(unsigned i=0;i<16;++i){const auto b=random()&255;s+=hex[b>>4];s+=hex[b&15];}return s;}

class PlatformInputPause {
public:
 explicit PlatformInputPause(NativeSessionPlatform& platform) : platform_(platform) {}
 ~PlatformInputPause() { if (paused_) platform_.resumePlatformInput(); }
 bool begin() { return paused_ = platform_.pausePlatformInput(); }
 void keepPaused() noexcept { paused_ = false; }
private:
 NativeSessionPlatform& platform_;
 bool paused_ = false;
};

void observeInk(runtime::RuntimeComposition& owner, const input::PointerKey& key,
                AndroidInkFeedback& feedback) {
 const auto& core = runtime::RuntimePlatformAccess::core(owner);
 feedback.admitted = core.platformPointerIsInk(key);
 if (!feedback.admitted || !feedback.readStyle) return;
 const auto& facade = owner.controlFacade();
 const auto targets = facade.mountedCanvasTargets();
 if (targets.size() != 1) return;
 const auto state = facade.readCanvasControlSnapshot(targets.front());
 if (!state.targetAvailable || !state.writable || state.tool != runtime::CanvasToolKind::kInk ||
     state.creationMode || state.creationActive || !state.brushConfig ||
     facade.readImageCrop().active || facade.readTextEditor().phase != runtime::TextPhase::kClosed) return;
 const auto kind = inkPreviewKind(state.preset.profileId, state.brushConfig->family);
 if (kind == InkPreviewKind::excluded) return;
 const auto paint = inkPreviewPaint(*state.brushConfig, state.cameraScale,
                                    runtime::RuntimePlatformAccess::readBoardColorMode(owner));
 feedback.kind = kind == InkPreviewKind::round ? 1U : 2U;
 feedback.width = static_cast<float>(paint.width);
 for (std::size_t i = 0; i < paint.color.size(); ++i) feedback.color[i] = static_cast<float>(paint.color[i]);
}
}
class NativeSessions::Entry final {
public:
 Json options;
 std::string legacyTemporaryRoot;
 std::vector<std::uint8_t> snapshot;
 std::unique_ptr<Session> session;
 std::uint64_t generation=0;
 bool attached=false,busy=false,importPaused=false,headless=false;
 std::map<std::pair<input::InputSourceId,input::PointerId>,input::PointerKey> contacts;
 std::optional<input::PointerKey> observedRound;
 void observe(const input::PointerKey& key, AndroidInkFeedback& feedback) {
  observeInk(*session->composition(),key,feedback);
  if (feedback.readStyle && feedback.kind==1) observedRound=key;
  else if (observedRound==key && (!feedback.admitted || feedback.readStyle)) observedRound.reset();
 }
 std::uint64_t sequence=0;
 ~Entry(){if(session){session->clearCallbacks();session->platform().release();}}
 NativeSessionPlatform& platform(){return static_cast<NativeSessionPlatform&>(session->platform());}
 bool cancel(){
  if(!session)return true;
  for(const auto& [id,key]:contacts){(void)id;if(!session->composition()->cancelContact(key,++sequence,platform().nowNs()))return false;}
  observedRound.reset();contacts.clear();return true;
 }
};
NativeSessions::NativeSessions(PlatformFactory factory):factory_(std::move(factory)){}
NativeSessions::~NativeSessions()=default;
NativeSessions::Entry* NativeSessions::find(const std::string& token){const auto i=sessions_.find(token);return i==sessions_.end()?nullptr:i->second.get();}
std::string NativeSessions::create(std::string_view json,std::span<const std::uint8_t> bytes){
 if(std::this_thread::get_id()!=thread_)throw std::runtime_error("WRONG_THREAD");
 if(json.size()>1048576||bytes.size()>134217728||sessions_.size()>=32)throw std::runtime_error("CAPACITY");
 auto options=Json::parse(json);
 validateStartupDiagnostics(options);
 std::string legacyTemporaryRoot;
 if (const auto cache = options.find("legacyImportCacheDir"); cache != options.end()) {
#if defined(__ANDROID__)
  if (!cache->is_string()) throw std::invalid_argument("Invalid import cache directory");
  legacyTemporaryRoot = cache->get<std::string>();
  if (legacyTemporaryRoot.empty() || legacyTemporaryRoot.size() > 4096 || legacyTemporaryRoot.front() != '/' ||
      legacyTemporaryRoot.find('\0') != std::string::npos) throw std::invalid_argument("Invalid import cache directory");
  options.erase(cache);
#else
  throw std::invalid_argument("Import cache directory requires Android");
#endif
 }
 if (const auto limit = options.find("androidCanvasResolution"); limit != options.end()) {
#if defined(__ANDROID__)
  if (!validRenderLimit(*limit)) throw std::invalid_argument("Invalid Android canvas resolution");
#else
  throw std::invalid_argument("Android canvas resolution requires an Android host");
#endif
 }
 if (const auto preview = options.find("windowsInkPreview"); preview != options.end()) {
#if defined(_WIN32)
  if (!WindowsInkOptions{}.patched(*preview) ||
      (options.contains("windowsRoundInk") && options.at("windowsRoundInk") != true))
   throw std::invalid_argument("Invalid windowsInkPreview");
#else
  throw std::invalid_argument("Windows Ink preview requires a Windows host");
#endif
 }
 if (!options.contains("documentId")) {
  if (options.contains("restore") || !bytes.empty()) throw std::invalid_argument("documentId required for restore");
  do { options["documentId"] = opaque(); } while (options["documentId"].get<std::string>().find_first_not_of('0') == std::string::npos);
 }
 const auto id=options.at("documentId").get<std::string>();
 if(id.size()!=32||id.find_first_not_of("0123456789abcdef")!=std::string::npos||id.find_first_not_of('0')==std::string::npos)throw std::invalid_argument("documentId");
 auto entry=std::make_unique<Entry>();entry->options=options;entry->legacyTemporaryRoot=std::move(legacyTemporaryRoot);entry->snapshot={bytes.begin(),bytes.end()};
 std::string token;do{token=opaque();}while(sessions_.contains(token));sessions_.emplace(token,std::move(entry));return token;
}
std::string NativeSessions::createHeadless(std::string_view json,std::span<const std::uint8_t> bytes,std::uint32_t width,std::uint32_t height){
 if(!width||!height||width>16384||height>16384)throw std::invalid_argument("headless dimensions");
 const auto token=create(json,bytes);
 try {
  auto* e=find(token);
  auto session=std::make_unique<Session>(std::make_unique<HeadlessPlatform>(width,height));
  auto open=e->options;open["command"]="open";
  if(!Json::parse(session->call(open.dump(),e->snapshot)).value("ok",false))throw std::runtime_error("headless open rejected");
  const auto permission=e->options.value("permission",std::string("unconfigured"));
  const int mode=permission=="unconfigured"?0:permission=="localSingleUser"?1:permission=="contextUnavailable"?2:-1;
  if(mode<0||!Json::parse(session->call(Json{{"command","multi"},{"action","permission"},{"mode",mode}}.dump())).value("ok",false))throw std::invalid_argument("permission");
  e->session=std::move(session);e->snapshot.clear();e->attached=true;e->headless=true;e->generation=1;
  return token;
 } catch(...) {sessions_.erase(token);throw;}
}
bool NativeSessions::pumpHeadless(const std::string& token,std::uint32_t steps){
 if(std::this_thread::get_id()!=thread_||!steps||steps>1024)return false;
 auto* e=find(token);if(!e||!e->headless||e->busy||!e->session)return false;
 e->busy=true;struct Reset{bool& busy;~Reset(){busy=false;}}reset{e->busy};
 for(std::uint32_t i=0;i<steps;++i)if(!Json::parse(e->session->call(R"({"command":"frame"})")).value("ok",false))return false;
 return true;
}
std::uint64_t NativeSessions::attach(const std::string& token,const NativeView& view){
 if(std::this_thread::get_id()!=thread_||!valid(view))return 0;
 auto* e=find(token);if(!e||e->busy||e->attached||e->generation==std::numeric_limits<std::uint64_t>::max())return 0;
 if(!e->session){
  auto platform=factory_(view);if(!platform)return 0;
  auto session=std::make_unique<Session>(std::move(platform));
  auto open=e->options;open["command"]="open";
  if(!Json::parse(session->call(open.dump(),e->snapshot)).value("ok",false)){session->platform().release();return 0;}
  const auto permission=e->options.value("permission",std::string("unconfigured"));
  const int mode=permission=="unconfigured"?0:permission=="localSingleUser"?1:permission=="contextUnavailable"?2:-1;
  if(mode<0||!Json::parse(session->call(Json{{"command","multi"},{"action","permission"},{"mode",mode}}.dump())).value("ok",false)){session->platform().release();return 0;}
  e->session=std::move(session);e->snapshot.clear();
 }else if(!e->platform().attach(view))return 0;
 e->attached=true;return ++e->generation;
}
bool NativeSessions::detach(const std::string& token,std::uint64_t generation){
 if(std::this_thread::get_id()!=thread_)return false;
 auto* e=find(token);if(!e||e->headless||e->busy||!e->attached||e->generation!=generation||e->importPaused||!e->cancel())return false;
 if(!e->platform().detach())return false;
 e->attached=false;return true;
}
bool NativeSessions::resize(const std::string& token,std::uint64_t generation,float w,float h,float dpr){
 if(std::this_thread::get_id()!=thread_||!validDimensions(w,h,dpr)||std::round(w*dpr)<1||std::round(h*dpr)<1)return false;
 auto* e=find(token);if(!e||e->headless||e->busy||!e->attached||e->generation!=generation||e->importPaused||!e->cancel())return false;
 e->platform().cancelPlatformInput();
 return Json::parse(e->session->call(Json{{"command","resize"},{"width",w},{"height",h},{"dpr",dpr}}.dump())).value("ok",false);
}
bool NativeSessions::frame(const std::string& token,std::uint64_t generation,std::uint64_t* presented,
                           input::InputSourceId coveredSource,input::PointerId coveredPointer){
 if(std::this_thread::get_id()!=thread_)return false;
 auto* e=find(token);if(!e||e->headless||e->busy||!e->attached||e->generation!=generation)return false;
 e->busy=true;struct Reset{bool& busy;~Reset(){busy=false;}}reset{e->busy};
 if(e->importPaused) {
  (void)e->session->importLegacyAction("advanceSingle");
  if(!e->session->importInProgress()) {e->platform().resumePlatformInput();e->importPaused=false;}
  else {
   auto* composition=e->session->composition();
   // The isolated staging document is not yet publishable. Avoid repeatedly
   // painting its entire growing scene; pending CPU operations still require
   // their ordinary frame opportunity to make forward progress.
   if(composition && !runtime::RuntimePlatformAccess::cpuPendingStatus(*composition).reserved)
    return composition->ownerPump();
  }
 }
 auto& covered=e->platform().roundInkCovered;
 struct ResetCoverage{bool& value;~ResetCoverage(){value=false;}}resetCoverage{covered};
 if (coveredPointer && e->contacts.size()==1 && e->observedRound) {
  const auto& key=*e->observedRound;
  covered=key.source==coveredSource && key.pointer==coveredPointer &&
      e->contacts.begin()->second==key &&
      runtime::RuntimePlatformAccess::core(*e->session->composition()).platformPointerIsInk(key);
 }
 const bool ok=Json::parse(e->session->call(R"({"command":"frame"})")).value("ok",false);
 if(ok&&presented)*presented=e->platform().presentedInkGeneration();
 return ok;
}
bool NativeSessions::hover(const std::string& token, std::uint64_t generation, float x, float y, std::uint32_t* cursor) {
 if (std::this_thread::get_id() != thread_ || !std::isfinite(x) || !std::isfinite(y)) return false;
 auto* entry = find(token);
 if (!entry || entry->headless || entry->busy || !entry->attached || entry->generation != generation) return false;
 entry->busy = true;
 struct Reset { bool& busy; ~Reset() { busy = false; } } reset{entry->busy};
 auto& composition = *entry->session->composition();
 (void)composition.hoverSelectionAtViewPoint(x, y);
 if (cursor) *cursor = runtime::RuntimePlatformAccess::selectionCursor(composition, x, y);
 return true;
}
bool NativeSessions::navigate(const std::string& token,std::uint64_t generation,
                             const interaction::ViewportNavigationSample& sample){
 if(std::this_thread::get_id()!=thread_)return false;
 auto* e=find(token);
 if(!e||e->headless||e->busy||!e->attached||e->generation!=generation||!e->session||e->importPaused)return false;
 e->busy=true;struct Reset{bool& busy;~Reset(){busy=false;}}reset{e->busy};
 PlatformInputPause pause(e->platform());
 if(e->contacts.empty()&&!pause.begin())return false;
 return runtime::RuntimePlatformAccess::core(*e->session->composition()).applyViewportNavigation(sample);
}
bool NativeSessions::input(const std::string& token,std::uint64_t generation,
                           const input::PlatformPointerBatch& batch,AndroidInkFeedback* feedback){
 if(std::this_thread::get_id()!=thread_||batch.samples.empty()||batch.samples.size()>4096)return false;
 auto* e=find(token);if(!e||e->headless||!e->attached||e->busy||e->generation!=generation||e->importPaused)return false;
 const auto& identity=batch.samples.front();
 if(identity.source<1||identity.source>3||batch.sourceLost||batch.terminalCancel)return false;
 for(const auto& sample:batch.samples)if(sample.source!=identity.source||sample.pointer!=identity.pointer)return false;
 if(batch.samples.size()>UINT64_MAX-e->sequence)return false;
 auto copy=batch;for(auto& s:copy.samples)s.sequence=++e->sequence;
 const auto& first=copy.samples.front();const auto id=std::make_pair(first.source,first.pointer);
 if(first.phase==input::PointerPhase::kDown){
  if(e->contacts.contains(id))return false;
  PlatformInputPause pause(e->platform());
  if(e->contacts.empty()&&!pause.begin())return false;
  const auto key=e->session->composition()->beginContact(copy);
  if(!key)return false;
  e->contacts.emplace(id,*key);
  pause.keepPaused();
  if(feedback)e->observe(*key,*feedback);
  return true;
 }
 const auto i=e->contacts.find(id);if(i==e->contacts.end())return false;
 auto& owner = *e->session->composition();
 auto& core = runtime::RuntimePlatformAccess::core(owner);
 const auto phase = copy.samples.back().phase;
 const bool observeCommit = feedback && phase==input::PointerPhase::kUp && core.platformPointerIsInk(i->second);
 const auto before = observeCommit ? core.readback().semanticGeneration : 0;
 const bool accepted = owner.submitContact(i->second,copy);
 if (feedback && accepted) {
  if (observeCommit) {
   const auto after = core.readback().semanticGeneration;
   if (after > before) feedback->committed = after;
  } else if (phase == input::PointerPhase::kMove) {
   e->observe(i->second, *feedback);
  }
 }
 if ((phase==input::PointerPhase::kUp||phase==input::PointerPhase::kCancel) &&
     (accepted || core.platformKey(first.source, first.pointer) != i->second)) {
  if (e->observedRound==i->second) e->observedRound.reset();
  e->contacts.erase(i);
  if (e->contacts.empty()) e->platform().resumePlatformInput();
 }
 return accepted;
}
std::string NativeSessions::call(const std::string& token,std::string_view json,std::span<const std::uint8_t> bytes,
                                 std::string* binaryOutput){
 if(std::this_thread::get_id()!=thread_)return error("WRONG_THREAD");
 auto* e=find(token);if(!e)return error("INVALID_SESSION");if(!e->attached)return error("NOT_ATTACHED");if(e->busy)return error("REENTRANT");
 try{
  if(json.size()>1048576||bytes.size()>134217728)return error("INVALID_ARGUMENT");
  const auto request=Json::parse(json);const auto command=request.at("command").get<std::string>();
  if(command=="open"||command=="pointer"||command=="hover"||command=="frame"||command=="resize"||command=="lose"||command=="close")return error("HOST_ONLY");
  e->busy=true;struct Reset{bool& b;~Reset(){b=false;}}reset{e->busy};
  const auto actionField = request.find("action");
  const auto action = actionField != request.end() && actionField->is_string()
      ? actionField->get<std::string>() : std::string{};
  if (command == "windowsInkPreview" && action == "configure" && !e->contacts.empty()) return error("BUSY");
  if (command == "windowsCanvasResolution" || command == "androidCanvasResolution") {
#if defined(__ANDROID__)
   if (command != "androidCanvasResolution") return error("UNSUPPORTED");
#else
   if (command != "windowsCanvasResolution") return error("UNSUPPORTED");
#endif
   auto limit = e->platform().canvasRenderLimit();
   if (!limit) return error("UNSUPPORTED");
   if (!bytes.empty() || (action != "read" && action != "set")) return error("INVALID_ARGUMENT");
   if (action == "set") {
    if (request.at("attachment").get<std::string>() != std::to_string(e->generation))
     return error("STALE_ATTACHMENT");
    const auto& value = request.at("limit");
    if (!validRenderLimit(value)) return error("INVALID_ARGUMENT");
    const auto height = value.get<std::uint32_t>();
    PlatformInputPause pause(e->platform());
    if (!e->contacts.empty() || !pause.begin()) return error("BUSY");
    if (!e->platform().setCanvasRenderLimit(height))
     return error("SURFACE_REJECTED");
    limit = height;
   }
   const auto metrics = e->session->composition()->surfaceMetrics();
   if (!metrics || !metrics->available) return error("SURFACE_REJECTED");
   return Json{{"ok", true}, {"value", {
     {"attachment", std::to_string(e->generation)}, {"limit", *limit},
     {"windowWidth", std::lround(metrics->logicalWidth * metrics->devicePixelRatio)},
     {"windowHeight", std::lround(metrics->logicalHeight * metrics->devicePixelRatio)},
     {"renderWidth", metrics->width}, {"renderHeight", metrics->height},
   }}}.dump();
  }
  const bool changesToolOrCamera = command == "control" || command == "textEdit" || command == "textInput" || command == "section" ||
      (command == "boardColorMode" && action == "set") ||
      (command == "text" && action == "intent") ||
      (command == "image" && action != "readCrop" && action != "read");
  PlatformInputPause pause(e->platform());
  if (changesToolOrCamera && !e->importPaused && e->contacts.empty() && !pause.begin()) return error("BUSY");
  auto result=Json::parse(e->session->call(json,bytes));
  if(command=="state"&&result.value("ok",false))
   result["value"]["activeContacts"]=e->contacts.size()+e->platform().activeContacts();
  if(result.value("ok",false)&&!e->session->bytes().empty()) {
   const auto output=e->session->bytes();
   if(binaryOutput)binaryOutput->assign(reinterpret_cast<const char*>(output.data()),output.size());
   else result["bytes"]=output;
  }
  return result.dump();
 }catch(const std::exception& ex){if(binaryOutput)binaryOutput->clear();return Json{{"ok",false},{"code","INVALID_ARGUMENT"},{"message",ex.what()}}.dump();}
}
std::string NativeSessions::importLegacy(const std::string& token,std::string_view action,
                                         std::span<const std::uint8_t> bytes,std::string_view font){
 if(std::this_thread::get_id()!=thread_)return error("WRONG_THREAD");
 auto* e=find(token);if(!e)return error("INVALID_SESSION");
 if(!e->attached)return error("NOT_ATTACHED");if(e->busy)return error("REENTRANT");
 if(!e->contacts.empty()||e->platform().activeContacts())return error("BUSY");
 e->busy=true;struct Reset{bool& value;~Reset(){value=false;}}reset{e->busy};
 PlatformInputPause pause(e->platform());
 if(!e->importPaused&&!pause.begin())return error("BUSY");
 const auto reply=e->session->importLegacyAction(action,bytes,font,e->legacyTemporaryRoot);
 if(e->session->importInProgress()) {
  if(!e->importPaused){pause.keepPaused();e->importPaused=true;}
 } else if(e->importPaused) {e->platform().resumePlatformInput();e->importPaused=false;}
 return reply;
}
bool NativeSessions::close(const std::string& token){
 if(std::this_thread::get_id()!=thread_)return false;
 auto* e=find(token);if(!e||e->busy)return false;
 if(e->session){
  PlatformInputPause pause(e->platform());
  if(!e->cancel()||(!e->importPaused&&!pause.begin())||
     !Json::parse(e->session->call(R"({"command":"close"})")).value("ok",false))return false;
  if(!e->importPaused)pause.keepPaused();
 }
 sessions_.erase(token);return true;
}
}
