#pragma once
#include "ws_frames.hpp"
namespace axiom::cli::live {
// Server HTTP upgrade for path / only, max 8192 bytes. expected_origin, when
// nonempty, must match the sole Origin header exactly; a trusted TLS host may
// pass empty only when its own authenticated policy accepts the connection.
// Returns after writing the complete 101 response; false requires closure.
bool websocket_upgrade(const FrameIO&, const std::string& expected_origin, std::chrono::steady_clock::time_point deadline);
}
