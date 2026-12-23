#include "scene.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <thread>
#include <utility>
#include <vector>
#ifdef AXIOM_CLI_NATIVE
#include <axiom/native.h>
#endif
#if NLOHMANN_JSON_VERSION_MAJOR != 3 || NLOHMANN_JSON_VERSION_MINOR != 12 || NLOHMANN_JSON_VERSION_PATCH != 0
#error "axiom-cli requires the repository-locked nlohmann-json 3.12.0"
#endif
namespace axiom::cli::core {
using J = Json;
Error::Error(int s, std::string c, J d) : std::runtime_error(c), status(s), code(std::move(c)), details(std::move(d)) {}
[[noreturn]] static void fail(int status, const std::string& code, J details = J::object()) { throw Error(status, code, std::move(details)); }
static constexpr size_t LIMIT = 64u*1024u*1024u;
J parse(const std::string& data) {
  if(data.size()>LIMIT) fail(2,"INPUT_TOO_LARGE");
  std::vector<std::set<std::string>> stack;
  try {
    return J::parse(data,[&](int depth,J::parse_event_t ev,J& value) {
      if(depth > 64) fail(2,"JSON_TOO_DEEP");
      if(ev==J::parse_event_t::object_start) stack.emplace_back();
      else if(ev==J::parse_event_t::key && !stack.back().insert(value.get<std::string>()).second) fail(2,"DUPLICATE_KEY");
      else if(ev==J::parse_event_t::object_end) stack.pop_back();
      return true;
    });
  } catch(const Error&) {throw;} catch(const std::exception&) {fail(2,"INVALID_JSON");}
}
static bool keys(const J& j, std::initializer_list<const char*> names) {
  if(!j.is_object() || j.size()!=names.size()) return false;
  return std::all_of(names.begin(),names.end(),[&](auto k){return j.contains(k);});
}
static bool num(const J& j,double lo,double hi) {return j.is_number() && std::isfinite(j.get<double>()) && j.get<double>()>=lo && j.get<double>()<=hi;}
static bool positive(const J& j,double max=std::numeric_limits<double>::max()) {return num(j,0,max) && j.get<double>()>0;}
static bool id(const J& j) {
  if(!j.is_string()) return false; auto s=j.get<std::string>();
  return s.size()==32 && s.find_first_not_of('0')!=std::string::npos && s.find_first_not_of("0123456789abcdef")==std::string::npos;
}
static bool tuple(const J& a,size_t n,double lo,double hi) {return a.is_array() && a.size()==n && std::all_of(a.begin(),a.end(),[&](const J& x){return num(x,lo,hi);});}
static bool color(const J& a) {return tuple(a,4,0,1);}
static bool integer(const J& x,int a,int b) {return x.is_number() && num(x,a,b) && std::floor(x.get<double>())==x.get<double>();}
static bool endpoint(const J& x) {
  if(keys(x,{"point"})) return tuple(x["point"],2,-1e7,1e7);
  if(keys(x,{"objectId"})) return id(x["objectId"]);
  if(keys(x,{"objectId","port"})) return id(x["objectId"]) && integer(x["port"],1,4);
  if(keys(x,{"objectId","hint"})) return id(x["objectId"]) && tuple(x["hint"],2,0,1) && !(x["hint"][0]==0.5 && x["hint"][1]==0.5);
  return false;
}
static bool object_valid(const J& o) {
  if(!o.is_object() || !o.contains("id") || !id(o["id"]) || !o.contains("kind") || !o["kind"].is_string() || !o.contains("transform") || !tuple(o["transform"],6,-1e7,1e7)) return false;
  auto kind=o["kind"].get<std::string>();
  if(kind=="shape") {
    if(!keys(o,{"id","kind","transform","shape","width","height","style"}) || !o["shape"].is_string()) return false;
    static const std::set<std::string> kinds={"rectangle","ellipse","triangle","diamond","parallelogram"};
    const auto& s=o["style"];
    return kinds.count(o["shape"].get<std::string>()) && positive(o["width"],1e7) && positive(o["height"],1e7) && keys(s,{"fill","stroke","fillEnabled","strokeEnabled","strokeWidth","opacity"}) && color(s["fill"]) && color(s["stroke"]) && s["fillEnabled"].is_boolean() && s["strokeEnabled"].is_boolean() && positive(s["strokeWidth"]) && std::isfinite(float(s["strokeWidth"].get<double>())) && float(s["strokeWidth"].get<double>())>0 && num(s["opacity"],0,1);
  }
  if(kind=="text") return keys(o,{"id","kind","transform","content","width","fontId"}) && o["content"].is_string() && !o["content"].get_ref<const std::string&>().empty() && o["content"].get_ref<const std::string&>().size()<=65536 && positive(o["width"],1e7) && id(o["fontId"]);
  if(kind=="roundStroke") {
    if(!keys(o,{"id","kind","transform","brush","seed","knots"}) || !o["seed"].is_string()) return false;
    const auto& b=o["brush"]; auto s=o["seed"].get<std::string>();
    if(s.empty() || s.size()>20 || (s.size()>1 && s[0]=='0') || s.find_first_not_of("0123456789")!=std::string::npos || (s.size()==20 && s>"18446744073709551615")) return false;
    if(!keys(b,{"size","color","opacity","roundMode","pressureSource"}) || !positive(b["size"],4096) || !color(b["color"]) || !num(b["opacity"],0,1) || !integer(b["roundMode"],1,2) || !integer(b["pressureSource"],1,2)) return false;
    const auto& k=o["knots"]; if(!k.is_array() || k.empty() || k.size()>262144) return false;
    return std::all_of(k.begin(),k.end(),[](const J& v){return v.is_array() && v.size()==3 && num(v[0],-1e7,1e7) && num(v[1],-1e7,1e7) && integer(v[2],0,65535);});
  }
  if(kind=="connector") {
    if(!keys(o,{"id","kind","transform","start","end","routing","bend","startMarker","endMarker","style"})) return false;
    const auto& s=o["style"];
    return endpoint(o["start"]) && endpoint(o["end"]) && integer(o["routing"],1,3) && num(o["bend"],-2,2) && (o["routing"]==3 || o["bend"]==0) && integer(o["startMarker"],1,5) && integer(o["endMarker"],1,5) && keys(s,{"stroke","opacity"}) && num(s["opacity"],0,1) && (s["stroke"].is_null() || (keys(s["stroke"],{"color","width"}) && color(s["stroke"]["color"]) && positive(s["stroke"]["width"])));
  }
  return false;
}
static void validate(const J& scene) {
  if(!scene.is_object() || !scene.contains("version") || scene["version"]!=1) fail(3,"UNSUPPORTED_VERSION");
  if(!keys(scene,{"version","objects"}) || !scene["objects"].is_array() || scene["objects"].size()>4096) fail(2,"INVALID_SCENE");
  std::map<std::string,std::string> ids;
  size_t i=0; for(const auto& o:scene["objects"]) {
    if(!object_valid(o)) fail(2,"INVALID_OBJECT",{{"index",i}});
    auto name=o["id"].get<std::string>(); if(!ids.emplace(name,o["kind"].get<std::string>()).second) fail(2,"DUPLICATE_ID",{{"index",i},{"id",name}}); ++i;
  }
  for(const auto& o:scene["objects"]) if(o["kind"]=="connector") for(auto side:{"start","end"}) if(o[side].contains("objectId")) {
    auto target=o[side]["objectId"].get<std::string>(); if(!ids.count(target) || ids[target]!="shape") fail(2,"DANGLING_REFERENCE",{{"id",o["id"]},{"side",side},{"target",target}});
  }
}

static J patched(J scene,const J& changes) {
  if(!changes.is_array() || changes.size()>4096) fail(2,"INVALID_CHANGES");
  auto& objects=scene["objects"];
  for(size_t i=0;i<changes.size();++i) {
    const auto& c=changes[i];
    if(!c.is_object() || !c.contains("action") || !c["action"].is_string()) fail(2,"INVALID_CHANGE",{{"index",i}});
    auto action=c["action"].get<std::string>();
    if((action=="add" && !keys(c,{"action","after"})) || (action=="remove" && !keys(c,{"action","before"})) || (action=="update" && !keys(c,{"action","before","after"})) || (action!="add" && action!="remove" && action!="update")) fail(2,"INVALID_CHANGE",{{"index",i}});
    if((c.contains("before") && !object_valid(c["before"])) || (c.contains("after") && !object_valid(c["after"]))) fail(2,"INVALID_CHANGE",{{"index",i}});
    const auto& wanted=c.contains("before")?c["before"]:c["after"];
    if(action=="update" && c["before"]["id"]!=c["after"]["id"]) fail(2,"INVALID_CHANGE",{{"index",i}});
    auto it=std::find_if(objects.begin(),objects.end(),[&](const J& x){return x["id"]==wanted["id"];});
    if(action=="add") {if(it!=objects.end()) fail(4,"CONFLICT",{{"index",i}}); objects.push_back(c["after"]);}
    else {if(it==objects.end() || *it!=c["before"]) fail(4,"CONFLICT",{{"index",i}}); if(action=="remove") objects.erase(it); else *it=c["after"];}
  }
  validate(scene); return scene;
}

#ifdef AXIOM_CLI_NATIVE
class Runtime {
  char session[33]{}; bool opened=false;
  static std::string buffer(axiom_native_buffer b) {
    if(!b) return {}; size_t n=0; int rc=axiom_native_buffer_copy(b,nullptr,0,&n);
    if(rc!=AXIOM_NATIVE_OK && rc!=AXIOM_NATIVE_BUFFER_TOO_SMALL) {axiom_native_buffer_release(b); fail(8,"SDK_BUFFER_ERROR");}
    if(n>LIMIT) {axiom_native_buffer_release(b); fail(8,"SDK_OUTPUT_TOO_LARGE");}
    struct Release { axiom_native_buffer value; ~Release() { axiom_native_buffer_release(value); } } release{b};
    std::string s(n,'\0'); rc=axiom_native_buffer_copy(b,s.data(),s.size(),&n);
    if(rc!=AXIOM_NATIVE_OK || n!=s.size()) fail(8,"SDK_BUFFER_ERROR"); return s;
  }
public:
  explicit Runtime(const std::string& assets) {
    int rc=axiom_native_initialize(assets.empty()?nullptr:assets.data(),assets.size());
    if(rc!=AXIOM_NATIVE_OK) fail(8,"SDK_INITIALIZE_FAILED",{{"status",rc}});
    std::string options=R"({"permission":"localSingleUser"})";
    rc=axiom_native_create_headless(options.data(),options.size(),nullptr,0,512,512,session);
    if(rc!=AXIOM_NATIVE_OK) fail(8,"SDK_CREATE_FAILED",{{"status",rc}}); opened=true;
  }
  ~Runtime() {if(opened) axiom_native_close(session);}
  std::pair<J,std::string> call(const J& req) {
    auto input=req.dump(); axiom_native_buffer a=0,b=0;
    int rc=axiom_native_call_binary(session,input.data(),input.size(),nullptr,0,&a,&b);
    if(rc!=AXIOM_NATIVE_OK) {if(a) axiom_native_buffer_release(a); if(b) axiom_native_buffer_release(b);
      auto command=req.value("command",std::string()); bool mutation=command=="createShape" || command=="insertRoundStroke" || command=="createTextObject" || command=="deleteObjects" || command=="transformObjects" || command=="updateTextObject" || command=="styleObjects" || (command=="connector" && req.value("action",std::string())!="read");
      fail(mutation?7:8,mutation?"UNKNOWN_COMMIT":"SDK_TRANSPORT_ERROR",{{"status",rc}});}
    // Release both outputs even when copying either buffer throws.
    struct OwnedBuffer { axiom_native_buffer value; ~OwnedBuffer() { if(value) axiom_native_buffer_release(value); } } first{a}, second{b};
    auto take=[](OwnedBuffer& owned) { auto value=owned.value; owned.value=0; return buffer(value); };
    auto output=take(first); auto bytes=take(second); J response;
    try {response=J::parse(output);} catch(...) {fail(8,"SDK_INVALID_RESPONSE");}
    if(!response.is_object() || !response.value("ok",false)) fail(6,response.value("code",std::string("SDK_REJECTED")),{{"response",response}});
    return {response,bytes};
  }
  static bool committed(const J& response) {
    if(!response.contains("commit") || !response["commit"].is_object()) return false;
    const auto& c=response["commit"];
    return c.contains("operationId") && id(c["operationId"]) && c.contains("runtimeEpoch") && c["runtimeEpoch"].is_string() && c.contains("ordinal") && c["ordinal"].is_string();
  }
  std::string generation() {
    auto result=call({{"command","state"}}).first;
    if(!result.contains("value") || !result["value"].contains("generation") || !result["value"]["generation"].is_string()) fail(8,"SDK_INVALID_RESPONSE");
    return result["value"]["generation"].get<std::string>();
  }
  static J comparable(J o) {
    if(o["kind"]=="shape") {
      auto& s=o["style"];
      for(auto name:{"fill","stroke"}) {
        const auto flag=std::string(name)+"Enabled";
        if(!s[flag].get<bool>()) s[name]=nullptr;
        else for(auto& channel:s[name]) channel=double(float(channel.get<double>()));
      }
      if(!s["strokeEnabled"].get<bool>()) s["strokeWidth"]=nullptr;
      else s["strokeWidth"]=double(float(s["strokeWidth"].get<double>()));
      s["opacity"]=double(float(s["opacity"].get<double>()));
    }
    if(o["kind"]=="connector") {
      auto& s=o["style"]; s["opacity"]=double(float(s["opacity"].get<double>()));
      if(!s["stroke"].is_null()) for(auto& channel:s["stroke"]["color"]) channel=double(float(channel.get<double>()));
    }
    return o;
  }
  void import(const J& scene, bool checkOrder=true) {
    // Complete preflight before any Runtime mutation.
    std::set<std::string> available;
    for(size_t i=0;i<scene["objects"].size();++i) {const auto& o=scene["objects"][i];
      if((o["kind"]=="shape" || o["kind"]=="text") && (o["transform"][0]!=1 || o["transform"][1]!=0 || o["transform"][2]!=0 || o["transform"][3]!=1)) fail(3,"UNSUPPORTED_OBJECT",{{"index",i},{"kind",o["kind"]}});
      if(checkOrder && o["kind"]=="connector") for(auto side:{"start","end"}) if(o[side].contains("objectId") && !available.count(o[side]["objectId"].get<std::string>())) fail(2,"INVALID_ORDER",{{"index",i},{"id",o["id"]},{"target",o[side]["objectId"]}});
      available.insert(o["id"].get<std::string>());
    }
    for(size_t i=0;i<scene["objects"].size();++i) {
      const auto& o=scene["objects"][i]; J req;
      auto gen=generation();
      if(o["kind"]=="shape") req={{"command","createShape"},{"objectId",o["id"]},{"generation",gen},{"kind",o["shape"]},{"bounds",{{"x",o["transform"][4]},{"y",o["transform"][5]},{"width",o["width"]},{"height",o["height"]}}},{"style",o["style"]}};
      else if(o["kind"]=="roundStroke") req={{"command","insertRoundStroke"},{"objectId",o["id"]},{"generation",gen},{"transform",o["transform"]},{"brush",o["brush"]},{"seed",o["seed"]},{"knots",o["knots"]}};
      else if(o["kind"]=="text") req={{"command","createTextObject"},{"objectId",o["id"]},{"generation",gen},{"x",o["transform"][4]},{"y",o["transform"][5]},{"width",o["width"]},{"content",o["content"]},{"expectedFont",o["fontId"]}};
      else req={{"command","connector"},{"action","create"},{"objectId",o["id"]},{"generation",gen},{"transform",o["transform"]},{"start",o["start"]},{"end",o["end"]},{"routing",o["routing"]},{"bend",o["bend"]},{"startMarker",o["startMarker"]},{"endMarker",o["endMarker"]},{"style",o["style"]}};
      J response;
      try {response=call(req).first;} catch(Error& e) {e.details["index"]=i; e.details["id"]=o["id"]; throw;}
      if(!committed(response)) fail(7,"UNKNOWN_COMMIT",{{"index",i}});
      auto kind=o["kind"].get<std::string>(); auto readCommand=kind=="shape"?"readShape":kind=="roundStroke"?"readRoundStroke":kind=="text"?"readPlainText":"readSimpleConnector";
      auto read=call({{"command",readCommand},{"objectId",o["id"]}}).first;
      if(!read.contains("value") || !read["value"].is_object() || !read["value"].contains("generation") || read["value"]["generation"]!=generation()) fail(8,"SDK_INVALID_READBACK",{{"index",i}});
      auto value=read["value"]; value.erase("generation");
      if(comparable(value)!=comparable(o)) fail(6,"READBACK_MISMATCH",{{"index",i},{"id",o["id"]}});
    }
  }
  void verify(const J& scene) {
    auto index=call({{"command","readSceneIndex"}}).first.at("value");
    if(!index.contains("objects") || index["objects"].size()!=scene["objects"].size()) fail(6,"READBACK_MISMATCH");
    for(size_t i=0;i<scene["objects"].size();++i) {
      const auto& o=scene["objects"][i]; if(index["objects"][i].value("objectId",std::string())!=o["id"].get<std::string>()) fail(6,"READBACK_MISMATCH",{{"index",i}});
      auto kind=o["kind"].get<std::string>(); auto cmd=kind=="shape"?"readShape":kind=="roundStroke"?"readRoundStroke":kind=="text"?"readPlainText":"readSimpleConnector";
      auto value=call({{"command",cmd},{"objectId",o["id"]}}).first.at("value");
      if(value.value("generation",std::string())!=index["generation"].get<std::string>()) fail(6,"STALE"); value.erase("generation");
      if(comparable(value)!=comparable(o)) fail(6,"READBACK_MISMATCH",{{"index",i},{"id",o["id"]}});
    }
  }
};
static std::string change_kind(const J& c,size_t index) {
  auto action=c["action"].get<std::string>(); if(action!="update") return action;
  const auto& before=c["before"]; const auto& after=c["after"];
  if(before["kind"]!=after["kind"]) fail(3,"UNSUPPORTED_CHANGE",{{"index",index}});
  if(Runtime::comparable(before)==Runtime::comparable(after)) return "none";
  auto equal_except=[&](const char* key){J a=before,b=after; a.erase(key); b.erase(key); return a==b;};
  if(equal_except("transform") && std::equal(before["transform"].begin(),before["transform"].begin()+4,after["transform"].begin())) return "translate";
  if(before["kind"]=="shape" && equal_except("style")) return "style";
  if(before["kind"]=="text" && equal_except("content")) return "text";
  if(before["kind"]=="connector" && equal_except("start")) return "start";
  if(before["kind"]=="connector" && equal_except("end")) return "end";
  fail(3,"UNSUPPORTED_CHANGE",{{"index",index},{"id",before["id"]}});
}
static void verify_patch_runtime(const J& source,const J& changes,const J& candidate) {
  std::vector<std::string> plans; for(size_t i=0;i<changes.size();++i) plans.push_back(change_kind(changes[i],i));
  Runtime runtime(""); runtime.import(source);
  for(size_t i=0;i<changes.size();++i) {
    const auto& c=changes[i]; const auto& plan=plans[i]; if(plan=="none") continue;
    const auto& o=c.contains("after")?c["after"]:c["before"];
    if(plan=="add") {runtime.import(J{{"version",1},{"objects",J::array({o})}},false); continue;}
    auto gen=runtime.generation(); J req;
    if(plan=="remove") req={{"command","deleteObjects"},{"objectIds",J::array({o["id"]})},{"generation",gen}};
    else if(plan=="translate") req={{"command","transformObjects"},{"objectIds",J::array({o["id"]})},{"generation",gen},{"matrix",J::array({1,0,0,1,c["after"]["transform"][4].get<double>()-c["before"]["transform"][4].get<double>(),c["after"]["transform"][5].get<double>()-c["before"]["transform"][5].get<double>()})}};
    else if(plan=="text") req={{"command","updateTextObject"},{"objectId",o["id"]},{"generation",gen},{"content",o["content"]}};
    else if(plan=="start" || plan=="end") req={{"command","connector"},{"action","endpoint"},{"objectId",o["id"]},{"generation",gen},{"side",plan},{"endpoint",o[plan]}};
    else {const auto& s=o["style"]; req={{"command","styleObjects"},{"objectIds",J::array({o["id"]})},{"generation",gen},{"patch",{{"fillKind",s["fillEnabled"].get<bool>()?"solid":"none"},{"fill",s["fill"]},{"strokeEnabled",s["strokeEnabled"]},{"stroke",s["stroke"]},{"strokeWidth",s["strokeWidth"]},{"opacity",s["opacity"]}}}};}
    J response;
    try {response=runtime.call(req).first;} catch(Error& e) {e.details["index"]=i; e.details["id"]=o["id"]; throw;}
    if(!Runtime::committed(response)) fail(7,"UNKNOWN_COMMIT",{{"index",i}});
  }
  runtime.verify(candidate);
}
static std::string render(const J& scene,const J& bounds,double scale,const std::string& assets) {
  Runtime runtime(assets); runtime.import(scene); auto gen=runtime.generation();
  auto [response,bytes]=runtime.call({{"command","exportImage"},{"options",{{"format","png"},{"bounds",bounds},{"scale",scale},{"padding",0},{"generation",gen}}}});
  static const std::string signature("\x89PNG\r\n\x1a\n",8);
  if(!response.contains("value") || response["value"].value("mimeType",std::string())!="image/png" || bytes.size()<8 || bytes.compare(0,8,signature)!=0) fail(8,"SDK_INVALID_PNG");
  return bytes;
}
#else
static void verify_patch_runtime(const J&,const J&,const J&) {}
static std::string render(const J&,const J&,double,const std::string&) {fail(8,"NATIVE_SDK_UNAVAILABLE");}
#endif


struct RenderSession::Impl {
  std::thread::id owner = std::this_thread::get_id();
#ifdef AXIOM_CLI_NATIVE
  std::unique_ptr<Runtime> runtime;
  Json scene;
  std::string assets;
#endif
  void check_thread() const {
    if (owner != std::this_thread::get_id()) fail(8,"WRONG_THREAD");
  }
};
RenderSession::RenderSession() : impl_(std::make_unique<Impl>()) {}
RenderSession::~RenderSession() = default;
void RenderSession::reset() {
  impl_->check_thread();
#ifdef AXIOM_CLI_NATIVE
  impl_->runtime.reset(); impl_->scene = nullptr; impl_->assets.clear();
#endif
}
RenderResult RenderSession::render(const Json& scene, const Json& bounds, double scale, const std::string& assets) {
  impl_->check_thread();
  validate(scene);
  if(!bounds.is_array() || bounds.size()!=4 || !std::all_of(bounds.begin(),bounds.end(),[](const Json& x){return x.is_number() && std::isfinite(x.get<double>());}) || bounds[2].get<double>()<=bounds[0].get<double>() || bounds[3].get<double>()<=bounds[1].get<double>()) fail(2,"INVALID_BOUNDS");
  if(!std::isfinite(scale) || scale<=0) fail(2,"INVALID_SCALE");
  const double width=std::ceil((bounds[2].get<double>()-bounds[0].get<double>())*scale);
  const double height=std::ceil((bounds[3].get<double>()-bounds[1].get<double>())*scale);
  if(!std::isfinite(width) || !std::isfinite(height) || width>4096 || height>4096 || width*height>16777216) fail(2,"RENDER_TOO_LARGE");
#ifdef AXIOM_CLI_NATIVE
  try {
    if(!impl_->runtime || impl_->scene!=scene || impl_->assets!=assets) {
      reset();
      auto candidate=std::make_unique<Runtime>(assets);
      candidate->import(scene);
      candidate->verify(scene);
      impl_->scene=scene; impl_->assets=assets; impl_->runtime=std::move(candidate);
    }
    auto generation=impl_->runtime->generation();
    auto [response,bytes]=impl_->runtime->call({{"command","exportImage"},{"options",{{"format","png"},{"bounds",bounds},{"scale",scale},{"padding",0},{"generation",generation}}}});
    static const std::string signature("\x89PNG\r\n\x1a\n",8);
    if(!response.contains("value") || response["value"].value("mimeType",std::string())!="image/png" || bytes.size()<8 || bytes.compare(0,8,signature)!=0) fail(8,"SDK_INVALID_PNG");
    return {std::move(bytes),std::move(generation)};
  } catch (...) { reset(); throw; }
#else
  (void)assets;
  fail(8,"NATIVE_SDK_UNAVAILABLE");
#endif
}


Json new_scene() { return {{"version",1},{"objects",Json::array()}}; }
void validate_scene(const Json& scene) { validate(scene); }
Json query_scene(const Json& scene, const std::string& kind, const std::string& object_id) {
  validate(scene);
  if(!kind.empty() && kind!="shape" && kind!="text" && kind!="roundStroke" && kind!="connector") fail(2,"INVALID_KIND");
  if(!object_id.empty() && !id(object_id)) fail(2,"INVALID_ID");
  Json result=Json::array();
  for(const auto& o:scene["objects"]) if((kind.empty() || o["kind"]==kind) && (object_id.empty() || o["id"]==object_id)) result.push_back(o);
  return result;
}
Json patch_scene(const Json& scene, const Json& changes) {
  validate(scene); auto candidate=patched(scene,changes); verify_patch_runtime(scene,changes,candidate); return candidate;
}
std::string render_scene(const Json& scene, const Json& bounds, double scale, const std::string& assets) {
  validate(scene);
  if(!bounds.is_array() || bounds.size()!=4 || !std::all_of(bounds.begin(),bounds.end(),[](const Json& x){return x.is_number() && std::isfinite(x.get<double>());}) || bounds[2].get<double>()<=bounds[0].get<double>() || bounds[3].get<double>()<=bounds[1].get<double>()) fail(2,"INVALID_BOUNDS");
  if(!std::isfinite(scale) || scale<=0) fail(2,"INVALID_SCALE");
  return render(scene,bounds,scale,assets);
}
} // namespace axiom::cli::core
