#include "trusted_websocket.hpp"
#include "../live/ws_frames.hpp"
#include "../live/ws_handshake.hpp"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <vector>

namespace axiom::mcp::trusted_live {
namespace {
using Clock = std::chrono::steady_clock;
struct Transport {
  int fd;
  SSL* ssl = nullptr;
  std::mutex ssl_mutex, write_mutex;
  std::atomic<bool> live{true};
  explicit Transport(int socket) : fd(socket) {}
  void close() { if (live.exchange(false)) shutdown(fd, SHUT_RDWR); }
  bool wait(short events, Clock::time_point deadline) {
    while (live.load()) {
      auto now = Clock::now(); if (now >= deadline) return false;
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
      pollfd p{fd, events, 0};
      int r = poll(&p, 1, static_cast<int>(std::min<long long>(ms + 1, INT_MAX)));
      if (r > 0) return (p.revents & events) != 0 && !(p.revents & (POLLERR | POLLNVAL));
      if (r == 0 || errno != EINTR) return false;
    }
    return false;
  }
  bool transfer(void* data, size_t size, bool write, Clock::time_point deadline) {
    auto* bytes = static_cast<unsigned char*>(data);
    while (size && live.load()) {
      int result, error;
      {
        std::lock_guard lock(ssl_mutex);
        if (!live.load()) return false;
        ERR_clear_error();
        auto n = static_cast<int>(std::min<size_t>(size, INT_MAX));
        result = write ? SSL_write(ssl, bytes, n) : SSL_read(ssl, bytes, n);
        error = result > 0 ? SSL_ERROR_NONE : SSL_get_error(ssl, result);
      }
      if (result > 0) { bytes += result; size -= static_cast<size_t>(result); continue; }
      if (error == SSL_ERROR_WANT_READ) { if (!wait(POLLIN, deadline)) return false; }
      else if (error == SSL_ERROR_WANT_WRITE) { if (!wait(POLLOUT, deadline)) return false; }
      else return false;
    }
    return size == 0 && live.load();
  }
};
Json parse(const std::string& text) {
  std::vector<std::set<std::string>> keys;
  return Json::parse(text, [&](int depth, Json::parse_event_t event, Json& value) {
    if (depth > 64) throw std::runtime_error("depth limit");
    if (event == Json::parse_event_t::object_start) keys.emplace_back();
    else if (event == Json::parse_event_t::key && !keys.back().insert(value.get<std::string>()).second) throw std::runtime_error("duplicate key");
    else if (event == Json::parse_event_t::object_end) keys.pop_back();
    return true;
  });
}
} // namespace
bool serve_websocket(Host& host, int fd, const std::string& cert, const std::string& key, const std::string& origin) {
  if (fd < 0) return false;
  auto t = std::make_shared<Transport>(fd);
  axiom::cli::live::FrameIO io;
  io.read = [t](void* data, size_t n, Clock::time_point deadline) { return t->transfer(data, n, false, deadline); };
  io.write = [t](const void* data, size_t n) { return t->transfer(const_cast<void*>(data), n, true, Clock::now() + std::chrono::seconds(5)); };
  auto send_frame = [t, &io](unsigned char opcode, const std::string& payload) {
    std::lock_guard lock(t->write_mutex);
    return t->live.load() && axiom::cli::live::write_server_frame(io, opcode, payload);
  };
  auto session = host.accept(fd, cert, key,
    [send_frame](const Json& message) { try { return send_frame(1, message.dump()); } catch (...) { return false; } },
    [t] { t->close(); });
  if (!session) { t->close(); return false; }
  t->ssl = session->ssl();
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
      !axiom::cli::live::websocket_upgrade(io, origin, Clock::now() + std::chrono::seconds(5))) {
    session->disconnect(); return false;
  }
  bool registered = false;
  try {
    while (t->live.load()) {
      unsigned char opcode = 0; std::string payload;
      if (!axiom::cli::live::read_client_frame(io, opcode, payload, Clock::now() + std::chrono::seconds(30))) break;
      if (opcode == 8) break;
      if (opcode == 9) { if (!send_frame(10, payload)) break; continue; }
      if (opcode == 10) continue;
      auto frame = parse(payload);
      if (!registered) { if (!session->register_frame(frame)) break; registered = true; }
      else session->response(frame);
    }
  } catch (...) {}
  session->disconnect();
  return registered;
}
} // namespace axiom::mcp::trusted_live
