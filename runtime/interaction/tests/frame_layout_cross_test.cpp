#include "canvas/interaction/internal/frame_layout_text.hpp"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>

using namespace canvas;
using namespace canvas::interaction::internal;
namespace {
void require(bool ok, const char* message) { if (!ok) { std::cerr << message << '\n'; std::exit(1); } }
LayoutDimension fixed(double value) { return {LayoutSizing::kFixed, value}; }
LayoutDimension fill() { return {LayoutSizing::kFill, 0}; }
void box(std::ostream& out, const LayoutBox& b) { out << '[' << b.x << ',' << b.y << ',' << b.width << ',' << b.height << ']'; }
}
int main() {
  std::ifstream in(W17_FONT_PATH, std::ios::binary);
  std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
  require(!bytes.empty(), "locked font unavailable");
  const semantic::ResourceId font{foundation::ObjectId::fromUint64(700)};
  runtime::MemoryResourceProvider resources; resources.publish(font.value, bytes);
  text::RichTextLayoutService service(resources, {128, 1});
  service.registerFont({font, std::string(text::kRobotoSha256), 0});
  semantic::ObjectRecord record; record.id = foundation::ObjectId::fromUint64(3); record.kind = semantic::ObjectKind::kRichText;
  semantic::RichTextContent content;
  content.document.paragraphs = {{foundation::ObjectId::fromUint64(4),
      {semantic::ParagraphAlignment::kLeft, 1.0, 0, 0}, {{"one two three four five six seven eight nine ten", {font, 16, 400, false, false, {0,0,0,1}}}}}};
  record.content = content;
  auto measure = makeFrameTextMeasurer(service, {&record});
  LayoutNode text; configureFrameTextLeaf(text, record, 0); text.width = fill();
  LayoutNode icon; icon.width = fixed(20); icon.height = fixed(10);
  LayoutNode nested; nested.container = true; nested.width = fixed(20); nested.parentWidth = fill();
  nested.padding = {2, 2, 2, 2}; nested.gap = 3; nested.crossAlign = LayoutAlign::kEnd; nested.children = {text, icon};
  LayoutNode sibling; sibling.width = fixed(18); sibling.height = fixed(8);
  LayoutNode root; root.container = true; root.axis = LayoutAxis::kVertical; root.width = fixed(120); root.height = fixed(120);
  root.padding = {8, 6, 8, 6}; root.gap = 5; root.mainAlign = LayoutAlign::kCenter; root.crossAlign = LayoutAlign::kEnd;
  root.children = {nested, sibling};
  std::ostringstream out; out << std::setprecision(17) << "{\"scenarios\":[";
  auto scenario = [&](double width, double nestedWidth, bool comma) {
    root.width = fixed(width);
    auto r = solveFrameLayout(root, measure); require(r.root.has_value(), "layout failed");
    const auto& n = r.root->children[0]; const auto& t = n.children[0];
    const auto near = [](double a, double b) { return std::abs(a - b) <= 1.0 / 1024; };
    require(near(n.x, width - 8 - nestedWidth) && near(n.width, nestedWidth) &&
            near(t.x, 2) && near(t.width, nestedWidth - 27), "padding or fill geometry");
    require(near(n.children[1].x, t.x + t.width + 3) && near(n.children[1].y, 2 + t.height - 10), "nested gap or cross alignment");
    require(near(n.y, 6 + (108 - n.height - 5 - 8) / 2) &&
            near(r.root->children[1].x, width - 8 - 18) &&
            near(r.root->children[1].y, n.y + n.height + 5), "root alignment or gap geometry");
    auto snapshot = service.resolveFrameMeasurement(record.id, std::get<semantic::RichTextContent>(record.content), static_cast<float>(t.width));
    require(snapshot && snapshot->diagnostics.empty() && !snapshot->usesSubstitutedFont && !snapshot->runs.empty(), "exact font shape failed");
    require(!snapshot->fonts.empty() && snapshot->fonts[0].resourceId == font && snapshot->fonts[0].sha256 == text::kRobotoSha256, "wrong shaping font");
    if (comma) out << ',';
    out << "{\"lines\":" << snapshot->lines.size() << ",\"boxes\":["; box(out, *r.root); out << ','; box(out, n); out << ',';
    box(out, t); out << ','; box(out, n.children[1]); out << ','; box(out, r.root->children[1]); out << "]}";
    return snapshot->lines.size();
  };
  const auto wide = scenario(120, 104, false);
  // Change only the constraint. The nested Frame retains its authored width.
  auto& child = root.children.front();
  child.parentWidth = fixed(64);
  const auto constrained = scenario(120, 64, true);
  require(constrained > wide && child.width.value == 20, "fixed override did not reflow");
  child.parentWidth = LayoutDimension{LayoutSizing::kHug, 0};
  const auto cycle = solveFrameLayout(root, measure);
  require(!cycle.root && cycle.error == LayoutError::kUnresolvedFill, "nested hug/fill cycle");
  child.parentWidth = fill();
  const auto narrow = scenario(80, 64, true); require(narrow == constrained && narrow > wide, "narrower text did not wrap");
  std::get<semantic::RichTextContent>(record.content).document.paragraphs[0].runs[0].text = "short";
  const auto edited = scenario(80, 64, true); require(edited < narrow, "edited text did not reflow");
  root.width = fixed(0); const auto zero = solveFrameLayout(root, measure);
  require(zero.error == LayoutError::kMeasurementFailed && !zero.root, "zero-width text did not fail");
  out << "],\"zeroWidthFailed\":true}";
  std::cout << out.str() << '\n';
}
