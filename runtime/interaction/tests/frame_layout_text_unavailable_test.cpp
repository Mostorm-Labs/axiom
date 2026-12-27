#include "canvas/interaction/internal/frame_layout_text.hpp"

#include <cstdlib>
#include <iostream>

using namespace canvas;
using namespace canvas::interaction::internal;
void require(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
int main() {
  runtime::MemoryResourceProvider resources;
  text::RichTextLayoutService service(resources, {100, 1});
  const semantic::ResourceId font{foundation::ObjectId::fromUint64(1)};
  service.registerFont({font, std::string(text::kRobotoSha256), 0});
  semantic::ObjectRecord r; r.id = foundation::ObjectId::fromUint64(2); r.kind = semantic::ObjectKind::kRichText;
  semantic::RichTextContent content;
  content.document.paragraphs = {{foundation::ObjectId::fromUint64(3),
      {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"text", {font, 16, 400, false, false, {0, 0, 0, 1}}}}}};
  r.content = content;
  LayoutNode leaf; configureFrameTextLeaf(leaf, r, 0); leaf.width = {LayoutSizing::kFixed, 20}; leaf.height = {LayoutSizing::kFixed, 10};
  auto measure = makeFrameTextMeasurer(service, {&r});
  auto result = solveFrameLayout(leaf, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "fixed text with unavailable layout fails");
  leaf.width.value = 0;
  result = solveFrameLayout(leaf, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "fixed zero-width text fails");
  leaf.width = {LayoutSizing::kFill, 0}; leaf.height = {LayoutSizing::kHug, 0};
  LayoutNode nested; nested.container = true; nested.width = {LayoutSizing::kFixed, 20};
  nested.height = {LayoutSizing::kFixed, 10}; nested.parentWidth = LayoutDimension{LayoutSizing::kFill, 0};
  nested.children = {leaf};
  LayoutNode root; root.container = true; root.width = {LayoutSizing::kFixed, 0};
  root.height = {LayoutSizing::kFixed, 10}; root.children = {nested};
  result = solveFrameLayout(root, measure);
  require(result.error == LayoutError::kMeasurementFailed && !result.root, "nested parent-derived zero-width text fails");
  require(std::get<semantic::RichTextContent>(r.content) == content, "derived failure preserves content");
  semantic::ObjectRecord shape; shape.kind = semantic::ObjectKind::kShape;
  configureFrameTextLeaf(leaf, shape, 0); leaf.width = {LayoutSizing::kFixed, 0}; leaf.height = {LayoutSizing::kFixed, 10};
  result = solveFrameLayout(leaf, {});
  require(result.root && result.root->width == 0, "fixed zero-width non-text succeeds");
}
