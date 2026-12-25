// Isolated integration fixture: task 80's live/tools.cpp is required.
#include "shared.hpp"
#include "../live/tools.hpp"
#include "../draft/command-descriptors.hpp"
#include <cassert>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>
using namespace axiom::mcp::shared;
using axiom::cli::live::Registry;
using axiom::cli::live::Tools;
using namespace std::chrono_literals;
struct Wire {
  std::mutex mutex;std::condition_variable cv;std::vector<Json> messages;
  Json next(size_t n){std::unique_lock lock(mutex);assert(cv.wait_for(lock,2s,[&]{return messages.size()>n;}));return messages[n];}
};
int connect_client(const std::string& path,const std::string& token) {
  int fd=socket(AF_UNIX,SOCK_STREAM,0);assert(fd>=0);sockaddr_un a{};a.sun_family=AF_UNIX;assert(path.size()<sizeof(a.sun_path));std::memcpy(a.sun_path,path.c_str(),path.size()+1);
  assert(connect(fd,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);auto auth=Json({{"token",token}}).dump()+"\n";assert(write(fd,auth.data(),auth.size())==static_cast<ssize_t>(auth.size()));
  std::string line;char c;while(read(fd,&c,1)==1&&c!='\n')line+=c;assert(Json::parse(line)["ready"]==true);return fd;
}
Json request(int fd,const Json& msg){auto s=msg.dump()+"\n";assert(write(fd,s.data(),s.size())==static_cast<ssize_t>(s.size()));std::string line;char c;while(read(fd,&c,1)==1&&c!='\n')line+=c;assert(!line.empty());return Json::parse(line);}
int main(){
  char temp[]="/tmp/axiom-tools-XXXXXX";assert(mkdtemp(temp));char* real=realpath(temp,nullptr);assert(real);std::string dir(real);free(real);
  Registry registry(false,2s);Wire wire;
  Tools descriptors(registry, {[](const Json&, const std::string&){return true;}});
  const auto expected_descriptions=Json::parse(axiom::cli::draft::command_descriptions);
  size_t shared_count=0;
  for (const auto& entry : descriptors.list_tools()) {
    const auto name=entry.at("name").get<std::string>();
    if (expected_descriptions.contains(name)) {
      assert(entry.at("description") == expected_descriptions.at(name));
      ++shared_count;
    }
  }
  assert(shared_count==13);
  auto target=registry.register_connection({"agent","",[&](const Json& msg){std::lock_guard lock(wire.mutex);wire.messages.push_back(msg);wire.cv.notify_all();return true;},[]{},{}},{{"sessionId","s"},{"canvasId","c"},{"generation","g"},{"capabilities",Json::array({"scene.read","scene.patch","document.basis","document.createShape","document.query"})}});
  registry.activate("agent");
  auto to_target=[](const Json& j)->Target{return {j.at("sessionId"),j.at("canvasId"),j.at("connectionId")};};
  auto dispatch=[&](Session& session,const Json& request)->Json {
    auto name=request.at("name").get<std::string>();auto args=request.at("arguments");
    Session::ReadTicket read;Session::WriteTicket write;bool checked_write=false;
    if(name=="live_read" || name=="live_project_basis")read=session.begin_read(to_target(args.at("target")),name=="live_project_basis"?"project":"scene");
    Tools route(registry,{[&](const Json& target,const std::string& action){
      if(action!="write")return session.allow(to_target(target),action);
      if(!checked_write){checked_write=true;write=session.begin_write(to_target(target),name=="live_project_create_shape"?"project":"scene");return write.valid();}
      return session.validate_write(write);
    }});
    auto result=route.call_tool(name,args);
    if(name=="live_read" || name=="live_project_basis")session.finish_read(read,!result.value("isError",false));
    return result;
  };
  {
    Owner owner(dir,{{std::string(32,'w'),{{"s","c",true,true,false}}}},false,dispatch);
    int client=connect_client(dir+"/broker.sock",std::string(32,'w'));Json basis={{"version","1"}};
    Json read={{"jsonrpc","2.0"},{"name","live_read"},{"arguments",{{"target",target}}}};
    Json patch={{"jsonrpc","2.0"},{"name","live_patch"},{"arguments",{{"target",target},{"basis",basis},{"changes",Json::array()}}}};
    auto pending=std::async(std::launch::async,[&]{return request(client,read);});auto msg=wire.next(0);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"basis",basis}}}});assert(!pending.get().value("isError",false));
    pending=std::async(std::launch::async,[&]{return request(client,patch);});msg=wire.next(1);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"ok",true}}}});assert(!pending.get().value("isError",false));
    auto denied=request(client,patch);assert(denied["isError"]==true);
    Json project_read={{"jsonrpc","2.0"},{"name","live_project_basis"},{"arguments",{{"target",target}}}};
    Json project_write={{"jsonrpc","2.0"},{"name","live_project_create_shape"},{"arguments",{{"target",target},{"basis",basis},{"shape",Json::object()}}}};
    pending=std::async(std::launch::async,[&]{return request(client,project_read);});msg=wire.next(2);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"basis",basis}}}});assert(!pending.get().value("isError",false));
    assert(request(client,patch)["isError"]==true);
    pending=std::async(std::launch::async,[&]{return request(client,project_read);});msg=wire.next(3);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"basis",basis}}}});assert(!pending.get().value("isError",false));
    pending=std::async(std::launch::async,[&]{return request(client,project_write);});msg=wire.next(4);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"ok",true}}}});assert(!pending.get().value("isError",false));
    pending=std::async(std::launch::async,[&]{return request(client,read);});msg=wire.next(5);
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"basis",basis}}}});assert(!pending.get().value("isError",false));
    pending=std::async(std::launch::async,[&]{return request(client,patch);});msg=wire.next(6);
    assert(owner.authorize("s","c"));
    registry.response("agent",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"ok",true}}}});
    auto unknown=pending.get();assert(unknown["isError"]==true && unknown["content"][0]["text"]=="LIVE_WRITE_OUTCOME_UNKNOWN");close(client);
  }
  assert(descriptors.call_tool("live_objects",{{"target",target},{"filter",{{"unknown",true}}}}).value("isError",false));
  auto query=std::async(std::launch::async,[&]{return descriptors.call_tool("live_objects",{{"target",target},{"filter",{{"selected",true}}}});});
  auto queryMessage=wire.next(7);assert(queryMessage["method"]=="document.query");
  registry.response("agent",{{"jsonrpc","2.0"},{"id",queryMessage["id"]},{"result",{{"objects",Json::array()}}}});
  assert(!query.get().value("isError",false));
  unlink((dir+"/owner.lock").c_str());assert(rmdir(dir.c_str())==0);
}
