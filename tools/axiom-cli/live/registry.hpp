#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

namespace axiom::cli::live {
using Json = nlohmann::json;
using Handle = std::string;
// Host-derived handle and peer identity only. All policy callbacks must be
// thread-safe, bounded, non-reentrant, and fail closed; true alone grants access.
struct Policy {
  std::function<bool(const Handle&)> is_live;
  std::function<bool(const Handle&, const std::string&, const std::string&, const std::string&)> authorize;
};
// A single logical connection uniquely owns a handle. send sends one JSON text
// frame and returns false if it cannot be sent; close fences the transport.
struct Connection {
  Handle handle;
  std::string peer_id; // empty only for authenticated loopback
  std::function<bool(const Json&)> send;
  std::function<void()> close;
  Policy policy; // empty only for authenticated loopback
};
class Registry {
 public:
  explicit Registry(bool read_only = false, std::chrono::milliseconds timeout = std::chrono::seconds(15));
  ~Registry();
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;
  // Registration accepts {sessionId,canvasId,generation,capabilities,
  // sessionName?,canvasName?}, no token/identity. Returns complete target.
  // Transport validates/authenticates wire first and confirms before exposing it.
  Json register_connection(Connection connection, const Json& registration);
  // Staged registration is invisible until confirmation is sent and activate
  // rechecks current policy. Failure closes/fences the staged connection.
  void activate(const Handle& handle);
  void disconnect(const Handle& handle);
  void revoke_device(const std::string& peer_id);
  void revoke(const Json& target);
  void response(const Handle& handle, const Json& message);
  Json targets() const;
  Json sessions() const;
  Json select(const Json& target) const;
  // Blocks at most timeout. Never retries; late replies only free the slot.
  Json call(const Json& target, const std::string& method, const Json& arguments = Json::object());
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace axiom::cli::live
