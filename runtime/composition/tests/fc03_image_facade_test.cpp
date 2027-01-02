#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/runtime_facade.hpp"

#include "canvas/render/image_resource.hpp"
#include "canvas/text/text_layout.hpp"

#include "canvas/ink/brush_package_catalog.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
#include <limits>

#ifndef FC03_FIXTURE_ROOT
#error FC03_FIXTURE_ROOT must be provided by the test target
#endif

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
 public:
  static const auto& scene(interaction::CanvasEditingRuntime& editor) {
    return editor.sceneCoordinator_->runtimeScene();
  }
  static auto layouts(interaction::CanvasEditingRuntime& editor) {
    return editor.textLayoutService_->metrics();
  }
  static void discardPixels(interaction::CanvasEditingRuntime& editor) {
    editor.skiaRenderer_.clearRenderCache();
  }
  static bool caughtUp(interaction::CanvasEditingRuntime& editor) {
    return editor.presentedSemanticGeneration_ == editor.semanticGeneration();
  }
  static auto& images(interaction::CanvasEditingRuntime& editor) { return *editor.imageResolver_; }
  static auto work(interaction::CanvasEditingRuntime& editor) { return editor.skiaRenderer_.renderCacheWork(); }
  static auto clears(interaction::CanvasEditingRuntime& editor) {
    return std::array{editor.skiaRenderer_.renderCacheWork().fullClears,
        editor.previewRenderer_.renderCacheWork().fullClears, editor.textLayoutService_->metrics().fontClears};
  }
  static auto fillBudget(interaction::CanvasEditingRuntime& editor) {
    auto& renderer = editor.skiaRenderer_;
    return renderer.reserveCpuPendingMetadata(
        renderer.renderCacheOptions().sharedMaxBytes - renderer.managedResourceBytes());
  }
  static auto epoch(const interaction::CanvasEditingRuntime& editor) { return editor.presentationResourceEpoch_; }
  static bool enableQueue(runtime::RuntimeCompositionCore& owner) {
    return owner.qualificationRuntime().bindPendingErase(owner.cpuWorkerBasis(), 1);
  }
};
}  // namespace canvas::ink_playground

namespace {
std::vector<std::uint8_t> readFixture(const char* name) {
  std::ifstream file(std::string(FC03_FIXTURE_ROOT) + "/" + name,
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// One-pixel RGB and RGBA files keep the extent constant while varying the
// digest and the actual decoded alpha. RGB is provably opaque to SkCodec.
const std::vector<std::uint8_t> redPng{
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
    8,2,0,0,0,144,119,83,222,0,0,0,12,73,68,65,84,120,156,99,248,207,192,0,0,
    3,1,1,0,201,254,146,239,0,0,0,0,73,69,78,68,174,66,96,130};
const std::vector<std::uint8_t> bluePng{
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
    8,2,0,0,0,144,119,83,222,0,0,0,12,73,68,65,84,120,156,99,96,96,248,15,0,
    1,3,1,0,8,137,194,236,0,0,0,0,73,69,78,68,174,66,96,130};
const std::vector<std::uint8_t> halfRedPng{
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
    8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,208,0,0,
    4,129,1,128,44,85,206,176,0,0,0,0,73,69,78,68,174,66,96,130};
const std::vector<std::uint8_t> splitPng{
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,
    8,2,0,0,0,123,64,232,221,0,0,0,13,73,68,65,84,120,156,99,248,207,0,4,255,1,
    7,0,1,255,226,35,158,89,0,0,0,0,73,69,78,68,174,66,96,130};

void verifyRetiredImageNotification() {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(128, 128));
  auto& editor = owner.qualificationRuntime();
  semantic::ResourceManifest manifest;
  manifest.manifest_revision = 1;
  const semantic::ResourceId retired{foundation::ObjectId::fromUint64(77)};
  const semantic::ResourceId retained{foundation::ObjectId::fromUint64(78)};
  for (const auto id : {retired, retained}) {
    manifest.entries.push_back({id, semantic::ResourceKind::kImage, 1,
        "sha256:b1ff9c8ea3a780bad09b346c423d2d0e46815926879b18e841d928376a946640",
        redPng.size(), 1, 0, {8, 1, 16, 1, 24, 1, 32, 1}});
  }
  assert(owner.bindManifest(manifest, 42));
  const auto old = owner.currentResourceToken(retired.value);
  assert(old && owner.publishResource(*old, redPng));
  assert(owner.publishResource(retained.value, redPng));
  assert(owner.readback().pendingNotifications == 2);
  const auto clears = Access::clears(editor);
  semantic::UpdateResourceManifestOp remove{};
  remove.expected_manifest_revision = manifest.manifest_revision;
  remove.removes.push_back(retired);
  remove.expectations.push_back({retired, semantic::ResourceExpectationState::kActive, 1});
  const semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(801)},
      editor.documentId(), 1, 1, remove};
  assert(owner.applyExternalOperation(op, semantic::ApplySource::kRemoteSync).disposition ==
         semantic::ApplyDisposition::kApplied);
  assert(owner.ownerPump() && !owner.readback().pendingNotifications);
  assert(Access::clears(editor) == clears);
  assert(!owner.resourceReceipt(retired.value) && !owner.currentResourceToken(retired.value));
  assert(!owner.readResourceBytes(*old) && !owner.publishResource(*old, redPng));
  const auto valid = owner.resourceReceipt(retained.value);
  assert(valid && valid->state == runtime::ResourceBindingState::kBytesValidated);
  assert(owner.readResourceBytes(valid->token) == redPng);
  assert(owner.close());
}

void verifyMissingBeforeManifest(bool queued) {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::ImageImportRequest request;
  request.bytes = redPng;
  request.width = request.height = 64;
  request.transform.tx = request.transform.ty = 32;
  auto render = [](runtime::RuntimeCompositionCore& owner) {
    assert(owner.headlessOwnerPump() && owner.clearLocalSelection());
    runtime::RuntimeFrameOpportunity frame;
    assert(owner.serviceFrameOpportunity(true, frame) && frame.canonicalWork);
    std::vector<std::uint8_t> pixels(128 * 128 * 4);
    assert(owner.readCanonicalRgba(pixels));
    assert(owner.receivePlatformPresented({*frame.canonicalWork, render::PresentOutcome::kPresented,
        render::PresentEvidenceKind::kPlatformQualified, {}}));
    return pixels;
  };
  runtime::RuntimeCompositionCore source;
  assert(source.open() && source.bindSurface(128, 128) && source.setPlatformPresentationDeferred(true));
  const auto first = source.controlFacade().importImage(request);
  assert(first.state == runtime::ImageCommandState::kApplied);
  const auto correct = render(source);
  assert(source.close());

  // A remote Insert can precede the manifest. Its blank pixels are not
  // equivalent to a subsequent insertion of the same fully opaque image.
  runtime::RuntimeCompositionCore receiver;
  assert(receiver.open() && receiver.bindSurface(128, 128) && receiver.setPlatformPresentationDeferred(true));
  auto& editor = receiver.qualificationRuntime();
  semantic::ObjectRecord object{};
  object.id = foundation::ObjectId::fromUint64(65000);
  object.kind = semantic::ObjectKind::kImage;
  object.kind_version = 1;
  object.placement.order_key = semantic::OrderKey({1});
  object.transform = request.transform;
  object.content = first.content;
  const semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(65001)},
      editor.documentId(), 1, 1, semantic::InsertObjectsOp{{object}}};
  assert(receiver.applyExternalOperation(op, semantic::ApplySource::kRemoteSync).disposition ==
         semantic::ApplyDisposition::kApplied);
  assert(render(receiver) != correct);
  const auto clears = Access::clears(editor);
  if (queued) assert(Access::enableQueue(receiver));
  const auto added = receiver.controlFacade().importImage(request);
  assert(added.state == (queued ? runtime::ImageCommandState::kPending : runtime::ImageCommandState::kApplied));
  assert(render(receiver) == correct);
  assert(receiver.semanticObjectCount() == 2);
  assert(receiver.notifyResource(first.content.resource_id.value) && render(receiver) == correct);
  assert(editor.undo() && render(receiver) == correct);
  assert(Access::clears(editor) == clears);
  assert(receiver.close());
}


