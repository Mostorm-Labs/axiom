#include "tools.hpp"
#include "../draft/command-descriptors.hpp"
#include <algorithm>
#include <regex>
#include <set>
namespace axiom::cli::live {
namespace {
Json text(const Json& value) { return {{"content",Json::array({{{"type","text"},{"text",value.dump()}}})}}; }
Json error(const std::string& reason) {return {{"isError",true},{"content",Json::array({{{"type","text"},{"text",reason}}})}};}
Json tool(const char* name,const char* description,const Json& properties,const Json& required=Json::array()) {
  static const Json descriptions = Json::parse(draft::command_descriptions);
  const auto text = descriptions.contains(name) ? descriptions.at(name).get<std::string>() : std::string(description ? description : "");
  return {{"name",name},{"description",text},{"inputSchema",{{"type","object"},{"properties",properties},{"required",required},{"additionalProperties",false}}}};
}
bool base64(const std::string& s) {
  if(s.empty() || s.size()%4 || s.size()>((8u*1024u*1024u+2)/3)*4) return false;
  size_t pad = s.back()=='=' ? (s.size()>1 && s[s.size()-2]=='=' ? 2 : 1) : 0;
  if(s.size()/4*3-pad > 8u*1024u*1024u) return false;
  for(size_t i=0;i<s.size();++i) {char c=s[i];bool valid=(c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/';if(!valid && !(c=='=' && i>=s.size()-pad))return false;}return true;
}
bool valid_filter(const Json& filter) {
  if(!filter.is_object()) return false;
  static const std::set<std::string> fields={"objectId","parentId","kind","selected"};
  static const std::set<std::string> kinds={"shape","image","vectorPath","text","vectorStroke","dabStroke","connector","sticky","group","section","table"};
  static const std::regex identity("^(?!0{32}$)[0-9a-f]{32}$");
  for(auto it=filter.begin();it!=filter.end();++it) {
    if(!fields.count(it.key()))return false;
    if(it.key()=="objectId" || it.key()=="parentId") {
      if(it.key()=="parentId" && it.value().is_null())continue;
      if(!it.value().is_string() || !std::regex_match(it.value().get<std::string>(),identity))return false;
    } else if(it.key()=="kind") {if(!it.value().is_string() || !kinds.count(it.value().get<std::string>()))return false;}
    else if(!it.value().is_boolean())return false;
  }
  return true;
}
}
Tools::Tools(Registry& r,ToolPolicy p):registry_(r),policy_(std::move(p)){}
bool Tools::allowed(const Json& t,const std::string& p)const{try{return policy_.allow && policy_.allow(t,p);}catch(...){return false;}}
Json Tools::list_tools()const {
  Json target={{"type","object"},{"properties",{{"sessionId",{{"type","string"}}},{"canvasId",{{"type","string"}}},{"connectionId",{{"type","string"}}}}},{"required",Json::array({"sessionId","canvasId","connectionId"})},{"additionalProperties",false}};
  Json t={{"target",target}}, write=t, patch=t, project=t, transform=t, managed=t, query=t; write["basis"]=Json::object();write["scene"]=Json::object();patch["basis"]=Json::object();patch["changes"]={{"type","array"},{"maxItems",4096}};project["basis"]=Json::object();project["shape"]={{"type","object"}};transform["basis"]=Json::object();transform["transform"]={{"type","object"}};managed["basis"]=Json::object();managed["managed"]={{"type","object"}};
  Json objectId={{"type","string"},{"pattern","^(?!0{32}$)[0-9a-f]{32}$"}};
  query["filter"]={{"type","object"},{"properties",{{"objectId",objectId},{"parentId",{{"anyOf",Json::array({objectId,Json{{"type","null"}}})}}},{"kind",{{"enum",Json::array({"shape","image","vectorPath","text","vectorStroke","dabStroke","connector","sticky","group","section","table"})}}},{"selected",{{"type","boolean"}}}}},{"additionalProperties",false}};
  return Json::array({tool("live_targets",nullptr,Json::object()),tool("live_sessions","List granted sessions and canvases.",Json::object()),tool("live_select","Validate a complete current target.",t,Json::array({"target"})),tool("live_revoke",nullptr,t,Json::array({"target"})),tool("live_read",nullptr,t,Json::array({"target"})),tool("live_project_basis",nullptr,t,Json::array({"target"})),tool("live_objects",nullptr,query,Json::array({"target"})),tool("live_project_create_shape",nullptr,project,Json::array({"target","basis","shape"})),tool("live_project_transform",nullptr,transform,Json::array({"target","basis","transform"})),tool("live_managed_info",nullptr,t,Json::array({"target"})),tool("live_managed_save",nullptr,managed,Json::array({"target","basis","managed"})),tool("live_import",nullptr,write,Json::array({"target","basis","scene"})),tool("live_patch",nullptr,patch,Json::array({"target","basis","changes"})),tool("live_patch_atomic",nullptr,patch,Json::array({"target","basis","changes"})),tool("live_screenshot",nullptr,t,Json::array({"target"}))});
}
Json Tools::call_tool(const std::string& name,const Json& args){
  try {
    if(!args.is_object())return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_targets") {if(!args.empty())return error("LIVE_ARGUMENTS_INVALID");Json a=Json::array();for(auto& t:registry_.targets())if(allowed(t,"read"))a.push_back(t);return text(a);}
    if(name=="live_sessions") {if(!args.empty())return error("LIVE_ARGUMENTS_INVALID");Json a=Json::array();for(auto& s:registry_.sessions()){Json canvases=Json::array();for(auto& c:s["canvases"])if(allowed(c["target"],"read"))canvases.push_back(c);if(!canvases.empty())a.push_back({{"sessionId",s["sessionId"]},{"canvases",canvases}});}return text(a);}
    static const std::set<std::string> names={"live_select","live_revoke","live_read","live_project_basis","live_objects","live_project_create_shape","live_project_transform","live_managed_info","live_managed_save","live_import","live_patch","live_patch_atomic","live_screenshot"};
    if(!names.count(name))return error("UNKNOWN_TOOL");
    if(!args.contains("target"))return error("LIVE_TARGET_UNAVAILABLE"); auto target=registry_.select(args["target"]);
    auto permission=name=="live_revoke"?"revoke":(name=="live_import"||name=="live_patch"||name=="live_patch_atomic"||name=="live_project_create_shape"||name=="live_project_transform"||name=="live_managed_save")?"write":"read";
    if(!allowed(target,permission))return error("LIVE_TARGET_UNAVAILABLE");
    std::set<std::string> keys={"target"};if(name=="live_import"){keys.insert("basis");keys.insert("scene");}if(name=="live_patch"||name=="live_patch_atomic"){keys.insert("basis");keys.insert("changes");}
    if(name=="live_project_create_shape"){keys.insert("basis");keys.insert("shape");}
    if(name=="live_project_transform"){keys.insert("basis");keys.insert("transform");}
    if(name=="live_managed_save"){keys.insert("basis");keys.insert("managed");}
    if(name=="live_objects" && args.contains("filter") && !valid_filter(args["filter"]))return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_objects" && args.contains("filter"))keys.insert("filter");
    for(auto it=args.begin();it!=args.end();++it)if(!keys.count(it.key()))return error("LIVE_ARGUMENTS_INVALID");
    for(const auto& k:keys)if(!args.contains(k))return error("LIVE_ARGUMENTS_INVALID");
    if((name=="live_patch"||name=="live_patch_atomic")&&(!args["changes"].is_array()||args["changes"].size()>4096))return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_project_create_shape" && !args["shape"].is_object())return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_project_transform" && !args["transform"].is_object())return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_managed_save" && !args["managed"].is_object())return error("LIVE_ARGUMENTS_INVALID");
    if(name=="live_select")return text(target);
    if(name=="live_revoke"){registry_.revoke(target);return text({{"revoked",true}});}
    std::string method=name=="live_read"?"scene.read":name=="live_project_basis"?"document.basis":name=="live_objects"?"document.query":name=="live_project_create_shape"?"document.createShape":name=="live_project_transform"?"document.transform":name=="live_managed_info"?"document.managedInfo":name=="live_managed_save"?"document.managedSave":name=="live_import"?"scene.import":name=="live_patch"?"scene.patch":name=="live_patch_atomic"?"scene.patchAtomic":"scene.screenshot";
    Json arguments=args;arguments.erase("target");if(name=="live_objects" && !arguments.contains("filter"))arguments["filter"]=Json::object(); auto result=registry_.call(target,method,arguments);
    if(!allowed(target,permission))return error(permission==std::string("write")?"LIVE_WRITE_OUTCOME_UNKNOWN":"LIVE_TARGET_UNAVAILABLE");
    if(name=="live_screenshot") {
      if(!result.is_object()||result.value("mimeType",std::string())!="image/png"||!result.contains("data")||!result["data"].is_string()||!base64(result["data"].get<std::string>())||!result.contains("width")||!result["width"].is_number_unsigned()||result["width"]==0||!result.contains("height")||!result["height"].is_number_unsigned()||result["height"]==0||!result.contains("generation")||!result["generation"].is_string())return error("LIVE_SCREENSHOT_INVALID");
      return {{"content",Json::array({{{"type","image"},{"mimeType","image/png"},{"data",result["data"]}},{{"type","text"},{"text",Json({{"width",result["width"]},{"height",result["height"]},{"generation",result["generation"]}}).dump()}}})}};
    }
    return text(result);
  }catch(const std::exception& e){std::string message=e.what();static const std::set<std::string> safe={"LIVE_TARGET_UNAVAILABLE","LIVE_CAPABILITY_UNSUPPORTED","LIVE_ACCESS_DENIED","LIVE_BUSY_NOT_DISPATCHED","LIVE_READ_REQUIRED_NOT_DISPATCHED","LIVE_BASIS_MISMATCH_NOT_DISPATCHED","LIVE_LIMIT_EXCEEDED","LIVE_WRITE_OUTCOME_UNKNOWN","LIVE_TIMEOUT","LIVE_AGENT_ERROR"};return error(safe.count(message)?message:"LIVE_INTERNAL_ERROR");}catch(...){return error("LIVE_INTERNAL_ERROR");}
}
}
