#pragma once
#include "registry.hpp"
#include "../mcp/shared.hpp"
namespace axiom::cli::live {
// Internal bridge. The caller retains Registry until every shared client stops.
axiom::mcp::shared::Owner::Dispatch shared_dispatch(Registry& registry);
}