int renderBoard(canvas::runtime::RuntimeCompositionCore& owner) {
  using namespace canvas;
  assert(owner.headlessOwnerPump() && owner.clearLocalSelection());
  for (int i = 0; i < 10000; ++i) {
    runtime::RuntimeFrameOpportunity frame;
    assert(owner.serviceFrameOpportunity(true, frame));
    if (!frame.canonicalWork) continue;
    assert(owner.receivePlatformPresented({*frame.canonicalWork, render::PresentOutcome::kPresented,
        render::PresentEvidenceKind::kPlatformQualified, {}}));
    assert(owner.ownerPump() && owner.pendingLocalValue().intents.empty());
    assert(ink_playground::InkPlaygroundHistoryTestAccess::caughtUp(owner.qualificationRuntime()));
    return i + 1;
  }
  std::abort();
}

enum class InkFixture { kIndependent, kTranslated, kGrouped };

void verifyFirstAndLastImage(bool queued, InkFixture fixture) {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(256, 256) && owner.setPlatformPresentationDeferred(true));
  auto& editor = owner.qualificationRuntime();
  const auto brush = ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 7);
  assert(brush && brush.package.compactConfig && brush.package.compactConfig->algorithmVersion == 4);
  semantic::InsertObjectsOp add{};
  const auto parent = foundation::ObjectId::fromUint64(9000);
  if (fixture == InkFixture::kGrouped) {
    semantic::ObjectRecord group;
    group.id = parent;
    group.kind = semantic::ObjectKind::kGroup;
    group.kind_version = 1;
    group.placement.order_key = semantic::OrderKey({1});
    group.content = semantic::GroupContent{};
    add.objects.push_back(group);
  }
  // Exceed residency with distinct, entirely visible ink. Every body,
  // including its AA fringe and end caps, is far from the 16px corner.
  constexpr int strokes = 600;
  for (int i = 0; i < strokes; ++i) {
    semantic::ObjectRecord stroke;
    stroke.id = foundation::ObjectId::fromUint64(120000 + i);
    stroke.kind = semantic::ObjectKind::kVectorStroke;
    stroke.kind_version = 3;
    stroke.placement.order_key = semantic::OrderKey(
        {2, static_cast<std::uint8_t>(i / 254 + 1), static_cast<std::uint8_t>(i % 254 + 1)});
    if (i == 0 && fixture == InkFixture::kTranslated) stroke.transform.tx = 1;
    if (i == 0 && fixture == InkFixture::kGrouped) stroke.placement.parent_id = parent;
    semantic::CompactStrokeContent body;
    body.stroke.config = *brush.package.compactConfig;
    body.stroke.seed = 8000 + i;
    const float x = 70.f + i % 137, y = 70.f + i / 137;
    body.stroke.knots = {{x, y, 32768}, {x + 3, y + 5, 32768}, {x + 7, y, 32768}};
    stroke.content = std::move(body);
    add.objects.push_back(std::move(stroke));
  }
  const semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(12000001)},
      editor.documentId(), 1, 1, std::move(add)};
  assert(owner.applyExternalOperation(op, semantic::ApplySource::kRemoteSync).disposition ==
         semantic::ApplyDisposition::kApplied);
  if (queued) assert(Access::enableQueue(owner));
  const auto pixels = [&] {
    renderBoard(owner);
    std::vector<std::uint8_t> rgba(256 * 256 * 4);
    assert(owner.readCanonicalRgba(rgba));
    return rgba;
  };
  const auto original = pixels();
  runtime::ImageImportRequest request;
  request.bytes = redPng;
  request.width = request.height = 16;
  request.transform.tx = request.transform.ty = 8;
  const auto check = [&](auto action, bool inserting) {
    const auto before = Access::work(editor);
    const auto clears = Access::clears(editor);
    action();
    const auto actual = pixels();
    const auto after = Access::work(editor);
    assert(Access::clears(editor) == clears);
    assert((actual != original) == inserting);
    Access::discardPixels(editor);
    assert(actual == pixels());
    if (fixture == InkFixture::kIndependent) {
      assert(after.rasterImageRepairs == before.rasterImageRepairs + 1);
      assert(after.rasterImageCulls - before.rasterImageCulls >= strokes);
      assert(after.rasterizedGroups - before.rasterizedGroups <= (inserting ? 1U : 0U));
    } else {
      assert(after.rasterImageRepairs == before.rasterImageRepairs);
    }
  };
  check([&] {
    const auto receipt = owner.controlFacade().importImage(request);
    assert(receipt.state == (queued ? runtime::ImageCommandState::kPending : runtime::ImageCommandState::kApplied));
  }, true);
  check([&] { assert(editor.undo()); }, false);
  check([&] { assert(editor.redo()); }, true);
  assert(owner.close());
}

