// Distinguish Runtime admission, pure values and audited reads of injected state.
#ifdef NDEBUG
#error W19 theme regression requires active assertions
#endif
#include "design_value_validation.hpp"
#include "object_store_mutator.hpp"
#include "../src/document_variable_instance_colors_owner.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "../src/document_variable_object_values.hpp"
#include "../src/document_variable_frame_values.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <optional>
#include <span>
#include <utility>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static void inject(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& state,
                     std::span<const semantic::ObjectRecord> objects = {}) {
    owner.invalidateResourceReadViews();
    for (const auto& object : objects)
      assert(semantic::internal::ObjectStoreMutator::insertFresh(owner.semanticObjects_, object));
    std::optional<semantic::DesignStateV1> copy{state};
    semantic::internal::ObjectStoreMutator::swapDesignState(owner.semanticObjects_, copy);
  }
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
namespace {
using Runtime = interaction::CanvasEditingRuntime;
using fixture::id;

struct ThemeValues {
  double top, left, gap;
  ColorValue shape, instance;
  TextStyle style;
  bool operator==(const ThemeValues&) const = default;
};

const ThemeTargets targets{id(1), id(4), id(3), id(52), id(53), {{id(50), id(51)}}};

std::optional<ThemeValues> readTheme(const Runtime& owner, const SemanticReadView& view) {
  const auto result = readThemeProjection(owner, view, owner.documentId(), owner.semanticGeneration(), targets);
  if (!result) return {};
  assert(result->document == view.documentId() && result->generation == view.generation());
  assert(result->resource_epoch == view.resourceEpoch() && result->manifest_revision == view.manifestRevision());
  assert(result->active_mode == view.designState()->active_mode_id);
  assert(result->instance.source == Source::mode);
  const auto& runs = result->text.document.paragraphs.at(0).runs;
  assert(runs.size() == 2 && runs.front().text == "same" && runs.back().style.font_size == 16);
  return ThemeValues{result->spacing.top, result->spacing.left, result->spacing.gap,
      std::get<SolidFill>(result->fill).color, std::get<SolidFill>(result->instance.fill).color, runs.front().style};
}

void checkAuditedTheme(fixture::Fixture f, ThemeValues light, ThemeValues dark) {
  using Role = internal::IdentityRole;
  auto& state = f.state;
  auto source = f.records.at(3);
  source.id = id(51);
  source.placement = {{}, OrderKey({1})};
  state.definitions = {{id(50), 1, source.id, {source}}};
  state.bindings.push_back({id(54), fixture::target(51, DesignTargetKind::kFillColor), id(41)});
  const SourcePath path{{id(50), source.id}};
  ComponentInstanceContentV1 content;
  content.definition_id = id(50);
  content.mappings = {{path, id(53)}};
  ObjectRecord instance;
  instance.id = id(52);
  instance.kind = ObjectKind::kComponentInstance;
  instance.kind_version = 1;
  instance.placement.order_key = OrderKey({6});
  instance.content = content;
  f.records.push_back(instance);

  const auto add = [&](unsigned key, Role role) {
    state.document_identities.push_back(fixture::identity({internal::IdentityScope::kDocument, id(key), {}, {}}, role));
  };
  add(41, Role::kVariable);
  add(42, Role::kVariable);
  add(43, Role::kRange);
  add(44, Role::kBinding);
  add(45, Role::kBinding);
  add(46, Role::kEndpoint);
  add(47, Role::kEndpoint);
  add(50, Role::kDefinition);
  add(51, Role::kSourceObject);
  add(52, Role::kInstance);
  add(53, Role::kMaterialized);
  auto& mapped = state.document_identities.back();
  mapped.current_owner = mapped.origin.initial_owner = instance.id;
  mapped.current_path = mapped.origin.initial_path = path;
  add(54, Role::kBinding);
  assert(internal::validDesignStateSyntax(state));

  Runtime owner, foreign;
  assert(owner.bindSurface(256, 256) && foreign.bindSurface(256, 256));
  Access::inject(owner, state, f.records);
  const auto first = owner.captureSemanticReadView();
  assert(first && readTheme(owner, *first) == light && !readTheme(foreign, *first));
  auto invalid = targets;
  invalid.materialized = id(55);
  assert(!readThemeProjection(owner, *first, owner.documentId(), owner.semanticGeneration(), invalid));
  assert(!readThemeProjection(owner, *first, DocumentId{id(55)}, owner.semanticGeneration(), targets));
  assert(!readThemeProjection(owner, *first, owner.documentId(),
      SemanticGeneration{owner.semanticGeneration().value() + 1}, targets));
  auto missingText = targets;
  missingText.text = targets.shape;
  assert(!readThemeProjection(owner, *first, owner.documentId(), owner.semanticGeneration(), missingText));
  const auto epoch = first->resourceEpoch();
  assert(epoch);
  const auto original = first->allObjects();
  const auto ordinal = owner.canonicalCommitOrdinal();
  const auto generation = owner.semanticGeneration();
  EditDesignStateOpV1 edit;
  edit.before = state;
  edit.after = state;
  edit.after->active_mode_id = id(22);
  assert(internal::validDesignStateSyntax(*edit.after));
  const Operation request{OperationId{id(91)}, owner.documentId(), 1, 1, edit};
#ifdef CANVAS_SEMANTIC_PROTOBUF
  const auto encoded = SemanticCodec::encodeProtobufOperation(request);
  assert(encoded.ok() && !encoded.bytes.empty());
  const auto decoded = SemanticCodec::decodeProtobufOperation(encoded.bytes);
  assert(decoded.ok() && decoded.operation.id == request.id && decoded.operation.document_id == owner.documentId());
  assert(std::get<EditDesignStateOpV1>(decoded.operation.payload) == edit);
  std::cout << "[codec] mode-only operation round trip" << std::endl;
#endif
  // Injection carries no scene/adoption proof. The local gate closes before
  // preparation, so this cannot demonstrate admission of a valid request.
  assert(!owner.beginExplicitIntent());
  const auto remote = owner.applyExternalOperation(request, ApplySource::kRemoteSync);
  assert(remote.disposition == ApplyDisposition::kRejected && !remote.commit_record);
  assert(readTheme(owner, *first) == light && *first->designState() == state);
  assert(owner.canonicalCommitOrdinal() == ordinal && owner.semanticGeneration() == generation);

  Access::inject(owner, *edit.after);
  assert(!first->isCurrent() && !readTheme(owner, *first));
  const auto second = owner.captureSemanticReadView();
  assert(second && readTheme(owner, *second) == dark && second->allObjects() == original);
  assert(second->resourceEpoch() && second->resourceEpoch() != epoch && owner.semanticGeneration() == generation);
#ifdef CANVAS_SEMANTIC_PROTOBUF
  SemanticSnapshot snapshot;
  snapshot.document_id = owner.documentId();
  snapshot.schema_version = 3;
  snapshot.objects = original;
  snapshot.design_state = *second->designState();
  const auto result = SnapshotCodec::encode(snapshot, SnapshotCapability::kCurrent);
  assert(result.error == SemanticError::kUnsupportedVersion && result.bytes.empty());
#endif
  auto missing = *edit.after;
  missing.document_identities.pop_back(); // Omit just the instance source binding.
  Access::inject(owner, missing);
  const auto incomplete = owner.captureSemanticReadView();
  assert(incomplete && !readTheme(owner, *incomplete));
  std::cout << "[injected Runtime] one audited read per mode covers spacing, shape, text and instance" << std::endl;
}

#ifdef CANVAS_SEMANTIC_PROTOBUF
void checkRestoreBoundary(const SemanticReadView& view, DesignStateV1 theme) {
  using Role = internal::IdentityRole;
  Runtime reopened;
  SemanticSnapshot snapshot;
  snapshot.schema_version = 3;
  snapshot.document_id = reopened.documentId();
  assert(view.documentId() == snapshot.document_id);
  snapshot.objects = view.allObjects();
  snapshot.manifest_present = true;
  snapshot.manifest = *view.manifest();
  snapshot.document_revision = 1;
  snapshot.digest_algorithm = 1;
  snapshot.recovery_frontier = {8, 1, 16, 1, 24, 1}; // V1, kind 1, sequence 1.
  assert(SnapshotCodec::populateRequirements(snapshot));
  assert(SnapshotCodec::bindDigests(snapshot, SnapshotCapability::kCurrent));
  const auto wire = SnapshotCodec::encode(snapshot, SnapshotCapability::kCurrent);
  assert(wire.ok());
  const auto control = SnapshotCodec::decode(wire.bytes, SnapshotCapability::kCurrent);
  assert(control.ok());
  const SnapshotBootstrapper::CheckpointBinding checkpoint{snapshot.document_id, snapshot.document_revision,
      snapshot.recovery_frontier, snapshot.checkpoint_digest};

  // The control checkpoint covers only the ordinary objects. Even structurally
  // complete theme data cannot be silently dropped or restored under it.
  for (const auto& [key, role] : {std::pair{1U, Role::kObject}, {3U, Role::kObject},
                                  {10U, Role::kVariable}, {11U, Role::kMode}, {12U, Role::kMode}})
    theme.document_identities.push_back(fixture::identity({internal::IdentityScope::kDocument, id(key), {}, {}}, role));
  assert(internal::validDesignStateSyntax(theme));
  snapshot.design_state = theme;
  assert(!SnapshotCodec::bindDigests(snapshot, SnapshotCapability::kCurrent));
  ResourceManifest manifest;
  const auto before = manifest;
  const auto generation = reopened.semanticGeneration();
  assert(reopened.restoreSnapshotBeforeSurface(snapshot, checkpoint, manifest) == interaction::SnapshotRestoreOutcome::kInvalid);
  assert(reopened.semanticObjectCount() == 0 && reopened.semanticGeneration() == generation && manifest == before);
  assert(reopened.restoreSnapshotBeforeSurface(*control.snapshot, checkpoint, manifest) ==
         interaction::SnapshotRestoreOutcome::kRestored);
  assert(reopened.snapshotObjects() == snapshot.objects && manifest == snapshot.manifest);
  std::cout << "[snapshot] theme rejected without mutation, ordinary v3 control restored" << std::endl;
}
#endif
} // namespace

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
  const auto scene = owner.sceneRevision();
  const auto unchanged = [&] {
    assert(initial->isCurrent() && owner.ownsSemanticReadView(*initial));
    const auto after = owner.captureSemanticReadView(); assert(after && after->isCurrent() && after->manifest());
    assert(after->designStateStatus() == DesignStateReadStatus::kAbsent && after->allObjects() == objects && *after->manifest() == manifest);
    assert(owner.semanticGeneration() == generation && owner.canonicalCommitOrdinal() == ordinal &&
        after->resourceEpoch() == epoch && after->manifestRevision() == revision);
    assert(Access::historySize(owner) == historySize && Access::canUndo(owner) == undo && Access::canRedo(owner) == redo);
    assert(historyPort.acceptedOperations()->find(insert.id) && historyPort.acceptedOperations()->find(insertChild.id) &&
        !historyPort.acceptedOperations()->find(request.id) && owner.documentBackground() == background);
    assert(owner.sceneRevision() == scene);
  };
  assert(owner.beginExplicitIntent());
  assert(!owner.prepareExplicitIntent(requestBatch));
  assert(!owner.commitExplicitIntent());
  unchanged();
  const auto remote = owner.applyExternalOperation(request, ApplySource::kRemoteSync);
  assert(remote.disposition == ApplyDisposition::kRejected && !remote.commit_record);
  unchanged();
  std::cout << "[real Runtime] unproven first theme request rejected locally and remotely; owner state preserved\n";

#ifdef CANVAS_SEMANTIC_PROTOBUF
  checkRestoreBoundary(*initial, proposed);
#endif

  // All three consumers see the same constructed active mode. This does not
  // emulate an Operation or claim that the three reads share an owner scope.
  const auto fonts = internal::managedFonts();
  assert(!fonts.empty());
  auto f = fixture::fixture(fonts.front().entry.resource_id);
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
  auto audited = f;
  f.state.document_identities.clear();
  f.state.scoped_identities.clear(); // Pure input with no claimed lineage.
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
  checkAuditedTheme(std::move(audited), {12, 0, 12, blue, blue, light}, {24, 0, 12, green, green, dark});
}
