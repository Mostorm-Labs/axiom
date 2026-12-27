#include "canvas/interaction/internal/frame_layout_document.hpp"
#include "canvas/interaction/internal/frame_layout_scoped_text.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "../src/frame_layout_candidate.hpp"
#include "object_store_mutator.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* what) { if (!ok) { std::cerr << what << '\n'; std::exit(1); } }
semantic::ObjectId id(std::uint64_t n) { return foundation::ObjectId::fromUint64(n); }
struct Store final : semantic::ObjectStore {
  std::vector<semantic::ObjectRecord> objects;
  mutable unsigned reads = 0;
  std::uint64_t* mutateEpoch = nullptr;
  std::function<void()> onChildren;
  std::size_t size() const noexcept override { return objects.size(); }
  bool contains(const semantic::ObjectId& v) const noexcept override { return find(v) != nullptr; }
  const semantic::ObjectRecord* find(const semantic::ObjectId& v) const noexcept override {
    ++reads; auto i = std::find_if(objects.begin(), objects.end(), [&](const auto& r) { return r.id == v; }); return i == objects.end() ? nullptr : &*i;
  }
  std::vector<semantic::ObjectRecord> allObjects() const override { return objects; }
  std::vector<semantic::ObjectRecord> children(const std::optional<semantic::ObjectId>& parent) const override {
    if (mutateEpoch) ++*mutateEpoch;
    if (onChildren) onChildren();
    std::vector<semantic::ObjectRecord> out; for (const auto& r : objects) if (r.placement.parent_id == parent) out.push_back(r);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.placement.order_key < b.placement.order_key; }); return out;
  }
};
semantic::DesignDimension fixed(double v) { return {semantic::DesignSizing::kFixed, v}; }
semantic::DesignDimension hug() { return {semantic::DesignSizing::kHug, {}}; }
semantic::ObjectRecord frame(std::uint64_t n, std::optional<semantic::ObjectId> parent) {
  semantic::ObjectRecord r; r.id = id(n); r.kind = semantic::ObjectKind::kFrame; r.kind_version = 1;
  r.placement = {parent, semantic::OrderKey({static_cast<std::uint8_t>(n)})};
  semantic::FrameContentV1 c; c.axis = semantic::DesignAxis::kVertical; c.width = fixed(80); c.height = hug();
  c.main_align = c.cross_align = semantic::DesignAlign::kStart; c.gap = 4; r.content = c; return r;
}
struct ControlledProvider final : runtime::ResourceProvider {
  runtime::MemoryResourceProvider resources;
  mutable std::function<void()> onResolve;
  mutable bool fail = false;
  runtime::EncodedResource resolve(foundation::ObjectId value) const override {
    if (fail) throw std::runtime_error("simulated provider failure");
    auto action = std::move(onResolve); onResolve = {}; if (action) action();
    return resources.resolve(value);
  }
};
void candidateGraph() {
  using namespace semantic;
  Store store; auto root = frame(1, {}); auto nested = frame(2, id(1));
  auto& rootFrame = std::get<FrameContentV1>(root.content);
  rootFrame.padding_left = 3; rootFrame.padding_top = 5; rootFrame.gap = 7; rootFrame.cross_align = DesignAlign::kEnd;
  rootFrame.children = {{nested.id, DesignDimension{DesignSizing::kFill, {}}, {}}};
  ObjectRecord text; text.id = id(4); text.kind = ObjectKind::kRichText; text.kind_version = 2;
  text.placement = {nested.id, OrderKey({1})};
  RichTextContent content; content.layout = RichTextLayout{48};
  content.document.paragraphs = {{id(6), {ParagraphAlignment::kLeft, 1, 0, 0},
      {{"actual graph text", {ResourceId{id(40)}, 16, 400, false, false, {0, 0, 0, 1}}}}}};
  text.content = content;
  ObjectRecord shape; shape.id = id(5); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
  shape.placement = {nested.id, OrderKey({2})}; shape.content = ShapeContent{1, 15, 10};
  auto& nestedFrame = std::get<FrameContentV1>(nested.content);
  nestedFrame.children = {{text.id, DesignDimension{DesignSizing::kFill, {}}, {}},
                          {shape.id, fixed(0), {}}};
  store.objects = {shape, text, root, nested}; const auto before = store.objects;
  interaction::CanvasEditingRuntime owner(store); auto view = owner.capture();
  const auto staged = prepareFrameReadCandidate(owner, view, root.id, owner.basis());
  require(staged.status == FrameCandidateStatus::kNeedsAudit && staged.root && staged.preorder ==
          std::vector<ObjectId>{root.id, nested.id, text.id, shape.id} && staged.textRecords.size() == 1 &&
          staged.textRecords[0] == text && store.objects == before, "owned candidate reads real placement and text");
  const auto& top = *staged.root; const auto& box = top.children[0]; const auto& label = box.children[0];
  require(top.gap == 7 && top.padding.left == 3 && top.padding.top == 5 && top.crossAlign == LayoutAlign::kEnd &&
          box.parentWidth && box.parentWidth->sizing == LayoutSizing::kFill && label.requiresMeasurement &&
          label.measurementKey == 0 && label.width.sizing == LayoutSizing::kFixed && label.width.value == 48 &&
          label.parentWidth && label.parentWidth->sizing == LayoutSizing::kFill &&
          box.children[1].parentWidth && box.children[1].parentWidth->value == 0,
          "authored axes, spacing and explicit zero survive mapping");
  // This exercises mapping only. It does not supply audit or owner proof.
  DesignStateV1 state;
  const auto mapped = mapFrameReadRecords(state, store.objects, root.id);
  require(mapped.status == FrameCandidateStatus::kNeedsAudit && mapped.root &&
          mapped.preorder == staged.preorder && mapped.textRecords == staged.textRecords && store.objects == before,
          "record mapping retains hierarchy and never claims audit");
  require(mapped.root->children[0].children[1].parentWidth &&
          mapped.root->children[0].children[1].parentWidth->value == 0 &&
          mapped.root->children[0].children[0].parentWidth->sizing == LayoutSizing::kFill,
          "record mapping preserves explicit zero and fill");
  auto duplicate = store.objects; duplicate.push_back(root);
  const auto malformedRecords = mapFrameReadRecords(state, duplicate, root.id);
  require(malformedRecords.status == FrameCandidateStatus::kRejected && !malformedRecords.root &&
          malformedRecords.textRecords.empty(), "record mapping rejects duplicate IDs without partial results");
  state.active_mode_id = id(71);
  const auto dynamicRecords = mapFrameReadRecords(state, store.objects, root.id);
  require(dynamicRecords.status == FrameCandidateStatus::kRejected && !dynamicRecords.root,
          "record mapping refuses dynamic values");
  Store otherStore; otherStore.objects = store.objects; interaction::CanvasEditingRuntime foreign(otherStore);
  const auto foreignResult = prepareFrameReadCandidate(owner, foreign.capture(), root.id, owner.basis());
  require(foreignResult.status == FrameCandidateStatus::kRejected && !foreignResult.root && foreignResult.textRecords.empty(),
          "foreign owner returns no candidate");
  auto wrongDocument = owner.basis(); wrongDocument.document = DocumentId{id(999)};
  const auto foreignDocument = prepareFrameReadCandidate(owner, owner.capture(), root.id, wrongDocument);
  require(foreignDocument.status == FrameCandidateStatus::kRejected && !foreignDocument.root,
          "foreign document basis rejected");
  auto stale = owner.capture(); ++owner.epoch;
  const auto staleResult = prepareFrameReadCandidate(owner, stale, root.id, owner.basis());
  require(staleResult.status == FrameCandidateStatus::kRejected && !staleResult.root, "stale epoch rejected");
  store.objects[3].placement.parent_id = text.id;
  const auto malformed = prepareFrameReadCandidate(owner, owner.capture(), root.id, owner.basis());
  require(malformed.status == FrameCandidateStatus::kRejected && !malformed.root && malformed.textRecords.empty(),
          "missing constrained child returns no partial candidate");
  store.objects = before; store.objects[1].transform.a = 2;
  const auto scaled = prepareFrameReadCandidate(owner, owner.capture(), root.id, owner.basis());
  require(scaled.status == FrameCandidateStatus::kRejected && !scaled.root && scaled.textRecords.empty(),
          "scaled managed text rejected without partial output");
  store.objects = before; std::get<RichTextContent>(store.objects[1].content).layout = RichTextLayout{0};
  const auto zeroText = prepareFrameReadCandidate(owner, owner.capture(), root.id, owner.basis());
  require(zeroText.status == FrameCandidateStatus::kRejected && !zeroText.root,
          "invalid authored text width rejected");
  store.objects = before; std::optional<DesignStateV1> dynamicState{DesignStateV1{}};
  semantic::internal::ObjectStoreMutator::swapDesignState(store, dynamicState);
  const auto dynamic = prepareFrameReadCandidate(owner, owner.capture(), root.id, owner.basis());
  require(dynamic.status == FrameCandidateStatus::kRejected && !dynamic.root && dynamic.textRecords.empty(),
          "unaudited present design state rejected");
}
void scopedText() {
  std::ifstream input(W17_FONT_PATH, std::ios::binary);
  std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
  require(!bytes.empty(), "locked font available");
  Store store; semantic::ObjectRecord record; record.id = id(41); record.kind = semantic::ObjectKind::kRichText; record.kind_version = 1;
  record.placement.order_key = semantic::OrderKey({1});
  const semantic::ResourceId font{id(40)};
  semantic::RichTextContent content;
  content.document.paragraphs = {{id(42), {semantic::ParagraphAlignment::kLeft, 1, 0, 0},
      {{"hello frame layout", {font, 16, 400, false, false, {0,0,0,1}}}}}};
  record.content = content; store.objects = {record}; const auto original = store.objects;
  canvas::interaction::CanvasEditingRuntime owner(store);
  semantic::ResourceManifestEntry entry; entry.resource_id = font; entry.resource_kind = semantic::ResourceKind::kFont;
  entry.resource_revision = 1; entry.content_hash = "sha256:" + std::string(text::kRobotoSha256); entry.byte_length = bytes.size();
  entry.decode_version = 1; entry.layout_version = 1; entry.metadata = {8, 1, 16, 0, 24, 1};
  owner.manifest.entries = {entry}; owner.manifest.manifest_revision = 1;
  ControlledProvider provider; provider.resources.publish(font.value, bytes);
  text::RichTextLayoutService service(provider, {128, 1}); service.registerFont({font, std::string(text::kRobotoSha256), 0});
  runtime::RuntimeCompositionCore composition(owner, service, provider, owner.manifest);
  auto painted = service.resolve(record.id, content);
  require(painted && painted->diagnostics.empty() && !painted->runs.empty(), "actual locked font ready");
  auto view = owner.capture(); const auto basis = owner.basis();
  auto measured = measureScopedFrameText(composition, owner, view, record.id, 80, basis);
  require(measured && measured->height > 0 && measured->fonts.size() == 1 && measured->fonts[0].id == font &&
          measured->fonts[0].generation == 1 && measured->basis.document == owner.document && store.objects == original,
          "same-owner scoped text measurement returns owned values");
  require(service.resolve(record.id, content) == painted, "measurement does not replace painted layout cache");
  require(!measureScopedFrameText(composition, owner, view, record.id, 0, basis), "zero width rejected");
  Store foreignStore; foreignStore.objects = store.objects;
  canvas::interaction::CanvasEditingRuntime foreignOwner(foreignStore);
  auto foreignView = foreignOwner.capture();
  require(!measureScopedFrameText(composition, owner, foreignView, record.id, 80, basis), "foreign runtime view rejected");
  runtime::RuntimeCompositionCore foreignComposition(foreignOwner, service, provider, foreignOwner.manifest);
  require(!measureScopedFrameText(foreignComposition, owner, view, record.id, 80, basis), "foreign composition scope rejected");
  // Simulate a read fence becoming stale without publishing from inside the
  // borrowed Composition callback.
  provider.onResolve = [&] { owner.invalidateResourceReadViews(); };
  require(!measureScopedFrameText(composition, owner, view, record.id, 80, basis) && store.objects == original,
          "resource epoch invalidation during measurement discards result");
  auto fresh = owner.capture(); auto freshBasis = owner.basis();
  provider.fail = true;
  require(!measureScopedFrameText(composition, owner, fresh, record.id, 80, freshBasis), "exception discards result");
  provider.fail = false;
  provider.resources.markMissing(font.value); owner.invalidateResourceReadViews();
  auto missing = owner.capture(); auto missingBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, missing, record.id, 80, missingBasis), "missing font discarded");
  const semantic::ResourceId fallback{id(99)};
  service.registerFont({fallback, std::string(text::kRobotoSha256), 0}); service.setPresentationFont(fallback);
  provider.resources.publish(fallback.value, bytes); owner.invalidateResourceReadViews();
  auto fallbackView = owner.capture(); auto fallbackBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, fallbackView, record.id, 80, fallbackBasis), "presentation substitution discarded");
  provider.resources.publish(font.value, bytes); owner.invalidateResourceReadViews();
  owner.manifest.entries[0].resource_kind = semantic::ResourceKind::kImage; ++owner.manifest.manifest_revision;
  auto wrongKind = owner.capture(); auto wrongBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, wrongKind, record.id, 80, wrongBasis), "wrong manifest type discarded");
  owner.manifest.entries[0] = entry; owner.manifest.entries[0].metadata = {8, 1, 16, 1, 24, 1}; ++owner.manifest.manifest_revision;
  auto wrongFace = owner.capture(); auto wrongFaceBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, wrongFace, record.id, 80, wrongFaceBasis), "unverified collection index discarded");
  owner.manifest.entries[0] = entry; ++owner.manifest.manifest_revision;
  provider.resources.publish(font.value, {1, 2, 3}); owner.invalidateResourceReadViews();
  auto corrupt = owner.capture(); auto corruptBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, corrupt, record.id, 80, corruptBasis), "corrupt font bytes discarded");
  provider.resources.publish(font.value, bytes); owner.invalidateResourceReadViews();
  std::optional<semantic::DesignStateV1> state{semantic::DesignStateV1{}};
  semantic::internal::ObjectStoreMutator::swapDesignState(store, state);
  auto dynamicView = owner.capture(); auto dynamicBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, dynamicView, record.id, 80, dynamicBasis), "unverified design state rejected");
  semantic::internal::ObjectStoreMutator::swapDesignState(store, state);
  store.objects[0].placement.parent_id = id(9); owner.generation = semantic::SemanticGenerationState{semantic::SemanticGeneration{1}};
  auto nestedView = owner.capture(); auto nestedBasis = owner.basis();
  require(!measureScopedFrameText(composition, owner, nestedView, record.id, 80, nestedBasis), "unverified nested target rejected");
}
}
int main() {
  candidateGraph();
  scopedText();
  Store store; auto root = frame(1, {}); auto nested = frame(2, id(1));
  semantic::ObjectRecord shape; shape.id = id(3); shape.kind = semantic::ObjectKind::kShape; shape.kind_version = 1;
  shape.placement = {id(2), semantic::OrderKey({3})}; shape.content = semantic::ShapeContent{1, 15, 10};
  store.objects = {root, nested, shape}; const auto before = store.objects;
  runtime::MemoryResourceProvider resources; text::RichTextLayoutService service(resources, {128, 1});
  canvas::interaction::CanvasEditingRuntime owner(store);
  auto view = owner.capture(); const auto basis = owner.basis();
  auto result = layoutFrameDocument(owner, view, id(1), service, basis);
  require(result.error == FrameDocumentError::kNone && result.boxes.size() == 3 && result.boxes[0].height == 10 &&
          result.basis.document == owner.document && result.basis.resourceEpoch == owner.epoch && store.objects == before,
          "owner-bound shape-only layout");
  result = layoutFrameFromOwner(owner, id(1), service, basis);
  require(result.error == FrameDocumentError::kNone && result.boxes.size() == 3, "synchronous owner capture executes layout");
  auto unbound = semantic::SemanticReadView(store, {}); const auto reads = store.reads;
  result = layoutFrameDocument(owner, unbound, id(1), service, basis);
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty() && store.reads == reads, "legacy store rejected before reading");
  auto foreign = basis; foreign.document = semantic::DocumentId{id(8)};
  result = layoutFrameDocument(owner, view, id(1), service, foreign);
  require(result.error == FrameDocumentError::kStaleBasis && result.boxes.empty(), "same generation foreign document rejected");
  Store otherStore; otherStore.objects = store.objects;
  canvas::interaction::CanvasEditingRuntime otherOwner(otherStore);
  auto otherView = otherOwner.capture(); result = layoutFrameDocument(owner, otherView, id(1), service, basis);
  require(result.error == FrameDocumentError::kForeignOwner && result.boxes.empty(), "same document and versions from different owner rejected");
  auto stale = owner.capture(); ++owner.epoch;
  result = layoutFrameDocument(owner, stale, id(1), service, basis);
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty(), "stale resource epoch rejected");
  auto newer = owner.capture(); auto wrongEpoch = basis;
  result = layoutFrameDocument(owner, newer, id(1), service, wrongEpoch);
  require(result.error == FrameDocumentError::kStaleBasis && result.boxes.empty(), "current view rejects old expected epoch");
  auto noManifestView = owner.capture(); owner.manifestPort = nullptr;
  result = layoutFrameDocument(owner, noManifestView, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty(), "missing manifest rejected");
  owner.manifestPort = &owner.manifest;
  auto changedManifest = owner.capture(); ++owner.manifest.manifest_revision;
  result = layoutFrameDocument(owner, changedManifest, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty(), "stale manifest revision rejected");
  auto replacedManifest = owner.capture(); semantic::ResourceManifest otherManifest = owner.manifest; owner.manifestPort = &otherManifest;
  result = layoutFrameDocument(owner, replacedManifest, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty(), "manifest pointer replacement rejected");
  owner.manifestPort = &owner.manifest;
  auto changedGeneration = owner.capture(); owner.generation = semantic::SemanticGenerationState{semantic::SemanticGeneration{1}};
  result = layoutFrameDocument(owner, changedGeneration, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty(), "stale generation rejected");
  std::optional<semantic::DesignStateV1> state{semantic::DesignStateV1{}};
  semantic::internal::ObjectStoreMutator::swapDesignState(store, state);
  auto present = owner.capture(); result = layoutFrameDocument(owner, present, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kDynamicStatePresent && result.boxes.empty(), "present state not treated as absent");
  semantic::internal::ObjectStoreMutator::swapDesignState(store, state);
  auto mutationDuringRead = owner.capture(); const auto beforeMutation = owner.basis(); store.mutateEpoch = &owner.epoch;
  result = layoutFrameDocument(owner, mutationDuringRead, id(1), service, beforeMutation); store.mutateEpoch = nullptr;
  require(result.error == FrameDocumentError::kUnavailableView && result.boxes.empty() && store.objects == before, "stale during read returns no result");
  const auto fontId = id(999); bool published = false;
  store.onChildren = [&] {
    if (!published) { resources.publish(fontId, {1, 2, 3}); owner.invalidateResourceReadViews(); published = true; }
  };
  auto resourceView = owner.capture(); const auto resourceBasis = owner.basis();
  result = layoutFrameDocument(owner, resourceView, id(1), service, resourceBasis); store.onChildren = {};
  require(published && resources.resolve(fontId).generation == 1 && result.error == FrameDocumentError::kUnavailableView &&
          result.boxes.empty() && store.objects == before, "resource publication during read returns no result");
  store.objects[2].kind = semantic::ObjectKind::kRichText; store.objects[2].content = semantic::RichTextContent{};
  auto textView = owner.capture(); result = layoutFrameDocument(owner, textView, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnverifiedResources && result.boxes.empty(), "unbound text resources rejected");
  store.objects = before; store.objects[1].kind = semantic::ObjectKind::kComponentInstance; store.objects[1].content = semantic::ComponentInstanceContentV1{};
  auto instance = owner.capture(); result = layoutFrameDocument(owner, instance, id(1), service, owner.basis());
  require(result.error == FrameDocumentError::kUnsupportedObject && result.boxes.empty(), "unverified instance rejected");
}