// The regular gate uses a small visible fixture. The optional image-board run
// keeps the same viewport and adds off-screen strokes to exercise publication
// on a large document. Capture imports and navigation in separate intervals.
void verifyImageBoard(bool queued, int strokes, bool dense = false) {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  constexpr int side = 256;
  const auto visible = static_cast<std::uint64_t>(dense ? strokes : 70);
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(side, side) && owner.setPlatformPresentationDeferred(true));
  auto& editor = owner.qualificationRuntime();
  semantic::ResourceManifest manifest;
  auto bytes = readFixture("../../../assets/fonts/imported/NotoSansLatin/NotoSans-Latin-Regular.ttf");
  const semantic::ResourceId font{foundation::ObjectId::fromUint64(500)};
  manifest.entries.push_back({font, semantic::ResourceKind::kFont, 1,
      "sha256:bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905",
      bytes.size(), 1, 1, {8, 1, 16, 0, 24, 1}});
  assert(owner.bindManifest(manifest, 1));
  assert(owner.publishResource(font.value, std::move(bytes)) && owner.ownerPump());
  semantic::TextStyle style;
  style.font_resource_id = font;
  style.font_size = 13;
  style.weight = 400;
  style.color = {0, 0, 0, 1};
  semantic::Paragraph paragraph;
  paragraph.id = foundation::ObjectId::fromUint64(511);
  paragraph.style.alignment = semantic::ParagraphAlignment::kLeft;
  paragraph.style.line_height = 1.2;
  paragraph.runs = {{"Image test", style}};
  semantic::RichTextContent caption;
  caption.document.paragraphs = {paragraph};
  semantic::ObjectRecord label;
  label.id = foundation::ObjectId::fromUint64(510);
  label.kind = semantic::ObjectKind::kRichText;
  label.kind_version = 1;
  label.placement.order_key = semantic::OrderKey({1});
  label.transform.tx = 42;
  label.transform.ty = 36;
  label.content = caption;
  semantic::InsertObjectsOp add{{label}};
  const char* profiles[]{"round-handdrawn", "highlighter-compact-v1", "fountain-pen-v1",
      "crayon-wax-v1", "chalk-compact-v1", "pencil-compact-v1", "watercolor-lite-v1"};
  const unsigned revisions[]{7, 1, 10, 8, 6, 4, 4};
  std::vector<foundation::InkBrushConfig> brushes;
  for (int i = 0; i < 7; ++i) {
    const auto loaded = ink::BrushPackageCatalog{}.loadDefault(profiles[i], revisions[i]);
    assert(loaded && loaded.package.compactConfig);
    brushes.push_back(*loaded.package.compactConfig);
  }
  for (int i = 0; i < strokes; ++i) {
    semantic::ObjectRecord stroke;
    stroke.kind = semantic::ObjectKind::kVectorStroke;
    stroke.kind_version = 3;
    stroke.placement.order_key = semantic::OrderKey(
        {2, static_cast<std::uint8_t>(i / 254 + 1), static_cast<std::uint8_t>(i % 254 + 1)});
    stroke.id = foundation::ObjectId::fromUint64(120000 + i);
    semantic::CompactStrokeContent body;
    body.stroke.config = brushes[i % 7];
    body.stroke.seed = 8000 + i;
    if (dense) {
      // Hold the 70 intersecting strokes fixed. All remaining ink is on
      // distant rows, including brush width, blending and AA support.
      const float x = i < 70 ? 118.f + i % 12 : 40.f + i % 137;
      const float y = i < 70 ? 105.f + i % 7 : 173.f + i % 32;
      body.stroke.knots = {{x, y, 32768}, {x + 3, y + 5, 32768}, {x + 7, y, 32768}};
    } else {
      const float x = i < 70 ? 50.f : 500.f + i;
      const float y = i < 7 ? 112.f + i : 173.f + i % 32;
      body.stroke.knots = {{x, y, 32768}, {x + 58, y + 5, 32768}, {x + 124, y, 32768}};
    }
    stroke.content = std::move(body);
    add.objects.push_back(std::move(stroke));
  }
  semantic::Operation op{semantic::OperationId{foundation::ObjectId::fromUint64(12000001)},
      editor.documentId(), 1, 1, std::move(add)};
  assert(owner.applyExternalOperation(op, semantic::ApplySource::kRemoteSync).disposition ==
         semantic::ApplyDisposition::kApplied);
  if (queued) assert(Access::enableQueue(owner));
  const auto render = [&] { return renderBoard(owner); };
  const auto pixels = [&] {
    std::vector<std::uint8_t> rgba(side * side * 4);
    assert(owner.readCanonicalRgba(rgba));
    return rgba;
  };
  (void)render();
  const auto& scene = Access::scene(editor);
  const auto snapshot = scene.find(label.id)->textLayout;
  assert(snapshot && !snapshot->fonts.empty() && snapshot->diagnostics.empty());
  auto previous = pixels();
  runtime::ImageImportRequest request;
  request.mimeType = "image/png";
  request.width = request.height = 44;
  request.transform.tx = 112;
  request.transform.ty = 84;
  foundation::ObjectId last;
  semantic::ResourceId imported;
  bool originalView = true;
  const auto step = [&](std::string_view name, const std::vector<std::uint8_t>* content, auto action,
                        bool imageEdit = false) {
    const auto before = Access::work(editor);
    const auto clears = Access::clears(editor);
    const auto layout = Access::layouts(editor);
    const auto records = scene.publicationWork();
    const auto old = scene.records();
    const auto start = std::chrono::steady_clock::now();
    if (content) {
      request.bytes = *content;
      const auto r = owner.controlFacade().importImage(request);
      last = r.objectId;
      imported = r.content.resource_id;
      assert(r.state == (queued ? runtime::ImageCommandState::kPending : runtime::ImageCommandState::kApplied));
    } else action();
    const auto frames = render();
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto after = Access::work(editor);
    const auto end = Access::clears(editor);
    const auto now = Access::layouts(editor);
    const auto changes = scene.publicationWork().materializationRecords - records.materializationRecords;
    const auto actual = pixels();
    int reused = 0;
    for (const auto& record : old) {
      if (record.kind != semantic::ObjectKind::kVectorStroke) continue;
      const auto* next = scene.find(record.objectId);
      if (next && next->content.shared() == record.content.shared() &&
          next->geometryChunks.storage() == record.geometryChunks.storage() &&
          next->geometryIndex == record.geometryIndex) ++reused;
    }
    int changed = 0;
    for (int pixel = 0; pixel < side * side; ++pixel) {
      const int i = pixel * 4;
      if (std::equal(actual.begin() + i, actual.begin() + i + 4, previous.begin() + i)) continue;
      ++changed;
      if (originalView && (content || imageEdit)) {
        const int x = pixel % side, y = pixel / side;
        assert(x >= request.transform.tx && x < request.transform.tx + request.width &&
               y >= request.transform.ty && y < request.transform.ty + request.height);
      }
    }
    const auto repairs = after.rasterImageRepairs - before.rasterImageRepairs;
    const auto culled = after.rasterImageCulls - before.rasterImageCulls;
    const auto hits = after.inkPixelHits - before.inkPixelHits;
    const auto raster = after.rasterizedGroups - before.rasterizedGroups;
    // Outside the measurement interval, discard every renderer pixel and
    // geometry cache. Render the same document and camera cold, including ink.
    Access::discardPixels(editor);
    (void)render();
    const auto cold = pixels();
    std::cout << "board=" << strokes << " queued=" << queued << " step=" << name
        << " ms=" << ms << " frames=" << frames << " rendererClears=" << end[0] - clears[0] + end[1] - clears[1]
        << " fontClears=" << end[2] - clears[2] << " layoutBuilds=" << now.objectLayouts - layout.objectLayouts
        << " layoutSame=" << (scene.find(label.id)->textLayout == snapshot)
        << " geometrySame=" << reused << " projected=" << changes << " inkPixelsReused=" << hits
        << " repairs=" << repairs << " culled=" << culled
        << " repairPixels=" << after.rasterImagePixels - before.rasterImagePixels
        << " raster=" << raster << " direct=" << after.directGroups - before.directGroups
        << " bodyBuilds=" << after.preparedBodyBuilds - before.preparedBodyBuilds
        << " changedPixels=" << changed << " coldEqual=" << (actual == cold) << std::endl;
    assert(actual == cold);
    if (name == "stable") assert(changed == 0 && repairs == 0);
    if (content || imageEdit) {
      assert(end == clears);
      assert(now.objectLayouts == layout.objectLayouts && scene.find(label.id)->textLayout == snapshot);
      assert(reused == strokes && changes <= 1);
      // The pre-repair stream rebuilt all nonresident strokes (488 for
      // 1000 visible strokes) even though the global clear count was zero.
      assert(raster < 70 && after.directGroups - before.directGroups < 70);
      assert((changed == 0) == (name == "same"));
      assert(hits + culled >= visible);
      if (dense) {
        assert(repairs == 1 && culled >= visible - 70);
        assert(after.rasterImagePixels - before.rasterImagePixels < side * side);
      }
    }
    previous = actual;
  };
  const auto insert = [&](const char* name, const auto& png) { step(name, &png, [] {}); };
  const auto pan = [&] { assert(editor.applyViewportNavigation({interaction::ViewportNavigationKind::kWheelPan, 8, -6})); };
  step("stable", nullptr, [] {});
  insert("cold", redPng);
  const auto redResource = imported;
  insert("same", redPng);
  insert("different", bluePng);
  const auto blueResource = imported;
  insert("half", halfRedPng);
  insert("half-again", halfRedPng);
  // A second reference lives on the right. Replacing the left one
  // reveals the blue layer below it and must preserve every pixel outside.
  request.transform.tx = 40;
  insert("underlay", bluePng);
  insert("front", redPng);
  const auto front = last;
  request.transform.tx = 176;
  insert("shared", redPng);
  request.transform.tx = 40;
  const auto shared = previous;
  step("replace", nullptr, [&] {
    runtime::ImageReplaceRequest change;
    change.objectId = front;
    change.bytes = halfRedPng;
    assert(owner.controlFacade().replaceImage(change).state == runtime::ImageCommandState::kApplied);
  }, true);
  const auto blend = previous;
  const int center = 4 * (92 * side + 58);
  assert(blend[center] >= 126 && blend[center] <= 129 && blend[center + 2] >= 126);
  step("undo", nullptr, [&] { assert(editor.undo()); }, true);
  assert(previous == shared);
  step("redo", nullptr, [&] { assert(editor.redo()); }, true);
  assert(previous == blend);
  request.transform.tx = 112;
  originalView = false;
  step("zoom", nullptr, [&] { assert(editor.setViewportZoomAt(1.125f, 128, 128)); });
  step("stable", nullptr, [] {});
  insert("post-zoom", bluePng);
  step("pan", nullptr, pan);
  step("stable", nullptr, [] {});
  insert("post-pan", redPng);
  step("combined", nullptr, [&] { pan(); assert(editor.setViewportZoomAt(1.05f, 128, 128)); });
  step("stable", nullptr, [] {});
  insert("post-combined", bluePng);
  request.transform.tx += 20;
  insert("translated", bluePng);
  // Extend beyond the blue rectangles already present to the left.
  request.transform.c = .35;
  insert("skewed", bluePng);
  request.transform.c = 0;
  request.sourceRect = semantic::NormalizedRect{0, 0, .5, 1};
  insert("left-crop", splitPng);
  request.sourceRect = semantic::NormalizedRect{.5, 0, .5, 1};
  insert("right-crop", splitPng);
  request.sourceRect.reset();
  insert("intervening-red", redPng);
  insert("reordered-blue", bluePng);

  // Retire a resource used by multiple images. The arrival uses the
  // same semantic generation, so relying only on Insert damage is unsafe.
  auto manifestUpdate = owner.resources().manifest;
  const auto oldToken = owner.currentResourceToken(redResource.value);
  const auto* blueEntry = owner.resources().find(blueResource.value);
  assert(oldToken && blueEntry);
  for (auto& entry : manifestUpdate.entries) {
    if (entry.resource_id != redResource) continue;
    entry.content_hash = blueEntry->content_hash;
    entry.byte_length = blueEntry->byte_length;
    ++entry.resource_revision;
  }
  ++manifestUpdate.manifest_revision;
  step("retire-shared", nullptr, [&] {
    assert(owner.bindManifest(manifestUpdate, 2));
    assert(!owner.publishResource(*oldToken, redPng));
  }, true);
  step("late-shared", nullptr, [&] {
    const auto current = owner.currentResourceToken(redResource.value);
    assert(current && owner.publishResource(*current, bluePng) && owner.ownerPump());
  }, true);

  // Do not admit a stale image plane after a surface change, or when
  // a second edit outside the image arrived since the previous display.
  const auto fallback = [&](const char* reason) {
    const auto prior = Access::work(editor);
    const auto result = owner.controlFacade().importImage(request);
    assert(result.state == (queued ? runtime::ImageCommandState::kPending : runtime::ImageCommandState::kApplied));
    (void)render();
    const auto current = pixels();
    assert(Access::work(editor).rasterImageRepairs == prior.rasterImageRepairs);
    Access::discardPixels(editor);
    (void)render();
    assert(current == pixels());
    std::cout << "fallback=" << reason << " queued=" << queued << " coldEqual=1" << std::endl;
  };
  request.bytes = halfRedPng;
  assert(owner.resizeSurface(side + 1, side) && owner.resizeSurface(side, side));
  fallback("surface");
  foundation::InkBrushConfig pen;
  pen.size = 4;
  pen.color = {.1, .2, .8, 1};
  const std::vector<ink::BrushSample> mark{
      {42, 64, .5, true, 1, 1000000, true, false},
      {55, 69, .5, true, 2, 9000000, true, false},
      {82, 64, .5, true, 3, 17000000, true, true}};
  assert(editor.submitProgrammaticStroke(pen, mark));
  fallback("unpresented-stroke");
  assert(owner.close());
}

