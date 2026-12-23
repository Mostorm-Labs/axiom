#pragma once

#include <nlohmann/json.hpp>
#include "core/scene.hpp"
#include <cstdint>
#include <string>
#include <memory>

namespace axiom::cli::draft {
// One instance owns one process-local draft. All calls are synchronous and must
// run on the Native SDK owner thread; no references into it escape a call.
class Files;
class Tools {
 public:
  Tools();
  Tools(const std::string& directory, const std::string& target, const std::string& output = {});
  ~Tools();
  Tools(const Tools&) = delete;
  Tools& operator=(const Tools&) = delete;
  nlohmann::json list_tools() const;
  nlohmann::json call_tool(const std::string& name, const nlohmann::json& arguments);
 private:
  core::RenderSession render_session_;
  std::unique_ptr<Files> files_;
  nlohmann::json scene_;
  std::string revision_;
  std::string nonce_;
  std::uint64_t next_ = 0;
  void fresh_revision();
  nlohmann::json invoke(const std::string&, const nlohmann::json&);
};
}
