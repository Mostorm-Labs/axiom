#include "canvas/interaction/internal/frame_layout.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/design_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* text) { if (!ok) { std::cerr << text << '\n'; std::exit(1); } }
ObjectId id(unsigned value) { return ObjectId::fromUint64(value); }
DesignDimension fixed(double value) { return {DesignSizing::kFixed, value}; }
DesignDimension hug() { return {DesignSizing::kHug, {}}; }
DesignDimension fill() { return {DesignSizing::kFill, {}}; }
ObjectRecord frame(unsigned value, std::optional<ObjectId> parent, unsigned order, double width, bool vertical) {
  ObjectRecord r; r.id = id(value); r.kind = ObjectKind::kFrame; r.kind_version = 1;
  r.placement = {parent, OrderKey({static_cast<std::uint8_t>(order)})};
  FrameContentV1 f; f.axis = vertical ? DesignAxis::kVertical : DesignAxis::kHorizontal;
  f.width = fixed(width); f.height = vertical ? fixed(70) : hug();
  f.main_align = DesignAlign::kStart; f.cross_align = DesignAlign::kEnd;
  r.content = f; return r;
}
ObjectRecord shape(unsigned value, ObjectId parent, unsigned order, double width) {
  ObjectRecord r; r.id = id(value); r.kind = ObjectKind::kShape; r.kind_version = 1;
  r.placement = {parent, OrderKey({static_cast<std::uint8_t>(order)})}; r.content = ShapeContent{1, width, 10}; return r;
}
LayoutDimension mapped(const DesignDimension& d) {
  if (d.sizing == DesignSizing::kFixed) { require(d.fixed_value.has_value(), "fixed value absent"); return {LayoutSizing::kFixed, *d.fixed_value}; }
  require(!d.fixed_value, "non-fixed value present");
  return {d.sizing == DesignSizing::kFill ? LayoutSizing::kFill : LayoutSizing::kHug, 0};
}
const FrameChildConstraint& constraint(const FrameContentV1& f, ObjectId child) {
  auto it = std::find_if(f.children.begin(), f.children.end(), [&](const auto& c) { return c.object_id == child; });
  require(it != f.children.end(), "child constraint missing"); return *it;
}
LayoutResult layout(const ObjectRecord& root, const ObjectRecord& nested, const ObjectRecord& leaf, const ObjectRecord& sibling) {
  const auto& f = std::get<FrameContentV1>(root.content); const auto& inner = std::get<FrameContentV1>(nested.content);
  LayoutNode r; r.container = true; r.axis = LayoutAxis::kVertical; r.width = mapped(f.width); r.height = mapped(f.height);
  r.padding = {f.padding_left, f.padding_top, f.padding_right, f.padding_bottom}; r.gap = f.gap; r.crossAlign = LayoutAlign::kEnd;
  LayoutNode n; n.container = true; n.width = mapped(inner.width); n.height = mapped(inner.height);
  const auto& nConstraint = constraint(f, nested.id); if (nConstraint.width) n.parentWidth = mapped(*nConstraint.width);
  LayoutNode l; l.width = {LayoutSizing::kFixed, std::get<ShapeContent>(leaf.content).width}; l.height = {LayoutSizing::kFixed, 10};
  const auto& lConstraint = constraint(inner, leaf.id); if (lConstraint.width) l.parentWidth = mapped(*lConstraint.width); n.children.push_back(l);
  LayoutNode s; s.width = {LayoutSizing::kFixed, std::get<ShapeContent>(sibling.content).width}; s.height = {LayoutSizing::kFixed, 10};
  const auto& sConstraint = constraint(f, sibling.id); if (sConstraint.width) s.parentWidth = mapped(*sConstraint.width); if (sConstraint.height) s.parentHeight = mapped(*sConstraint.height);
  require(sibling.placement.order_key < nested.placement.order_key, "placement ordering changed"); r.children = {s, n};
  return solveFrameLayout(r, [](std::size_t, std::optional<double>) -> std::optional<LayoutSize> { return LayoutSize{12, 10}; });
}
}
int main() {
  auto before = frame(10, {}, 3, 100, true); auto after = before;
  auto& oldFrame = std::get<FrameContentV1>(before.content); auto& newFrame = std::get<FrameContentV1>(after.content);
  oldFrame.padding_left = 2; oldFrame.padding_top = 3; oldFrame.padding_right = 4; oldFrame.padding_bottom = 5; oldFrame.gap = 6;
  oldFrame.children = {{id(40), fixed(-0.0), {}}, {id(20), fill(), {}}};
  newFrame = oldFrame; newFrame.padding_top = 4; newFrame.gap = 8; newFrame.children[0].height = hug();
  auto nested = frame(20, id(10), 2, 20, false);
  std::get<FrameContentV1>(nested.content).children = {{id(30), hug(), {}}};
  auto leaf = shape(30, id(20), 1, 12); auto sibling = shape(40, id(10), 1, 15);
  nested.transform.tx = 7; nested.transform.ty = 9;
  EditDesignStateOpV1 edit; edit.objects = {{sibling.id, {}, sibling}, {nested.id, {}, nested}, {before.id, before, after}, {leaf.id, {}, leaf}};
  const Operation op{OperationId{id(100)}, DocumentId{id(101)}, 1, 1, edit};
  const auto encoded = SemanticCodec::encodeProtobufOperation(op); require(encoded.ok() && !encoded.bytes.empty(), "encode");
  const auto measure = SemanticCodec::measureProtobufOperation(op); require(measure.ok() && measure.bytes == encoded.bytes.size(), "measure");
  const auto decoded = SemanticCodec::decodeProtobufOperation(encoded.bytes); require(decoded.ok(), "decode");
  require(decoded.operation.id == op.id && decoded.operation.document_id == op.document_id, "envelope identities");
  const auto& change = std::get<EditDesignStateOpV1>(decoded.operation.payload);
  require(change.objects.size() == 4 && change.objects[0].object_id == id(10) && change.objects[1].object_id == id(20) &&
          change.objects[2].object_id == id(30) && change.objects[3].object_id == id(40), "transitions sorted by identity");
  require(change.objects[0].before && change.objects[0].after && change.objects[1].after && change.objects[2].after && change.objects[3].after, "before/after presence");
  const auto& oldRoot = *change.objects[0].before; const auto& newRoot = *change.objects[0].after;
  const auto& old = std::get<FrameContentV1>(oldRoot.content); const auto& newer = std::get<FrameContentV1>(newRoot.content);
  require(old.children.size() == 2 && old.children[0].object_id == id(20) && old.children[1].object_id == id(40), "constraints sorted by identity");
  require(old.children[1].width && old.children[1].width->fixed_value && *old.children[1].width->fixed_value == 0 &&
          !std::signbit(*old.children[1].width->fixed_value) && !old.children[1].height, "zero normalized without losing presence");
  require(newer.children[1].height && newer.children[1].height->sizing == DesignSizing::kHug && !newer.children[1].height->fixed_value, "explicit hug survives");
  require(old.padding_left == 2 && old.padding_top == 3 && old.padding_right == 4 && old.padding_bottom == 5 && old.gap == 6 &&
          newer.padding_top == 4 && newer.gap == 8, "padding and gap roundtrip");
  const auto& nestedOut = *change.objects[1].after; const auto& leafOut = *change.objects[2].after; const auto& siblingOut = *change.objects[3].after;
  require(nestedOut.placement.parent_id == id(10) && leafOut.placement.parent_id == id(20) && siblingOut.placement.parent_id == id(10) &&
          nestedOut.transform.tx == 7 && nestedOut.transform.ty == 9 && siblingOut.placement.order_key < nestedOut.placement.order_key, "stable parent-local placement");
  const auto first = layout(oldRoot, nestedOut, leafOut, siblingOut), second = layout(newRoot, nestedOut, leafOut, siblingOut);
  require(first.root && second.root && first.root->children[0].x == 96 && first.root->children[0].y == 3 &&
          first.root->children[1].y == 19 && second.root->children[1].y == 22, "decoded constraints drive expected layout");
  require(SemanticCodec::encodeProtobufOperation(decoded.operation).bytes == encoded.bytes, "canonical bytes stable");

  auto limitFrame = frame(1, {}, 1, 1, true); auto& limit = std::get<FrameContentV1>(limitFrame.content);
  for (unsigned i = 1; i <= 4096; ++i) limit.children.push_back({id(i + 1), fixed(0), {}});
  EditDesignStateOpV1 many; many.objects = {{limitFrame.id, {}, limitFrame}};
  Operation limitOp{OperationId{id(102)}, DocumentId{id(101)}, 1, 1, many};
  auto limitWire = SemanticCodec::encodeProtobufOperation(limitOp); require(limitWire.ok(), "4096 constraints encode");
  auto limitDecoded = SemanticCodec::decodeProtobufOperation(limitWire.bytes); require(limitDecoded.ok(), "4096 constraints decode");
  const auto& limitOut = std::get<EditDesignStateOpV1>(limitDecoded.operation.payload);
  require(std::get<FrameContentV1>(limitOut.objects[0].after->content).children.size() == 4096, "budget boundary preserved");
  auto& mutableLimit = std::get<FrameContentV1>(std::get<EditDesignStateOpV1>(limitOp.payload).objects[0].after->content);
  mutableLimit.children.push_back({id(4098), fixed(0), {}});
  require(!SemanticCodec::encodeProtobufOperation(limitOp).ok(), "4097 constraints rejected");
  // A structurally decoded operation is not admitted, applied or graph-valid.
}
