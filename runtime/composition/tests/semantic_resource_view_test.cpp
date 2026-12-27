#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/text/text_layout.hpp"
#include "../../semantic/src/object_store_mutator.hpp"
#include "../../semantic/src/snapshot_encoding_test_hook.hpp"

#include <cassert>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace canvas::ink_playground {
// Fixture injection only: this does not model an admitted design operation.
class InkPlaygroundHistoryTestAccess final {
 public:
  static void setDesign(interaction::CanvasEditingRuntime& runtime, std::optional<semantic::DesignStateV1> value) {
    semantic::internal::ObjectStoreMutator::swapDesignState(runtime.semanticObjects_, value);
  }
  static bool insert(interaction::CanvasEditingRuntime& runtime, semantic::ObjectRecord value) {
    return semantic::internal::ObjectStoreMutator::insertFresh(runtime.semanticObjects_, std::move(value));
  }
};
}

namespace {
// Only the graph and its identity ledger are injected; font bytes, resource
// binding, generation and layout are owned by the actual Composition.
[[maybe_unused]] void injectFrame(canvas::interaction::CanvasEditingRuntime& runtime, canvas::semantic::ResourceId font,
                                  bool themed = false) {
  using namespace canvas;
  using namespace canvas::semantic;
  using canvas::ink_playground::InkPlaygroundHistoryTestAccess;
  const auto id = [](unsigned n) { return foundation::ObjectId::fromUint64(n); };
  ObjectRecord frame;
  frame.id = id(101); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
  frame.placement.order_key = OrderKey({1});
  FrameContentV1 frameContent; frameContent.axis = DesignAxis::kHorizontal;
  frameContent.width = {DesignSizing::kFixed, 120}; frameContent.height = {DesignSizing::kHug, {}};
  frameContent.main_align = DesignAlign::kStart; frameContent.cross_align = DesignAlign::kStart;
  frame.content = frameContent;
  TextStyle style; style.font_resource_id = font; style.font_size = 16; style.weight = 400; style.color = {0, 0, 0, 1};
  RichTextContent content; content.layout = RichTextLayout{120};
  content.document.paragraphs = {{id(103), {ParagraphAlignment::kLeft, 1, 0, 0},
      {{"Canvas text wraps across several lines of the frame", style}}}};
  ObjectRecord textObject; textObject.id = id(102); textObject.kind = ObjectKind::kRichText; textObject.kind_version = 2;
  textObject.placement.parent_id = frame.id; textObject.placement.order_key = OrderKey({1}); textObject.content = content;
  assert(InkPlaygroundHistoryTestAccess::insert(runtime, frame));
  assert(InkPlaygroundHistoryTestAccess::insert(runtime, textObject));
  namespace si = canvas::semantic::internal;
  const auto identity = [&](si::IdentityKey key, si::IdentityRole role) {
    si::IdentityRecord result; result.key = key; result.role = role; result.origin.initial_role = role;
    result.origin.creation_operation = OperationId{id(104)}; return result;
  };
  DesignStateV1 state;
  state.document_identities = {identity({si::IdentityScope::kDocument, frame.id, {}, {}}, si::IdentityRole::kObject),
      identity({si::IdentityScope::kDocument, textObject.id, {}, {}}, si::IdentityRole::kObject)};
  if (themed) {
    auto themedStyle = style; themedStyle.font_size = 32;
    DesignTarget target; target.object_id = textObject.id; target.kind = DesignTargetKind::kTextStyle;
    target.text_range_id = id(107); target.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
    state.variables.push_back({id(105), VariableType::kTextStyle, themedStyle});
    state.bindings.push_back({id(106), target, id(105)});
    state.ranges.push_back({id(107), {id(108), id(103), 0, EndpointAffinity::kBefore},
        {id(109), id(103), 6, EndpointAffinity::kAfter}});
    state.document_identities.push_back(identity({si::IdentityScope::kDocument, id(105), {}, {}}, si::IdentityRole::kVariable));
    state.document_identities.push_back(identity({si::IdentityScope::kDocument, id(106), {}, {}}, si::IdentityRole::kBinding));
    state.document_identities.push_back(identity({si::IdentityScope::kDocument, id(107), {}, {}}, si::IdentityRole::kRange));
    state.document_identities.push_back(identity({si::IdentityScope::kDocument, id(108), {}, {}}, si::IdentityRole::kEndpoint));
    state.document_identities.push_back(identity({si::IdentityScope::kDocument, id(109), {}, {}}, si::IdentityRole::kEndpoint));
  }
  state.scoped_identities = {identity({si::IdentityScope::kParagraph, id(103), textObject.id,
      TextContainer{TextContainerKind::kTextObject, {}, {}}}, si::IdentityRole::kParagraph)};
  InkPlaygroundHistoryTestAccess::setDesign(runtime, state);
}
}

