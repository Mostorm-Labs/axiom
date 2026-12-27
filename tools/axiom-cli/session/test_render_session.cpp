#undef NDEBUG
#include "core/scene.hpp"
#include <axiom/native.h>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <thread>

using axiom::cli::core::Json;
static int created=0, closed=0, exports=0;
static bool fail_export=false, fail_copy=false;
static std::uint64_t next_buffer=1;
static std::map<std::uint64_t,std::string> buffers;
extern "C" {
int axiom_native_initialize(const char*,size_t) { return 0; }
int axiom_native_create_headless(const char*,size_t,const uint8_t*,size_t,uint32_t,uint32_t,char session[33]) {
  ++created; std::memset(session,'a',32); session[32]=0; return 0;
}
int axiom_native_close(const char*) { ++closed; return 0; }
int axiom_native_call_binary(const char*,const char* data,size_t size,const uint8_t*,size_t,axiom_native_buffer* a,axiom_native_buffer* b) {
  Json req=Json::parse(data,data+size), value;
  auto command=req.at("command").get<std::string>();
  if(command=="state") value={{"generation","42"}};
  else if(command=="readSceneIndex") value={{"generation","42"},{"objects",Json::array()}};
  else if(command=="exportImage") {
    ++exports;
    if(fail_export) { fail_export=false; return AXIOM_NATIVE_INTERNAL; }
    value={{"mimeType","image/png"}};
    *b=next_buffer++; buffers[*b]=std::string("\x89PNG\r\n\x1a\n",8);
  } else assert(false);
  *a=next_buffer++; buffers[*a]=Json({{"ok",true},{"value",value}}).dump();
  return 0;
}
int axiom_native_buffer_copy(axiom_native_buffer id,void* out,size_t capacity,size_t* required) {
  if(fail_copy) { fail_copy=false; return AXIOM_NATIVE_INTERNAL; }
  auto& s=buffers.at(id); *required=s.size();
  if(capacity<s.size()) return AXIOM_NATIVE_BUFFER_TOO_SMALL;
  std::memcpy(out,s.data(),s.size()); return 0;
}
int axiom_native_buffer_release(axiom_native_buffer id) { buffers.erase(id); return 0; }
}
int main() {
  using namespace axiom::cli::core;
  Json scene=new_scene(), bounds=Json::array({0,0,8,8});
  {
    RenderSession a, b;
    auto first=a.render(scene,bounds); assert(first.runtime_generation=="42");
    for(int i=0;i<500;++i) assert(a.render(scene,bounds).png==first.png);
    assert(created==1 && exports==501);
    b.render(scene,bounds); assert(created==2);
    bool wrong=false;
    std::thread other([&] { try { a.render(scene,bounds); } catch(const Error& e) { wrong=e.code=="WRONG_THREAD"; } });
    other.join(); assert(wrong && created==2);
    bool limit=false;
    try { a.render(scene,Json::array({0,0,4097,1})); } catch(const Error& e) { limit=e.code=="RENDER_TOO_LARGE"; }
    assert(limit && created==2);
    fail_export=true; bool failed=false;
    try { a.render(scene,bounds); } catch(const Error&) { failed=true; }
    assert(failed && closed==1 && exports==503);
    a.render(scene,bounds); assert(created==3 && exports==504);
    fail_copy=true; failed=false;
    try { a.render(scene,bounds); } catch(const Error&) { failed=true; }
    assert(failed && closed==2 && buffers.empty());
    a.render(scene,bounds); assert(created==4);
    a.reset(); assert(closed==3);
  }
  assert(created==closed && buffers.empty());
}
