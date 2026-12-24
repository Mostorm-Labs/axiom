#pragma once

#include <functional>
#include <iosfwd>
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

namespace axiom::mcp {
using Json = nlohmann::json;

// Both callbacks execute synchronously on the caller's thread. list_tools returns
// the array of MCP Tool objects; call_tool returns an MCP CallToolResult object.
// The callbacks must not write to the protocol output stream.
struct Tools {
  std::function<Json()> list_tools;
  std::function<Json(const std::string& name, const Json& arguments)> call_tool;
};

// One protocol state machine per authenticated connection. The callback owner
// must outlive the session; process is serialized by that connection.
class ProtocolSession {
 public:
  explicit ProtocolSession(Tools tools);
  ~ProtocolSession();
  ProtocolSession(const ProtocolSession&) = delete;
  ProtocolSession& operator=(const ProtocolSession&) = delete;
  Json process(const Json& message);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Runs until EOF or an output failure. Returns 0 on clean EOF, 1 on I/O error.
int serve_stdio(std::istream& input, std::ostream& output, const Tools& tools);
} // namespace axiom::mcp
