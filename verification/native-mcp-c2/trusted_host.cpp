// Test-only loopback host; never installed or used by the CLI.
#include "../../tools/axiom-cli/mcp/trusted_websocket.hpp"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

using namespace axiom::mcp::trusted_live;
using axiom::cli::live::Registry;
static std::string read(const std::string& p) { std::ifstream f(p); std::ostringstream s; s << f.rdbuf(); return s.str(); }
int main(int argc, char** argv) {
  if (argc != 2) return 2;
  std::signal(SIGPIPE, SIG_IGN); const std::string dir = argv[1];
  Registry registry(false, std::chrono::seconds(30)); Host host(registry);
  if (!host.pair("device-a",read(dir+"/a.crt")) || !host.pair("device-b",read(dir+"/b.crt")) ||
      !host.grant("device-a",{"sa","a"},true,true) || !host.grant("device-b",{"sb","b"},true,true)) return 3;
  int listener = socket(AF_INET, SOCK_STREAM, 0); if (listener < 0) return 4;
  sockaddr_in addr{}; addr.sin_family=AF_INET; addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if (bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) || listen(listener,8)) return 5;
  socklen_t len=sizeof(addr); if (getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&len)) return 6;
  std::mutex output, workers_mutex; std::vector<std::thread> workers, commands;
  auto emit = [&](const Json& j) { std::lock_guard lock(output); std::cout << j.dump() << std::endl; };
  std::thread acceptor([&] {
    for (;;) {
      int fd=accept(listener,nullptr,nullptr); if(fd<0) break;
      timeval t{5,0}; setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t)); setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
      std::lock_guard lock(workers_mutex);
      workers.emplace_back([&,fd] { serve_websocket(host,fd,dir+"/server.crt",dir+"/server.key","http://test-bridge"); close(fd); });
    }
  });
  emit({{"port",ntohs(addr.sin_port)}});
  std::string line;
  while (std::getline(std::cin,line)) {
    Json request;
    try { request=Json::parse(line); } catch (...) { continue; }
    commands.emplace_back([&,request] {
      Json reply={{"id",request.value("id",0)}};
      try {
        auto op=request.at("op").get<std::string>();
        if(op=="targets") reply["result"]=registry.targets();
        else if(op=="call") reply["result"]=registry.call(request.at("target"),request.at("method").get<std::string>(),request.value("args",Json::object()));
        else if(op=="revoke-a") {host.revoke_board("device-a",{"sa","a"});reply["result"]=true;}
        else if(op=="grant-a") reply["result"]=host.grant("device-a",{"sa","a"},true,true);
        else throw std::runtime_error("invalid test command");
      } catch (const std::exception& e) {reply["error"]=e.what();}
      emit(reply);
    });
  }
  shutdown(listener,SHUT_RDWR); close(listener); acceptor.join();
  host.revoke_device("device-a"); host.revoke_device("device-b");
  for(auto& command:commands) command.join();
  for(auto& worker:workers) worker.join();
}
