#include "../src/frame_layout_candidate.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/internal/design_identity.hpp"
#include "object_store_mutator.hpp"

#include <cassert>
#include <fstream>
#include <iterator>
#include <optional>

using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
semantic::ObjectId id(std::uint64_t n) { return foundation::ObjectId::fromUint64(n); }
class Owner final : public interaction::CanvasEditingRuntime {
 public:
  bool insert(semantic::ObjectRecord r) {
    return semantic::internal::ObjectStoreMutator::insertFresh(semanticObjects_, std::move(r));
  }
  void inject(std::optional<semantic::DesignStateV1> state) {
    semantic::internal::ObjectStoreMutator::swapDesignState(semanticObjects_, state);
  }
};
semantic::ObjectRecord frame(std::uint64_t value, std::optional<semantic::ObjectId> parent) {
  semantic::ObjectRecord r;
  r.id = id(value); r.kind = semantic::ObjectKind::kFrame; r.kind_version = 1;
  r.placement = {parent, semantic::OrderKey({static_cast<std::uint8_t>(value)})};
  semantic::FrameContentV1 content;
  content.axis = semantic::DesignAxis::kVertical;
  content.width = {semantic::DesignSizing::kFixed, 80};
  content.height = {semantic::DesignSizing::kHug, {}};
  content.main_align = content.cross_align = semantic::DesignAlign::kStart;
  content.gap = 4; r.content = content; return r;
}
semantic::internal::IdentityRecord identity(semantic::internal::IdentityKey key,
                                             semantic::internal::IdentityRole role) {
  semantic::internal::IdentityRecord result;
  result.key = std::move(key); result.role = role; result.origin.initial_role = role;
  result.origin.creation_operation = semantic::OperationId{id(99)};
  return result;
}
FrameReadBasis basis(const semantic::SemanticReadView& v) {
  return {*v.documentId(), v.generation(), *v.resourceEpoch(), *v.manifestRevision()};
}
}
int main() {
  using namespace semantic;
  std::ifstream font(W17_FONT_PATH, std::ios::binary);
  const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(font), {}};
  assert(!bytes.empty());
  ResourceManifest manifest;
  ResourceManifestEntry fontEntry;
  fontEntry.resource_id = ResourceId{id(40)}; fontEntry.resource_kind = ResourceKind::kFont;
  fontEntry.resource_revision = 1; fontEntry.decode_version = 1; fontEntry.layout_version = 1;
  fontEntry.content_hash = "sha256:" + std::string(text::kRobotoSha256);
  fontEntry.byte_length = bytes.size(); fontEntry.metadata = {8, 1, 16, 0, 24, 1};
  manifest.entries.push_back(fontEntry); manifest.manifest_revision = 1;
  Owner owner; owner.bindResourceManifest(&manifest); assert(owner.bindSurface(256, 256));
  auto root = frame(1, {}); auto nested = frame(2, root.id);
  auto& outer = std::get<FrameContentV1>(root.content);
  outer.padding_left = 3; outer.padding_top = 5; outer.gap = 7; outer.cross_align = DesignAlign::kEnd;
  outer.children = {{nested.id, DesignDimension{DesignSizing::kFill, {}}, {}}};
  ObjectRecord text; text.id = id(4); text.kind = ObjectKind::kRichText; text.kind_version = 2;
  text.placement = {nested.id, OrderKey({1})};
  RichTextContent content; content.layout = RichTextLayout{48};
  content.document.paragraphs = {{id(6), {ParagraphAlignment::kLeft, 1, 0, 0},
      {{"actual graph text", {ResourceId{id(40)}, 16, 400, false, false, {0, 0, 0, 1}}}}}};
  text.content = content;
  ObjectRecord shape; shape.id = id(5); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
  shape.placement = {nested.id, OrderKey({2})}; shape.content = ShapeContent{1, 15, 10};
  std::get<FrameContentV1>(nested.content).children = {
      {text.id, DesignDimension{DesignSizing::kFill, {}}, {}},
      {shape.id, DesignDimension{DesignSizing::kFixed, 0}, {}}};
  assert(owner.insert(root)); assert(owner.insert(nested)); assert(owner.insert(text)); assert(owner.insert(shape));
  DesignStateV1 state;
  for (auto object : {root.id, nested.id, text.id, shape.id})
    state.document_identities.push_back(identity({internal::IdentityScope::kDocument, object, {}, {}}, internal::IdentityRole::kObject));
  state.scoped_identities.push_back(identity({internal::IdentityScope::kParagraph, id(6), text.id,
      TextContainer{TextContainerKind::kTextObject, {}, {}}}, internal::IdentityRole::kParagraph));
  // Private test injection: no OperationEngine design transaction or persistence.
  owner.inject(state);
  auto view = owner.captureSemanticReadView(); assert(view);
  const auto initialBasis = basis(*view);
  const auto read = prepareAuditedFrameReadCandidate(owner, *view, root.id, initialBasis);
  assert(read.status == FrameCandidateStatus::kNeedsFinalValidation && read.root &&
         read.preorder == std::vector<ObjectId>({root.id, nested.id, text.id, shape.id}) &&
         read.textRecords == std::vector<ObjectRecord>({text}));
  assert(read.root->gap == 7 && read.root->padding.left == 3 && read.root->padding.top == 5 &&
         read.root->crossAlign == LayoutAlign::kEnd && read.root->children[0].parentWidth->sizing == LayoutSizing::kFill &&
         read.root->children[0].children[1].parentWidth->value == 0);
  Owner foreign; ResourceManifest otherManifest = manifest;
  foreign.bindResourceManifest(&otherManifest); assert(foreign.bindSurface(256, 256));
  auto other = foreign.captureSemanticReadView(); assert(other);
  auto bad = prepareAuditedFrameReadCandidate(owner, *other, root.id, basis(*other));
  assert(bad.status == FrameCandidateStatus::kRejected && !bad.root && bad.textRecords.empty());
  owner.invalidateResourceReadViews();
  bad = prepareAuditedFrameReadCandidate(owner, *view, root.id, initialBasis);
  assert(bad.status == FrameCandidateStatus::kRejected && !bad.root && bad.textRecords.empty());
  state.document_identities.pop_back(); owner.inject(state);
  auto incomplete = owner.captureSemanticReadView(); assert(incomplete);
  bad = prepareAuditedFrameReadCandidate(owner, *incomplete, root.id, basis(*incomplete));
  assert(bad.status == FrameCandidateStatus::kRejected && !bad.root && bad.textRecords.empty());
}