int main() {
  using namespace canvas;
  runtime::RuntimeCompositionCore checkpointOwner;
  assert(checkpointOwner.open() && checkpointOwner.bindSurface(256, 256));
#if defined(AXIOM_SNAPSHOT_CAPTURE_TEST_HOOKS)
  semantic::ResourceManifest checkpointManifest;
  semantic::ResourceManifestEntry checkpointEntry;
  checkpointEntry.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(60)};
  checkpointEntry.resource_revision = 1;
  checkpointEntry.content_hash = "sha256:4bf5122f344554c53bde2ebb8cd2b7e3d1600ad631c385a5d7cce23c7785459a";
  checkpointEntry.byte_length = 1; checkpointEntry.decode_version = 1;
  checkpointEntry.metadata = {0x08, 0x01, 0x10, 0x01, 0x18, 0x01, 0x20, 0x01};
  checkpointManifest.entries.push_back(checkpointEntry); checkpointManifest.manifest_revision = 1;
  assert(checkpointOwner.bindManifest(checkpointManifest, 14));
  const auto checkpointToken = checkpointOwner.currentResourceToken(checkpointEntry.resource_id.value);
  assert(checkpointToken);
#endif
  auto& checkpointRuntime = checkpointOwner.qualificationRuntime();
  runtime::DocumentSnapshotRequest checkpointRequest;
  checkpointRequest.expectedSemanticGeneration = checkpointRuntime.semanticGeneration().value();
  checkpointRequest.documentRevision = 5;
  checkpointRequest.recoveryFrontier = {0x08, 1, 0x10, 1, 0x18, 5};
  const auto checkpointBefore = checkpointOwner.captureDocumentSnapshot(checkpointRequest);
  assert(checkpointBefore.status == runtime::DocumentSnapshotStatus::kCaptured && !checkpointBefore.bytes.empty());
  ink_playground::InkPlaygroundHistoryTestAccess::setDesign(checkpointRuntime, semantic::DesignStateV1{});
  const auto presentView = checkpointRuntime.captureSemanticReadView();
  assert(presentView && presentView->designStateStatus() == semantic::DesignStateReadStatus::kPresent);
  const auto blocked = checkpointOwner.captureDocumentSnapshot(checkpointRequest);
  assert((blocked.status == runtime::DocumentSnapshotStatus::kNotReady ||
          blocked.status == runtime::DocumentSnapshotStatus::kBusy) && blocked.bytes.empty());
  assert(checkpointRuntime.semanticGeneration().value() == checkpointRequest.expectedSemanticGeneration &&
         presentView->designStateStatus() == semantic::DesignStateReadStatus::kPresent);
  ink_playground::InkPlaygroundHistoryTestAccess::setDesign(checkpointRuntime, std::nullopt);
  const auto checkpointAfter = checkpointOwner.captureDocumentSnapshot(checkpointRequest);
  assert(checkpointAfter.status == runtime::DocumentSnapshotStatus::kCaptured && checkpointAfter.bytes == checkpointBefore.bytes);
#if defined(AXIOM_SNAPSHOT_CAPTURE_TEST_HOOKS)
  bool publishedDuringCapture = false;
  semantic::internal::setSnapshotEncodingTestHook([&] {
    publishedDuringCapture = checkpointOwner.publishResource(*checkpointToken, {0x01});
  });
  const auto staleCapture = checkpointOwner.captureDocumentSnapshot(checkpointRequest);
  semantic::internal::setSnapshotEncodingTestHook({});
  assert(publishedDuringCapture && staleCapture.status == runtime::DocumentSnapshotStatus::kStale && staleCapture.bytes.empty());
  assert(checkpointRuntime.semanticGeneration().value() == checkpointRequest.expectedSemanticGeneration);
  assert(checkpointOwner.ownerPump());
  const auto afterPublication = checkpointOwner.captureDocumentSnapshot(checkpointRequest);
  assert(afterPublication.status == runtime::DocumentSnapshotStatus::kCaptured && afterPublication.bytes == checkpointBefore.bytes);
