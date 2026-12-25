#include "shared_route.hpp"
#include "tools.hpp"
#include "../mcp/stdio.hpp"
#include <memory>
namespace axiom::cli::live {
namespace {
using axiom::mcp::shared::Session;
using Target = axiom::mcp::shared::Target;
Target target(const Json& j) { return {j.at("sessionId").get<std::string>(),j.at("canvasId").get<std::string>(),j.at("connectionId").get<std::string>()}; }
Json denied() {return {{"isError",true},{"content",Json::array({{{"type","text"},{"text","LIVE_TARGET_UNAVAILABLE"}}})}};}
Json call(Session& session,Registry& registry,const std::string& name,const Json& args) {
  try {
    Session::ReadTicket read;
    if(name=="live_read" || name=="live_project_basis") {read=session.begin_read(target(args.at("target")),name=="live_project_basis"?"project":"scene");if(!read.valid())return denied();}
    Session::WriteTicket write;bool write_checked=false;
    Tools route(registry,{[&](const Json& t,const std::string& action){
      if(action!="write")return session.allow(target(t),action);
      if(!write_checked){write_checked=true;write=session.begin_write(target(t),(name=="live_project_create_shape"||name=="live_project_transform"||name=="live_managed_save")?"project":"scene");return write.valid();}
      return session.validate_write(write);
    }});
    auto result=route.call_tool(name,args);
    if(name=="live_read" || name=="live_project_basis")session.finish_read(read,!result.value("isError",false));
    return result;
  } catch (...) {return denied();}
}
}
axiom::mcp::shared::Owner::Dispatch shared_dispatch(Registry& registry) {
  return [&registry](Session& session,const Json& request)->Json {
    auto& attachment=session.attachment();
    if(!attachment) {
      axiom::mcp::Tools callbacks{
        [&registry] {return Tools(registry,{}).list_tools();},
        [&registry,&session](const std::string& name,const Json& args) {return call(session,registry,name,args);}
      };
      attachment=std::make_shared<axiom::mcp::ProtocolSession>(std::move(callbacks));
    }
    return std::static_pointer_cast<axiom::mcp::ProtocolSession>(attachment)->process(request);
  };
}
}
