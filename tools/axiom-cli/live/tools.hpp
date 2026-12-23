#pragma once
#include "registry.hpp"
#include <functional>
namespace axiom::cli::live {
// Policy is per MCP client. Missing/throwing callbacks deny. The host owns its
// lifetime and revocation; no global current target is stored by this router.
struct ToolPolicy { std::function<bool(const Json&,const std::string&)> allow; };
class Tools {
 public:
  Tools(Registry& registry, ToolPolicy policy);
  Json list_tools() const;
  Json call_tool(const std::string& name,const Json& arguments);
 private:
  Registry& registry_; ToolPolicy policy_;
  bool allowed(const Json&,const std::string&) const;
};
}
