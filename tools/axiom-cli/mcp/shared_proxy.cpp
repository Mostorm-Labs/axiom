#include "shared_proxy.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <sys/socket.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <poll.h>
#include <limits.h>
#include <unistd.h>

namespace axiom::mcp::shared {
namespace {
using Json=nlohmann::json;
using Clock=std::chrono::steady_clock;
constexpr size_t limit=8u*1024u*1024u;
bool send_all(int fd,const std::string& data,bool socket) {
  size_t at=0;
  while(at<data.size()) {
    ssize_t n;
    if (socket) {
#ifdef MSG_NOSIGNAL
      n=send(fd,data.data()+at,data.size()-at,MSG_NOSIGNAL);
#else
      n=send(fd,data.data()+at,data.size()-at,0);
#endif
    } else n=write(fd,data.data()+at,data.size()-at);
    if(n<0 && errno==EINTR) continue;
    if(n<=0) return false;
    at+=static_cast<size_t>(n);
  }
  return true;
}
bool private_directory(const std::string& dir) {
  char real[PATH_MAX]; struct stat s{};
  return !dir.empty() && dir.front()=='/' && realpath(dir.c_str(),real) && dir==real &&
    !lstat(dir.c_str(),&s) && S_ISDIR(s.st_mode) && s.st_uid==getuid() && !(s.st_mode&0077);
}
int connect_owner(const std::string& dir) {
  if(!private_directory(dir)) return -1;
  std::string path=dir+"/broker.sock"; struct stat s{}; sockaddr_un addr{};
  if(path.size()>=sizeof(addr.sun_path) || lstat(path.c_str(),&s) || !S_ISSOCK(s.st_mode) || s.st_uid!=getuid() || (s.st_mode&0077)) return -1;
  int fd=socket(AF_UNIX,SOCK_STREAM,0); if(fd<0) return -1;
#ifdef SO_NOSIGPIPE
  int yes=1; setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
#endif
  addr.sun_family=AF_UNIX; std::memcpy(addr.sun_path,path.c_str(),path.size()+1);
  if(connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))) {close(fd);return -1;}
  return fd;
}
struct Pending { Json id; bool tool=false, write=false; };
bool is_read(const Json& msg) {
  static const std::set<std::string> names={"live_targets","live_sessions","live_select","live_read","live_project_basis","live_managed_info","live_screenshot"};
  if(!msg.contains("params") || !msg["params"].is_object() || !msg["params"].contains("name") || !msg["params"]["name"].is_string()) return false;
  return names.count(msg["params"]["name"].get<std::string>())!=0;
}
Json failure(const Pending& p,bool dispatched) {
  std::string code=dispatched && p.write?"LIVE_WRITE_OUTCOME_UNKNOWN":"LIVE_TARGET_UNAVAILABLE";
  if(p.tool) return {{"jsonrpc","2.0"},{"id",p.id},{"result",{{"isError",true},{"content",Json::array({{{"type","text"},{"text",code}}})}}}};
  return {{"jsonrpc","2.0"},{"id",p.id},{"error",{{"code",-32000},{"message",code}}}};
}
bool read_chunk(int fd,std::string& buffer) {
  char bytes[4096]; auto n=read(fd,bytes,sizeof(bytes));
  if(n<0 && errno==EINTR) return true;
  if(n<=0) return false;
  buffer.append(bytes,static_cast<size_t>(n)); return buffer.size()<=limit;
}
}
int proxy_stdio(const std::string& dir,const std::string& token,int input,int output) {
  if(!private_directory(dir) || token.size()<32 || token.size()>4096 || input<0 || output<0) return 1;
  enum class State { disconnected,auth,handshake,connected } state=State::disconnected;
  int socket=-1; unsigned attempts=0; bool started=false,initialized=false,output_ok=true;
  std::string input_buffer,owner_buffer; Json initial,handshake_id;
  std::map<std::string,Pending> pending;
  auto next=Clock::now(), deadline=Clock::now();
  auto emit=[&](const Json& msg) { auto data=msg.dump()+"\n"; if(data.size()>limit || !send_all(output,data,false)) output_ok=false; return output_ok; };
  auto lost=[&] {
    if(socket>=0) {close(socket);socket=-1;}
    state=State::disconnected; owner_buffer.clear();
    for(const auto& [key,p]:pending) { (void)key; emit(failure(p,true)); }
    pending.clear();
    unsigned power=std::min(attempts,4u); unsigned delay=std::min(100u*(1u<<power),1000u);
    ++attempts; next=Clock::now()+std::chrono::milliseconds(delay);
  };
  while(output_ok) {
    auto now=Clock::now();
    if(state==State::disconnected && now>=next) {
      if(attempts>=12) break;
      socket=connect_owner(dir);
      if(socket<0) {lost();continue;}
      auto auth=Json({{"token",token}}).dump()+"\n";
      if(!send_all(socket,auth,true)) {lost();continue;}
      state=State::auth; deadline=now+std::chrono::seconds(5);
    }
    if((state==State::auth || state==State::handshake) && now>=deadline) {lost();continue;}
    pollfd fds[2]{{started?input:-1,POLLIN,0},{socket,POLLIN,0}};
    int polled=poll(fds,2,50); if(polled<0) {if(errno==EINTR) continue;break;}
    if(fds[1].revents&(POLLIN|POLLHUP|POLLERR)) {
      if(!read_chunk(socket,owner_buffer)) {lost(); if(!initialized && started) break; continue;}
      bool failed=false;
      for(;;) {
        auto end=owner_buffer.find('\n'); if(end==std::string::npos) break;
        auto text=owner_buffer.substr(0,end); owner_buffer.erase(0,end+1);
        Json msg=Json::parse(text,nullptr,false);
        if(!msg.is_object()) {failed=true;break;}
        if(state==State::auth) {
          if(msg.size()!=1 || !msg.contains("ready") || msg["ready"]!=true) {failed=true;break;}
          if(initialized) {
            unsigned char bytes[16]; if(getentropy(bytes,sizeof(bytes))) {failed=true;break;}
            static constexpr char hex[]="0123456789abcdef"; std::string id="resume-";
            for(auto b:bytes) {id+=hex[b>>4];id+=hex[b&15];}
            handshake_id=id; auto resume=initial; resume["id"]=id;
            if(!send_all(socket,resume.dump()+"\n",true)) {failed=true;break;}
            state=State::handshake; deadline=Clock::now()+std::chrono::seconds(5);
          } else {state=State::connected;started=true;attempts=0;}
        } else if(state==State::handshake) {
          if(!msg.contains("id") || msg["id"]!=handshake_id || !msg.contains("result") || msg.contains("error")) {failed=true;break;}
          Json notification={{"jsonrpc","2.0"},{"method","notifications/initialized"}};
          if(!send_all(socket,notification.dump()+"\n",true)) {failed=true;break;}
          state=State::connected; attempts=0;
        } else if(state==State::connected) {
          if(msg.contains("id") && !msg.contains("method")) pending.erase(msg["id"].dump());
          if(!emit(msg)) break;
        } else {failed=true;break;}
      }
      if(failed) {lost();if(!initialized && started) break;continue;}
    }
    if(started && (fds[0].revents&(POLLIN|POLLHUP|POLLERR))) {
      if(!read_chunk(input,input_buffer)) break;
      for(;;) {
        auto end=input_buffer.find('\n'); if(end==std::string::npos) break;
        auto text=input_buffer.substr(0,end); input_buffer.erase(0,end+1);
        Json msg=Json::parse(text,nullptr,false);
        if(!msg.is_object() || msg.value("jsonrpc",std::string())!="2.0" || !msg.contains("method") || !msg["method"].is_string()) {output_ok=false;break;}
        auto method=msg["method"].get<std::string>();
        if(method=="initialize") initial=msg;
        if(method=="notifications/initialized") initialized=true;
        bool has_id=msg.contains("id");
        if(has_id && !(msg["id"].is_string() || msg["id"].is_number_integer() || msg["id"].is_number_unsigned())) {output_ok=false;break;}
        Pending p{has_id?msg["id"]:Json(),method=="tools/call",method=="tools/call" && !is_read(msg)};
        if(state!=State::connected) {if(has_id) emit(failure(p,false));continue;}
        if(has_id) {
          auto key=msg["id"].dump(); if(pending.count(key)) {output_ok=false;break;}
          pending.emplace(key,p);
        }
        if(!send_all(socket,text+"\n",true)) {lost();if(!initialized) output_ok=false;break;}
      }
    }
  }
  for(const auto& [key,p]:pending) { (void)key; emit(failure(p,true)); }
  if(socket>=0) close(socket);
  return output_ok?0:1;
}
}
