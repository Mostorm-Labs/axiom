#include "stdio.hpp"

#include <exception>
#include <istream>
#include <ostream>
#include <set>
#include <streambuf>
#include <stdexcept>
#include <string>
#include <vector>

namespace axiom::mcp {
namespace {
constexpr std::size_t kMaxFrame = 8u * 1024u * 1024u;
constexpr std::size_t kMaxOutput = 16u * 1024u * 1024u;
constexpr int kMaxDepth = 64;

Json error(const Json& id, int code, const char* message) {
  return {{"jsonrpc", "2.0"}, {"id", id},
          {"error", {{"code", code}, {"message", message}}}};
}
Json success(const Json& id, Json result) {
  Json response = Json::object();
  response["jsonrpc"] = "2.0";
  response["id"] = id;
  response["result"] = std::move(result);
  return response;
}
bool valid_id(const Json& id) {
  return id.is_string() || id.is_number_integer();
}

// A bounded, newline-delimited read; discard the remainder of an oversized
// frame so the following frame can still be processed.
enum class Read { frame, oversized, eof, io_error };
Read read_frame(std::istream& in, std::string& line) {
  line.clear();
  bool too_big = false;
  for (;;) {
    const auto c = in.get();
    if (c == std::char_traits<char>::eof()) {
      if (in.bad() || (!in.eof() && in.fail())) return Read::io_error;
      // Accept a final complete JSON value when the peer closes without LF.
      if (too_big) return Read::oversized;
      return line.empty() ? Read::eof : Read::frame;
    }
    if (c == '\n') return too_big ? Read::oversized : Read::frame;
    if (line.size() < kMaxFrame) line.push_back(static_cast<char>(c));
    else too_big = true;
  }
}

Json parse_frame(const std::string& line) {
  std::vector<std::set<std::string>> keys;
  return Json::parse(line, [&](int depth, Json::parse_event_t event, Json& value) {
    if (depth > kMaxDepth) throw std::runtime_error("depth limit");
    if (event == Json::parse_event_t::object_start) keys.emplace_back();
    else if (event == Json::parse_event_t::key &&
             !keys.back().insert(value.get<std::string>()).second)
      throw std::runtime_error("duplicate key");
    else if (event == Json::parse_event_t::object_end) keys.pop_back();
    return true;
  });
}

struct OutputLimit : std::exception {};

// Serialize into a bounded staging buffer before writing any protocol bytes.
// In particular, counting source string characters would miss JSON escaping.
class LimitedBuffer final : public std::streambuf {
 public:
  const std::string& data() const { return data_; }
 protected:
  std::streamsize xsputn(const char* data, std::streamsize size) override {
    if (size < 0 || static_cast<std::size_t>(size) > kMaxOutput - data_.size())
      throw OutputLimit{};
    data_.append(data, static_cast<std::size_t>(size));
    return size;
  }
  int_type overflow(int_type ch) override {
    if (traits_type::eq_int_type(ch, traits_type::eof())) return traits_type::not_eof(ch);
    if (data_.size() == kMaxOutput) throw OutputLimit{};
    data_.push_back(traits_type::to_char_type(ch));
    return ch;
  }
 private:
  std::string data_;
};

void serialize(LimitedBuffer& buffer, const Json& message) {
  std::ostream stream(&buffer);
  stream.exceptions(std::ios::badbit | std::ios::failbit);
  stream << message;
}

bool send(std::ostream& out, const Json& message, bool tool_invoked) {
  LimitedBuffer frame;
  const char* reason = nullptr;
  try { serialize(frame, message); }
  catch (const OutputLimit&) {
    reason = tool_invoked
        ? "Response exceeds size limit; tool may have changed state; inspect state before retrying"
        : "Response exceeds size limit";
  } catch (const std::exception&) {
    reason = tool_invoked
        ? "Invalid response encoding; tool may have changed state; inspect state before retrying"
        : "Invalid response encoding";
  }
  if (reason) {
    LimitedBuffer fallback;
    try { serialize(fallback, error(message.value("id", Json()), -32603, reason)); }
    catch (const std::exception&) { return false; }
    out.write(fallback.data().data(), static_cast<std::streamsize>(fallback.data().size()));
  } else {
    out.write(frame.data().data(), static_cast<std::streamsize>(frame.data().size()));
  }
  out.put('\n');
  out.flush();
  return bool(out);
}

class Server {
 public:
  explicit Server(const Tools& tools) : tools_(tools) {}

