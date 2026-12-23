#include "loopback.hpp"
#include "ws_frames.hpp"
#include "ws_handshake.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <poll.h>
#include <set>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <sys/random.h>
#include <vector>
namespace axiom::cli::live {
namespace {
using Clock = std::chrono::steady_clock;
std::string base64(const unsigned char* data,size_t n) {
  static constexpr char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out; out.reserve((n+2)/3*4);
  for(size_t i=0;i<n;i+=3) { unsigned v=unsigned(data[i])<<16; if(i+1<n) v|=unsigned(data[i+1])<<8; if(i+2<n) v|=data[i+2]; out+=tab[(v>>18)&63]; out+=tab[(v>>12)&63]; out+=i+1<n?tab[(v>>6)&63]:'='; out+=i+2<n?tab[v&63]:'='; }
  return out;
}
bool equal_secret(const std::string& a,const std::string& b) { size_t n=std::max(a.size(),b.size()); unsigned diff=static_cast<unsigned>(a.size()!=b.size()); for(size_t i=0;i<n;++i) diff|=static_cast<unsigned char>(i<a.size()?a[i]:0)^static_cast<unsigned char>(i<b.size()?b[i]:0); return diff==0; }
std::string random_handle() { unsigned char b[16]; if(getentropy(b,sizeof(b))!=0) throw std::runtime_error("LIVE_RANDOM_FAILED"); return base64(b,sizeof(b)); }
bool send_all(int fd,const void* data,size_t length) { auto p=static_cast<const char*>(data); while(length) { auto n=send(fd,p,length,0); if(n<0&&errno==EINTR) continue; if(n<=0) return false; p+=n; length-=static_cast<size_t>(n); } return true; }
bool recv_exact(int fd,void* out,size_t length,Clock::time_point deadline) {
  auto p=static_cast<char*>(out);
  while(length) {
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count(); if(ms<=0) return false;
    pollfd f{fd,POLLIN,0}; int r; do {r=poll(&f,1,static_cast<int>(std::min<long long>(ms,1000)));} while(r<0&&errno==EINTR);
    if(r<0 || (r>0 && (f.revents&(POLLERR|POLLHUP|POLLNVAL)))) return false; if(!r) continue;
    auto n=recv(fd,p,length,0); if(n<0&&errno==EINTR) continue; if(n<=0) return false; p+=n; length-=static_cast<size_t>(n);
  } return true;
}
bool valid_origin(const std::string& s) {
  auto pos=s.find("://"); if(pos==std::string::npos || (s.substr(0,pos)!="http" && s.substr(0,pos)!="https")) return false;
  auto host=s.substr(pos+3); if(host.empty() || host.find_first_of("/?#@\\ \t\r\n")!=std::string::npos) return false;
  return std::all_of(host.begin(),host.end(),[](unsigned char c){return c>=0x21 && c<=0x7e;});
}
} // namespace
struct Loopback::Impl {
  struct Client {
    int fd; std::mutex send_mutex, lifetime_mutex; std::atomic<bool> done{false}; std::thread thread;
    explicit Client(int socket):fd(socket) {}
    bool frame(unsigned char opcode,const std::string& data) {
      std::lock_guard lock(send_mutex);
      FrameIO io; io.write=[this](const void* data,size_t n){return send_all(fd,data,n);};
      return write_server_frame(io,opcode,data);
    }
    void close() { std::lock_guard lock(lifetime_mutex); if(fd>=0) shutdown(fd,SHUT_RDWR); }
    void finish() { std::lock_guard lock(lifetime_mutex); if(fd>=0) {::close(fd);fd=-1;} }
  };
  Registry& registry; std::string origin,token; int listener=-1; std::uint16_t bound=0; std::atomic<bool> stopping{false}; std::thread accept_thread; std::mutex mutex; std::vector<std::shared_ptr<Client>> clients;
  Impl(Registry& r,std::uint16_t port,std::string o,std::string t):registry(r),origin(std::move(o)),token(std::move(t)) {
    if(!valid_origin(origin) || token.size()<32 || token.size()>4096) throw std::runtime_error("LIVE_CONFIG_INVALID");
    listener=socket(AF_INET,SOCK_STREAM,0); if(listener<0) throw std::runtime_error("LIVE_LISTEN_FAILED");
    int yes=1; setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons(port); a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(bind(listener,reinterpret_cast<sockaddr*>(&a),sizeof(a)) || listen(listener,16)) {close(listener); listener=-1; throw std::runtime_error("LIVE_LISTEN_FAILED");}
    socklen_t len=sizeof(a); if(getsockname(listener,reinterpret_cast<sockaddr*>(&a),&len)) {close(listener); listener=-1; throw std::runtime_error("LIVE_LISTEN_FAILED");}
    bound=ntohs(a.sin_port); accept_thread=std::thread([this]{accept_loop();});
  }
  ~Impl() {
    stopping=true; shutdown(listener,SHUT_RDWR); close(listener); if(accept_thread.joinable()) accept_thread.join();
    std::vector<std::shared_ptr<Client>> all; {std::lock_guard lock(mutex); all.swap(clients);} for(auto& c:all)c->close(); for(auto& c:all)if(c->thread.joinable())c->thread.join();
  }
  void accept_loop() {
    while(!stopping) {
      int fd=accept(listener,nullptr,nullptr); if(fd<0) {if(errno==EINTR)continue; break;}
#ifdef SO_NOSIGPIPE
      int one=1; setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#endif
      timeval send_timeout{5,0}; setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&send_timeout,sizeof(send_timeout));
      auto c=std::make_shared<Client>(fd); std::lock_guard lock(mutex);
      for(auto it=clients.begin();it!=clients.end();) { if((*it)->done) {if((*it)->thread.joinable())(*it)->thread.join(); it=clients.erase(it);} else ++it; }
      if(stopping || clients.size()>=16) {close(fd);continue;} clients.push_back(c); c->thread=std::thread([this,c]{serve(c);});
    }
  }
  bool handshake(const std::shared_ptr<Client>& c) {
    FrameIO io; io.read=[&](void* out,size_t n,Clock::time_point until){return recv_exact(c->fd,out,n,until);};
    io.write=[&](const void* bytes,size_t n){return send_all(c->fd,bytes,n);};
    return websocket_upgrade(io,origin,Clock::now()+std::chrono::seconds(5));
  }
  bool read_frame(const std::shared_ptr<Client>& c,unsigned char& opcode,std::string& data,Clock::time_point deadline) {
    FrameIO io; io.read=[&](void* out,size_t n,Clock::time_point until){return recv_exact(c->fd,out,n,until);};
    return read_client_frame(io,opcode,data,deadline);
  }
  void serve(const std::shared_ptr<Client>& c) {
    std::string handle;
    try {
      if(!handshake(c)) throw 0;
      auto deadline=Clock::now()+std::chrono::seconds(5); unsigned char opcode; std::string text;
      if(!read_frame(c,opcode,text,deadline) || opcode!=1) throw 0;
      auto m=Json::parse(text); if(!m.is_object() || m.value("jsonrpc",std::string())!="2.0" || m.value("method",std::string())!="session.register" || !m.contains("id") || !(m["id"].is_string() || m["id"].is_number_integer()) || !m.contains("params") || !m["params"].is_object()) throw 0;
      auto p=m["params"]; if(p.value("protocol",std::string())!="axiom-live/1" || !p.contains("token") || !p["token"].is_string() || !equal_secret(p["token"].get<std::string>(),token))throw 0;
      p.erase("protocol");p.erase("token");handle=random_handle();
      Connection connection{handle,"",[c](const Json& j){return c->frame(1,j.dump());},[c]{c->close();},{}};
      auto target=registry.register_connection(std::move(connection),p);
      Json result={{"jsonrpc","2.0"},{"id",m["id"]},{"result",{{"connectionId",target["connectionId"]}}}};
      if(!c->frame(1,result.dump()))throw 0; registry.activate(handle);
      auto window=Clock::now();unsigned count=0;
      while(!stopping) {
        if(!read_frame(c,opcode,text,Clock::now()+std::chrono::hours(24)))break;
        if(opcode==8)break; if(opcode==9) {if(!c->frame(10,text))break;continue;} if(opcode==10)continue;
        if(Clock::now()-window>=std::chrono::seconds(1)) {window=Clock::now();count=0;} if(++count>100)break;
        auto response=Json::parse(text); registry.response(handle,response);
      }
    } catch(...) {}
    if(!handle.empty())registry.disconnect(handle); c->close();c->finish();c->done=true;
  }
};
Loopback::Loopback(Registry& r,std::uint16_t p,std::string o,std::string t):impl_(std::make_unique<Impl>(r,p,std::move(o),std::move(t))){}
Loopback::~Loopback()=default;
std::uint16_t Loopback::port()const{return impl_->bound;}
} // namespace