#endif
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(256, 256));
  semantic::ResourceManifest manifest;
  semantic::ResourceManifestEntry entry;
  entry.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(7)};
  entry.resource_revision = 1;
  entry.content_hash = "sha256:4bf5122f344554c53bde2ebb8cd2b7e3d1600ad631c385a5d7cce23c7785459a";
  entry.byte_length = 1;
  entry.decode_version = 1;
  entry.metadata = {0x08, 0x01, 0x10, 0x01, 0x18, 0x01, 0x20, 0x01};
  manifest.entries.push_back(entry);
  manifest.manifest_revision = 1;
  assert(owner.bindManifest(manifest, 12));
  auto& runtime = owner.qualificationRuntime();
  const auto view = runtime.captureSemanticReadView();
  assert(view && runtime.ownsSemanticReadView(*view));
  const auto token = owner.currentResourceToken(entry.resource_id.value);
  assert(token);
  assert(!owner.publishResource(*token, {0x02}));
  assert(view->isCurrent());
  const auto scoped = owner.withSemanticTextResources(*view, [&](auto& service, const auto& provider) {
    semantic::TextStyle style;
    style.font_resource_id = entry.resource_id;
    style.font_size = 16;
    style.weight = 400;
    semantic::RichTextContent text;
    text.document.paragraphs = {{foundation::ObjectId::fromUint64(8),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"hello", style}}}};
    const auto layout = service.resolve(foundation::ObjectId::fromUint64(9), text);
    return !provider.resolve(entry.resource_id.value).bytes && layout && !layout->diagnostics.empty();
  });
  assert(scoped && *scoped);
  runtime::RuntimeCompositionCore other;
  assert(other.open() && other.bindSurface(256, 256));
  const auto other_view = other.qualificationRuntime().captureSemanticReadView();
  assert(other_view);
  bool called = false;
  const auto foreign = owner.withSemanticTextResources(*other_view, [&](auto&, const auto&) {
    called = true;
    return 1;
  });
  assert(!foreign && !called);
  const auto stale = owner.withSemanticTextResources(*view, [&](auto&, const auto&) {
    assert(owner.publishResource(*token, {0x01}));
    return 1;
  });
  assert(!stale);
  // Invalidation must happen at publication, not only on the later pump.
  assert(!view->isCurrent());
  const auto after = runtime.captureSemanticReadView();
  assert(after && after->isCurrent());
  assert(owner.ownerPump());
  assert(!after->isCurrent());
  // A legacy document with Group remains absent; the new present-only scope
  // neither promotes its design state nor runs its callback.
  semantic::ObjectRecord group;
  group.id = foundation::ObjectId::fromUint64(810);
  group.kind = semantic::ObjectKind::kGroup; group.kind_version = 1;
  group.placement.order_key = semantic::OrderKey({1}); group.content = semantic::GroupContent{};
  const semantic::Operation groupInsert{semantic::OperationId{foundation::ObjectId::fromUint64(811)},
      other.documentId(), 1, 1, semantic::InsertObjectsOp{{group}}};
  assert(other.applyExternalOperation(groupInsert, semantic::ApplySource::kRemoteSync).disposition ==
      semantic::ApplyDisposition::kApplied);
  const auto groupView = other.qualificationRuntime().captureSemanticReadView();
  assert(groupView && groupView->designStateStatus() == semantic::DesignStateReadStatus::kAbsent && groupView->find(group.id));
  bool groupCalled = false;
  assert(!other.withAuditedDesignText(*groupView, [&](const auto&, auto, auto&) { groupCalled = true; return 1; }));
  assert(!groupCalled && groupView->find(group.id)->kind == semantic::ObjectKind::kGroup);