void verifyImageReuse(bool queued) {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(256, 256));
  auto& editor = owner.qualificationRuntime();
  auto& images = Access::images(editor);
  auto& facade = owner.controlFacade();
  if (queued) assert(Access::enableQueue(owner));
  const auto epoch = Access::epoch(editor);
  const auto clears = Access::clears(editor);
  runtime::ImageImportRequest request;
  request.bytes = readFixture("../../fixtures/g47/image-stripes.png");
  request.mimeType = "image/png";
  request.width = request.height = 80;
  request.transform.tx = request.transform.ty = 80;
  const auto original = request.bytes;
  if (queued) {
    const auto used = owner.renderCacheUsage();
    auto pressure = Access::fillBudget(editor);
    assert(pressure);
    assert(facade.importImage(request).reason == runtime::ImageFailureReason::kResourceRejected);
    assert(images.decodeCount() == 0 && owner.semanticObjectCount() == 0);
    assert(owner.resources().manifest.entries.empty() && owner.pendingLocalValue().intents.empty());
    pressure.reset();
    assert(owner.renderCacheUsage() == used);
  }
  const auto first = facade.importImage(request);
  assert(first.state == (queued ? runtime::ImageCommandState::kPending : runtime::ImageCommandState::kApplied));
  const auto id = first.content.resource_id;
  auto preview = images.resolve(id);
  assert(preview->state == render::ImageResourceState::kReady);
  request.bytes.clear();  // Caller storage need not outlive admission.
  assert(owner.headlessOwnerPump() && owner.semanticObjectCount() == 1);
  const auto token = owner.currentResourceToken(id.value);
  assert(token && owner.readResourceBytes(*token) == original);
  const auto receipt = owner.resourceReceipt(id.value);
  assert(receipt && receipt->state == runtime::ResourceBindingState::kBytesValidated);
  assert(owner.imageResourceDecodeReady(id.value));
  const auto committed = images.resolve(id);
  assert(committed->rgba.data() == preview->rgba.data());
  assert(!committed->pendingLease && bool(preview->pendingLease) == queued);
  assert(committed->generation == receipt->providerGeneration);
  request.bytes = original;
  const auto second = facade.importImage(request);
  assert(second.state == first.state && first.objectId != second.objectId);
  assert(second.content.resource_id == id);
  assert(owner.headlessOwnerPump() && owner.semanticObjectCount() == 2);
  assert(owner.resources().manifest.entries.size() == 1);
  assert(owner.imageResourceDecodeReady(id.value));
  assert(images.decodeCount() == 1);
  assert(owner.resourceReceipt(id.value)->providerGeneration == receipt->providerGeneration);
  assert(Access::epoch(editor) == epoch && Access::clears(editor) == clears);
  const auto generation = owner.readback().semanticGeneration;
  request.mimeType = "image/jpeg";
  assert(facade.importImage(request).reason == runtime::ImageFailureReason::kMimeMismatch);
  request.mimeType = "image/png";
  request.bytes.resize(40);  // PNG header alone does not prove valid pixels.
  assert(facade.importImage(request).reason == runtime::ImageFailureReason::kDecodeFailed);
  assert(!owner.publishResource(*token, request.bytes));
  assert(owner.readResourceBytes(*token) == original);
  assert(owner.readback().semanticGeneration == generation);
  assert(owner.semanticObjectCount() == 2 && owner.resources().manifest.entries.size() == 1);
  assert(owner.pendingLocalValue().intents.empty());
  if (queued) {
    request.bytes = readFixture("fc03-red.jpg");
    request.mimeType = "image/jpeg";
    const auto a = facade.importImage(request);
    const auto b = facade.importImage(request);
    assert(a.state == runtime::ImageCommandState::kPending && b.state == a.state);
    assert(a.content.resource_id == b.content.resource_id && a.objectId != b.objectId);
    const auto held = images.resolve(a.content.resource_id);
    const auto decodes = images.decodeCount();
    assert(owner.headlessOwnerPump() && owner.headlessOwnerPump());
    assert(owner.semanticObjectCount() == 4 && owner.pendingLocalValue().intents.empty());
    assert(images.resolve(a.content.resource_id)->rgba.data() == held->rgba.data());
    assert(!images.pending(a.content.resource_id) && images.decodeCount() == decodes);
  }
  assert(Access::clears(editor) == clears);
  assert(preview->state == render::ImageResourceState::kReady && !preview->rgba.empty());
  assert(owner.close());
}

