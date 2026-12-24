// Integration fixture: compile with the task 80 Registry implementation.
#include "shared.hpp"
#include "../live/registry.hpp"
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>
using namespace axiom::mcp::shared;
using axiom::cli::live::Registry;
using axiom::cli::live::Connection;
using axiom::cli::live::Policy;
using namespace std::chrono_literals;
struct Wire {
  std::mutex m; std::condition_variable cv; std::vector<Json> requests; std::atomic<bool> closed{false};
  Json next(size_t index) { std::unique_lock l(m); assert(cv.wait_for(l,2s,[&]{return requests.size()>index;})); return requests[index]; }
  size_t count() { std::lock_guard l(m); return requests.size(); }
  Connection connection(const std::string& h, Policy policy) {
    return {h,"device",[this](const Json& v){std::lock_guard l(m); requests.push_back(v); cv.notify_all(); return true;},[this]{closed=true;},policy};
  }
};
int connect_client(const std::string& path, const std::string& token) {
  int fd = socket(AF_UNIX,SOCK_STREAM,0); assert(fd >= 0); sockaddr_un addr{}; addr.sun_family=AF_UNIX;
  assert(path.size()<sizeof(addr.sun_path)); std::memcpy(addr.sun_path,path.c_str(),path.size()+1);
  assert(connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) == 0);
  auto data=Json({{"token",token}}).dump()+"\n"; assert(write(fd,data.data(),data.size())==static_cast<ssize_t>(data.size()));
  std::string line; char c; while (read(fd,&c,1)==1 && c!='\n') line+=c; assert(Json::parse(line)["ready"] == true); return fd;
}
Json request(int fd, const Json& j) {
  auto data=j.dump()+"\n"; assert(write(fd,data.data(),data.size())==static_cast<ssize_t>(data.size()));
  std::string line; char c; while(read(fd,&c,1)==1 && c!='\n') line+=c; assert(!line.empty()); return Json::parse(line);
}
int main() {
  char temp[]="/tmp/axiom-integrated-XXXXXX"; assert(mkdtemp(temp)); char* canonical=realpath(temp,nullptr); assert(canonical);
  std::string dir(canonical); free(canonical);
  Wire agent, failed; std::atomic<bool> trusted{true};
  Policy policy{[&](const auto&){return trusted.load();},[&](const auto&,const auto&,const auto&,const auto&){return trusted.load();}};
  Registry registry(false,2s);
  Json registration={{"sessionId","s"},{"canvasId","c"},{"generation","g"},{"capabilities",Json::array({"scene.read","scene.patch"})}};
  Json failed_target=registry.register_connection(failed.connection("failed",policy),registration);
  assert(registry.targets().empty()); registry.disconnect("failed"); assert(failed.closed); assert(registry.targets().empty());
  Json target=registry.register_connection(agent.connection("agent",policy),registration);
  assert(registry.targets().empty()); // Simulated registration confirmation succeeds.
  registry.activate("agent"); assert(registry.targets().size()==1);
  Target t{"s","c",target["connectionId"].get<std::string>()};
  const std::string read_token(32,'r'), write_token(32,'w');
  auto dispatch=[&](Session& session,const Json& msg)->Json {
    try {
      auto op=msg.at("op").get<std::string>();
      if (op=="targets") { Json filtered=Json::array(); for (auto& item:registry.targets()) if(session.allow({item["sessionId"],item["canvasId"],item["connectionId"]},"read")) filtered.push_back(item); return {{"targets",filtered}}; }
      if (op=="read") {
        auto ticket=session.begin_read(t); if(!ticket.valid()) return {{"error","DENIED"}};
        auto result=registry.call(target,"scene.read"); session.finish_read(ticket,true); return {{"result",result}};
      }
      if (op=="write") {
        if(!session.allow(t,"write")) return {{"error","DENIED"}};
        auto result=registry.call(target,"scene.patch",{{"basis",msg.at("basis")},{"changes",Json::array()}}); return {{"result",result}};
      }
      return {{"error","DENIED"}};
    } catch (const std::exception& e) { return {{"error",e.what()}}; }
  };
  {
    Owner owner(dir,{{read_token,{{"s","c",true,false,false}}},{write_token,{{"s","c",true,true,false}}}},true,dispatch);
    int reader=connect_client(dir+"/broker.sock",read_token), writer=connect_client(dir+"/broker.sock",write_token);
    Json read={{"jsonrpc","2.0"},{"op","read"}}, list={{"jsonrpc","2.0"},{"op","targets"}};
    Json basis={{"generation","9007199254740993"}};
    Json write={{"jsonrpc","2.0"},{"op","write"},{"basis",basis}};
    assert(request(reader,list)["targets"].empty()); assert(owner.authorize("s","c"));
    assert(request(reader,list)["targets"].size()==1); assert(request(reader,write)["error"]=="DENIED");
    assert(request(writer,write)["error"]=="DENIED");
    auto pending_read=std::async(std::launch::async,[&]{return request(writer,read);}); auto sent=agent.next(0);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",sent["id"]},{"result",{{"basis",basis}}}});
    assert(pending_read.get()["result"]["basis"]==basis);
    auto pending_write=std::async(std::launch::async,[&]{return request(writer,write);}); agent.next(1);
    trusted=false; registry.disconnect("agent"); // Revoke policy first, then fence the connection.
    assert(pending_write.get()["error"]=="LIVE_WRITE_OUTCOME_UNKNOWN"); assert(agent.closed);
    assert(request(writer,read)["error"]=="LIVE_TARGET_UNAVAILABLE");
    assert(request(writer,write)["error"]=="DENIED"); assert(agent.count()==2);
    close(reader); close(writer);
  }
  unlink((dir+"/owner.lock").c_str()); assert(rmdir(dir.c_str())==0);
}
