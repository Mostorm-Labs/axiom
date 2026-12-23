#include "stdio.hpp"

#include <cassert>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using axiom::mcp::Json;

static std::vector<Json> run(const std::string& requests) {
  int calls = 0;
  axiom::mcp::Tools tools{
      [] { return Json::array({{{"name", "echo"}, {"inputSchema", {{"type", "object"}}}}}); },
      [&](const std::string& name, const Json& args) -> Json {
        ++calls;
        if (name == "throw") throw std::runtime_error("private");
        if (name == "huge") return {{"content", Json::array({{{"type", "text"}, {"text", std::string(17u*1024u*1024u, 'x')}}})}};
        return {{"content", Json::array({{{"type", "text"}, {"text", args.dump()}}})}};
      }};
  std::istringstream in(requests);
  std::ostringstream out;
  assert(axiom::mcp::serve_stdio(in, out, tools) == 0);
  std::istringstream frames(out.str());
  std::string line;
  std::vector<Json> responses;
  while (std::getline(frames, line)) responses.push_back(Json::parse(line));
  return responses;
}

static std::string init(const std::string& version, const std::string& id) {
  return Json{{"jsonrpc","2.0"}, {"id",id}, {"method","initialize"},
              {"params",{{"protocolVersion",version},{"capabilities",Json::object()},
                         {"clientInfo",{{"name","test"},{"version","1"}}}}}}.dump() + "\n";
}
static const std::string ready = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n";

int main() {
  // Two client-shaped transcripts: legacy version with string IDs and a newer
  // version with numeric IDs and CRLF framing.
  auto a = run(init("2024-11-05", "init") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":\"list\",\"method\":\"tools/list\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":\"call\",\"method\":\"tools/call\",\"params\":{\"name\":\"echo\",\"arguments\":{\"x\":1}}}\n");
  assert(a.size() == 3 && a[0]["result"]["protocolVersion"] == "2024-11-05");
  assert(a[1]["result"]["tools"][0]["name"] == "echo");
  assert(a[2]["result"]["content"][0]["text"] == "{\"x\":1}");
  auto b = run(init("2025-11-25", "init") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":42,\"method\":\"ping\"}\r\n"
      "{\"jsonrpc\":\"2.0\",\"id\":43,\"method\":\"tools/call\",\"params\":{\"name\":\"echo\"}}\r\n");
  assert(b.size() == 3 && b[0]["result"]["protocolVersion"] == "2025-06-18");
  assert(b[1]["id"] == 42 && b[2]["result"]["content"][0]["text"] == "{}");

  auto bad = run("not json\n{\"a\":1,\"a\":2}\n[]\n" +
      std::string("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n") +
      init("2025-06-18", "i") + ready +
      "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":1}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"throw\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"echo\",\"arguments\":[]}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"unknown\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}\n");
  assert(bad.size() == 10);
  assert(bad[0]["error"]["code"] == -32700 && bad[1]["error"]["code"] == -32700);
  assert(bad[2]["error"]["code"] == -32600 && bad[3]["error"]["code"] == -32002);
  assert(bad[5]["error"]["code"] == -32603 && bad[6]["error"]["code"] == -32602);
  assert(bad[7]["error"]["code"] == -32601 && bad[8]["error"]["code"] == -32600 && bad[9]["id"] == 5);

  auto limits = run(std::string(8u*1024u*1024u+1, 'x') + "\n" + init("2025-03-26", "i") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"huge\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"ping\"}\n");
  assert(limits.size() == 4 && limits[0]["error"]["code"] == -32700);
  assert(limits[2]["error"]["code"] == -32603 && limits[3]["id"] == 8);
  auto depth = run(std::string(70, '[') + "0" + std::string(70, ']') + "\n");
  assert(depth.size() == 1 && depth[0]["error"]["code"] == -32700);
  std::istringstream input("not json\n");
  std::ostringstream failed_output;
  failed_output.setstate(std::ios::badbit);
  assert(axiom::mcp::serve_stdio(input, failed_output, {}) == 1);
}
