#include "core/scene.hpp"
#ifdef AXIOM_CLI_MCP
#include "mcp/stdio.hpp"
#include "draft/tools.hpp"
#ifdef AXIOM_CLI_LIVE
#include "live/loopback.hpp"
#include "live/tools.hpp"
#include "live/shared_entry.hpp"
#endif
#endif
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <filesystem>
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
using J = axiom::cli::core::Json;
using namespace axiom::cli::core;
[[noreturn]] static void fail(int status, const std::string& code, J details = J::object()) { throw Error(status,code,std::move(details)); }
static constexpr size_t LIMIT = 64u*1024u*1024u;
#ifdef _WIN32
static std::wstring utf8_to_wide(const std::string& s) {
  if (s.empty()) return {};
  int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (needed <= 0) fail(5, "IO_ERROR", {{"path", s}});
  std::wstring out(static_cast<size_t>(needed), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), needed) <= 0)
    fail(5, "IO_ERROR", {{"path", s}});
  return out;
}
static std::string read_input(const std::string& path) {
  std::string out; char buf[16384];
  if (path == "-") {
    _setmode(_fileno(stdin), _O_BINARY);
    for (;;) {
      int n = _read(_fileno(stdin), buf, sizeof(buf));
      if (n < 0) fail(5, "IO_ERROR", {{"path", path}, {"reason", std::strerror(errno)}});
      if (!n) break;
      if (out.size() + static_cast<size_t>(n) > LIMIT) fail(2, "INPUT_TOO_LARGE");
      out.append(buf, static_cast<size_t>(n));
    }
    return out;
  }
  HANDLE h = CreateFileW(utf8_to_wide(path).c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) fail(5, "IO_ERROR", {{"path", path}});
  for (;;) {
    DWORD n = 0;
    if (!ReadFile(h, buf, sizeof(buf), &n, nullptr)) { CloseHandle(h); fail(5, "IO_ERROR", {{"path", path}}); }
    if (!n) break;
    if (out.size() + static_cast<size_t>(n) > LIMIT) { CloseHandle(h); fail(2, "INPUT_TOO_LARGE"); }
    out.append(buf, static_cast<size_t>(n));
  }
  CloseHandle(h);
  return out;
}
// A same-directory temporary file is fully written and flushed before a hard-link
// publishes it with no replacement. Existing files and symlinks both conflict.
static void publish(const std::string& path, const std::string& data) {
  if (path == "-") {
    _setmode(_fileno(stdout), _O_BINARY);
    std::cout.write(data.data(), std::streamsize(data.size())); std::cout.flush();
    if (!std::cout) fail(5, "IO_ERROR");
    return;
  }
  std::filesystem::path target(utf8_to_wide(path));
  auto base = target.filename();
  if (base.empty() || base == L"." || base == L"..") fail(2, "INVALID_OUTPUT");
  auto dir = target.parent_path();
  if (dir.empty()) dir = L".";
  std::filesystem::path temp;
  HANDLE h = INVALID_HANDLE_VALUE;
  const DWORD pid = GetCurrentProcessId();
  for (unsigned i = 0; i < 100; ++i) {
    temp = dir / (L".axiom-cli-" + std::to_wstring(pid) + L"-" + std::to_wstring(i));
    h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
  }
  if (h == INVALID_HANDLE_VALUE) fail(5, "IO_ERROR", {{"path", path}});
  bool ok = true; size_t pos = 0;
  while (pos < data.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - pos, 1u << 20));
    DWORD written = 0;
    if (!WriteFile(h, data.data() + pos, chunk, &written, nullptr) || written == 0) { ok = false; break; }
    pos += static_cast<size_t>(written);
  }
  if (ok && !FlushFileBuffers(h)) ok = false;
  if (!CloseHandle(h)) ok = false;
  DWORD err = 0;
  if (ok && !CreateHardLinkW(target.c_str(), temp.c_str(), nullptr)) { err = GetLastError(); ok = false; }
  DeleteFileW(temp.c_str());
  if (!ok) {
    const bool exists = err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS;
    fail(exists ? 4 : 5, exists ? "OUTPUT_EXISTS" : "IO_ERROR", {{"path", path}});
  }
}
#else
static std::string read_input(const std::string& path) {
  int fd = path == "-" ? STDIN_FILENO : open(path.c_str(),O_RDONLY | O_CLOEXEC);
  if(fd < 0) fail(5,"IO_ERROR",{{"path",path},{"reason",std::strerror(errno)}});
  std::string out; char buf[16384];
  for(;;) { ssize_t n = read(fd,buf,sizeof(buf)); if(n<0 && errno==EINTR) continue;
    if(n<0) {if(fd!=STDIN_FILENO) close(fd); fail(5,"IO_ERROR",{{"path",path}});}
    if(!n) break; if(out.size()+size_t(n)>LIMIT) {if(fd!=STDIN_FILENO) close(fd); fail(2,"INPUT_TOO_LARGE");} out.append(buf,size_t(n)); }
  if(fd!=STDIN_FILENO) close(fd); return out;
}
// A same-directory temporary file is fully written and fsynced before a hard-link
// publishes it with no replacement. Existing files and symlinks both conflict.
static void publish(const std::string& path,const std::string& data) {
  if(path=="-") {std::cout.write(data.data(),std::streamsize(data.size())); std::cout.flush(); if(!std::cout) fail(5,"IO_ERROR"); return;}
  auto slash=path.find_last_of('/'); auto dir=slash==std::string::npos?std::string("."):path.substr(0,slash); if(dir.empty()) dir="/";
  auto base=slash==std::string::npos?path:path.substr(slash+1); if(base.empty() || base=="." || base=="..") fail(2,"INVALID_OUTPUT");
  int d=open(dir.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC); if(d<0) fail(5,"IO_ERROR",{{"path",dir}});
  std::string name; int fd=-1;
  for(unsigned i=0;i<100;++i) {name=".axiom-cli-"+std::to_string(getpid())+"-"+std::to_string(i); fd=openat(d,name.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600); if(fd>=0 || errno!=EEXIST) break;}
  if(fd<0) {close(d); fail(5,"IO_ERROR");}
  bool ok=true; size_t pos=0; while(pos<data.size()) {ssize_t n=write(fd,data.data()+pos,data.size()-pos); if(n<0 && errno==EINTR) continue; if(n<=0) {ok=false; break;} pos+=size_t(n);}
  if(ok && fsync(fd)!=0) ok=false; if(close(fd)!=0) ok=false;
  int error=0; if(ok && linkat(d,name.c_str(),d,base.c_str(),0)!=0) {error=errno; ok=false;} unlinkat(d,name.c_str(),0); close(d);
  if(!ok) fail(error==EEXIST?4:5,error==EEXIST?"OUTPUT_EXISTS":"IO_ERROR",{{"path",path}});
}
#endif

