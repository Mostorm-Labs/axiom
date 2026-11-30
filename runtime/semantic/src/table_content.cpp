#include "canvas/semantic/table_content.hpp"
#include "rich_text_state_plan.hpp"
#include "object_record_semantics_internal.hpp"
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

bool prepareTableTextDelta(const TableContent& before,ObjectId row,ObjectId column,const RichTextDelta& delta,TableContent& next){
  const auto index=tableCellIndex(before,row,column);if(!index)return false;next=before;
  if(!internal::prepareRichTextDeltaState(before.cells[*index].text,delta,&next.cells[*index].text).ok())return false;
  next.cells[*index].text.layout=before.cells[*index].text.layout;
  return internal::normalizeTableContent(next)&&internal::validateTableContent(next);
}
}