#if defined(CANVAS_RENDER_HAS_SKIA) && defined(G47_LATIN_FONT)
  runtime::RuntimeCompositionCore font_owner;
  assert(font_owner.open() && font_owner.bindSurface(256, 256));
  std::ifstream input(G47_LATIN_FONT, std::ios::binary);
  std::vector<std::uint8_t> font_bytes{std::istreambuf_iterator<char>(input), {}};
  assert(!font_bytes.empty());
  semantic::ResourceManifest font_manifest;
  semantic::ResourceManifestEntry font_entry;
  font_entry.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(40)};
  font_entry.resource_kind = semantic::ResourceKind::kFont;
  font_entry.resource_revision = 1;
  font_entry.content_hash = "sha256:" + std::string(text::kRobotoSha256);
  font_entry.byte_length = font_bytes.size();
  font_entry.decode_version = 1;
  font_entry.layout_version = 1;
  font_entry.metadata = {8, 1, 16, 0, 24, 1};
  font_manifest.entries.push_back(font_entry);
  assert(font_owner.bindManifest(font_manifest, 13));
  runtime::RuntimeCompositionCore waitingOwner;
  assert(waitingOwner.open() && waitingOwner.bindSurface(256, 256));
  assert(waitingOwner.bindManifest(font_manifest, 14));
  injectFrame(waitingOwner.qualificationRuntime(), font_entry.resource_id);
  const auto waitingView = waitingOwner.qualificationRuntime().captureSemanticReadView();
  assert(waitingView);
  bool waitingCalled = false;
  assert(!waitingOwner.withAuditedDesignText(*waitingView, [&](const auto&, auto records, auto& measure) {
    waitingCalled = true;
    assert(records.size() == 2);
    (void)measure.measureThemed(foundation::ObjectId::fromUint64(102), 120.0);
    return 1;
  }));
  assert(waitingCalled); // audit passed; real font bytes were not yet published
  const auto font_token = font_owner.currentResourceToken(font_entry.resource_id.value);
  assert(font_token && font_owner.publishResource(*font_token, font_bytes) && font_owner.ownerPump());
  auto& font_runtime = font_owner.qualificationRuntime();
  const auto font_view = font_runtime.captureSemanticReadView();
  assert(font_view);
  const auto measured = font_owner.withSemanticTextResources(*font_view, [&](auto& service, const auto& provider) {
    semantic::TextStyle style;
    style.font_resource_id = font_entry.resource_id;
    style.font_size = 16;
    style.weight = 400;
    style.color = {0, 0, 0, 1};
    semantic::RichTextContent content;
    content.document.paragraphs = {{foundation::ObjectId::fromUint64(41),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"hello", style}}}};
    const auto layout = service.resolve(foundation::ObjectId::fromUint64(42), content);
    const auto bytes = provider.resolve(font_entry.resource_id.value);
    return layout && layout->diagnostics.empty() && !layout->usesSubstitutedFont &&
        !layout->runs.empty() && !layout->fonts.empty() && bytes.bytes &&
        layout->fonts.front().generation == bytes.generation && layout->fonts.front().bytes == bytes.bytes &&
        layout->fonts.front().sha256 == text::kRobotoSha256;
  });
  assert(measured && *measured);

  injectFrame(font_runtime, font_entry.resource_id);
  const auto graphView = font_runtime.captureSemanticReadView();
  assert(graphView && semantic::internal::readBoundedDesignDocument(*graphView).issue ==
      semantic::internal::DesignDocumentReadIssue::kReady);
  const auto textId = foundation::ObjectId::fromUint64(102);
  const auto whole = font_owner.withAuditedDesignText(*graphView, [&](const auto& state, auto records, auto& measure) {
    assert(state.document_identities.size() == 2 && state.scoped_identities.size() == 1 && records.size() == 2);
    const auto wide = measure.measure(textId, 120.0);
    const auto narrow = measure.measure(textId, 40.0);
    const auto natural = measure.measure(textId, std::nullopt);
    const auto unbound = measure.measureThemed(textId, 120.0);
    assert(wide && narrow && natural && narrow->height > wide->height && natural->width > 0);
    assert(unbound && unbound->width == wide->width && unbound->height == wide->height);
    return narrow->height;
  });
  assert(whole && *whole > 0);
  // The design graph and identity records are test-injected; the owner,
  // provider, font bytes, publication and layout service are real.
  runtime::RuntimeCompositionCore themedOwner;
  assert(themedOwner.open() && themedOwner.bindSurface(256, 256));
  assert(themedOwner.bindManifest(font_manifest, 15));
  const auto themedToken = themedOwner.currentResourceToken(font_entry.resource_id.value);
  assert(themedToken && themedOwner.publishResource(*themedToken, font_bytes) && themedOwner.ownerPump());
  auto& themedRuntime = themedOwner.qualificationRuntime();
  injectFrame(themedRuntime, font_entry.resource_id, true);
  const auto themedView = themedRuntime.captureSemanticReadView();
  assert(themedView && semantic::internal::readBoundedDesignDocument(*themedView).issue ==
      semantic::internal::DesignDocumentReadIssue::kReady);
  const auto themedSize = themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    const auto original = measure.measure(textId, 120.0);
    const auto effective = measure.measureThemed(textId, 120.0);
    assert(original && effective && effective->height > original->height);
    return *effective;
  });
  assert(themedSize && themedSize->height > 0);
  const auto frameId = foundation::ObjectId::fromUint64(101);
  bool classified = false;
  assert(!themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    const auto result = measure.resolveFrameTextSubtree(frameId);
    assert(result && result->textObjects.size() == 1 && result->textObjects.front() == textId);
    classified = true;
    return 1; // The required text was not projected and measured.
  }));
  assert(classified);
  const auto covered = themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    const auto result = measure.resolveFrameTextSubtree(frameId);
    assert(result && result->frames.size() == 1 && result->textObjects.size() == 1);
    assert(measure.measureThemed(textId, 120.0));
    return 1;
  });
  assert(covered && *covered == 1);
  assert(!themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    assert(measure.resolveFrameTextSubtree(frameId));
    (void)measure.resolveFrameTextSubtree(frameId); // Duplicate classification poisons the scope.
    return 1;
  }));
  assert(!themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    (void)measure.measureThemed(textId, 0.0); return 1;
  }));
  bool exhausted = false;
  assert(!themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    for (std::size_t i = 0; i <= 256; ++i) {
      if (!measure.measureThemed(textId, 120.0)) { exhausted = true; break; }
    }
    return 1; // Ignoring a failed measurement must not deliver this result.
  }));
  assert(exhausted);
  assert(!themedOwner.withAuditedDesignText(*themedView, [&](const auto&, auto, auto& measure) {
    assert(measure.measureThemed(textId, 120.0));
    assert(themedOwner.publishResource(*themedToken, font_bytes));
    return 1;
  }));
  bool wrongThreadAccepted = true;
  std::thread wrongThread([&] {
    wrongThreadAccepted = font_owner.withAuditedDesignText(*graphView,
        [](const auto&, auto, auto&) { return 1; }).has_value();
  });
  wrongThread.join();
  assert(!wrongThreadAccepted);
  bool foreignCalled = false;
  assert(!font_owner.withAuditedDesignText(*waitingView, [&](const auto&, auto, auto&) {
    foreignCalled = true; return 1;
  }));
  assert(!foreignCalled);
  assert(!font_owner.withAuditedDesignText(*graphView, [&](const auto&, auto, auto& measure) {
    (void)measure.measure(textId, 0.0); return 1;
  }));
  assert(!font_owner.withAuditedDesignText(*graphView, [&](const auto&, auto, auto& measure) {
    (void)measure.measure(foundation::ObjectId::fromUint64(999), 120.0); return 1;
  }));
  assert(!font_owner.withAuditedDesignText(*graphView, [](const auto&, auto, auto&) -> int {
    throw std::runtime_error("injected callback exception");
  }));
  const auto nesting = font_owner.withAuditedDesignText(*graphView, [&](const auto&, auto, auto&) {
    return !font_owner.withSemanticTextResources(*graphView, [](auto&, const auto&) { return 1; });
  });
  assert(nesting && *nesting);
  const auto newToken = font_owner.currentResourceToken(font_entry.resource_id.value);
  assert(newToken);
  assert(!font_owner.withAuditedDesignText(*graphView, [&](const auto&, auto, auto& measure) {
    assert(measure.measure(textId, 120.0));
    assert(font_owner.publishResource(*newToken, font_bytes)); // actual resource publication invalidates the view
    return 1;
  }));
  assert(!graphView->isCurrent());
#endif
}