void verifyLateImage() {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(256, 256) && Access::enableQueue(owner));
  auto& editor = owner.qualificationRuntime();
  auto& resolver = Access::images(editor);
  const auto baseline = owner.renderCacheUsage();
  runtime::ImageImportRequest request;
  request.bytes = readFixture("../../fixtures/g47/image-stripes.png");
  const auto queued = owner.controlFacade().importImage(request);
  assert(queued.state == runtime::ImageCommandState::kPending);
  const auto id = queued.content.resource_id;
  const std::weak_ptr<const render::DecodedImage> preview = resolver.resolve(id);

  // An external binding supplants the queued preview before its FIFO turn.
  const auto jpeg = readFixture("fc03-red.jpg");
  semantic::ResourceManifest manifest;
  manifest.manifest_revision = 1;
  manifest.entries.push_back({id, semantic::ResourceKind::kImage, 1,
      "sha256:1df3a19acd973f85c4470dec6266fbc668cee8221e30cde2bae66d04decc0a5c",
      jpeg.size(), 1, 0, {8, 1, 16, 1, 24, 1, 32, 1}});
  assert(owner.bindManifest(manifest, 18));
  const auto token = owner.currentResourceToken(id.value);
  assert(token && owner.publishResource(*token, jpeg) && owner.headlessOwnerPump());
  assert(owner.pendingLocalValue().intents.empty() && !resolver.pending(id));
  assert(owner.resources().manifest == manifest && owner.readResourceBytes(*token) == jpeg);
  assert(resolver.resolve(id)->mimeType == "image/jpeg");
  assert(preview.expired() && owner.renderCacheUsage() == baseline);
  assert(owner.semanticObjectCount() == 0 && !editor.undo());
  assert(owner.close());
}

void verifyImagePixels() {
  using namespace canvas;
  using Access = ink_playground::InkPlaygroundHistoryTestAccess;
  runtime::RuntimeCompositionCore owner;
  assert(owner.open() && owner.bindSurface(256, 256) && owner.setPlatformPresentationDeferred(true));
  auto& editor = owner.qualificationRuntime();
  auto& facade = owner.controlFacade();
  const auto render = [&] {
    assert(owner.clearLocalSelection());
    runtime::RuntimeFrameOpportunity frame;
    assert(owner.serviceFrameOpportunity(true, frame) && frame.canonicalWork);
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    assert(owner.readCanonicalRgba(pixels));
    assert(owner.receivePlatformPresented({*frame.canonicalWork, render::PresentOutcome::kPresented,
        render::PresentEvidenceKind::kPlatformQualified, {}}));
    return pixels;
  };
  foundation::InkBrushConfig brush;
  brush.size = 4;
  brush.color = {.1, .2, .8, 1};
  const std::vector<ink::BrushSample> stroke{
      {15, 190, .5, true, 1, 1000000, true, false},
      {125, 215, .5, true, 2, 9000000, true, false},
      {220, 190, .5, true, 3, 17000000, true, true}};
  assert(editor.submitProgrammaticStroke(brush, stroke));
  const auto before = render();
  const auto ink = Access::work(editor);
  const auto clears = Access::clears(editor);
  runtime::ImageImportRequest request;
  request.bytes = readFixture("fc03-red.jpg");
  request.width = request.height = 60;
  request.transform.tx = request.transform.ty = 50;
  const auto insert = [&] {
    const auto receipt = facade.importImage(request);
    assert(receipt.state == runtime::ImageCommandState::kApplied);
    return receipt;
  };
  const auto first = insert();
  const auto opaque = render();
  assert(opaque != before);
  const auto work = Access::work(editor);
  assert(work.hits > ink.hits && work.rasterizedGroups == ink.rasterizedGroups + 1);
  assert(std::equal(before.begin() + 160 * 256 * 4, before.end(), opaque.begin() + 160 * 256 * 4));
  assert(Access::clears(editor) == clears);
  for (int i = 0; i < 4; ++i) {
    insert();
    assert(render() == opaque);
    assert(Access::clears(editor) == clears && Access::images(editor).decodeCount() == 1);
  }
  assert(owner.semanticObjectCount() == 6);
  for (int i = 0; i < 4; ++i) {
    assert(editor.undo());
    assert(render() == opaque);
  }
  assert(owner.semanticObjectCount() == 2);
  for (int i = 0; i < 4; ++i) {
    assert(editor.redo());
    assert(render() == opaque);
  }
  assert(owner.semanticObjectCount() == 6);

  // A changed transform and a translucent repeat both require a new paint.
  request.transform.tx = 150;
  request.bytes = halfRedPng;
  const auto alpha = insert();
  const auto one = render();
  const auto upper = insert();
  const auto two = render();
  const auto green = 4 * (256 * 80 + 180) + 1;
  assert(one[green] < 150 && one[green] > 110 && two[green] < one[green]);
  assert(editor.undo() && render() == one);
  assert(editor.redo() && render() == two);
  const auto red = request.bytes;
  request.bytes = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
      8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,96,96,248,223,0,0,
      2,131,1,128,67,187,248,3,0,0,0,0,73,69,78,68,174,66,96,130};
  assert(request.bytes.size() == red.size());
  const auto blue = insert();
  assert(blue.content.resource_id != alpha.content.resource_id);
  assert(render()[green + 1] > two[green + 1]);
  assert(editor.undo() && render() == two);
  assert(Access::clears(editor) == clears);
  request.bytes = red;

  // Replacing one of two shared references must leave the lower image intact.
  runtime::ImageReplaceRequest replace;
  replace.objectId = upper.objectId;
  replace.bytes = readFixture("fc03-red.jpg");
  const auto replaced = facade.replaceImage(replace);
  assert(replaced.state == runtime::ImageCommandState::kApplied);
  assert(replaced.content.resource_id == first.content.resource_id);
  const auto solidGreen = opaque[4 * (256 * 80 + 80) + 1];
  assert(solidGreen != two[green] && render()[green] == solidGreen);
  assert(editor.undo() && render() == two);
  assert(Access::images(editor).decodeCount() == 3);

  request.transform.ty = 120;
  const auto lower = insert();
  assert(lower.content.resource_id == alpha.content.resource_id);
  const auto secondGreen = 4 * (256 * 150 + 180) + 1;
  assert(render()[secondGreen] == one[green]);

  // Replace the encoding under an existing resource id. A stale completion
  // must not populate the new binding. Both objects must repaint on delivery.
  auto manifest = owner.resources().manifest;
  const auto id = alpha.content.resource_id.value;
  const auto oldToken = owner.currentResourceToken(id);
  assert(oldToken);
  for (auto& entry : manifest.entries) {
    if (entry.resource_id.value != id) continue;
    entry.content_hash = "sha256:1df3a19acd973f85c4470dec6266fbc668cee8221e30cde2bae66d04decc0a5c";
    entry.byte_length = replace.bytes.size();
    ++entry.resource_revision;
  }
  ++manifest.manifest_revision;
  assert(owner.bindManifest(manifest, 42));
  assert(!owner.publishResource(*oldToken, request.bytes));
  assert(render() == opaque);
  const auto current = owner.currentResourceToken(id);
  assert(current && owner.publishResource(*current, replace.bytes) && owner.ownerPump());
  const auto updated = render();
  assert(updated[green] == solidGreen && updated[secondGreen] == solidGreen);
  assert(Access::images(editor).decodeCount() == 4);
  assert(owner.close());
}

