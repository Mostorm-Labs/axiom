#include "canvas/semantic/component_reference_graph.hpp"

#include <cassert>
#include <cstddef>
#include <vector>

using canvas::foundation::ObjectId;
using namespace canvas::semantic;

int main() {
  const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
  const auto check = [](const std::vector<ComponentReferenceNode>& nodes,
                        std::size_t defs, std::size_t refs, std::size_t depth) {
    return validateComponentReferenceGraph(nodes, defs, refs, depth);
  };
  assert(check({}, 0, 0, 0).ok());
  const std::vector<ComponentReferenceNode> repeated{{id(1), {id(2), id(2)}}, {id(2), {}}};
  assert(check(repeated, 2, 2, 1).ok());
  assert(check(repeated, 1, 2, 1).error == ComponentGraphError::kLimit);
  assert(check(repeated, 2, 1, 1).error == ComponentGraphError::kLimit);
  assert(check(repeated, 2, 2, 0).error == ComponentGraphError::kDepth);
  assert(check({{id(1), {}}, {id(1), {}}}, 2, 2, 2).error == ComponentGraphError::kDuplicateDefinition);
  assert(check({{{}, {}}}, 1, 0, 0).error == ComponentGraphError::kZeroId);
  assert(check({{id(1), {ObjectId{}}}}, 1, 1, 1).error == ComponentGraphError::kZeroId);
  const auto missing = check({{id(1), {id(3)}}, {id(2), {}}}, 2, 1, 1);
  assert(missing.error == ComponentGraphError::kMissingDefinition && missing.from == id(1) && missing.to == id(3));
  assert(check({{id(1), {id(1)}}}, 1, 1, 1).error == ComponentGraphError::kCycle);
  const auto cycle = check({{id(3), {id(1)}}, {id(2), {id(3)}}, {id(1), {id(2)}}}, 3, 3, 3);
  assert(cycle.error == ComponentGraphError::kCycle && cycle.from == id(3) && cycle.to == id(1));
  // Shared tails still contribute to the longest path regardless of traversal order.
  const std::vector<ComponentReferenceNode> dag{{id(1), {id(4)}}, {id(2), {id(3)}},
      {id(3), {id(1)}}, {id(4), {}}};
  assert(check(dag, 4, 3, 3).ok());
  assert(check(dag, 4, 3, 2).error == ComponentGraphError::kDepth);
  std::vector<ComponentReferenceNode> longChain;
  for (unsigned i = 1; i <= 10000; ++i)
    longChain.push_back({id(i), i == 10000 ? std::vector<ObjectId>{} : std::vector<ObjectId>{id(i + 1)}});
  assert(check(longChain, 10000, 9999, 9999).ok());
  assert(check(longChain, 10000, 9999, 32).error == ComponentGraphError::kDepth);
}
