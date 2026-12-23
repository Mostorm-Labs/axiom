#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>

struct ssl_st;

namespace axiom::mcp::trust {

enum class Action { Register, Read, Write };
struct Board { std::string session; std::string canvas; };
// Live protocol IDs are UTF-8 strings limited by UTF-16 code units.
bool valid_id(const std::string& id, std::size_t max_units = 256);

// Private host-owned policy. The host must independently verify device identity
// and obtain explicit operator consent before calling pair or rotate. Nothing
// in this class discovers peers, opens listeners, or persists credentials.
class Authority {
 public:
  class Connection;
  Authority();
  ~Authority();
  Authority(const Authority&) = delete;
  Authority& operator=(const Authority&) = delete;

  // PEM is a single end-entity certificate, not a CA bundle. A certificate may
  // identify only one device. Rotation invalidates all its old connections.
  bool pair(const std::string& device, const std::string& certificate_pem);
  bool rotate(const std::string& device, const std::string& certificate_pem);
  void revoke_device(const std::string& device);
  bool grant(const std::string& device, const Board& board, bool read, bool write);
  void revoke_board(const std::string& device, const Board& board);

  // Synchronous server-side TLS handshake on an already accepted connected fd.
  // The caller owns fd, supplies timeouts and bounds concurrency. The private
  // key must be protected by the embedding host. Returns null on any failure.
  std::unique_ptr<Connection> accept(int fd, const std::string& server_cert_file,
                                      const std::string& server_key_file);

 private:
  struct State;
  std::shared_ptr<State> state_;
};

class Authority::Connection {
 public:
  ~Connection();
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  const std::string& device() const;
  // Check immediately before dispatch and again before releasing a response.
  // A successful check does not cancel work already dispatched.
  bool allowed(const Board& board, Action action) const;
  // Non-owning SSL; valid only while this Connection lives. One thread owns all
  // SSL operations; never expose it as a public SDK API or accept it from RPC.
  ssl_st* ssl() const;
 private:
  friend class Authority;
  struct Impl;
  explicit Connection(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
} // namespace axiom::mcp::trust