void verifyCropPreview() {
  using namespace canvas;
  runtime::RuntimeCompositionCore composition;
  assert(composition.open() && composition.bindSurface(800, 600));
  auto& facade = composition.controlFacade();
  assert(composition.setPlatformPresentationDeferred(true));
  const auto renderPixels = [&] {
    runtime::RuntimeFrameOpportunity frame;
    assert(composition.serviceFrameOpportunity(true, frame));
    std::vector<std::uint8_t> pixels(800 * 600 * 4);
    assert(composition.readCanonicalRgba(pixels));
    assert(frame.canonicalWork);
    assert(composition.receivePlatformPresented({*frame.canonicalWork, render::PresentOutcome::kPresented,
        render::PresentEvidenceKind::kPlatformQualified, {}}));
    return pixels;
  };
  assert(composition.registerSource(87));
  std::uint64_t sequence = 0;
  const auto pointer = [&](input::PointerPhase phase, float x, float y) {
    input::PlatformPointerBatch batch;
    batch.samples.push_back({87, 1, ++sequence, sequence * 1000000,
        x, y, 0, 0, 0, {}, {}, input::SampleProvenance::kConfirmedCurrent, phase});
    assert(composition.submit(batch));
  };
  // A Crop preview must reveal the full source beyond its fixed trim frame,
  // dim only that outside region, and let that visible area pan the source.
  runtime::ImageImportRequest stripe;
  stripe.bytes = readFixture("../../fixtures/g47/image-stripes.png");
  stripe.mimeType = "image/png";
  stripe.width = stripe.height = 100;
  stripe.sourceRect = semantic::NormalizedRect{.5, 0, .5, 1};
  stripe.transform.tx = 250; stripe.transform.ty = 350;
  const auto stripeInserted = facade.importImage(stripe);
  assert(stripeInserted.state == runtime::ImageCommandState::kApplied);
  const auto stripeBefore = renderPixels();
  const auto rgbaAt = [](const auto& pixels, int x, int y) {
    const auto offset = static_cast<std::size_t>((y*800+x)*4);
    return std::array<std::uint8_t,4>{pixels[offset],pixels[offset+1],pixels[offset+2],pixels[offset+3]};
  };
  const std::array<std::uint8_t,4> white{255,255,255,255}, blue{0,0,255,255};
  assert(rgbaAt(stripeBefore,180,400) == white);
  const auto generationBeforeCrop = composition.readback().semanticGeneration;
  auto stripeCrop = facade.beginImageCrop({stripeInserted.objectId});
  assert(stripeCrop.state == runtime::ImageCommandState::kApplied);
  const auto stripePreview = renderPixels();
  const auto outside = rgbaAt(stripePreview,180,400);
  assert(outside[0] > 70 && outside[0] < 200 && outside[1] == 0 && outside[2] == 0 && outside[3] == 255);
  assert(rgbaAt(stripePreview,300,400) == blue);
  assert(rgbaAt(stripePreview,140,400) == white);
  assert(facade.readSelectedImage().content == stripeInserted.content);
  assert(composition.readback().semanticGeneration == generationBeforeCrop);
  pointer(input::PointerPhase::kDown,180,400); // visible source outside the trim frame
  pointer(input::PointerPhase::kMove,230,400);
  pointer(input::PointerPhase::kUp,230,400);
  assert(facade.readImageCrop().content.source_rect->x == .25);
  assert(composition.readback().semanticGeneration == generationBeforeCrop);
  assert(facade.cancelImageCrop(stripeCrop.cropToken).state == runtime::ImageCommandState::kApplied);
  assert(renderPixels() == stripeBefore);
  stripeCrop = facade.beginImageCrop({stripeInserted.objectId});
  assert(stripeCrop.state == runtime::ImageCommandState::kApplied);
  assert(facade.updateImageCrop({stripeCrop.cropToken,{0,0,.25,1},100,100}).state == runtime::ImageCommandState::kApplied);
  const auto narrowPreview = renderPixels();
  assert(rgbaAt(narrowPreview,260,400) == white); // Fit letterbox remains identical to Done
  assert(facade.cancelImageCrop(stripeCrop.cropToken).state == runtime::ImageCommandState::kApplied);
  stripeCrop = facade.beginImageCrop({stripeInserted.objectId});
  assert(stripeCrop.state == runtime::ImageCommandState::kApplied);
  assert(facade.updateImageCrop({stripeCrop.cropToken,{.25,0,.5,1},100,100}).state == runtime::ImageCommandState::kApplied);
  // x=205 is inside the full-source backdrop and outside the selected
  // image's left Connector affordance (center x=222, radius 4).
  const auto beforeDone = rgbaAt(renderPixels(),205,400);
  assert(beforeDone[0] > 70 && beforeDone[0] < 200 && beforeDone[1] == 0 && beforeDone[2] == 0 && beforeDone[3] == 255);
  assert(facade.commitImageCrop(stripeCrop.cropToken).state == runtime::ImageCommandState::kApplied);
  const auto committedStripe = renderPixels();
  assert(rgbaAt(committedStripe,205,400) == white); // editing backdrop disappears
  assert(facade.undo(602,facade.readRuntimeState().identity.runtimeGeneration).state == runtime::ProductControlState::kQueued);
  assert(composition.ownerPump());
  assert(renderPixels() == stripeBefore);

  // Fit must include the earlier image after attaching a new object.
  runtime::StickyCreateRequest sticky;
  sticky.objectId = foundation::ObjectId::fromUint64(610);
  sticky.transform.tx = 1000;
  sticky.transform.ty = 650;
  sticky.content = {90, 90};
  assert(facade.createSticky(sticky).state == runtime::ConnectorCommandState::kApplied);
  runtime::ConnectorCreateRequest connector;
  connector.objectId = foundation::ObjectId::fromUint64(611);
  connector.content = {
      {semantic::AttachedEndpoint{stripeInserted.objectId, semantic::StablePortAnchor{2}}},
      {semantic::AttachedEndpoint{sticky.objectId, semantic::StablePortAnchor{4}}},
      semantic::ConnectorRouting::kOrthogonal,
  };
  assert(facade.createConnector(connector).state == runtime::ConnectorCommandState::kApplied);
  const auto runtimeGeneration = facade.readRuntimeState().identity.runtimeGeneration;
  assert(facade.fitToContent(603, runtimeGeneration).state == runtime::ProductControlState::kQueued);
  assert(composition.ownerPump());
  const auto receipt = facade.canvasControlReceipt({1, 603});
  assert(receipt && receipt->state == runtime::CanvasControlReceiptState::kApplied);
  const auto fitted = facade.readRuntimeState().camera;
  for (const auto point : {std::array{250.0F, 350.0F}, std::array{350.0F, 450.0F},
                          std::array{1000.0F, 650.0F}, std::array{1090.0F, 740.0F}}) {
    const auto x = point[0] * fitted.scale + fitted.translationX;
    const auto y = point[1] * fitted.scale + fitted.translationY;
    assert(x >= 30.0F && x <= 770.0F && y >= 30.0F && y <= 570.0F);
  }
}
}

