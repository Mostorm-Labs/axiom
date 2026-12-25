#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Private CLI integration interface. This is not a Native SDK API.
namespace axiom::mcp::shared {
using Json = nlohmann::json;
struct Target { std::string session, canvas, connection; };
struct GrantTarget { std::string session, canvas; bool read = false, write = false, revoke = false; };
struct Grant { std::string token; std::vector<GrantTarget> targets; };

class Session {
 public:
  // A read ticket is valid only for this session, complete target and current
  // authorization epoch. A successful live_read must finish the ticket.
  struct ReadTicket {
    bool valid() const { return valid_; }
   private:
    Target target_;
    std::string kind_;
    std::uint64_t epoch_ = 0;
    bool valid_ = false;
    std::weak_ptr<void> issuer_;
    friend class Session;
  };
  struct WriteTicket {
    bool valid() const { return valid_; }
   private:
    Target target_;
    std::uint64_t epoch_ = 0;
    bool valid_ = false;
    std::weak_ptr<void> issuer_;
    friend class Session;
  };
  // begin_write consumes one read; validate_write checks the same in-flight
  // authorization again without consuming another read. A host must keep the
  // ticket local to that one tool call and never use it for a later request.
  WriteTicket begin_write(const Target&, const std::string& kind = "scene");
  bool validate_write(const WriteTicket&) const;
  // Connection-local protocol state. Access only from this session's dispatch
  // thread; it is destroyed with the session after the connection closes.
  std::shared_ptr<void>& attachment();
  bool allow(const Target&, const std::string& action);
  ReadTicket begin_read(const Target&, const std::string& kind = "scene");
  void finish_read(const ReadTicket&, bool succeeded);
 private:
  struct State;
  explicit Session(std::shared_ptr<State>);
  std::shared_ptr<State> state_;
  friend class Owner;
};

// Each callback is invoked on its client's worker thread, in request order.
// It must route only after Session::allow/begin_read, filter discovery results
// using allow(read), and finish successful reads. It must be thread safe.
// Exceptions close that client. Disconnects never replay dispatched requests.
class Owner {
 public:
  using Dispatch = std::function<Json(Session&, const Json&)>;
  Owner(const std::string& canonical_private_directory, std::vector<Grant>,
        bool fenced, Dispatch);
  ~Owner();
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // Only restores targets already in grants. Invalidates all prior read tickets.
  bool authorize(const std::string& session, const std::string& canvas);
  // Stop may wait for a dispatch callback already running. Callbacks must have
  // bounded execution; do not destroy or stop the Owner from a callback.
  void stop();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace axiom::mcp::shared
