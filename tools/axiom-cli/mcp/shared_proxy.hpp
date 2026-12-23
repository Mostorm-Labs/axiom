#pragma once
#include <string>
namespace axiom::mcp::shared {
// Bridges one MCP stdio client to a private owner socket. Only initialize and
// initialized are repeated after reconnect; tool requests are never replayed.
// File descriptors remain caller-owned. Caller must arrange SIGPIPE handling
// on output and must obtain the secret through a private, out-of-band channel.
int proxy_stdio(const std::string& canonical_private_directory, const std::string& token,
                int input, int output);
}
