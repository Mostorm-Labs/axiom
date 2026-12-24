#include "stdio.hpp"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); std::abort(); } } while (false)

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
  CHECK(axiom::mcp::serve_stdio(in, out, tools) == 0);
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

static void output_and_cancellation_boundaries() {
  constexpr std::size_t limit = 16u * 1024u * 1024u;
  auto result = [](std::string text) {
    return Json{{"content", Json::array({{{"type", "text"}, {"text", std::move(text)}}})}};
  };
  const auto overhead = Json{{"jsonrpc", "2.0"}, {"id", 10}, {"result", result("")}}.dump().size();
  const auto count = (limit - overhead) / 6; // Each U+0001 serializes as six bytes.
  const auto remainder = (limit - overhead) % 6;
  std::string requests = init("2025-06-18", "i") + ready;
  // Oversized but syntactically valid request: no callback may run.
  requests += "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"mutate\",\"arguments\":{\"padding\":\"";
  requests += std::string(8u * 1024u * 1024u, 'a');
  requests += "\"}}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"boundary\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"mutate\"}}\n";
  const auto cancellation_position = requests.size();
  requests += "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":11}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"state\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"invalid_utf8\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{\"name\":\"throws\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"tools/call\",\"params\":{\"name\":\"state\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":16,\"method\":\"tools/call\",\"params\":{\"name\":\"escapes\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":17,\"method\":\"tools/call\",\"params\":{\"name\":\"invalid_result\"}}\n";
  requests += "{\"jsonrpc\":\"2.0\",\"id\":18,\"method\":\"tools/call\",\"params\":{\"name\":\"state\"}}\n";
  std::istringstream input(requests);
  std::ostringstream output;
  int mutations = 0;
  const auto owner = std::this_thread::get_id();
  axiom::mcp::Tools tools{[] { return Json::array(); },
      [&](const std::string& name, const Json&) -> Json {
        CHECK(std::this_thread::get_id() == owner);
        if (name == "boundary") return result(std::string(count, '\x01') + std::string(remainder, 'a'));
        if (name == "mutate") {
          // The cancellation is already queued in the input but has not been read.
          CHECK(input.tellg() == std::streampos(cancellation_position));
          ++mutations;
          return result(std::string(count + 1, '\x01') + std::string(remainder, 'a'));
        }
        if (name == "state") return result(std::to_string(mutations));
        if (name == "invalid_utf8") { ++mutations; return result(std::string(1, '\xff')); }
        if (name == "throws") { ++mutations; throw std::runtime_error("private"); }
        if (name == "invalid_result") { ++mutations; return Json::object(); }
        return result("quote \" slash \\ newline \n tab \t \xe4\xb8\xad");
      }};
  CHECK(axiom::mcp::serve_stdio(input, output, tools) == 0);
  CHECK(mutations == 4);
  std::istringstream frames(output.str());
  std::string line;
  auto next = [&] { CHECK(static_cast<bool>(std::getline(frames, line))); return Json::parse(line); };
  CHECK(next()["id"] == "i");
  const auto oversized_input = next();
  CHECK(oversized_input["id"].is_null() && oversized_input["error"]["message"].get<std::string>().find("not executed") != std::string::npos);
  auto boundary = next();
  CHECK(line.size() == limit);
  CHECK(boundary["id"] == 10 && boundary["result"]["content"][0]["text"].get<std::string>().size() == count + remainder);
  boundary = nullptr;
  const auto oversized_output = next();
  CHECK(oversized_output["id"] == 11 && oversized_output["error"]["code"] == -32603);
  CHECK(oversized_output["error"]["message"].get<std::string>().find("exceeds size limit") != std::string::npos);
  CHECK(oversized_output["error"]["message"].get<std::string>().find("inspect state before retrying") != std::string::npos);
  CHECK(next()["result"]["content"][0]["text"] == "1");
  const auto invalid = next();
  CHECK(invalid["id"] == 13 && invalid["error"]["message"].get<std::string>().find("inspect state before retrying") != std::string::npos);
  const auto thrown = next();
  CHECK(thrown["id"] == 14 && thrown["error"]["message"].get<std::string>().find("inspect state before retrying") != std::string::npos);
  CHECK(next()["result"]["content"][0]["text"] == "3");
  CHECK(next()["result"]["content"][0]["text"] == "quote \" slash \\ newline \n tab \t \xe4\xb8\xad");
  const auto invalid_result = next();
  CHECK(invalid_result["id"] == 17 && invalid_result["error"]["message"].get<std::string>().find("inspect state before retrying") != std::string::npos);
  CHECK(next()["result"]["content"][0]["text"] == "4");
  CHECK(!std::getline(frames, line));
}

int main() {
  // Two client-shaped transcripts: legacy version with string IDs and a newer
  // version with numeric IDs and CRLF framing.
  auto a = run(init("2024-11-05", "init") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":\"list\",\"method\":\"tools/list\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":\"call\",\"method\":\"tools/call\",\"params\":{\"name\":\"echo\",\"arguments\":{\"x\":1}}}\n");
  CHECK(a.size() == 3 && a[0]["result"]["protocolVersion"] == "2024-11-05");
  CHECK(a[1]["result"]["tools"][0]["name"] == "echo");
  CHECK(a[2]["result"]["content"][0]["text"] == "{\"x\":1}");
  auto b = run(init("2025-11-25", "init") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":42,\"method\":\"ping\"}\r\n"
      "{\"jsonrpc\":\"2.0\",\"id\":43,\"method\":\"tools/call\",\"params\":{\"name\":\"echo\"}}\r\n");
  CHECK(b.size() == 3 && b[0]["result"]["protocolVersion"] == "2025-06-18");
  CHECK(b[1]["id"] == 42 && b[2]["result"]["content"][0]["text"] == "{}");

  auto bad = run("not json\n{\"a\":1,\"a\":2}\n[]\n" +
      std::string("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}\n") +
      init("2025-06-18", "i") + ready +
      "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":1}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"throw\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"echo\",\"arguments\":[]}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"unknown\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}\n");
  CHECK(bad.size() == 10);
  CHECK(bad[0]["error"]["code"] == -32700 && bad[1]["error"]["code"] == -32700);
  CHECK(bad[2]["error"]["code"] == -32600 && bad[3]["error"]["code"] == -32002);
  CHECK(bad[5]["error"]["code"] == -32603 && bad[6]["error"]["code"] == -32602);
  CHECK(bad[7]["error"]["code"] == -32601 && bad[8]["error"]["code"] == -32600 && bad[9]["id"] == 5);

  auto limits = run(std::string(8u*1024u*1024u+1, 'x') + "\n" + init("2025-03-26", "i") + ready +
      "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"huge\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"ping\"}\n");
  CHECK(limits.size() == 4 && limits[0]["error"]["code"] == -32700);
  CHECK(limits[2]["error"]["code"] == -32603 && limits[3]["id"] == 8);
  auto depth = run(std::string(70, '[') + "0" + std::string(70, ']') + "\n");
  CHECK(depth.size() == 1 && depth[0]["error"]["code"] == -32700);
  std::istringstream input("not json\n");
  std::ostringstream failed_output;
  failed_output.setstate(std::ios::badbit);
  CHECK(axiom::mcp::serve_stdio(input, failed_output, {}) == 1);
  output_and_cancellation_boundaries();
}
