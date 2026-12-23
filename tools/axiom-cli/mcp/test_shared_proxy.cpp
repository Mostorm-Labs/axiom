#include "shared.hpp"
#include "shared_proxy.hpp"
#include <cassert>
#include <csignal>
#include <cstdlib>
#include <string>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>
using namespace axiom::mcp::shared;
namespace {
void send_json(int fd,const Json& j) { auto s=j.dump()+"\n"; assert(write(fd,s.data(),s.size())==static_cast<ssize_t>(s.size())); }
Json receive(int fd) {
  std::string line; char c; pollfd p{fd,POLLIN,0};
  while(true) {assert(poll(&p,1,5000)>0); assert(read(fd,&c,1)==1); if(c=='\n') break; line+=c;}
  return Json::parse(line);
}
struct Process { pid_t pid; int in; int out; };
Process owner(const std::string& dir,bool fenced,bool crash_on_write) {
  int control[2],events[2]; assert(pipe(control)==0 && pipe(events)==0);
  auto pid=fork(); assert(pid>=0);
  if(!pid) {
    close(control[1]); close(events[0]); signal(SIGPIPE,SIG_IGN);
    std::string read_token(32,'r'),write_token(32,'w'); Target target{"s","c","connection"};
    auto dispatch=[&](Session& session,const Json& req)->Json {
      auto method=req.value("method",std::string());
      if(method=="initialize") return {{"jsonrpc","2.0"},{"id",req["id"]},{"result",Json::object()}};
      if(method=="notifications/initialized") return nullptr;
      auto name=req.at("params").at("name").get<std::string>();
      bool allowed=false;
      if(name=="live_read") {auto ticket=session.begin_read(target);allowed=ticket.valid();session.finish_read(ticket,allowed);}
      if(name=="live_patch") {
        char event='w'; assert(write(events[1],&event,1)==1);
        allowed=session.allow(target,"write");
        if(allowed && crash_on_write) {for(;;) pause();}
      }
      return {{"jsonrpc","2.0"},{"id",req["id"]},{"result",{{"allowed",allowed}}}};
    };
    Owner service(dir,{{read_token,{{"s","c",true,false,false}}},{write_token,{{"s","c",true,true,false}}}},fenced,dispatch);
    char event='r'; assert(write(events[1],&event,1)==1);
    char command; while(read(control[0],&command,1)==1) if(command=='a') {assert(service.authorize("s","c"));event='a';assert(write(events[1],&event,1)==1);}
    _exit(0);
  }
  close(control[0]);close(events[1]); char ready;assert(read(events[0],&ready,1)==1 && ready=='r');return {pid,control[1],events[0]};
}
Process proxy(const std::string& dir,const std::string& token) {
  int in[2],out[2];assert(pipe(in)==0 && pipe(out)==0);auto pid=fork();assert(pid>=0);
  if(!pid) {close(in[1]);close(out[0]);signal(SIGPIPE,SIG_IGN);_exit(proxy_stdio(dir,token,in[0],out[1]));}
  close(in[0]);close(out[1]);return {pid,in[1],out[0]};
}
Json call(int id,const std::string& name) {return {{"jsonrpc","2.0"},{"id",id},{"method","tools/call"},{"params",{{"name",name},{"arguments",Json::object()}}}};}
void initialize(Process& p) {
  send_json(p.in,{{"jsonrpc","2.0"},{"id",1},{"method","initialize"},{"params",Json::object()}});
  assert(receive(p.out)["result"].is_object());
  send_json(p.in,{{"jsonrpc","2.0"},{"method","notifications/initialized"}});
}
}
int main() {
  char temp[]="/tmp/axiom-proxy-XXXXXX";assert(mkdtemp(temp));char* real=realpath(temp,nullptr);assert(real);std::string dir(real);free(real);
  auto primary=owner(dir,false,true);
  auto reader=proxy(dir,std::string(32,'r')),writer=proxy(dir,std::string(32,'w'));
  initialize(reader);initialize(writer);
  send_json(writer.in,call(2,"live_read"));assert(receive(writer.out)["result"]["allowed"]==true);
  send_json(writer.in,call(3,"live_patch"));char event;assert(read(primary.out,&event,1)==1 && event=='w');
  kill(primary.pid,SIGKILL);int status;assert(waitpid(primary.pid,&status,0)==primary.pid);close(primary.in);close(primary.out);
  auto unknown=receive(writer.out);assert(unknown["id"]==3 && unknown["result"]["content"][0]["text"]=="LIVE_WRITE_OUTCOME_UNKNOWN");
  send_json(reader.in,call(4,"live_read"));assert(receive(reader.out)["result"]["content"][0]["text"]=="LIVE_TARGET_UNAVAILABLE");
  auto replacement=owner(dir,true,false);
  // Give both proxies time to reconnect and perform only their MCP initialization.
  poll(nullptr,0,1300);
  pollfd no_replay{replacement.out,POLLIN,0};assert(poll(&no_replay,1,50)==0);
  send_json(writer.in,call(5,"live_read"));assert(receive(writer.out)["result"]["allowed"]==false);
  assert(write(replacement.in,"a",1)==1);assert(read(replacement.out,&event,1)==1 && event=='a');
  send_json(writer.in,call(6,"live_patch"));assert(receive(writer.out)["result"]["allowed"]==false);
  assert(read(replacement.out,&event,1)==1 && event=='w');
  send_json(writer.in,call(7,"live_read"));assert(receive(writer.out)["result"]["allowed"]==true);
  send_json(writer.in,call(8,"live_patch"));assert(receive(writer.out)["result"]["allowed"]==true);
  assert(read(replacement.out,&event,1)==1 && event=='w');
  send_json(reader.in,call(9,"live_read"));assert(receive(reader.out)["result"]["allowed"]==true);
  send_json(reader.in,call(10,"live_patch"));assert(receive(reader.out)["result"]["allowed"]==false);
  assert(read(replacement.out,&event,1)==1 && event=='w');
  close(reader.in);close(writer.in);close(reader.out);close(writer.out);
  kill(replacement.pid,SIGTERM);assert(waitpid(replacement.pid,&status,0)==replacement.pid);close(replacement.in);close(replacement.out);
  assert(waitpid(reader.pid,&status,0)==reader.pid);assert(waitpid(writer.pid,&status,0)==writer.pid);
  unlink((dir+"/broker.sock").c_str());unlink((dir+"/owner.lock").c_str());assert(rmdir(dir.c_str())==0);
}
