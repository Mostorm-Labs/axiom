// The rejection below uses the real Runtime and a real ordinary object. The
// cross-domain value section is a pure, deliberately constructed design state;
// it is neither an admitted theme operation nor a same-owner combined read.
#include "../src/document_variable_object_values.hpp"
#include "../src/document_variable_frame_values.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include <array>
#include <cassert>
#include <iostream>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static std::size_t historySize(const interaction::CanvasEditingRuntime& owner) { return owner.history_.size(); }
  static bool canUndo(const interaction::CanvasEditingRuntime& owner) { return owner.history_.canUndo(); }
  static bool canRedo(const interaction::CanvasEditingRuntime& owner) { return owner.history_.canRedo(); }
};
}
using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace fixture = canvas::interaction::document_variables::test;
using Access = canvas::ink_playground::InkPlaygroundHistoryTestAccess;
int main() {
  interaction::CanvasEditingRuntime owner;
  assert(owner.bindSurface(256, 256));
  ObjectRecord group; group.id = fixture::id(1); group.kind = ObjectKind::kGroup; group.kind_version = 1;
  group.placement.order_key = OrderKey({1}); group.content = GroupContent{};
  const Operation insert{OperationId{fixture::id(2)}, owner.documentId(), 1, 1, InsertObjectsOp{{group}}};
  assert(owner.applyExternalOperation(insert, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied);
  auto child = group; child.id = fixture::id(3); child.placement.parent_id = group.id;
  const Operation insertChild{OperationId{fixture::id(4)}, owner.documentId(), 1, 1, InsertObjectsOp{{child}}};
  assert(owner.applyExternalOperation(insertChild, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied);
  auto background = owner.documentBackground(); background.color = {0.9F, 0.8F, 0.7F, 1};
  assert(owner.setDocumentBackground(background));
  const auto initial = owner.captureSemanticReadView(); assert(initial && initial->isCurrent() && initial->manifest());
  assert(initial->designStateStatus() == DesignStateReadStatus::kAbsent);
  const auto objects = initial->allObjects(); const auto manifest = *initial->manifest();
  const auto generation = owner.semanticGeneration(); const auto ordinal = owner.canonicalCommitOrdinal();
  const auto epoch = initial->resourceEpoch(), revision = initial->manifestRevision();
  const auto historySize = Access::historySize(owner); const auto undo = Access::canUndo(owner), redo = Access::canRedo(owner);
  assert(historySize > 0 && undo);
  auto& historyPort = static_cast<interaction::HistorySubmitPort&>(owner);
  assert(historyPort.acceptedOperations() && historyPort.acceptedOperations()->find(insert.id));
  DesignStateV1 proposed; proposed.variables.push_back({fixture::id(10), VariableType::kSpacing, 8.0});
  proposed.modes = {{fixture::id(11), {{fixture::id(10), 12.0}}}, {fixture::id(12), {{fixture::id(10), 24.0}}}};
  proposed.active_mode_id = fixture::id(12);
  // No fabricated identity ledger: this request intentionally lacks adoption
  // evidence. It proves rejection/invariance, not that a valid edit is admitted.
  EditDesignStateOpV1 edit; edit.after = proposed;
  const Operation request{OperationId{fixture::id(13)}, owner.documentId(), 1, 1, edit};
  const std::array requestBatch{request};
  assert(owner.beginExplicitIntent()); assert(!owner.prepareExplicitIntent(requestBatch)); assert(!owner.commitExplicitIntent());
  const auto remote = owner.applyExternalOperation(request, ApplySource::kRemoteSync);
  assert(remote.disposition == ApplyDisposition::kRejected && !remote.commit_record);
  assert(initial->isCurrent() && owner.ownsSemanticReadView(*initial));
  const auto after = owner.captureSemanticReadView(); assert(after && after->isCurrent() && after->manifest());
  assert(after->designStateStatus() == DesignStateReadStatus::kAbsent && after->allObjects() == objects && *after->manifest() == manifest);
  assert(owner.semanticGeneration() == generation && owner.canonicalCommitOrdinal() == ordinal &&
      after->resourceEpoch() == epoch && after->manifestRevision() == revision);
  assert(Access::historySize(owner) == historySize && Access::canUndo(owner) == undo && Access::canRedo(owner) == redo);
  assert(historyPort.acceptedOperations()->find(insert.id) && historyPort.acceptedOperations()->find(insertChild.id) &&
      !historyPort.acceptedOperations()->find(request.id) && owner.documentBackground() == background);
  std::cout << "[real Runtime] unproven first theme request rejected locally and remotely; owner state preserved\n";

  // All three consumers see the same constructed active mode. This does not
  // emulate an Operation or claim that the three reads share an owner scope.
  auto f = fixture::fixture(ResourceId{fixture::id(40)});
  f.state.document_identities.clear(); f.state.scoped_identities.clear(); // Pure input; no claimed lineage.
  auto& frame = f.records[0]; auto& rich = f.records[2]; auto& shape = f.records[3];
  const ColorValue red{1,0,0,1}, blue{0,0,1,1}, green{0,1,0,1};
  shape.properties.entries = {{0x100U, FillStyleValue{SolidFill{red}}}};
  auto style = std::get<RichTextContent>(rich.content).document.paragraphs[0].runs[0].style;
  auto light = style; light.font_size = 20; auto dark = style; dark.font_size = 30;
  DesignTarget color; color.object_id = shape.id; color.kind = DesignTargetKind::kFillColor;
  DesignTarget textTarget; textTarget.object_id = rich.id; textTarget.kind = DesignTargetKind::kTextStyle;
  textTarget.text_range_id = fixture::id(43); textTarget.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
  f.state.variables.push_back({fixture::id(41), VariableType::kColor, red});
  f.state.variables.push_back({fixture::id(42), VariableType::kTextStyle, style});
  f.state.modes[0].values.push_back({fixture::id(41), blue}); f.state.modes[0].values.push_back({fixture::id(42), light});
  f.state.modes[1].values.push_back({fixture::id(41), green}); f.state.modes[1].values.push_back({fixture::id(42), dark});
  f.state.bindings.push_back({fixture::id(44), color, fixture::id(41)});
  f.state.bindings.push_back({fixture::id(45), textTarget, fixture::id(42)});
  f.state.ranges.push_back({fixture::id(43), {fixture::id(46), fixture::id(6), 0, EndpointAffinity::kBefore},
      {fixture::id(47), fixture::id(6), 4, EndpointAffinity::kAfter}});
  f.state.local_overrides.push_back({fixture::id(48), color, blue});
  f.state.local_overrides.push_back({fixture::id(49), textTarget, light});
  const auto oldFrame = frame, oldRich = rich, oldShape = shape;
  const auto initialSpacing = calculateFrameValues(f.state, frame);
  const auto initialColor = calculateObjectColors(f.state, shape);
  TextStyleProjectionBudget lightBudget; const auto initialText = resolveTextStyleProjection(f.state, rich, lightBudget);
  assert(initialSpacing.values && initialSpacing.values->gap == 12 && initialSpacing.values->left == 0 && initialSpacing.values->top == 12);
  assert(initialColor.object && std::get<SolidFill>(std::get<FillStyleValue>(initialColor.object->properties.entries[0].value)).color == blue);
  assert(initialText.content && initialText.content->document.paragraphs[0].runs[0].style == light);
  f.state.active_mode_id = fixture::id(22);
  const auto spacing = calculateFrameValues(f.state, frame);
  const auto painted = calculateObjectColors(f.state, shape);
  TextStyleProjectionBudget budget; const auto projected = resolveTextStyleProjection(f.state, rich, budget);
  assert(spacing.values && spacing.values->gap == 12 && spacing.values->left == 0 && spacing.values->top == 24);
  assert(painted.object && std::get<SolidFill>(std::get<FillStyleValue>(painted.object->properties.entries[0].value)).color == blue);
  assert(projected.content && projected.content->document.paragraphs[0].runs[0].style == light);
  f.state.local_overrides.clear();
  const auto restoredSpacing = calculateFrameValues(f.state, frame);
  const auto restoredColor = calculateObjectColors(f.state, shape);
  TextStyleProjectionBudget clearedBudget; const auto restoredText = resolveTextStyleProjection(f.state, rich, clearedBudget);
  assert(restoredSpacing.values && restoredSpacing.values->gap == 24 && restoredSpacing.values->left == 24);
  assert(restoredColor.object && std::get<SolidFill>(std::get<FillStyleValue>(restoredColor.object->properties.entries[0].value)).color == green);
  assert(restoredText.content && restoredText.content->document.paragraphs[0].runs[0].style == dark);
  assert(frame == oldFrame && rich == oldRich && shape == oldShape);
  std::cout << "[pure constructed state] mode, equal/zero overrides and clear across spacing, color and text\n";
}
