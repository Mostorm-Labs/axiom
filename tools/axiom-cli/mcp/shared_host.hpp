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

// The host starts the Registry and loopback listener first, then enters this
// function with its actual bound port. It constructs and stops the IPC owner;
// it emits ready only after the IPC listener is active. EOF/shutdown stops and
// joins IPC callbacks before returning, so the host can destroy its Registry.
int run_owner(const std::string& directory, std::vector<Grant> grants, bool fenced,
              int control_fd, int status_fd, Owner::Dispatch dispatch, int actual_port);
}
