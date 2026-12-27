#include "canvas/interaction/internal/frame_layout_text.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
std::vector<std::uint8_t> load(const char* path) {
  std::ifstream in(path, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}};
}
semantic::ObjectRecord textRecord(semantic::ResourceId font) {
  semantic::ObjectRecord r; r.id = foundation::ObjectId::fromUint64(3); r.kind = semantic::ObjectKind::kRichText; r.kind_version = 2;
  semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
  semantic::RichTextContent content;
  content.document.paragraphs = {{foundation::ObjectId::fromUint64(4),
      {semantic::ParagraphAlignment::kLeft, 1.0, 0, 0}, {{"one two three four five six seven eight nine ten", style}}}};
  r.content = std::move(content); return r;
}
LayoutDimension fixed(double v) { return {LayoutSizing::kFixed, v}; }
LayoutDimension fill() { return {LayoutSizing::kFill, 0}; }
}
int main() {
  runtime::MemoryResourceProvider resources;
  text::RichTextLayoutService service(resources, {128, 1});
  const semantic::ResourceId font{foundation::ObjectId::fromUint64(700)};
  service.registerFont({font, std::string(text::kRobotoSha256), 0});
  auto record = textRecord(font);
  auto measure = makeFrameTextMeasurer(service, {&record});
  LayoutNode text; configureFrameTextLeaf(text, record, 0); text.width = fill();
  LayoutNode inner; inner.container = true; inner.axis = LayoutAxis::kVertical; inner.width = fixed(20);
  inner.parentWidth = fill(); inner.children = {text};
  LayoutNode root; root.container = true; root.axis = LayoutAxis::kVertical; root.width = fixed(80); root.children = {inner};
  auto result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "missing font prevents entire derived result");
  const auto missing = service.resolveFrameMeasurement(record.id, std::get<semantic::RichTextContent>(record.content), 80);
  require(std::find(missing->diagnostics.begin(), missing->diagnostics.end(), "font-resource-missing") != missing->diagnostics.end(),
          "missing font distinguished from unavailable text engine");
  const auto fontBytes = load(G47_LATIN_FONT); require(!fontBytes.empty(), "fixture font unavailable");
  resources.publish(font.value, fontBytes);
  const auto ready = service.resolveFrameMeasurement(record.id, std::get<semantic::RichTextContent>(record.content), 80);
  require(ready->diagnostics.empty() && !ready->usesSubstitutedFont && !ready->runs.empty(), "real text engine produced exact-font glyphs");
  require(std::any_of(ready->fonts.begin(), ready->fonts.end(), [&](const auto& face) {
    return face.resourceId == font && face.sha256 == text::kRobotoSha256 && face.bytes && *face.bytes == fontBytes;
  }), "actual shaping used the specified locked font");
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->children[0].width == 80 && result.root->height > 0, "real nested text layout");
  const auto before = result.root->height;
  root.width = fixed(40); result = solveFrameLayout(root, measure);
  require(result.root && result.root->height > before, "actual narrower text wraps");
  std::get<semantic::RichTextContent>(record.content).document.paragraphs[0].runs[0].text = "short";
  result = solveFrameLayout(root, measure);
  require(result.root && result.root->height < before, "actual text change reflows");
  auto& leaf = root.children[0].children[0]; leaf.width = fixed(0); leaf.height = fixed(10);
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "fixed zero-width text rejected");
  leaf.width = fill(); root.width = fixed(0);
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "parent-derived nested zero-width text rejected");
  root.width = fixed(40);
  leaf.width = fixed(30); resources.markMissing(font.value);
  const auto preFailure = record;
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "fixed text still requires ready font");
  require(record == preFailure, "derived failure preserves full input");
  const semantic::ResourceId fallback{foundation::ObjectId::fromUint64(701)};
  service.registerFont({fallback, std::string(text::kRobotoSha256), 0});
  resources.publish(fallback.value, fontBytes); service.setPresentationFont(fallback);
  const auto substituted = service.resolveFrameMeasurement(record.id, std::get<semantic::RichTextContent>(record.content), 30);
  require(substituted->diagnostics.empty() && substituted->usesSubstitutedFont && !substituted->runs.empty(), "presentation fallback is distinguished from missing text engine");
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root && record == preFailure, "substituted font is rejected without mutation");
  semantic::ObjectRecord shape; shape.kind = semantic::ObjectKind::kShape;
  LayoutNode nonText; configureFrameTextLeaf(nonText, shape, 0); nonText.width = fixed(0); nonText.height = fixed(10);
  result = solveFrameLayout(nonText, {});
  require(result.root && result.root->width == 0, "non-text fixed zero accepted");
}
