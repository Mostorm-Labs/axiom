// Isolated integration fixture: task 80 Registry and WebSocket commits required.
#include "shared.hpp"
#include "../live/registry.hpp"
#include "../live/ws_handshake.hpp"
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstring>
#include <cstdlib>
#include <future>
#include <mutex>
#include <thread>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
using namespace axiom::mcp::shared;
using namespace axiom::cli::live;
using namespace std::chrono_literals;
bool exact(int fd,void* data,size_t size) {auto* p=static_cast<char*>(data);while(size){auto n=read(fd,p,size);if(n<=0)return false;p+=n;size-=static_cast<size_t>(n);}return true;}
bool write_all(int fd,const void* data,size_t size) {auto* p=static_cast<const char*>(data);while(size){auto n=write(fd,p,size);if(n<=0)return false;p+=n;size-=static_cast<size_t>(n);}return true;}
std::string server_frame(int fd) {
  unsigned char h[2];assert(exact(fd,h,2));assert(h[0]==0x81 && !(h[1]&0x80));size_t size=h[1];
  if(size==126){unsigned char n[2];assert(exact(fd,n,2));size=(size_t(n[0])<<8)|n[1];} assert(size<65536);
  std::string text(size,'\0');assert(exact(fd,text.data(),size));return text;
}
void client_frame(int fd,const Json& message) {
  auto text=message.dump();assert(text.size()<65536);std::string wire;wire.push_back(char(0x81));
  if(text.size()<126) wire.push_back(char(0x80|text.size())); else {wire.push_back(char(0x80|126));wire.push_back(char(text.size()>>8));wire.push_back(char(text.size()));}
  const unsigned char mask[4]={1,2,3,4};wire.append(reinterpret_cast<const char*>(mask),4);
  for(size_t i=0;i<text.size();++i) wire.push_back(char(static_cast<unsigned char>(text[i])^mask[i%4]));
  assert(write_all(fd,wire.data(),wire.size()));
}
int ipc(const std::string& path,const std::string& token) {
  int fd=socket(AF_UNIX,SOCK_STREAM,0);assert(fd>=0);sockaddr_un a{};a.sun_family=AF_UNIX;assert(path.size()<sizeof(a.sun_path));std::memcpy(a.sun_path,path.c_str(),path.size()+1);
  assert(connect(fd,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);auto auth=Json({{"token",token}}).dump()+"\n";assert(write_all(fd,auth.data(),auth.size()));
  std::string line;char c;while(read(fd,&c,1)==1&&c!='\n')line+=c;assert(Json::parse(line)["ready"]==true);return fd;
}
Json request(int fd,const Json& msg) {auto s=msg.dump()+"\n";assert(write_all(fd,s.data(),s.size()));std::string line;char c;while(read(fd,&c,1)==1&&c!='\n')line+=c;assert(!line.empty());return Json::parse(line);}
int main() {
  signal(SIGPIPE,SIG_IGN);char temp[]="/tmp/axiom-ws-XXXXXX";assert(mkdtemp(temp));char* real=realpath(temp,nullptr);assert(real);std::string dir(real);free(real);
  int listener=socket(AF_INET,SOCK_STREAM,0);assert(listener>=0);sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=0;
  assert(bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0 && listen(listener,1)==0);socklen_t size=sizeof(addr);assert(getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&size)==0);
  int client=socket(AF_INET,SOCK_STREAM,0);assert(client>=0 && connect(client,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0);int host=accept(listener,nullptr,nullptr);assert(host>=0);close(listener);
  Registry registry(false,2s);std::mutex send_mutex;std::promise<Json> target_promise;auto target_future=target_promise.get_future();
  std::thread server([&] {
    FrameIO io{[&](void* p,size_t n,auto deadline){auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count();pollfd fd{host,POLLIN,0};return ms>0 && poll(&fd,1,static_cast<int>(ms))>0 && exact(host,p,n);},[&](const void* p,size_t n){return write_all(host,p,n);}};
    assert(websocket_upgrade(io,"http://localhost:5173",std::chrono::steady_clock::now()+2s));
    unsigned char opcode;std::string text;assert(read_client_frame(io,opcode,text,std::chrono::steady_clock::now()+2s));auto registration=Json::parse(text);
    Connection connection{"agent","",[&](const Json& msg){std::lock_guard lock(send_mutex);return write_server_frame(io,1,msg.dump());},[&]{shutdown(host,SHUT_RDWR);},{}};
    auto target=registry.register_connection(connection,registration);assert(registry.targets().empty());
    {std::lock_guard lock(send_mutex);assert(write_server_frame(io,1,Json({{"target",target}}).dump()));} registry.activate("agent");target_promise.set_value(target);
    while(read_client_frame(io,opcode,text,std::chrono::steady_clock::now()+5s)) registry.response("agent",Json::parse(text));
    registry.disconnect("agent");close(host);
  });
  std::string upgrade="GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nOrigin: http://localhost:5173\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
  assert(write_all(client,upgrade.data(),upgrade.size()));std::string headers;char c;while(headers.find("\r\n\r\n")==std::string::npos){assert(read(client,&c,1)==1);headers+=c;}assert(headers.find("101 Switching Protocols")!=std::string::npos);
  client_frame(client,{{"sessionId","s"},{"canvasId","c"},{"generation","g"},{"capabilities",Json::array({"scene.read","scene.patch"})}});
  auto confirmation=Json::parse(server_frame(client));auto target=target_future.get();assert(confirmation["target"]==target);
  Target t{"s","c",target["connectionId"].get<std::string>()};Json basis={{"generation","1"}};
  auto dispatch=[&](Session& session,const Json& msg)->Json{try{auto op=msg.at("op").get<std::string>();if(op=="read"){auto ticket=session.begin_read(t);if(!ticket.valid())return {{"error","DENIED"}};auto result=registry.call(target,"scene.read");session.finish_read(ticket,true);return {{"result",result}};}if(!session.allow(t,"write"))return {{"error","DENIED"}};return {{"result",registry.call(target,"scene.patch",{{"basis",basis},{"changes",Json::array()}})}};}catch(const std::exception& e){return {{"error",e.what()}};}};
  {
    Owner owner(dir,{{std::string(32,'r'),{{"s","c",true,false,false}}},{std::string(32,'w'),{{"s","c",true,true,false}}}},false,dispatch);
    int reader=ipc(dir+"/broker.sock",std::string(32,'r')),writer=ipc(dir+"/broker.sock",std::string(32,'w'));
    Json read={{"jsonrpc","2.0"},{"op","read"}},write={{"jsonrpc","2.0"},{"op","write"}};assert(request(reader,write)["error"]=="DENIED");
    auto reading=std::async(std::launch::async,[&]{return request(writer,read);});auto sent=Json::parse(server_frame(client));assert(sent["method"]=="scene.read");
    client_frame(client,{{"jsonrpc","2.0"},{"id",sent["id"]},{"result",{{"basis",basis}}}});assert(reading.get()["result"]["basis"]==basis);
    auto writing=std::async(std::launch::async,[&]{return request(writer,write);});sent=Json::parse(server_frame(client));assert(sent["method"]=="scene.patch");
    shutdown(client,SHUT_RDWR);close(client);server.join();assert(writing.get()["error"]=="LIVE_WRITE_OUTCOME_UNKNOWN");
    assert(request(writer,read)["error"]=="LIVE_TARGET_UNAVAILABLE");close(reader);close(writer);
  }
  unlink((dir+"/owner.lock").c_str());assert(rmdir(dir.c_str())==0);
}
