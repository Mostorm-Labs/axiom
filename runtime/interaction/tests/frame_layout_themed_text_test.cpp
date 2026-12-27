#include "../src/frame_layout_themed_text.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "document_variable_frame_subtree_fixture.hpp"
#include "object_store_mutator.hpp"

#include <algorithm>
#include <cassert>
#include <fstream>
#include <iterator>
#include <optional>

// Canonical state and edits here are injected only for this private test.
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static bool insert(interaction::CanvasEditingRuntime& r, semantic::ObjectRecord v) {
    return semantic::internal::ObjectStoreMutator::insertFresh(r.semanticObjects_, std::move(v));
  }
  static void design(interaction::CanvasEditingRuntime& r, std::optional<semantic::DesignStateV1> v) {
    semantic::internal::ObjectStoreMutator::swapDesignState(r.semanticObjects_, v);
  }
};
}
using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
namespace fixture = interaction::document_variables::test;
using Access = ink_playground::InkPlaygroundHistoryTestAccess;
FrameReadBasis basis(const semantic::SemanticReadView& v) {
  return {*v.documentId(), v.generation(), *v.resourceEpoch(), *v.manifestRevision()};
}
void inject(interaction::CanvasEditingRuntime& owner, const fixture::Fixture& f) {
  for (const auto& record : f.records) assert(Access::insert(owner, record));
  Access::design(owner, f.state);
}
void state(interaction::CanvasEditingRuntime& owner, const semantic::DesignStateV1& value) {
  Access::design(owner, value);
  // Private injection does not advance canonical generation as a real
  // Operation would; explicitly invalidate the borrowed view in this fixture.
  owner.invalidateResourceReadViews();
}
void clearOverride(semantic::DesignStateV1& value, unsigned number) {
  const auto id = fixture::id(number);
  std::erase_if(value.local_overrides, [&](const auto& o) { return o.override_id == id; });
  std::erase_if(value.document_identities, [&](const auto& i) { return i.key.id == id; });
}
bool same(const std::vector<FrameObjectBox>& a, const std::vector<FrameObjectBox>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].id != b[i].id || a[i].x != b[i].x || a[i].y != b[i].y ||
        a[i].width != b[i].width || a[i].height != b[i].height) return false;
  return true;
}
AuditedFrameCalculation calculate(runtime::RuntimeCompositionCore& composition,
                                  interaction::CanvasEditingRuntime& owner,
                                  const semantic::SemanticReadView& view, unsigned root) {
  return calculateThemedFrameCandidate(composition, owner, view, fixture::id(root), basis(view));
}
}
int main() {
  using namespace semantic;
  std::ifstream input(W17_FONT_PATH, std::ios::binary);
  const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
  assert(!bytes.empty());
  ResourceManifest manifest;
  ResourceManifestEntry font; font.resource_id = ResourceId{fixture::id(40)}; font.resource_kind = ResourceKind::kFont;
  font.resource_revision = 1; font.content_hash = "sha256:" + std::string(text::kRobotoSha256);
  font.byte_length = bytes.size(); font.decode_version = 1; font.layout_version = 1;
  font.metadata = {8, 1, 16, 0, 24, 1}; manifest.entries.push_back(font);
  runtime::RuntimeCompositionCore composition;
  assert(composition.open() && composition.bindSurface(256, 256) && composition.bindManifest(manifest, 13));
  const auto token = composition.currentResourceToken(font.resource_id.value); assert(token);
  assert(composition.publishResource(*token, bytes) && composition.ownerPump());
  auto f = fixture::fixture(font.resource_id);
  // Make the shape a second root child, so the bound root gap is observable.
  f.records[3].placement.parent_id = f.records[0].id;
  f.records[3].placement.order_key = OrderKey({3});
  auto& owner = composition.qualificationRuntime(); inject(owner, f);
  auto firstView = owner.captureSemanticReadView(); assert(firstView);
  const auto firstBasis = basis(*firstView);
  // The shared owner performs the ordinary text projection even when no
  // text binding exists; compare the two measurement passes in the same scope.
  const auto equivalent = composition.withAuditedDesignText(*firstView, [&](const auto&, auto, auto& measure) {
    const auto plain = measure.measure(fixture::id(3), 48.0);
    const auto themed = measure.measureThemed(fixture::id(3), 48.0);
    return plain && themed && plain->width == themed->width && plain->height == themed->height;
  });
  assert(equivalent && *equivalent);
  const auto first = calculate(composition, owner, *firstView, 1);
  const auto unrelatedFirst = calculate(composition, owner, *firstView, 5);
  assert(first.status == FrameCandidateStatus::kNeedsFinalValidation && first.boxes.size() == 4 &&
         first.boxes[1].x == 0 && first.boxes[1].y == 12 && unrelatedFirst.boxes.size() == 1);
  // Explicit equal override equals the theme value, then clearing it leaves
  // identical geometry while the active mode remains unchanged.
  auto equalCleared = f.state; clearOverride(equalCleared, 28); state(owner, equalCleared);
  auto equalView = owner.captureSemanticReadView(); assert(equalView);
  const auto equal = calculate(composition, owner, *equalView, 1);
  assert(equal.status == FrameCandidateStatus::kNeedsFinalValidation && same(first.boxes, equal.boxes));
  // Change only the active theme; explicit gap=12 and left=0 still win.
  auto secondState = f.state; secondState.active_mode_id = fixture::id(22); state(owner, secondState);
  const auto stale = calculateThemedFrameCandidate(composition, owner, *firstView, fixture::id(1), firstBasis);
  assert(stale.status == FrameCandidateStatus::kRejected && stale.boxes.empty());
  auto secondView = owner.captureSemanticReadView(); assert(secondView);
  const auto second = calculate(composition, owner, *secondView, 1);
  const auto unrelatedSecond = calculate(composition, owner, *secondView, 5);
  assert(second.status == FrameCandidateStatus::kNeedsFinalValidation && second.boxes.size() == 4 &&
         second.boxes[1].x == 0 && second.boxes[1].y == 24 &&
         second.boxes[0].height > first.boxes[0].height &&
         second.boxes[2].height == first.boxes[2].height && same(unrelatedFirst.boxes, unrelatedSecond.boxes));
  // Clear the gap and zero-left overrides: mode 2 now supplies 24 for both.
  auto cleared = secondState; clearOverride(cleared, 28); clearOverride(cleared, 29); state(owner, cleared);
  auto clearedView = owner.captureSemanticReadView(); assert(clearedView);
  const auto afterClear = calculate(composition, owner, *clearedView, 1);
  assert(afterClear.status == FrameCandidateStatus::kNeedsFinalValidation && afterClear.boxes.size() == 4 &&
         afterClear.boxes[1].x == 24 && afterClear.boxes[3].y == second.boxes[3].y + 12 &&
         afterClear.boxes[0].height == second.boxes[0].height + 12);
  // A real ordinary text-style binding is measured by the shared scope, but
  // W17 still refuses to consume it until W19's combined target classifier and
  // cumulative budget are available. This graph remains test-injected.
  auto textBound = f.state;
  auto style = std::get<RichTextContent>(f.records[2].content).document.paragraphs[0].runs[0].style;
  style.font_size = 32;
  DesignTarget textTarget; textTarget.object_id = fixture::id(3); textTarget.kind = DesignTargetKind::kTextStyle;
  textTarget.text_range_id = fixture::id(37);
  textTarget.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
  textBound.variables.push_back({fixture::id(35), VariableType::kTextStyle, style});
  textBound.bindings.push_back({fixture::id(36), textTarget, fixture::id(35)});
  textBound.ranges.push_back({fixture::id(37), {fixture::id(38), fixture::id(6), 0, EndpointAffinity::kBefore},
      {fixture::id(39), fixture::id(6), 4, EndpointAffinity::kAfter}});
  for (const auto [n, role] : {std::pair{35U, internal::IdentityRole::kVariable},
      std::pair{36U, internal::IdentityRole::kBinding}, std::pair{37U, internal::IdentityRole::kRange},
      std::pair{38U, internal::IdentityRole::kEndpoint}, std::pair{39U, internal::IdentityRole::kEndpoint}})
    textBound.document_identities.push_back(fixture::identity({internal::IdentityScope::kDocument, fixture::id(n), {}, {}}, role));
  std::sort(textBound.document_identities.begin(), textBound.document_identities.end(),
      [](const auto& a, const auto& b) { return internal::identityKeyOrder(a.key) < internal::identityKeyOrder(b.key); });
  state(owner, textBound); auto boundView = owner.captureSemanticReadView(); assert(boundView);
  const auto observed = composition.withAuditedDesignText(*boundView, [&](const auto&, auto, auto& measure) {
    const auto plain = measure.measure(fixture::id(3), 48.0);
    const auto themed = measure.measureThemed(fixture::id(3), 48.0);
    return plain && themed && themed->height > plain->height;
  });
  assert(observed && *observed);
  const auto notAdmitted = calculate(composition, owner, *boundView, 1);
  assert(notAdmitted.status == FrameCandidateStatus::kRejected && notAdmitted.boxes.empty());
  // Unsupported target and failed audit never publish a partial layout.
  auto unsupported = cleared; unsupported.bindings[0].target.kind = DesignTargetKind::kFillColor;
  state(owner, unsupported); auto badView = owner.captureSemanticReadView(); assert(badView);
  const auto bad = calculate(composition, owner, *badView, 1);
  assert(bad.status == FrameCandidateStatus::kRejected && bad.boxes.empty());
  runtime::RuntimeCompositionCore missing;
  assert(missing.open() && missing.bindSurface(256, 256) && missing.bindManifest(manifest, 14));
  auto& missingOwner = missing.qualificationRuntime(); inject(missingOwner, f);
  auto missingView = missingOwner.captureSemanticReadView(); assert(missingView);
  const auto unavailable = calculate(missing, missingOwner, *missingView, 1);
  assert(unavailable.status == FrameCandidateStatus::kRejected && unavailable.boxes.empty());
}