  // Null means no response, including notifications and peer responses.
  Json process(const Json& msg, bool& tool_invoked) {
    if (!msg.is_object()) return error(nullptr, -32600, "Invalid Request");
    const bool has_id = msg.contains("id");
    const Json id = has_id && valid_id(msg["id"]) ? msg["id"] : Json();
    // Ignore responses to requests we never issue, avoiding response loops.
    if (!msg.contains("method") && (msg.contains("result") || msg.contains("error"))) return nullptr;
    if (!msg.contains("jsonrpc") || msg["jsonrpc"] != "2.0" ||
        !msg.contains("method") || !msg["method"].is_string() ||
        (has_id && !valid_id(msg["id"])) ||
        (msg.contains("params") && !msg["params"].is_object()))
      return error(id, -32600, "Invalid Request");
    const auto method = msg["method"].get<std::string>();
    const Json params = msg.value("params", Json::object());
    if (!has_id) {
      if (method == "notifications/initialized" && state_ == State::initializing)
        state_ = State::ready;
      // Operations are serialized; cancellation received after a callback
      // finishes has no outstanding request to cancel.
      return nullptr;
    }
    if (method == "initialize") {
      if (state_ != State::fresh) return error(id, -32600, "Already initialized");
      if (!params.contains("protocolVersion") || !params["protocolVersion"].is_string() ||
          !params.contains("capabilities") || !params["capabilities"].is_object() ||
          !params.contains("clientInfo") || !params["clientInfo"].is_object() ||
          !params["clientInfo"].contains("name") || !params["clientInfo"]["name"].is_string() ||
          !params["clientInfo"].contains("version") || !params["clientInfo"]["version"].is_string())
        return error(id, -32602, "Invalid params");
      auto version = params["protocolVersion"].get<std::string>();
      if (version != "2024-11-05" && version != "2025-03-26" && version != "2025-06-18")
        version = "2025-06-18";
      state_ = State::initializing;
      return success(id, {{"protocolVersion", version},
                          {"capabilities", {{"tools", Json::object()}}},
                          {"serverInfo", {{"name", "axiom"}, {"version", "0.1.0"}}}});
    }
    if (method == "ping" && state_ != State::fresh) return success(id, Json::object());
    if (state_ != State::ready) return error(id, -32002, "Server not initialized");
    try {
      if (method == "tools/list") {
        if (params.contains("cursor")) return error(id, -32602, "Invalid cursor");
        if (!tools_.list_tools) return error(id, -32603, "Internal error");
        auto list = tools_.list_tools();
        if (!list.is_array()) return error(id, -32603, "Invalid tool list");
        return success(id, {{"tools", std::move(list)}});
      }
      if (method == "tools/call") {
        if (!params.contains("name") || !params["name"].is_string() ||
            (params.contains("arguments") && !params["arguments"].is_object()))
          return error(id, -32602, "Invalid params");
        if (!tools_.call_tool) return error(id, -32603, "Internal error");
        tool_invoked = true;
        auto result = tools_.call_tool(params["name"].get<std::string>(),
                                       params.value("arguments", Json::object()));
        if (!result.is_object() || !result.contains("content") || !result["content"].is_array())
          return error(id, -32603, "Invalid tool result; tool may have changed state; inspect state before retrying");
        return success(id, std::move(result));
      }
      return error(id, -32601, "Method not found");
    } catch (const std::exception&) {
      return error(id, -32603, tool_invoked ? "Tool failed; it may have changed state; inspect state before retrying" : "Internal error");
    } catch (...) {
      return error(id, -32603, tool_invoked ? "Tool failed; it may have changed state; inspect state before retrying" : "Internal error");
    }
  }
 private:
  enum class State { fresh, initializing, ready };
  State state_ = State::fresh;
  const Tools& tools_;
};
} // namespace

struct ProtocolSession::Impl {
  Tools tools;
  Server server;
  explicit Impl(Tools t) : tools(std::move(t)), server(tools) {}
};
ProtocolSession::ProtocolSession(Tools tools) : impl_(std::make_unique<Impl>(std::move(tools))) {}
ProtocolSession::~ProtocolSession() = default;
Json ProtocolSession::process(const Json& message) { bool invoked = false; return impl_->server.process(message, invoked); }

int serve_stdio(std::istream& input, std::ostream& output, const Tools& tools) {
  Server server(tools);
  std::string line;
  for (;;) {
    const auto read = read_frame(input, line);
    if (read == Read::eof) return 0;
    if (read == Read::io_error) return 1;
    Json response;
    bool tool_invoked = false;
    if (read == Read::oversized) response = error(nullptr, -32700, "Frame exceeds size limit; request not executed");
    else {
      Json message;
      try { message = parse_frame(line); }
      catch (const std::exception&) { response = error(nullptr, -32700, "Parse error"); }
      if (response.is_null()) {
        try { response = server.process(message, tool_invoked); }
        catch (const std::exception&) {
          response = error(message.is_object() ? message.value("id", Json()) : Json(), -32603,
              tool_invoked ? "Tool failed; it may have changed state; inspect state before retrying" : "Internal error");
        }
      }
    }
    if (!response.is_null() && !send(output, response, tool_invoked)) return 1;
  }
}
} // namespace axiom::mcp
