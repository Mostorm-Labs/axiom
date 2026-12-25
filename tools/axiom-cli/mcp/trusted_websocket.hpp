#pragma once
#include "trusted_live.hpp"
#include <string>

namespace axiom::mcp::trusted_live {
// Runs one already accepted socket until it closes. No listener is created.
// Caller owns fd, limits concurrent connections and sets handshake timeouts.
// After TLS handshake, this function sets fd nonblocking and shuts it down on
// exit. The caller closes it only after the function returns. Host and Registry
// must outlive the call. Returns true only after a confirmed registration.
bool serve_websocket(Host& host, int fd, const std::string& server_cert,
                     const std::string& server_key, const std::string& exact_origin);
} // namespace axiom::mcp::trusted_live
