#include "canvas/interaction/internal/frame_layout.hpp"
#include "canvas/interaction/internal/frame_layout_scoped_text.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/semantic/rich_text_state.hpp"

#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {
using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::internal;
void require(bool value, const char* message) { if (!value) { std::cerr << message << '\n'; std::exit(1); } }
auto id(unsigned n) { return foundation::ObjectId::fromUint64(n); }
auto load(const char* path) { std::ifstream in(path, std::ios::binary); return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), {}}; }
FrameReadBasis basis(const SemanticReadView& view) {
  return {*view.documentId(), view.generation(), *view.resourceEpoch(), *view.manifestRevision()};
}
LayoutResult layout(runtime::RuntimeCompositionCore& core, interaction::CanvasEditingRuntime& owner,
                    const SemanticReadView& view, ObjectId text, double available) {
  LayoutNode root; root.container = true; root.axis = LayoutAxis::kVertical; root.width = {LayoutSizing::kFixed, available};
  LayoutNode child; child.container = true; child.axis = LayoutAxis::kVertical; child.width = {LayoutSizing::kFill, 0};
  child.padding = {2, 3, 2, 3}; child.gap = 7;
  LayoutNode label; label.width = {LayoutSizing::kFill, 0}; label.requiresMeasurement = true;
  LayoutNode shape; shape.width = {LayoutSizing::kFixed, 8}; shape.height = {LayoutSizing::kFixed, 8};
  child.children = {label, shape}; root.children = {child};
  return solveFrameLayout(root, [&](std::size_t, std::optional<double> width) -> std::optional<LayoutSize> {
    if (!width) return {};
    const auto value = measureScopedFrameText(core, owner, view, text, *width, basis(view));
    if (!value) return {};
    return LayoutSize{value->width, value->height};
  });
}
}
int main() {
  const auto latin = load(W17_FONT_PATH), cjk = load(W17_CJK_FONT_PATH), notoLatin = load(W17_LATIN_FONT_PATH);
  require(!latin.empty() && !cjk.empty() && !notoLatin.empty(), "locked fonts unavailable");
  runtime::RuntimeCompositionCore core, unrelated;
  require(core.open() && core.bindSurface(256, 256) && unrelated.open() && unrelated.bindSurface(256, 256), "open");
  ResourceManifest manifest; ResourceManifestEntry font;
  font.resource_id = ResourceId{id(40)}; font.resource_kind = ResourceKind::kFont;
  font.resource_revision = 1; font.content_hash = "sha256:" + std::string(text::kRobotoSha256);
  font.byte_length = latin.size(); font.decode_version = 1; font.layout_version = 1; font.metadata = {8, 1, 16, 0, 24, 1};
  manifest.entries = {font}; manifest.manifest_revision = 1;
  require(core.bindManifest(manifest, 13), "bind manifest");
  auto& owner = core.qualificationRuntime();
  TextStyle style; style.font_resource_id = font.resource_id; style.font_size = 16; style.weight = 400; style.color = {0, 0, 0, 1};
  RichTextContent content; content.layout = RichTextLayout{120};
  content.document.paragraphs = {{id(51), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"MMMM wide words flow through nested layouts when the font is changed", style}}}};
  ObjectRecord textRecord; textRecord.id = id(52); textRecord.kind = ObjectKind::kRichText; textRecord.kind_version = 2;
  textRecord.placement.order_key = OrderKey({1}); textRecord.content = content;
  const Operation insert{OperationId{id(53)}, core.documentId(), 1, 1, InsertObjectsOp{{textRecord}}};
  require(core.applyExternalOperation(insert, ApplySource::kRemoteSync).disposition == ApplyDisposition::kApplied, "insert text");
  const auto token = core.currentResourceToken(font.resource_id.value); require(token.has_value(), "font token");
  auto old = owner.captureSemanticReadView(); auto foreign = unrelated.qualificationRuntime().captureSemanticReadView();
  require(old && foreign && core.publishResource(*token, latin), "publish font");
  require(!old->isCurrent() && foreign->isCurrent() && !owner.fitViewportToObject(textRecord.id), "publication fence");
  runtime::ImageExportOptions options; options.bounds = std::array<double,4>{-10, -10, 200, 200};
  const auto blocked = owner.exportImage(options);
  require(blocked.status == runtime::ImageExportStatus::kNotReady && blocked.bytes.empty(), "old scene exported before pump");
  require(core.ownerPump(), "font pump");
  auto current = owner.captureSemanticReadView(); require(current && current->isCurrent(), "current view");
  const auto wide = layout(core, owner, *current, textRecord.id, 120);
  const auto narrow = layout(core, owner, *current, textRecord.id, 45);
  require(wide.root && narrow.root && narrow.root->height > wide.root->height, "measured nested reflow");
  const auto before = measureScopedFrameText(core, owner, *current, textRecord.id, 120, basis(*current));
  require(before && !before->fonts.empty() && before->fonts[0].sha256 == text::kRobotoSha256, "Roboto observation");
  const auto rendered = owner.exportImage(options);
  require(rendered.status == runtime::ImageExportStatus::kExported && !rendered.bytes.empty(), "current scene export");
  require(core.publishResource(*token, latin) && !current->isCurrent(), "republish invalidates view");
  require(!owner.fitViewportToObject(textRecord.id), "republish exposed old projection");
  require(core.ownerPump(), "republish pump");
  auto republished = owner.captureSemanticReadView(); require(republished && republished->isCurrent(), "republish view");
  require(measureScopedFrameText(core, owner, *republished, textRecord.id, 120, basis(*republished)).has_value(), "republish measure");

  // Same canonical record and constraints, two real font resources. A sweep
  // uses the same width on both sides; at least one width must reflow.
  const auto* originalPointer = republished->find(textRecord.id);
  require(originalPointer, "original canonical text missing");
  const auto originalRecord = *originalPointer;
  std::vector<LayoutResult> originalLayouts;
  for (int width = 45; width <= 150; width += 5)
    originalLayouts.push_back(layout(core, owner, *republished, textRecord.id, width));
  const auto originalNatural = measureScopedFrameText(core, owner, *republished, textRecord.id, 1000, basis(*republished));
  require(originalNatural && originalNatural->fonts.size() == 1 && originalNatural->fonts[0].glyphCount > 0 &&
          originalNatural->fonts[0].sha256 == text::kRobotoSha256,
          "original glyph evidence");
  font.resource_revision = 2;
  font.content_hash = "sha256:bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905";
  font.byte_length = notoLatin.size(); font.metadata = {8, 1, 16, 0, 24, 1};
  manifest.entries = {font}; manifest.manifest_revision = 2;
  require(core.bindManifest(manifest, 13) && !republished->isCurrent(), "same-text manifest change");
  auto pendingLatin = owner.captureSemanticReadView(); require(pendingLatin && pendingLatin->isCurrent(), "same-text pending view");
  require(!measureScopedFrameText(core, owner, *pendingLatin, textRecord.id, 120, basis(*pendingLatin)), "old font bytes accepted");
  const auto latinToken = core.currentResourceToken(font.resource_id.value);
  require(latinToken && core.publishResource(*latinToken, notoLatin) && !pendingLatin->isCurrent(), "same-text font publication");
  require(!owner.fitViewportToObject(textRecord.id) && owner.exportImage(options).status == runtime::ImageExportStatus::kNotReady,
          "old projection consumed before pump");
  require(core.ownerPump(), "same-text font pump");
  auto latinChanged = owner.captureSemanticReadView(); require(latinChanged && latinChanged->isCurrent(), "same-text current view");
  const auto* retainedRecord = latinChanged->find(textRecord.id);
  require(retainedRecord && *retainedRecord == originalRecord, "font replacement changed canonical text");
  const auto replacementNatural = measureScopedFrameText(core, owner, *latinChanged, textRecord.id, 1000, basis(*latinChanged));
  require(replacementNatural && replacementNatural->fonts.size() == 1 && replacementNatural->fonts[0].glyphCount > 0 &&
          replacementNatural->fonts[0].sha256 == "bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905" &&
          replacementNatural->width != originalNatural->width, "same-text actual font metrics");
  bool reflow = false;
  for (int width = 45, i = 0; width <= 150; width += 5, ++i) {
    const auto next = layout(core, owner, *latinChanged, textRecord.id, width);
    require(originalLayouts[i].root && next.root, "same-text nested solve");
    if (!reflow && next.root->height != originalLayouts[i].root->height) {
      std::cout << "same-text reflow width=" << width << " before=" << originalLayouts[i].root->height
                << " after=" << next.root->height << '\n';
      reflow = true;
    }
  }
  require(reflow, "same-text font change produced no nested reflow");
  std::cout << "same-text natural ink width before=" << originalNatural->width
            << " after=" << replacementNatural->width << '\n';
  require(owner.exportImage(options).status == runtime::ImageExportStatus::kExported, "same-text replacement export");

  // Replace the same resource identity with a different locked font face.
  font.resource_revision = 3; font.content_hash = "sha256:" + std::string(text::kNotoSha256);
  font.byte_length = cjk.size(); font.metadata = {8, 1, 16, 1, 24, 1};
  manifest.entries = {font}; manifest.manifest_revision = 3;
  require(core.bindManifest(manifest, 15) && !latinChanged->isCurrent(), "replace manifest");
  auto replacement = owner.captureSemanticReadView(); require(replacement && replacement->isCurrent(), "replacement view");
  require(!measureScopedFrameText(core, owner, *replacement, textRecord.id, 120, basis(*replacement)), "old bytes accepted for replacement");
  const auto replacementToken = core.currentResourceToken(font.resource_id.value);
  require(replacementToken && core.publishResource(*replacementToken, cjk) && !replacement->isCurrent(), "replace font bytes");
  require(!owner.fitViewportToObject(textRecord.id) && core.ownerPump(), "replacement fence and pump");
  auto changed = owner.captureSemanticReadView(); require(changed && changed->isCurrent(), "changed view");
  require(!measureScopedFrameText(core, owner, *changed, textRecord.id, 120, basis(*changed)) &&
          !layout(core, owner, *changed, textRecord.id, 120).root, "missing glyph yielded layout");
  // The locked Noto subset contains U+662F only, so Latin text must fail.
  // Exercise a real text edit to use the new face's supported character.
  const auto scalarCount = static_cast<std::uint32_t>(content.document.paragraphs[0].runs[0].text.size());
  const std::string cjkText = "\xe6\x98\xaf\xe6\x98\xaf\xe6\x98\xaf\xe6\x98\xaf"
                              "\xe6\x98\xaf\xe6\x98\xaf\xe6\x98\xaf\xe6\x98\xaf";
  const auto* currentRecord = changed->find(textRecord.id); require(currentRecord, "edited text record missing");
  const RichTextDelta delta{2, {DeleteTextStep{id(51), 0, scalarCount}, InsertTextStep{id(51), 0, cjkText, style}},
                            richTextStateDigest(core.documentId(), *currentRecord)};
  const Operation edit{OperationId{id(54)}, core.documentId(), 1, 1, EditRichTextOp{textRecord.id, delta}};
  const auto textEdit = core.applyExternalOperation(edit, ApplySource::kRemoteSync);
  if (textEdit.disposition != ApplyDisposition::kApplied)
    std::cerr << "text edit disposition=" << static_cast<unsigned>(textEdit.disposition)
              << " issue=" << static_cast<unsigned>(textEdit.error.issue) << '\n';
  require(textEdit.disposition == ApplyDisposition::kApplied && !changed->isCurrent(), "real text update after replacement");
  auto edited = owner.captureSemanticReadView(); require(edited && edited->isCurrent(), "edited view");
  const auto after = measureScopedFrameText(core, owner, *edited, textRecord.id, 120, basis(*edited));
  const auto changedLayout = layout(core, owner, *edited, textRecord.id, 120);
  require(after && !after->fonts.empty() && after->fonts[0].sha256 == text::kNotoSha256 && changedLayout.root,
          "replacement measurement and nested solve");
  require(after->layoutDigest != before->layoutDigest, "font change did not invalidate measurement");
  require(changedLayout.root->height != wide.root->height, "font change did not reflow nested ancestor");
  require(owner.exportImage(options).status == runtime::ImageExportStatus::kExported, "replacement export");

  ResourceManifest removed; removed.manifest_revision = 4;
  require(core.bindManifest(removed, 16) && !edited->isCurrent(), "remove font");
  auto absent = owner.captureSemanticReadView(); require(absent && absent->isCurrent(), "removed view");
  require(!measureScopedFrameText(core, owner, *absent, textRecord.id, 120, basis(*absent)) &&
          !layout(core, owner, *absent, textRecord.id, 120).root, "removed font produced layout");
  require(owner.exportImage(options).status != runtime::ImageExportStatus::kExported, "removed font exported stale text");
  require(foreign->isCurrent(), "unrelated document invalidated");
}
