#include "canvas/interaction/internal/frame_layout_scoped_text.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"

#include <cassert>
#include <fstream>
#include <iterator>

int main() {
  using namespace canvas;
  using namespace canvas::semantic;
  using namespace canvas::interaction::internal;
  const auto id = [](unsigned n) { return foundation::ObjectId::fromUint64(n); };
  const auto load = [](const char* file) { std::ifstream in(file, std::ios::binary); return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), {}}; };
  const auto latin = load(W17_FONT_PATH), cjk = load(W17_CJK_FONT_PATH); assert(!latin.empty() && !cjk.empty());
  runtime::RuntimeCompositionCore core; assert(core.open() && core.bindSurface(256, 256));
  ResourceManifest manifest;
  ResourceManifestEntry primary; primary.resource_id = ResourceId{id(40)}; primary.resource_kind = ResourceKind::kFont;
  primary.resource_revision = 1; primary.content_hash = "sha256:" + std::string(text::kRobotoSha256); primary.byte_length = latin.size();
  primary.decode_version = 1; primary.layout_version = 2; primary.metadata = {8, 2, 16, 0, 24, 1, 34, 16};
  const auto fallbackId = id(41); primary.metadata.insert(primary.metadata.end(), fallbackId.bytes.begin(), fallbackId.bytes.end());
  ResourceManifestEntry fallback; fallback.resource_id = ResourceId{fallbackId}; fallback.resource_kind = ResourceKind::kFont;
  fallback.resource_revision = 1; fallback.content_hash = "sha256:" + std::string(text::kNotoSha256); fallback.byte_length = cjk.size();
  fallback.decode_version = 1; fallback.layout_version = 1; fallback.metadata = {8, 1, 16, 1, 24, 1};
  manifest.entries = {primary, fallback}; manifest.manifest_revision = 1; assert(core.bindManifest(manifest, 13));
  auto& owner = core.qualificationRuntime();
  TextStyle style; style.font_resource_id = primary.resource_id; style.font_size = 16; style.weight = 400; style.color = {0, 0, 0, 1};
  RichTextContent content; content.layout = RichTextLayout{120};
  content.document.paragraphs = {{id(51), {ParagraphAlignment::kLeft, 1, 0, 0},
      {{"Canvas \xe6\x98\xaf mixed glyph text and more words for wrapping", style}}}};
  ObjectRecord object; object.id = id(52); object.kind = ObjectKind::kRichText; object.kind_version = 2;
  object.placement.order_key = OrderKey({1}); object.content = content;
  const Operation insert{OperationId{id(53)}, core.documentId(), 1, 1, InsertObjectsOp{{object}}};
  assert(core.applyExternalOperation(insert, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied);
  auto tokenPrimary = core.currentResourceToken(primary.resource_id.value), tokenFallback = core.currentResourceToken(fallback.resource_id.value);
  assert(tokenPrimary && tokenFallback);
  auto initial = owner.captureSemanticReadView(); assert(initial && initial->isCurrent() && initial->designStateStatus() == DesignStateReadStatus::kAbsent);
  const auto initialBasis = FrameReadBasis{*initial->documentId(), initial->generation(), *initial->resourceEpoch(), *initial->manifestRevision()};
  assert(!measureScopedFrameText(core, owner, *initial, object.id, 120, initialBasis));
  assert(core.publishResource(*tokenPrimary, latin)); assert(!initial->isCurrent()); assert(core.ownerPump());
  auto waiting = owner.captureSemanticReadView(); assert(waiting && waiting->isCurrent());
  const auto waitingBasis = FrameReadBasis{*waiting->documentId(), waiting->generation(), *waiting->resourceEpoch(), *waiting->manifestRevision()};
  assert(!measureScopedFrameText(core, owner, *waiting, object.id, 120, waitingBasis));
  assert(core.publishResource(*tokenFallback, cjk)); assert(!waiting->isCurrent()); assert(core.ownerPump());
  auto view = owner.captureSemanticReadView(); assert(view && view->isCurrent());
  const auto basis = FrameReadBasis{*view->documentId(), view->generation(), *view->resourceEpoch(), *view->manifestRevision()};
  const auto paint = core.withSemanticTextResources(*view, [&](auto& service, const auto&) {
    auto snapshot = service.resolve(object.id, content); assert(snapshot && snapshot->diagnostics.empty() && !snapshot->runs.empty());
    return snapshot->digest;
  }); assert(paint);
  const auto wide = measureScopedFrameText(core, owner, *view, object.id, 120, basis);
  const auto narrow = measureScopedFrameText(core, owner, *view, object.id, 40, basis);
  assert(wide && narrow && narrow->height > wide->height && wide->fonts.size() >= 2);
  bool sawPrimary = false, sawFallback = false;
  for (const auto& f : wide->fonts) { if (f.id == primary.resource_id && f.glyphCount > 0) sawPrimary = true; if (f.id == fallback.resource_id && f.collectionIndex == 1 && f.glyphCount > 0) sawFallback = true; }
  assert(sawPrimary && sawFallback);
  const auto paintAfter = core.withSemanticTextResources(*view, [&](auto& service, const auto&) { return service.resolve(object.id, content)->digest; });
  assert(paintAfter && *paintAfter == *paint);
  assert(!measureScopedFrameText(core, owner, *view, object.id, 0, basis));
  runtime::RuntimeCompositionCore other; assert(other.open() && other.bindSurface(256, 256));
  auto otherView = other.qualificationRuntime().captureSemanticReadView(); assert(otherView);
  assert(!measureScopedFrameText(core, owner, *otherView, object.id, 120, basis));
  assert(core.publishResource(*tokenPrimary, latin)); assert(!view->isCurrent());
  assert(!measureScopedFrameText(core, owner, *view, object.id, 120, basis));
}