static J parse_bounds(const std::string& input) {
  J a=J::array(); size_t start=0;
  for(size_t i=0;i<=input.size();++i) if(i==input.size() || input[i]==',') {
    auto s=input.substr(start,i-start); if(s.empty()) fail(2,"INVALID_BOUNDS"); char* end=nullptr; errno=0; double x=std::strtod(s.c_str(),&end);
    if(errno || end!=s.c_str()+s.size() || !std::isfinite(x)) fail(2,"INVALID_BOUNDS"); a.push_back(x); start=i+1;
  }
  if(a.size()!=4 || a[2].get<double>()<=a[0].get<double>() || a[3].get<double>()<=a[1].get<double>()) fail(2,"INVALID_BOUNDS"); return a;
}
int main(int argc,char** argv) {
  try {
    // Optional source-profile project host. Its path is explicitly selected by
    // the caller; the ordinary standalone Scene CLI remains unchanged.
    if(argc>=2 && std::string(argv[1])=="project") {
      const char* helper=std::getenv("AXIOM_CLI_PROJECT_HELPER");
#ifdef _WIN32
      if(!helper || !std::filesystem::path(utf8_to_wide(helper)).is_absolute()) fail(2,"PROJECT_HELPER_NOT_CONFIGURED");
      std::vector<const char*> arguments{"node",helper};
      for(int i=2;i<argc;++i) arguments.push_back(argv[i]);
      arguments.push_back(nullptr);
      intptr_t status=_spawnvp(_P_WAIT,"node",arguments.data());
      if(status<0) fail(5,"PROJECT_HELPER_UNAVAILABLE");
      return static_cast<int>(status);
#else
      if(!helper || helper[0]!='/') fail(2,"PROJECT_HELPER_NOT_CONFIGURED");
      std::vector<char*> arguments{const_cast<char*>("node"),const_cast<char*>(helper)};
      for(int i=2;i<argc;++i) arguments.push_back(argv[i]);
      arguments.push_back(nullptr);
      execvp("node",arguments.data());
      fail(5,"PROJECT_HELPER_UNAVAILABLE");
#endif
    }
#ifdef AXIOM_CLI_MCP
    if(argc>=2 && std::string(argv[1])=="mcp") {
#ifdef AXIOM_CLI_LIVE
      int shared_status=0; if(axiom::cli::live::shared_entry(argc,argv,shared_status)) return shared_status;
#endif
      std::string directory, target, output;
#ifdef AXIOM_CLI_LIVE
      std::string live_port, live_origin; bool live_read_only=false;
#endif
      std::set<std::string> seen;
      for (int i=2;i<argc;++i) {
        std::string flag=argv[i];
#ifdef AXIOM_CLI_LIVE
        if (flag=="--live-read-only") {if (!seen.insert(flag).second) fail(2,"USAGE"); live_read_only=true; continue;}
        if (flag=="--live-port" || flag=="--live-origin") {if(!seen.insert(flag).second || i+1>=argc) fail(2,"USAGE"); auto value=std::string(argv[++i]); if(value.empty()) fail(2,"USAGE"); if(flag=="--live-port") live_port=value; else live_origin=value; continue;}
#endif
        if ((flag!="--directory" && flag!="--target" && flag!="--output") ||
            !seen.insert(flag).second || i+1>=argc) fail(2,"USAGE");
        std::string value=argv[++i];
        if(value.empty()) fail(2,"USAGE");
        if(flag=="--directory") directory=value;
        else if(flag=="--target") target=value;
        else output=value;
      }
      bool has_files = seen.count("--directory") || seen.count("--target") || seen.count("--output");
      if (has_files && (!seen.count("--directory") || !seen.count("--target"))) fail(2,"USAGE");
#ifdef AXIOM_CLI_MCP_FILES
      auto draft = !has_files ? std::make_unique<axiom::cli::draft::Tools>() :
                                  std::make_unique<axiom::cli::draft::Tools>(directory,target,output);
#else
      if (has_files) fail(2,"USAGE");
      auto draft = std::make_unique<axiom::cli::draft::Tools>();
#endif
#ifdef AXIOM_CLI_LIVE
      bool live_enabled = seen.count("--live-port") || seen.count("--live-origin") || live_read_only;
      std::unique_ptr<axiom::cli::live::Registry> live_registry;
      std::unique_ptr<axiom::cli::live::Loopback> listener;
      std::unique_ptr<axiom::cli::live::Tools> live_tools;
      if (live_enabled) {
        if (live_port.empty() || live_origin.empty() || live_port.size()>5 || live_port.find_first_not_of("0123456789")!=std::string::npos) fail(2,"USAGE");
        unsigned long port=std::stoul(live_port); if(port>65535) fail(2,"USAGE");
        const char* token=std::getenv("AXIOM_LIVE_TOKEN"); if(!token) fail(2,"LIVE_CONFIG_INVALID");
        live_registry=std::make_unique<axiom::cli::live::Registry>(live_read_only);
        listener=std::make_unique<axiom::cli::live::Loopback>(*live_registry,static_cast<std::uint16_t>(port),live_origin,token);
        live_tools=std::make_unique<axiom::cli::live::Tools>(*live_registry,axiom::cli::live::ToolPolicy{[](const J&,const std::string&){return true;}});
        std::cerr << "Axiom Live RPC listening on 127.0.0.1:" << listener->port() << std::endl;
      }
#endif
      axiom::mcp::Tools tools{
        [&] { auto list=draft->list_tools();
#ifdef AXIOM_CLI_LIVE
          if(live_tools) for(auto& item:live_tools->list_tools()) list.push_back(item);
#endif
          return list; },
        [&](const std::string& name, const J& arguments) {
#ifdef AXIOM_CLI_LIVE
          if(live_tools && name.rfind("live_",0)==0) return live_tools->call_tool(name,arguments);
#endif
          return draft->call_tool(name, arguments); }
      };
      return axiom::mcp::serve_stdio(std::cin, std::cout, tools);
    }
#endif
    if(argc<3 || std::string(argv[1])!="scene") fail(2,"USAGE");
    std::string action=argv[2],input,output,changes,kind,objectId,assets,bounds; double scale=1; bool json=false;
    std::set<std::string> seen;
    for(int i=3;i<argc;++i) {std::string arg=argv[i];
      if(arg=="--json") {if(!seen.insert(arg).second) fail(2,"USAGE"); json=true; continue;}
      if(arg.rfind("--",0)==0) {if(!seen.insert(arg).second || i+1>=argc) fail(2,"USAGE"); std::string v=argv[++i];
        if(arg=="--output") output=v; else if(arg=="--changes") changes=v; else if(arg=="--kind") kind=v; else if(arg=="--id") objectId=v; else if(arg=="--assets") assets=v; else if(arg=="--bounds") bounds=v;
        else if(arg=="--scale") {char* end=nullptr; errno=0; scale=std::strtod(v.c_str(),&end); if(errno || end!=v.c_str()+v.size() || !std::isfinite(scale) || scale<=0) fail(2,"INVALID_SCALE");}
        else fail(2,"USAGE");
      } else {if(!input.empty()) fail(2,"USAGE"); input=arg;}
    }
    auto has=[&](const char* s){return seen.count(s)!=0;};
    if(action=="new") {
      if(!input.empty() || output.empty() || has("--changes") || has("--kind") || has("--id") || has("--assets") || has("--bounds") || has("--scale")) fail(2,"USAGE");
      publish(output,new_scene().dump(2)+"\n");
    } else if(action=="validate" || action=="query" || action=="patch" || action=="render") {
      if(input.empty()) fail(2,"USAGE");
      if(action!="patch" && has("--changes")) fail(2,"USAGE");
      if(action!="query" && (has("--kind") || has("--id"))) fail(2,"USAGE");
      if(action!="render" && (has("--assets") || has("--bounds") || has("--scale"))) fail(2,"USAGE");
      if((action=="patch" || action=="render") != has("--output") || (has("--output") && output.empty())) fail(2,"USAGE");
      if(action=="patch" && (changes.empty() || (changes=="-" && input=="-"))) fail(2,"USAGE");
      J scene=parse(read_input(input)); validate_scene(scene);
      if(action=="query") {
        J result=query_scene(scene,kind,objectId);
        std::cout<<J({{"ok",true},{"objects",result}}).dump()<<'\n'; return 0;
      }
      if(action=="patch") {auto edits=parse(read_input(changes)); auto candidate=patch_scene(scene,edits); publish(output,candidate.dump(2)+"\n");}
      if(action=="render") {if(bounds.empty()) fail(2,"INVALID_BOUNDS"); auto image=render_scene(scene,parse_bounds(bounds),scale,assets); publish(output,image);}
    } else fail(2,"USAGE");
    if(output!="-") std::cout<<J({{"ok",true},{"operation",action}}).dump()<<'\n';
    return 0;
  } catch(const Error& e) {std::cerr<<J({{"ok",false},{"code",e.code},{"details",e.details}}).dump()<<'\n'; return e.status;}
    catch(const std::exception&) {std::cerr<<R"({"ok":false,"code":"INTERNAL_ERROR","details":{}})"<<'\n'; return 8;}
}
