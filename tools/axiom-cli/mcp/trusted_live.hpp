#pragma once

#include "trust.hpp"
#include "../live/registry.hpp"

#include <functional>
#include <memory>
#include <string>

namespace axiom::mcp::trusted_live {
using Json = axiom::cli::live::Json;
class Session;

// The trusted host owns this policy and the Registry must outlive it. Neither
// constructor nor accept opens a listener. The host independently verifies
// device identities and obtains explicit consent before pair/rotate/grant.
class Host {
 public:
  explicit Host(axiom::cli::live::Registry& registry);
  ~Host();
  Host(const Host&) = delete;
  Host& operator=(const Host&) = delete;
  bool pair(const std::string& device, const std::string& pem);
  bool rotate(const std::string& device, const std::string& pem);
  void revoke_device(const std::string& device);
  bool grant(const std::string& device, const trust::Board& board, bool read, bool write);
  void revoke_board(const std::string& device, const trust::Board& board);

  // Callbacks implement bounded WebSocket framing over this session's TLS.
  // They must be thread-safe, non-reentrant, bounded, and close must promptly
  // unblock receive. Never call Registry or Session from either callback.
  // The caller owns fd and bounds TLS handshake duration/concurrency.
  std::shared_ptr<Session> accept(int fd, const std::string& cert, const std::string& key,
                                 std::function<bool(const Json&)> send,
                                 std::function<void()> close);
 private:
  struct State;
  std::shared_ptr<State> state_;
  friend class Session;
};

class Session : public std::enable_shared_from_this<Session> {
 public:
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
  // Called once with a bounded JSON text frame on the TLS connection. Returns
  // false and fences on any invalid registration or failed confirmation.
  bool register_frame(const Json& frame);
  // Feed subsequent bounded frames on the same connection to the Registry.
  void response(const Json& frame);
  // Required on receive-loop exit before releasing the last Session reference.
  void disconnect();
  ssl_st* ssl() const;
 private:
  friend class Host;
  struct Impl;
  explicit Session(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
} // namespace axiom::mcp::trusted_live
