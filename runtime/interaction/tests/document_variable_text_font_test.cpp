#include "../src/document_variable_object_values.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
using namespace canvas;
using namespace canvas::semantic;
using namespace canvas::interaction::document_variables;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
TextStyle style(ResourceId font, double size, ColorValue c) { TextStyle s; s.font_resource_id=font; s.font_size=size; s.weight=400; s.color=c; return s; }
DesignTarget target(ObjectId object, ObjectId range) { DesignTarget t; t.object_id=object; t.kind=DesignTargetKind::kTextStyle; t.text_range_id=range; t.text_container=TextContainer{TextContainerKind::kTextObject,{},{}}; return t; }
}
int main() {
    std::ifstream file(W19_FONT_PATH, std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),{}}; assert(!bytes.empty());
    runtime::MemoryResourceProvider resources; const ResourceId font{id(10)}, fallback{id(11)};
    resources.publish(font.value,bytes);
    text::RichTextLayoutService service(resources,{400,1}); service.registerFont({font,std::string(text::kRobotoSha256),0});
    const ColorValue black{0,0,0,1}, red{1,0,0,1}, blue{0,0,1,1};
    const auto base=style(font,14,black), light=style(font,16,red), dark=style(font,24,blue), local=style(font,20,black);
    ObjectRecord object; object.id=id(1); object.kind=ObjectKind::kRichText; object.kind_version=3;
    RichTextContent content; Paragraph p; p.id=id(2); p.style.alignment=ParagraphAlignment::kLeft; p.style.line_height=1; p.runs.push_back({"abcdef",base}); content.document.paragraphs.push_back(p); object.content=content;
    const auto original=object; auto t=target(object.id,id(3));
    DesignStateV1 state; state.variables.push_back({id(4),VariableType::kTextStyle,base});
    state.bindings.push_back({id(5),t,id(4)});
    state.ranges.push_back({id(3),{id(6),id(2),1,EndpointAffinity::kBefore},{id(7),id(2),3,EndpointAffinity::kAfter}});
    state.modes={{id(8),{{id(4),light}}},{id(9),{{id(4),dark}}}}; state.active_mode_id=id(8);
    ResourceManifest manifest; ResourceManifestEntry fontEntry; fontEntry.resource_id=font;
    fontEntry.resource_kind=ResourceKind::kFont; fontEntry.resource_revision=1; fontEntry.decode_version=1; fontEntry.byte_length=bytes.size();
    fontEntry.layout_version=1; fontEntry.content_hash="sha256:"+std::string(text::kRobotoSha256);
    fontEntry.metadata={8,1,16,0,24,1}; manifest.entries.push_back(fontEntry);
    auto painted=service.resolve(object.id,content); assert(painted && !painted->runs.empty());
    auto out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::none && out.object && object==original);
    assert(service.resolve(object.id,content)==painted);
    TextStyleProjectionBudget projectionBudget;
    const auto pureProjection=resolveTextStyleProjection(state,object,projectionBudget);
    assert(pureProjection.content && *pureProjection.content==std::get<RichTextContent>(out.object->content));
    state.local_overrides.push_back({id(18),t,light}); state.active_mode_id=id(9);
    const auto equalOverride=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(equalOverride.object && std::get<RichTextContent>(equalOverride.object->content).document.paragraphs[0].runs[1].style==light);
    state.local_overrides.clear();
    const auto cleared=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(cleared.object && std::get<RichTextContent>(cleared.object->content).document.paragraphs[0].runs[1].style==dark);
    state.active_mode_id=id(8);
    const auto noWidth=calculateUnboundTextStylesForMeasurement(state,object,service,resources,0,manifest);
    assert(noWidth.error==ObjectValueError::invalid_target && !noWidth.object && object==original);
    assert(calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest).object);
    manifest.entries[0].metadata={8,1,16,1,24,1};
    auto badManifest=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(badManifest.error==ObjectValueError::font_not_ready && !badManifest.object);
    manifest.entries[0]=fontEntry; manifest.entries[0].byte_length++;
    badManifest=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(badManifest.error==ObjectValueError::font_not_ready && !badManifest.object);
    manifest.entries[0]=fontEntry;
    auto runs=std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs;
    assert(runs.size()==3 && runs[0].text=="a" && runs[0].style==base && runs[1].text=="bc" && runs[1].style==light && runs[2].text=="def" && runs[2].style==base);
    auto snap=service.resolveFrameMeasurement(object.id,std::get<RichTextContent>(out.object->content),400);
    assert(snap && snap->diagnostics.empty() && !snap->runs.empty() && !snap->usesSubstitutedFont && !snap->fonts.empty() && snap->fonts[0].sha256==text::kRobotoSha256);
    bool observedRed=false; for (const auto& r : snap->runs) if (r.color==red && r.fontSize==16 && !r.glyphs.empty()) observedRed=true; assert(observedRed);
    runtime::MemoryResourceProvider other; other.publish(font.value,std::vector<std::uint8_t>{1,2,3});
    auto foreign=calculateUnboundTextStylesForMeasurement(state,object,service,other,400,manifest);
    assert(foreign.error==ObjectValueError::font_not_ready && !foreign.object && object==original);
    state.active_mode_id=id(9); out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(out.object && std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs[1].style==dark);
    state.local_overrides.push_back({id(12),t,local}); out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(out.object && std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs[1].style==local);
    state.active_mode_id=id(8); out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(out.object && std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs[1].style==local);
    state.local_overrides.clear(); out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest);
    assert(out.object && std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs[1].style==light);
    auto t2=target(object.id,id(13)); state.variables.push_back({id(30),VariableType::kTextStyle,local}); state.bindings.push_back({id(14),t2,id(30)});
    state.ranges.push_back({id(13),{id(15),id(2),2,EndpointAffinity::kBefore},{id(16),id(2),4,EndpointAffinity::kAfter}});
    out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::overlapping_range && !out.object && object==original);
    state.ranges[1].start.scalar_offset=3; out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.object && object==original);
    runs=std::get<RichTextContent>(out.object->content).document.paragraphs[0].runs;
    assert(runs.size()==4 && runs[0].text=="a" && runs[0].style==base && runs[1].text=="bc" && runs[1].style==light &&
           runs[2].text=="d" && runs[2].style==local && runs[3].text=="ef" && runs[3].style==base);
    snap=service.resolveFrameMeasurement(object.id,std::get<RichTextContent>(out.object->content),400);
    bool observedLocal=false; for (const auto& run : snap->runs) if (run.fontSize==20 && !run.glyphs.empty()) observedLocal=true;
    assert(observedLocal);
    state.ranges[1].end.scalar_offset=100; out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::invalid_anchor && !out.object && object==original);
    state.bindings.pop_back(); state.ranges.pop_back();
    ObjectRecord shape; shape.id=id(31); shape.kind=ObjectKind::kShape; shape.kind_version=3;
    ShapeContent shapeContent; shapeContent.label=content; shape.content=shapeContent;
    auto shapeState=state; shapeState.bindings[0].target.object_id=shape.id;
    shapeState.bindings[0].target.text_container=TextContainer{TextContainerKind::kShapeLabel,{},{}};
    auto label=calculateUnboundTextStylesForMeasurement(shapeState,shape,service,resources,400,manifest);
    assert(label.object && std::get<ShapeContent>(label.object->content).label->document.paragraphs[0].runs[1].style==light);
    ObjectRecord table; table.id=id(32); table.kind=ObjectKind::kTable; table.kind_version=1;
    TableContent tableContent; tableContent.rows.push_back({id(33),40}); tableContent.columns.push_back({id(34),80});
    TableCell cell; cell.text=content; tableContent.cells.push_back(cell); table.content=tableContent;
    auto tableState=state; tableState.bindings[0].target.object_id=table.id;
    tableState.bindings[0].target.text_container=TextContainer{TextContainerKind::kTableCell,id(33),id(34)};
    auto cellResult=calculateUnboundTextStylesForMeasurement(tableState,table,service,resources,400,manifest);
    assert(cellResult.object && std::get<TableContent>(cellResult.object->content).cells[0].text.document.paragraphs[0].runs[1].style==light);
    resources.markMissing(font.value);
    out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::font_not_ready && !out.object && object==original);
    resources.publish(fallback.value,bytes); service.registerFont({fallback,std::string(text::kRobotoSha256),0}); service.setPresentationFont(fallback);
    auto substitute=service.resolveFrameMeasurement(object.id,std::get<RichTextContent>(original.content),400);
    assert(substitute && substitute->usesSubstitutedFont && !substitute->runs.empty());
    out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::font_not_ready && !out.object && object==original);
    resources.publish(font.value,bytes); out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.object && object==original);
    auto corrupted=bytes; corrupted[0]^=1; resources.publish(font.value,std::move(corrupted));
    out=calculateUnboundTextStylesForMeasurement(state,object,service,resources,400,manifest); assert(out.error==ObjectValueError::font_not_ready && !out.object && object==original);

    std::ifstream cjkFile(W19_CJK_FONT_PATH, std::ios::binary);
    std::vector<std::uint8_t> cjk{std::istreambuf_iterator<char>(cjkFile),{}}; assert(!cjk.empty());
    runtime::MemoryResourceProvider linkedResources; linkedResources.publish(font.value,bytes); linkedResources.publish(fallback.value,cjk);
    text::RichTextLayoutService linkedService(linkedResources,{400,1});
    linkedService.registerFont({font,std::string(text::kRobotoSha256),0,fallback});
    linkedService.registerFont({fallback,std::string(text::kNotoSha256),1});
    ResourceManifest linkedManifest; auto primary=fontEntry; primary.layout_version=2; primary.metadata={8,2,16,0,24,1,34,16};
    primary.metadata.insert(primary.metadata.end(),fallback.value.bytes.begin(),fallback.value.bytes.end());
    ResourceManifestEntry fallbackEntry; fallbackEntry.resource_id=fallback; fallbackEntry.resource_kind=ResourceKind::kFont;
    fallbackEntry.resource_revision=1; fallbackEntry.decode_version=1; fallbackEntry.layout_version=1;
    fallbackEntry.byte_length=cjk.size(); fallbackEntry.content_hash="sha256:"+std::string(text::kNotoSha256);
    fallbackEntry.metadata={8,1,16,1,24,1}; linkedManifest.entries={primary,fallbackEntry};
    auto mixed=object; auto& mixedText=std::get<RichTextContent>(mixed.content);
    mixedText.document.paragraphs[0].runs[0].text="a\xe6\x98\xaf" "cdef";
    const auto mixedBefore=mixed;
    auto linked=calculateUnboundTextStylesForMeasurement(state,mixed,linkedService,linkedResources,400,linkedManifest);
    assert(linked.object && mixed==mixedBefore);
    const auto observed=linkedService.resolveFrameMeasurement(mixed.id,std::get<RichTextContent>(linked.object->content),400);
    bool usedFallback=false;
    for (const auto& run : observed->runs)
        if (run.font<observed->fonts.size() && observed->fonts[run.font].resourceId==fallback &&
            observed->fonts[run.font].collectionIndex==1 && !run.glyphs.empty()) usedFallback=true;
    assert(usedFallback && !observed->usesSubstitutedFont);
    auto wrongIndex=linkedManifest; wrongIndex.entries[1].metadata={8,1,16,0,24,1};
    linked=calculateUnboundTextStylesForMeasurement(state,mixed,linkedService,linkedResources,400,wrongIndex);
    assert(linked.error==ObjectValueError::font_not_ready && !linked.object && mixed==mixedBefore);
    auto missingFallback=linkedManifest; missingFallback.entries.pop_back();
    linked=calculateUnboundTextStylesForMeasurement(state,mixed,linkedService,linkedResources,400,missingFallback);
    assert(linked.error==ObjectValueError::font_not_ready && !linked.object && mixed==mixedBefore);
    auto duplicateFallback=linkedManifest; duplicateFallback.entries.push_back(fallbackEntry);
    linked=calculateUnboundTextStylesForMeasurement(state,mixed,linkedService,linkedResources,400,duplicateFallback);
    assert(linked.error==ObjectValueError::font_not_ready && !linked.object && mixed==mixedBefore);
    linkedResources.markMissing(fallback.value);
    linked=calculateUnboundTextStylesForMeasurement(state,mixed,linkedService,linkedResources,400,linkedManifest);
    assert(linked.error==ObjectValueError::font_not_ready && !linked.object && mixed==mixedBefore);
}