int main(int argc, char** argv) {
  verifyRetiredImageNotification();
  const bool large = argc == 2 && std::string_view(argv[1]) == "image-board";
  const bool dense = argc == 2 && std::string_view(argv[1]) == "image-pressure";
  for (bool queued : {false, true}) {
    for (auto fixture : {InkFixture::kIndependent, InkFixture::kTranslated, InkFixture::kGrouped})
      verifyFirstAndLastImage(queued, fixture);
    verifyMissingBeforeManifest(queued);
    if (!dense) verifyImageBoard(queued, large ? 10000 : 70);
    if (!large) verifyImageBoard(queued, dense ? 10000 : 600, true);
  }
  if (large || dense) return 0;
  verifyCropPreview();
  verifyImageReuse(false);
  verifyImageReuse(true);
  verifyImagePixels();
  verifyLateImage();
  using namespace canvas;
  runtime::RuntimeCompositionCore composition;
  assert(composition.open());
  assert(composition.bindSurface(256U, 256U));
  auto& facade = composition.controlFacade();

  const std::vector<std::uint8_t> png = {
      137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
      8,4,0,0,0,181,28,12,2,0,0,0,11,73,68,65,84,120,218,99,100,248,15,
      0,1,5,1,1,39,24,227,102,0,0,0,0,73,69,78,68,174,66,96,130};
  const auto jpeg = readFixture("fc03-red.jpg");
  const auto webp = readFixture("fc03-sample.webp");
  assert(!jpeg.empty() && !webp.empty());
  // An ordinary consumer supplies file bytes, not a prebuilt Manifest.
  // Rejecting this request leaves the actual Minimal Host unable to import.
  {
    runtime::RuntimeCompositionCore files;
    assert(files.open() && files.bindSurface(800, 600));
    auto& consumer = files.controlFacade();
    runtime::ImageImportRequest file;
    file.bytes = jpeg;
    const auto receipt = consumer.importImage(file);
    assert(receipt.state == runtime::ImageCommandState::kApplied);
    assert(receipt.content.intrinsic_width == 1.0);
    assert(receipt.content.intrinsic_height == 1.0);
    assert(files.resources().manifest.entries.size() == 1U);
    assert(files.semanticObjectCount() == 1U);
    const auto beforeInvalid = files.resources();
    const auto beforeInvalidGeneration = files.readback().semanticGeneration;
    auto invalid = file;
    invalid.bytes = webp;
    invalid.transform.a = std::numeric_limits<double>::quiet_NaN();
    assert(consumer.importImage(invalid).state == runtime::ImageCommandState::kRejected);
    assert(files.resources().manifest == beforeInvalid.manifest);
    assert(files.resources().lifetimeGeneration == beforeInvalid.lifetimeGeneration);
    assert(files.readback().semanticGeneration == beforeInvalidGeneration);
    invalid = file; invalid.bytes = webp;
    invalid.placement.parent_id = foundation::ObjectId::fromUint64(99123);
    assert(consumer.importImage(invalid).state == runtime::ImageCommandState::kRejected);
    assert(files.resources().manifest == beforeInvalid.manifest);
    assert(files.readback().semanticGeneration == beforeInvalidGeneration);
    invalid = file; invalid.mimeType = "image/png";
    assert(consumer.importImage(invalid).reason == runtime::ImageFailureReason::kMimeMismatch);
    assert(files.resources().manifest == beforeInvalid.manifest);
    assert(consumer.undo(501, consumer.readRuntimeState().identity.runtimeGeneration).state ==
           runtime::ProductControlState::kQueued);
    assert(files.ownerPump());
    assert(files.semanticObjectCount() == 0U);
    assert(consumer.redo(502, consumer.readRuntimeState().identity.runtimeGeneration).state ==
           runtime::ProductControlState::kQueued);
    assert(files.ownerPump());
    assert(files.semanticObjectCount() == 1U);
  }
  for (const auto& bytes : {png, jpeg, webp}) {
    runtime::RuntimeCompositionCore ordinary;
    assert(ordinary.open() && ordinary.bindSurface(800,600));
    auto& consumer = ordinary.controlFacade();
    runtime::CanvasControlRequest tool{};
    tool.clientId=123; tool.requestId=1; tool.target=consumer.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool=runtime::CanvasToolKind::kText;
    assert(consumer.submitCanvasControl(tool).state == runtime::ProductControlState::kQueued);
    assert(ordinary.ownerPump());
    runtime::ImageImportRequest file{}; file.bytes=bytes;
    const auto result=consumer.importImage(file);
    assert(result.state==runtime::ImageCommandState::kApplied);
    assert(consumer.readCanvasControlSnapshot(consumer.mountedCanvasTargets().front()).tool==runtime::CanvasToolKind::kSelect);
    const auto before=ordinary.readback().semanticGeneration;
    const auto manifest=ordinary.resources().manifest;
    file.bytes={1,2,3};
    assert(consumer.importImage(file).reason==runtime::ImageFailureReason::kDecodeFailed);
    assert(ordinary.readback().semanticGeneration==before && ordinary.resources().manifest==manifest);
  }
  semantic::ResourceManifest manifest{};
  manifest.manifest_revision = 1U;
  manifest.entries.push_back({semantic::ResourceId{foundation::ObjectId::fromUint64(77U)},
      semantic::ResourceKind::kImage, 1U,
      "sha256:431ced6916a2a21a156e38701afe55bbd7f88969fbbfc56d7fe099d47f265460",
      png.size(), 1U, 0U, {0x08, 0x01, 0x10, 0x01, 0x18, 0x01, 0x20, 0x01}});
  manifest.entries.push_back({semantic::ResourceId{foundation::ObjectId::fromUint64(78U)},
      semantic::ResourceKind::kImage, 1U,
      "sha256:1df3a19acd973f85c4470dec6266fbc668cee8221e30cde2bae66d04decc0a5c",
      jpeg.size(), 1U, 0U, {0x08, 0x01, 0x10, 0x01, 0x18, 0x01, 0x20, 0x01}});
  manifest.entries.push_back({semantic::ResourceId{foundation::ObjectId::fromUint64(79U)},
      semantic::ResourceKind::kImage, 1U,
      "sha256:4a5afeaff8483923da964bc7896f02d0283e8bff99b5b8f82a31ae3214dab1d0",
      webp.size(), 1U, 0U, {0x08, 0x01, 0x10, 0x01, 0x18, 0x01, 0x20, 0x01}});
  assert(composition.bindManifest(manifest, 42U));
  runtime::ImageImportRequest request{};
  request.resourceId = semantic::ResourceId{foundation::ObjectId::fromUint64(77U)};
  request.bytes = png;
  request.intrinsicWidth = 30.0;
  request.intrinsicHeight = 20.0;
  request.objectId = foundation::ObjectId::fromUint64(9001U);
  request.placement.order_key = semantic::OrderKey{{0x40U}};
  const auto imported = facade.importImage(request);
  assert(imported.state == runtime::ImageCommandState::kApplied);
  assert(imported.objectId != foundation::ObjectId{});

  runtime::ImageImportRequest jpegRequest = request;
  jpegRequest.resourceId = semantic::ResourceId{foundation::ObjectId::fromUint64(78U)};
  jpegRequest.bytes = jpeg;
  jpegRequest.objectId = foundation::ObjectId::fromUint64(9002U);
  jpegRequest.placement.order_key = semantic::OrderKey{{0x50U}};
  const auto jpegImported = facade.importImage(jpegRequest);
  assert(jpegImported.state == runtime::ImageCommandState::kApplied);

  runtime::ImageImportRequest webpRequest = request;
  webpRequest.resourceId = semantic::ResourceId{foundation::ObjectId::fromUint64(79U)};
  webpRequest.bytes = webp;
  webpRequest.objectId = foundation::ObjectId::fromUint64(9003U);
  webpRequest.placement.order_key = semantic::OrderKey{{0x60U}};
  const auto webpImported = facade.importImage(webpRequest);
  assert(webpImported.state == runtime::ImageCommandState::kApplied);

  runtime::ImageCropBeginRequest begin{};
  begin.objectId = imported.objectId;
  const auto started = facade.beginImageCrop(begin);
  assert(started.state == runtime::ImageCommandState::kApplied);
  assert(started.cropToken != 0U);
  const auto initialCrop = facade.readImageCrop().content;
  assert(facade.updateImageCrop({started.cropToken, {0,0,1.0/4096,1}, 30,20}).state ==
      runtime::ImageCommandState::kRejected);
  assert(facade.updateImageCrop({started.cropToken, {0,0,1,1}, 1,20}).state ==
      runtime::ImageCommandState::kRejected);
  assert(facade.readImageCrop().content == initialCrop);
  runtime::ImageCropUpdateRequest scaleRequest{started.cropToken, {}, 0, 0, 0.1};
  assert(facade.updateImageCrop(scaleRequest).state == runtime::ImageCommandState::kRejected);
  scaleRequest.contentScale = 2;
  assert(facade.updateImageCrop(scaleRequest).state == runtime::ImageCommandState::kApplied);
  assert(facade.readImageCrop().content.source_rect == semantic::NormalizedRect(.25,.25,.5,.5));
  assert(facade.readImageCrop().contentScale == 2);
  // Narrow the frame horizontally, then scale the artwork inside that frame.
  assert(facade.updateImageCrop({started.cropToken, {.375,.25,.25,.5}, 60,80}).state ==
      runtime::ImageCommandState::kApplied);
  scaleRequest.contentScale = 4;
  assert(facade.updateImageCrop(scaleRequest).state == runtime::ImageCommandState::kApplied);
  auto scaledFrame = facade.readImageCrop();
  assert(scaledFrame.content.width == 60 && scaledFrame.content.height == 80);
  assert(scaledFrame.content.source_rect == semantic::NormalizedRect(.4375,.375,.125,.25));
  scaleRequest.contentScale = .25;
  assert(facade.updateImageCrop(scaleRequest).state == runtime::ImageCommandState::kApplied);
  scaledFrame = facade.readImageCrop();
  assert(scaledFrame.contentScale == 1);
  assert(scaledFrame.content.source_rect == semantic::NormalizedRect(.25,0,.5,1));
  runtime::ImageCropUpdateRequest update{};
  update.cropToken = started.cropToken;
  update.sourceRect = semantic::NormalizedRect{0.1, 0.1, 0.8, 0.8};
  update.width = 120.0;
  update.height = 80.0;
  assert(facade.updateImageCrop(update).state == runtime::ImageCommandState::kApplied);
  const auto committed = facade.commitImageCrop(started.cropToken);
  assert(committed.state == runtime::ImageCommandState::kApplied);
  assert(committed.content.source_rect.has_value());
  assert(committed.content.width == 120.0);

  const auto beforeBadImportObjects = composition.semanticObjectCount();
  const auto beforeBadImportGeneration = composition.readback().semanticGeneration;
  auto bad = request;
  bad.objectId = foundation::ObjectId::fromUint64(9902U);
  bad.bytes = {1U, 2U, 3U};
  const auto rejected = facade.importImage(bad);
  assert(rejected.state == runtime::ImageCommandState::kRejected);
  assert(rejected.reason == runtime::ImageFailureReason::kResourceRejected);
  assert(composition.semanticObjectCount() == beforeBadImportObjects);
  assert(composition.readback().semanticGeneration == beforeBadImportGeneration);

  const auto resized = facade.resizeImage({imported.objectId, 240.0, 1.0,
      runtime::ImageResizePolicy::kPreserveAspect});
  assert(resized.state == runtime::ImageCommandState::kApplied);
  assert(resized.content.width == 240.0);
  assert(resized.content.height == 160.0);
  const auto stretched = facade.resizeImage({imported.objectId, 240.0, 90.0,
      runtime::ImageResizePolicy::kFreeStretch});
  assert(stretched.state == runtime::ImageCommandState::kApplied);
  assert(stretched.content.height == 90.0);

  assert(composition.qualificationRuntime().undo());
  const auto afterUndo = composition.qualificationRuntime().qualificationObjectRecord(imported.objectId);
  assert(afterUndo != nullptr);
  assert(std::get<semantic::ImageContent>(afterUndo->content).height == 160.0);
  assert(composition.qualificationRuntime().redo());
  const auto afterRedo = composition.qualificationRuntime().qualificationObjectRecord(imported.objectId);
  assert(afterRedo != nullptr);
  assert(std::get<semantic::ImageContent>(afterRedo->content).height == 90.0);

  semantic::UpdateResourceManifestOp remove{};
  remove.expected_manifest_revision = manifest.manifest_revision;
  remove.removes.push_back(request.resourceId);
  const semantic::Operation removeOperation{
      semantic::OperationId{foundation::ObjectId::fromUint64(7001U)},
      semantic::DocumentId{foundation::ObjectId::fromUint64(1U)}, 1U, 1U, remove};
  const auto beforeRemoveObjects = composition.semanticObjectCount();
  const auto beforeRemoveGeneration = composition.readback().semanticGeneration;
  const auto removeResult = composition.applyExternalOperation(
      removeOperation, semantic::ApplySource::kRemoteSync);
  assert(removeResult.disposition == semantic::ApplyDisposition::kRejected);
  assert(composition.semanticObjectCount() == beforeRemoveObjects);
  assert(composition.readback().semanticGeneration == beforeRemoveGeneration);

  const auto beforeCancel = composition.readback().semanticGeneration;
  const auto second = facade.beginImageCrop({imported.objectId});
  assert(second.state == runtime::ImageCommandState::kApplied);
  assert(facade.cancelImageCrop(second.cropToken).state == runtime::ImageCommandState::kApplied);
  assert(composition.readback().semanticGeneration == beforeCancel);

  const auto lostSession = facade.beginImageCrop({imported.objectId});
  assert(lostSession.state == runtime::ImageCommandState::kApplied);
  assert(composition.loseSurface());
  assert(!facade.readImageCrop().active);
  assert(composition.rebindSurface());
  const auto closeSession = facade.beginImageCrop({imported.objectId});
  assert(closeSession.state == runtime::ImageCommandState::kApplied);
  assert(composition.close());
  assert(!facade.readImageCrop().active);
  return 0;
}
