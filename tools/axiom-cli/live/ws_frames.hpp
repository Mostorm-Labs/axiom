#pragma once
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
namespace axiom::cli::live {
// The transport owns lifetime, serialization and any TLS state. Callbacks must
// transfer exactly n bytes or return false. read must honor the deadline.
struct FrameIO {
  std::function<bool(void*, std::size_t, std::chrono::steady_clock::time_point)> read;
  std::function<bool(const void*, std::size_t)> write;
};
constexpr std::size_t max_websocket_message = 12u * 1024u * 1024u;
// One complete masked client frame; v1 accepts unfragmented UTF-8 text and
// control frames only. False means the connection must be closed.
bool read_client_frame(const FrameIO&, unsigned char& opcode, std::string& payload, std::chrono::steady_clock::time_point deadline);
// Writes a single unmasked server frame. Callers serialize writes per socket.
bool write_server_frame(const FrameIO&, unsigned char opcode, const std::string& payload);
}
