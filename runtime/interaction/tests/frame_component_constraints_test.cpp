#include "canvas/interaction/internal/frame_component_constraints.hpp"

#include <cstdlib>
#include <iostream>

using namespace canvas::semantic;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
SourcePath path(unsigned boundary, unsigned child) { return {{id(1), id(boundary)}, {id(2), id(child)}}; }
ComponentExpansionNode node(unsigned boundary, unsigned source, unsigned materialized, unsigned parent, ObjectKind kind) {
  ObjectRecord record; record.id = id(source); record.kind = kind; record.kind_version = 1;
  if (source != 21) { record.placement.parent_id = id(21); record.placement.order_key = OrderKey({static_cast<std::uint8_t>(source)}); }
  return {id(100), path(boundary, source), id(materialized), id(parent), record};
}
}
int main() {
  FrameContentV1 content; content.width = {DesignSizing::kFixed, 80}; content.height = {DesignSizing::kHug, {}};
  content.children = {{id(22), DesignDimension{DesignSizing::kFixed, 0}, {}}, {id(23), DesignDimension{DesignSizing::kFill, {}}, {}}};
  auto a = node(11, 21, 101, 111, ObjectKind::kFrame); a.source.content = content;
  auto b = node(12, 21, 201, 112, ObjectKind::kFrame); b.source.content = content;
  auto aText = node(11, 22, 102, 101, ObjectKind::kRichText);
  auto bText = node(12, 22, 202, 201, ObjectKind::kRichText);
  auto aNested = node(11, 23, 103, 101, ObjectKind::kComponentInstance);
  auto bNested = node(12, 23, 203, 201, ObjectKind::kComponentInstance);
  auto nestedRoot = aText; nestedRoot.source.id = id(31); nestedRoot.source.kind = ObjectKind::kFrame;
  nestedRoot.source_path = path(11, 23); nestedRoot.source_path.push_back({id(3), id(31)});
  nestedRoot.materialized_id = id(104); nestedRoot.parent_id = id(103);
  ComponentExpansionCandidate c{ComponentExpansionIssue::kNeedsResolution, {a, aText, aNested, nestedRoot, b, bText, bNested}};
  auto p = proposeFrameComponentConstraints(c, id(101), {});
  require(p.issue == FrameConstraintProposalIssue::kNeedsResolution && p.items.size() == 2, "proposal remains unresolved");
  require(p.items[0].materializedId == id(102) && p.items[0].width->fixed_value == 0 && !p.items[0].height, "explicit zero and missing axis preserved");
  require(p.items[1].materializedId == id(103) && !p.items[1].masked, "constraint names nested instance boundary, not its root");
  p = proposeFrameComponentConstraints(c, id(201), {});
  require(p.issue == FrameConstraintProposalIssue::kNeedsResolution && p.items[0].materializedId == id(202) && p.items[1].materializedId == id(203), "repeated source instances remain distinct");
  c.nodes.erase(c.nodes.begin() + 5);
  p = proposeFrameComponentConstraints(c, id(201), {});
  require(p.issue == FrameConstraintProposalIssue::kMissingChild && p.items.empty(), "missing is not a mask");
  const FrameMaskedChildEvidence evidence{id(100), id(201), path(12, 22)};
  p = proposeFrameComponentConstraints(c, id(201), {&evidence, 1});
  require(p.issue == FrameConstraintProposalIssue::kNeedsResolution && p.items[0].masked && p.items[0].materializedId.isZero() && p.items[1].materializedId == id(203), "explicit mask stays diagnostic and other child remains");
  require(std::get<FrameContentV1>(c.nodes[0].source.content).children == content.children, "authored constraints unchanged");
  auto wrong = evidence; wrong.parentMaterialized = id(101);
  p = proposeFrameComponentConstraints(c, id(201), {&wrong, 1});
  require(p.issue == FrameConstraintProposalIssue::kAmbiguousChild && p.items.empty(), "wrong mask parent rejected");
  c.nodes.push_back(bText); p = proposeFrameComponentConstraints(c, id(201), {&evidence, 1});
  require(p.issue == FrameConstraintProposalIssue::kAmbiguousChild && p.items.empty(), "visible and masked rejected");
  c.nodes.back().parent_id = id(101); p = proposeFrameComponentConstraints(c, id(201), {});
  require(p.issue == FrameConstraintProposalIssue::kAmbiguousChild && p.items.empty(), "wrong materialized parent rejected");
  c.nodes.back() = bText; c.nodes.back().materialized_id = id(102); p = proposeFrameComponentConstraints(c, id(201), {});
  require(p.issue == FrameConstraintProposalIssue::kInvalidCandidate && p.items.empty(), "duplicate identity rejected");
  c.nodes.back() = bText;
  std::get<FrameContentV1>(c.nodes[4].source.content).children[0].width = DesignDimension{DesignSizing::kHug, 0};
  p = proposeFrameComponentConstraints(c, id(201), {});
  require(p.issue == FrameConstraintProposalIssue::kInvalidFrame && p.items.empty(), "contradictory dimension rejected");
  c.issue = ComponentExpansionIssue::kInvalidGraph; p = proposeFrameComponentConstraints(c, id(101), {});
  require(p.issue == FrameConstraintProposalIssue::kInvalidCandidate && p.items.empty(), "invalid candidate rejected");
}
