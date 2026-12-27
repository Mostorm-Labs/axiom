#include "../src/frame_layout_audited_text.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"

#include <cassert>
#include <fstream>
#include <iterator>
#include <optional>

// Test-only graph injection. This is not an admitted design transaction.
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static bool insert(interaction::CanvasEditingRuntime& r, semantic::ObjectRecord v) {
    return semantic::internal::ObjectStoreMutator::insertFresh(r.semanticObjects_, std::move(v));
  }
  static bool replace(interaction::CanvasEditingRuntime& r, semantic::ObjectRecord v) {
    return semantic::internal::ObjectStoreMutator::replaceExisting(r.semanticObjects_, std::move(v));
  }
  static void design(interaction::CanvasEditingRuntime& r, std::optional<semantic::DesignStateV1> v) {
    semantic::internal::ObjectStoreMutator::swapDesignState(r.semanticObjects_, v);
  }
};
}
using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
semantic::ObjectId id(std::uint64_t n) { return foundation::ObjectId::fromUint64(n); }
semantic::internal::IdentityRecord identity(semantic::internal::IdentityKey key,
                                             semantic::internal::IdentityRole role) {
  semantic::internal::IdentityRecord r;
  r.key = std::move(key); r.role = role; r.origin.initial_role = role;
  r.origin.creation_operation = semantic::OperationId{id(99)}; return r;
}
FrameReadBasis basis(const semantic::SemanticReadView& v) {
  return {*v.documentId(), v.generation(), *v.resourceEpoch(), *v.manifestRevision()};
}
semantic::ObjectRecord frame(unsigned number, std::optional<semantic::ObjectId> parent, double width) {
  semantic::ObjectRecord r; r.id = id(number); r.kind = semantic::ObjectKind::kFrame; r.kind_version = 1;
  r.placement = {parent, semantic::OrderKey({static_cast<std::uint8_t>(number)})};
  semantic::FrameContentV1 c; c.axis = semantic::DesignAxis::kVertical;
  c.width = {semantic::DesignSizing::kFixed, width}; c.height = {semantic::DesignSizing::kHug, {}};
  c.main_align = semantic::DesignAlign::kStart; c.cross_align = semantic::DesignAlign::kEnd;
  c.padding_left = 2; c.padding_right = 2; c.gap = 3; r.content = c; return r;
}
}
int main() {
  using namespace semantic;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  std::ifstream input(W17_FONT_PATH, std::ios::binary);
  const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
  assert(!bytes.empty());
  ResourceManifest manifest;
  ResourceManifestEntry entry; entry.resource_id = ResourceId{id(40)}; entry.resource_kind = ResourceKind::kFont;
  entry.resource_revision = 1; entry.content_hash = "sha256:" + std::string(text::kRobotoSha256);
  entry.byte_length = bytes.size(); entry.decode_version = 1; entry.layout_version = 1;
  entry.metadata = {8, 1, 16, 0, 24, 1}; manifest.entries.push_back(entry);
  runtime::RuntimeCompositionCore composition;
  assert(composition.open() && composition.bindSurface(256, 256) && composition.bindManifest(manifest, 13));
  const auto token = composition.currentResourceToken(entry.resource_id.value); assert(token);
  assert(composition.publishResource(*token, bytes) && composition.ownerPump());
  auto& owner = composition.qualificationRuntime();
  auto root = frame(1, {}, 120); auto nested = frame(2, root.id, 80);
  std::get<FrameContentV1>(root.content).children = {{nested.id, DesignDimension{DesignSizing::kFill, {}}, {}}};
  ObjectRecord rich; rich.id = id(4); rich.kind = ObjectKind::kRichText; rich.kind_version = 2;
  rich.placement = {nested.id, OrderKey({1})};
  RichTextContent content; content.layout = RichTextLayout{48};
  content.document.paragraphs = {{id(6), {ParagraphAlignment::kLeft, 1, 0, 0},
      {{"Canvas text wraps across several lines of the frame", {ResourceId{id(40)}, 16, 400, false, false, {0, 0, 0, 1}}}}}};
  rich.content = content;
  ObjectRecord shape; shape.id = id(5); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
  shape.placement = {nested.id, OrderKey({2})}; shape.content = ShapeContent{1, 15, 10};
  std::get<FrameContentV1>(nested.content).children = {
      {rich.id, DesignDimension{DesignSizing::kFill, {}}, {}},
      {shape.id, DesignDimension{DesignSizing::kFixed, 0}, {}}};
  assert(Access::insert(owner, root) && Access::insert(owner, nested) && Access::insert(owner, rich) && Access::insert(owner, shape));
  DesignStateV1 state;
  for (auto object : {root.id, nested.id, rich.id, shape.id})
    state.document_identities.push_back(identity({internal::IdentityScope::kDocument, object, {}, {}}, internal::IdentityRole::kObject));
  state.scoped_identities.push_back(identity({internal::IdentityScope::kParagraph, id(6), rich.id,
      TextContainer{TextContainerKind::kTextObject, {}, {}}}, internal::IdentityRole::kParagraph));
  Access::design(owner, state);
  auto view = owner.captureSemanticReadView(); assert(view);
  const auto initialBasis = basis(*view);
  const auto wide = calculateAuditedFrameCandidate(composition, owner, *view, root.id, initialBasis);
  assert(wide.status == FrameCandidateStatus::kNeedsFinalValidation && wide.boxes.size() == 4);
  assert(wide.boxes[0].width == 120 && wide.boxes[1].id == nested.id && wide.boxes[2].id == rich.id &&
         wide.boxes[3].id == shape.id && wide.boxes[3].width == 0);
  runtime::RuntimeCompositionCore foreign; assert(foreign.open() && foreign.bindSurface(256, 256));
  auto foreignView = foreign.qualificationRuntime().captureSemanticReadView(); assert(foreignView);
  auto wrong = calculateAuditedFrameCandidate(composition, owner, *foreignView, root.id, basis(*foreignView));
  assert(wrong.status == FrameCandidateStatus::kRejected && wrong.boxes.empty());
  // Keep the authored nested width and root extent fixed. Only change the
  // parent constraint, then verify that the measurement propagates both ways.
  auto& overrideWidth = std::get<FrameContentV1>(root.content).children.front().width;
  overrideWidth = DesignDimension{DesignSizing::kFixed, 51}; // 55 minus both 2-unit insets
  assert(Access::replace(owner, root)); owner.invalidateResourceReadViews();
  auto constrainedView = owner.captureSemanticReadView(); assert(constrainedView);
  const auto before = owner.snapshotObjects();
  const auto constrained = calculateAuditedFrameCandidate(composition, owner, *constrainedView, root.id, basis(*constrainedView));
  assert(constrained.status == FrameCandidateStatus::kNeedsFinalValidation && constrained.boxes.size() == 4 &&
         constrained.boxes[0].width == 120 && constrained.boxes[1].width == 51 &&
         constrained.boxes[2].height > wide.boxes[2].height && constrained.boxes[0].height > wide.boxes[0].height &&
         owner.snapshotObjects() == before && !owner.canUndo());
  overrideWidth = DesignDimension{DesignSizing::kFill, {}};
  std::get<FrameContentV1>(root.content).width = {DesignSizing::kFixed, 55};
  assert(Access::replace(owner, root)); owner.invalidateResourceReadViews();
  const auto stale = calculateAuditedFrameCandidate(composition, owner, *view, root.id, initialBasis);
  assert(stale.status == FrameCandidateStatus::kRejected && stale.boxes.empty());
  auto narrowView = owner.captureSemanticReadView(); assert(narrowView);
  const auto narrow = calculateAuditedFrameCandidate(composition, owner, *narrowView, root.id, basis(*narrowView));
  assert(narrow.status == FrameCandidateStatus::kNeedsFinalValidation && narrow.boxes.size() == 4 &&
         narrow.boxes[0].width == 55 && narrow.boxes[1].width == constrained.boxes[1].width &&
         narrow.boxes[2].height == constrained.boxes[2].height && narrow.boxes[2].height > wide.boxes[2].height &&
         narrow.boxes[0].height > wide.boxes[0].height);
  auto updated = std::get<RichTextContent>(rich.content);
  updated.document.paragraphs[0].runs[0].text = "short"; rich.content = updated;
  assert(Access::replace(owner, rich)); owner.invalidateResourceReadViews();
  auto editedView = owner.captureSemanticReadView(); assert(editedView);
  const auto edited = calculateAuditedFrameCandidate(composition, owner, *editedView, root.id, basis(*editedView));
  assert(edited.status == FrameCandidateStatus::kNeedsFinalValidation && edited.boxes.size() == 4 &&
         edited.boxes[0].height < narrow.boxes[0].height);
  const auto editedBasis = basis(*editedView);
  assert(composition.publishResource(*token, bytes));
  const auto invalidated = calculateAuditedFrameCandidate(composition, owner, *editedView, root.id, editedBasis);
  assert(invalidated.status == FrameCandidateStatus::kRejected && invalidated.boxes.empty());
  auto refreshedView = owner.captureSemanticReadView(); assert(refreshedView);
  const auto refreshed = calculateAuditedFrameCandidate(composition, owner, *refreshedView, root.id, basis(*refreshedView));
  assert(refreshed.status == FrameCandidateStatus::kNeedsFinalValidation && refreshed.boxes.size() == 4);
  auto& constraints = std::get<FrameContentV1>(nested.content).children;
  constraints[0].width = DesignDimension{DesignSizing::kFixed, 0};
  assert(Access::replace(owner, nested)); owner.invalidateResourceReadViews();
  auto zeroView = owner.captureSemanticReadView(); assert(zeroView);
  const auto zero = calculateAuditedFrameCandidate(composition, owner, *zeroView, root.id, basis(*zeroView));
  assert(zero.status == FrameCandidateStatus::kRejected && zero.boxes.empty());
}
