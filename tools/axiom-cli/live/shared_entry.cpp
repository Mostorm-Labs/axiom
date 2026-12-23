#include "shared_entry.hpp"
#include "shared_route.hpp"
#include "loopback.hpp"
#include "../mcp/shared.hpp"
#include "../mcp/shared_host.hpp"
#include "../mcp/shared_proxy.hpp"
#include <csignal>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
namespace axiom::cli::live {
namespace {
using namespace axiom::mcp::shared;
[[noreturn]] void invalid(){throw std::runtime_error("SHARED_CONFIG_INVALID");}
int integer(const std::string& text,int max) {
  if(text.empty() || text.size()>10 || text.find_first_not_of("0123456789")!=std::string::npos) invalid();
  unsigned long value=std::stoul(text);if(value>static_cast<unsigned long>(max))invalid();return static_cast<int>(value);
}
const char* environment(const char* key){const char* value=std::getenv(key);if(!value || !*value)invalid();return value;}
void keys(const Json& object,const std::set<std::string>& allowed) {
  if(!object.is_object()||object.size()!=allowed.size())invalid();
  for(auto it=object.begin();it!=object.end();++it)if(!allowed.count(it.key()))invalid();
}
std::string executable_path(const char* fallback) {
  char resolved[4096];
#ifdef __APPLE__
  char path[4096]; std::uint32_t size=sizeof(path);
  if (_NSGetExecutablePath(path,&size)==0 && realpath(path,resolved)) return resolved;
#else
  auto n=readlink("/proc/self/exe",resolved,sizeof(resolved)-1); if(n>0) {resolved[n]=0;return resolved;}
#endif
  if(fallback && realpath(fallback,resolved))return resolved;invalid();
}
std::vector<Grant> grants() {
  std::string data=environment("AXIOM_SHARED_GRANTS");if(data.size()>1024u*1024u)invalid();
  std::vector<std::set<std::string>> stack;
  auto check=[&](int,Json::parse_event_t event,Json& parsed) {
    if(event==Json::parse_event_t::object_start) stack.emplace_back();
    else if(event==Json::parse_event_t::key) {if(stack.empty() || !stack.back().insert(parsed.get<std::string>()).second)invalid();}
    else if(event==Json::parse_event_t::object_end) {if(stack.empty())invalid();stack.pop_back();}
    return true;
  };
  auto value=Json::parse(data,check);if(!value.is_array()||value.empty()||value.size()>32)invalid();
  std::vector<Grant> result;std::set<std::string> tokens;
  for(const auto& entry:value) {
    keys(entry,{"token","targets"});if(!entry["token"].is_string()||!entry["targets"].is_array()||entry["targets"].empty()||entry["targets"].size()>128)invalid();
    Grant g;g.token=entry["token"].get<std::string>();if(g.token.size()<32||g.token.size()>4096||!tokens.insert(g.token).second)invalid();std::set<std::pair<std::string,std::string>> boards;
    for(const auto& item:entry["targets"]) {
      keys(item,{"sessionId","canvasId","read","write","revoke"});
      if(!item["sessionId"].is_string()||!item["canvasId"].is_string()||!item["read"].is_boolean()||!item["write"].is_boolean()||!item["revoke"].is_boolean())invalid();
      GrantTarget t{item["sessionId"],item["canvasId"],item["read"],item["write"],item["revoke"]};
      if(t.session.empty()||t.canvas.empty()||t.session.size()>256||t.canvas.size()>256||!(t.read||t.write||t.revoke)||!boards.emplace(t.session,t.canvas).second)invalid();g.targets.push_back(std::move(t));
    } result.push_back(std::move(g));
  } return result;
}
}
bool shared_entry(int argc,char** argv,int& status) {
  std::string role;for(int i=2;i<argc;++i){std::string v=argv[i];if(v=="--shared-proxy"||v=="--shared-supervisor"||v=="--shared-owner"){if(!role.empty())invalid();role=v;}}
  if(role.empty())return false;
  std::map<std::string,std::string> options;std::set<std::string> flags;
  for(int i=2;i<argc;++i) {
    std::string arg=argv[i];
    if(arg==role||arg=="--shared-fenced"||arg=="--live-read-only") {if(!flags.insert(arg).second)invalid();continue;}
    if(arg!="--shared-directory"&&arg!="--live-port"&&arg!="--live-origin"&&arg!="--shared-control-fd"&&arg!="--shared-status-fd")invalid();
    if(i+1>=argc||options.count(arg))invalid();std::string v=argv[++i];if(v.empty())invalid();options[arg]=v;
  }
  auto get=[&](const char* name)->std::string {auto it=options.find(name);if(it==options.end())invalid();return it->second;};
  auto directory=get("--shared-directory");
  if(role=="--shared-proxy") {
    if(options.size()!=1||flags.size()!=1)invalid();std::signal(SIGPIPE,SIG_IGN);status=proxy_stdio(directory,environment("AXIOM_SHARED_TOKEN"),STDIN_FILENO,STDOUT_FILENO);return true;
  }
  auto port=get("--live-port"),origin=get("--live-origin");int parsed_port=integer(port,65535);
  const auto token=std::string(environment("AXIOM_LIVE_TOKEN"));if(token.size()<32||token.size()>4096)invalid();
  auto parsed_grants=grants();bool read_only=flags.count("--live-read-only");
  if(role=="--shared-supervisor") {
    if(options.size()!=3||flags.count("--shared-fenced"))invalid();
    std::vector<std::string> args={"mcp","--shared-owner","--shared-directory",directory,"--live-port",port,"--live-origin",origin};if(read_only)args.push_back("--live-read-only");
    std::signal(SIGPIPE,SIG_IGN);status=run_supervisor(executable_path(argv[0]),args,STDIN_FILENO,STDOUT_FILENO);return true;
  }
  if(options.size()!=5)invalid();int control=integer(get("--shared-control-fd"),std::numeric_limits<int>::max()),output=integer(get("--shared-status-fd"),std::numeric_limits<int>::max());
  if(control<3||output<3||control==output)invalid();
  Registry registry(read_only);std::unique_ptr<Loopback> listener;
  auto start=[&] { listener=std::make_unique<Loopback>(registry,static_cast<std::uint16_t>(parsed_port),origin,token);return int(listener->port()); };
  auto stop=[&] { listener.reset(); };
  status=run_owner(directory,std::move(parsed_grants),flags.count("--shared-fenced"),control,output,shared_dispatch(registry),start,stop);return true;
}
}
