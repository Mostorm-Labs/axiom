#include "../../tools/command-contract/generated/command-types.hpp"
#include <type_traits>

using namespace axiom::command_contract::v0_1;
static_assert(!std::is_convertible_v<DraftRevision, LiveBasis>);
static_assert(!std::is_convertible_v<LiveBasis, DraftRevision>);
int main() {
  LivePatchParams params{{"session", "canvas", "connection"}, {Json::object()}, Json::array()};
  return params.target.connectionId == "connection" && params.changes.empty() ? 0 : 1;
}
