#pragma once

#include "shared.hpp"
#include <string>
#include <vector>

namespace axiom::mcp::shared {
// Must be run before spawning application threads. executable is an absolute
// executable path, arguments exclude argv[0] and carry no secrets. Child owner
// control/status fds and fenced flag are appended as private CLI options.
// The current environment, including host-provided secrets, is inherited.
int run_supervisor(const std::string& executable, const std::vector<std::string>& owner_arguments,
                   int control_input_fd, int status_output_fd);

// The host constructs the Registry first. start_loopback is called only after
// the IPC owner has acquired the exclusive kernel lock, so contenders cannot
// open another TCP listener. It starts the host-owned listener and returns its
// actual bound port. stop_loopback closes that listener while the lock is
// still held; it must tolerate a failed or partial start and must not throw.
// EOF/shutdown joins IPC callbacks before returning, so the host can then
// destroy its Registry.
int run_owner(const std::string& directory, std::vector<Grant> grants, bool fenced,
              int control_fd, int status_fd, Owner::Dispatch dispatch,
              std::function<int()> start_loopback,
              std::function<void()> stop_loopback);
}
