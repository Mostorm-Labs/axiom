#pragma once

#include <functional>
#include <sys/types.h>

namespace axiom::mcp::shared {
// Factory creates one child and returns a socket used to send control and a
// separate descriptor from which to read newline-framed status. The child must
// terminate when control closes, and must never replay a previous request.
struct Child { pid_t pid = -1; int control = -1; int status = -1; };
struct SupervisorOptions { unsigned max_restarts = 5; unsigned initial_delay_ms = 100; unsigned max_delay_ms = 1600; unsigned shutdown_ms = 2000; };
// Must run on a supervisor process, outside any SDK owner. The factory must use
// an exec-based spawn when other threads exist. The first child receives false,
// every replacement receives true and must start all target grants fenced.
// input and output carry JSON lines. This function owns neither descriptor.
int supervise(const std::function<Child(bool fenced)>& spawn, int input, int output,
              SupervisorOptions options = {});
}
