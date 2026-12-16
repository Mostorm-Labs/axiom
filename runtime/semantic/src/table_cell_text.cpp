#include "canvas/semantic/table_content.hpp"

namespace canvas::semantic {

void clearTableCellText(RichTextContent& text) {
  auto& paragraphs = text.document.paragraphs;
  if (paragraphs.empty()) return;
  paragraphs.resize(1);
  auto& runs = paragraphs.front().runs;
  if (runs.empty()) return;
  runs.resize(1);
  runs.front().text.clear();
}

} // namespace canvas::semantic
