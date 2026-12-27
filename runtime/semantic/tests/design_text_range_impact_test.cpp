#include "../src/design_text_range_impact.hpp"
#include "../src/design_text_range_transform.hpp"

#include <array>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(std::uint64_t n) { return ObjectId::fromUint64(n); }
TextStyle style() { TextStyle s; s.font_resource_id=ResourceId{id(90)}; s.font_size=16; s.weight=400; s.color={0,0,0,1}; return s; }
TextRange range(unsigned n, unsigned p, unsigned a, unsigned b, EndpointAffinity left=EndpointAffinity::kBefore,
                EndpointAffinity right=EndpointAffinity::kBefore) {
    return {id(n), {id(n+1),id(p),a,left}, {id(n+2),id(p),b,right}};
}
RichTextContent text(std::string s) {
    RichTextContent t; Paragraph p; p.id=id(1); p.style.alignment=ParagraphAlignment::kLeft; p.style.line_height=1;
    p.runs.push_back({std::move(s),style()}); t.document.paragraphs.push_back(std::move(p)); return t;
}
RichTextDelta delta(RichTextStep step) { RichTextDelta d; d.delta_version=1; d.steps.push_back(std::move(step)); return d; }
void failure(const RichTextContent& input, const RichTextDelta& d, const std::vector<TextRange>& ranges,
             const TextImpactBudget& budget, TextImpactError error) {
    const auto t=input; const auto r=ranges; const auto b=budget; const auto step=d;
    const auto out=analyzeDesignTextRangeImpact(input,d,ranges,budget);
    assert(out.error==error && !out.output && input==t && ranges==r && budget==b && d==step);
}
}
int main() {
    const TextImpactBudget initial{};
    const auto repeated=text("aaa"); const auto anchor=range(10,1,1,2);
    const std::vector<TextRange> one{anchor};
    const auto atZero=delta(InsertTextStep{id(1),0,"a",style()});
    const auto atOne=delta(InsertTextStep{id(1),1,"a",style()});
    const auto a=analyzeDesignTextRangeImpact(repeated,atZero,one,initial);
    const auto b=analyzeDesignTextRangeImpact(repeated,atOne,one,initial);
    assert(a.output && b.output && a.output->text==b.output->text && a.output->affected_preimages.empty());
    assert(a.output->unaffected_afterimages[0].start.scalar_offset==2 && a.output->unaffected_afterimages[0].end.scalar_offset==3);
    assert(b.output->unaffected_afterimages[0].start.scalar_offset==1 && b.output->unaffected_afterimages[0].end.scalar_offset==3);
    const auto existing=prepareDesignTextRangeTransform(repeated,atOne,one);
    assert(existing.output && existing.output->text==b.output->text && existing.output->ranges==b.output->unaffected_afterimages);
    assert((b.output->budget==TextImpactBudget{1,4,24,19}));
    auto afterAffinity=range(20,1,1,2,EndpointAffinity::kAfter,EndpointAffinity::kAfter);
    const auto c=analyzeDesignTextRangeImpact(repeated,atOne,std::span{&afterAffinity,1},initial);
    assert(c.output && c.output->unaffected_afterimages[0].start.scalar_offset==2);
    const auto atEnd=delta(InsertTextStep{id(1),2,"a",style()});
    const auto endBefore=analyzeDesignTextRangeImpact(repeated,atEnd,one,initial);
    const auto endAfter=analyzeDesignTextRangeImpact(repeated,atEnd,std::span{&afterAffinity,1},initial);
    assert(endBefore.output && endBefore.output->unaffected_afterimages[0].end.scalar_offset==2);
    assert(endAfter.output && endAfter.output->unaffected_afterimages[0].end.scalar_offset==3);
    const auto plain=text("abcde"); const std::vector<TextRange> mixed{range(10,1,1,3),range(20,1,2,4),range(30,1,4,5)};
    const auto removed=delta(DeleteTextStep{id(1),2,1});
    const auto impacted=analyzeDesignTextRangeImpact(plain,removed,mixed,initial);
    assert(impacted.output && impacted.output->affected_preimages==std::vector<TextRange>({mixed[0],mixed[1]}));
    assert(impacted.output->unaffected_afterimages.size()==1 && impacted.output->unaffected_afterimages[0].start.scalar_offset==3);
    const auto strictOverlap=analyzeDesignTextRangeImpact(plain,removed,mixed,initial,true);
    assert(strictOverlap.error==TextImpactError::invalid_range && !strictOverlap.output);
    const std::vector<TextRange> touching{range(40,1,0,1),range(50,1,1,2)};
    const auto strictTouching=analyzeDesignTextRangeImpact(plain,delta(InsertTextStep{id(1),5,"x",style()}),touching,initial,true);
    const auto looseTouching=analyzeDesignTextRangeImpact(plain,delta(InsertTextStep{id(1),5,"x",style()}),touching,initial,false);
    assert(strictTouching.output && looseTouching.output && strictTouching.output->affected_preimages.empty());
    assert(strictTouching.output->unaffected_afterimages==touching &&
           strictTouching.output->budget.structural_work==looseTouching.output->budget.structural_work+2);
    const auto adjacent=analyzeDesignTextRangeImpact(plain,delta(DeleteTextStep{id(1),3,1}),std::span{&mixed[0],1},initial);
    assert(adjacent.output && adjacent.output->affected_preimages.empty() && adjacent.output->unaffected_afterimages[0]==mixed[0]);
    const auto unicode=text("a\xc3\xa9\xf0\x9f\x98\x80" "b");
    const std::vector<TextRange> ur{range(10,1,1,3),range(20,1,3,4)};
    const auto u=analyzeDesignTextRangeImpact(unicode,delta(DeleteTextStep{id(1),2,1}),ur,initial);
    assert(u.output && u.output->affected_preimages==std::vector<TextRange>{ur[0]} && u.output->unaffected_afterimages[0].start.scalar_offset==2);
    const auto deleted=analyzeDesignTextRangeImpact(plain,delta(DeleteTextStep{id(1),1,1}),std::span{&mixed[0],1},initial);
    assert(deleted.output && deleted.output->affected_preimages==std::vector<TextRange>{mixed[0]});
    const auto reinsert=analyzeDesignTextRangeImpact(deleted.output->text,delta(InsertTextStep{id(1),1,"b",style()}),{},deleted.output->budget);
    assert(reinsert.output && reinsert.output->text==plain && reinsert.output->budget.steps==2 && reinsert.output->affected_preimages.empty());
    const auto split=analyzeDesignTextRangeImpact(plain,delta(SplitParagraphStep{id(1),2,id(2)}),one,initial);
    assert(split.output && split.output->affected_preimages.empty());
    auto spanning=range(40,1,1,1); spanning.end.paragraph_id=id(2); spanning.end.scalar_offset=2;
    const auto inSecond=range(50,2,2,3);
    const std::vector<TextRange> multiParagraph{spanning,inSecond};
    const auto crossDelete=analyzeDesignTextRangeImpact(split.output->text,
        delta(DeleteTextStep{id(2),0,1}),multiParagraph,split.output->budget);
    assert(crossDelete.output && crossDelete.output->affected_preimages==std::vector<TextRange>{spanning});
    auto movedSecond=inSecond; movedSecond.start.scalar_offset=1; movedSecond.end.scalar_offset=2;
    assert(crossDelete.output->unaffected_afterimages==std::vector<TextRange>{movedSecond});
    const auto merged=analyzeDesignTextRangeImpact(split.output->text,delta(MergeParagraphStep{id(1),id(2)}),split.output->unaffected_afterimages,split.output->budget);
    assert(merged.output && merged.output->text==plain && merged.output->unaffected_afterimages==one);
    auto across=range(60,1,2,2); across.end.paragraph_id=id(2); across.end.scalar_offset=0;
    const auto collapse=analyzeDesignTextRangeImpact(split.output->text,delta(MergeParagraphStep{id(1),id(2)}),std::span{&across,1},split.output->budget);
    assert(collapse.output && collapse.output->affected_preimages==std::vector<TextRange>{across});
    auto bad=anchor; bad.end.scalar_offset=99;
    failure(repeated,atOne,{bad},initial,TextImpactError::invalid_range);
    bad=anchor; bad.start.paragraph_id=id(99);
    failure(repeated,atOne,{bad},initial,TextImpactError::invalid_range);
    failure(repeated,atOne,{anchor,anchor},initial,TextImpactError::invalid_range);
    failure(repeated,delta(DeleteTextStep{id(1),99,1}),one,initial,TextImpactError::planner_failure);
    failure(repeated,delta(RestoreRichTextStateStep{}),one,initial,TextImpactError::unsupported_restore);
    auto invalidStyle=style(); invalidStyle.font_size=-1;
    failure(repeated,delta(InsertTextStep{id(1),0,"x",invalidStyle}),one,initial,TextImpactError::invalid_delta);
    auto near=TextImpactBudget{4095,3,1,1};
    const auto last=analyzeDesignTextRangeImpact(repeated,atOne,one,near);
    assert(last.output && last.output->budget.steps==4096);
    failure(repeated,atOne,one,last.output->budget,TextImpactError::limit);
    near={1,8U*1024U*1024U,1,1}; failure(repeated,atOne,one,near,TextImpactError::limit);
    near={1,3,64U*1024U*1024U,1}; failure(repeated,atOne,one,near,TextImpactError::limit);
    near={1,3,1,2000000}; failure(repeated,atOne,one,near,TextImpactError::limit);
    near={1,2,1,1}; failure(repeated,atOne,one,near,TextImpactError::invalid_budget);
    near={1,3,64U*1024U*1024U-24,1};
    const auto exactBytes=analyzeDesignTextRangeImpact(repeated,atOne,one,near);
    assert(exactBytes.output && exactBytes.output->budget.byte_work==64U*1024U*1024U);
    near={1,3,1,2000000-19};
    const auto exactWork=analyzeDesignTextRangeImpact(repeated,atOne,one,near);
    assert(exactWork.output && exactWork.output->budget.structural_work==2000000);
    // The analyzer repeats text planning per range. Its checked cumulative byte
    // budget deliberately rejects this case before the bulk transformer does.
    const auto longText=text(std::string(1024,'a'));
    std::vector<TextRange> many;
    for (unsigned i=0; i<40000; ++i) many.push_back(range(100+i*3,1,0,1));
    const auto append=delta(InsertTextStep{id(1),1024,"a",style()});
    assert(prepareDesignTextRangeTransform(longText,append,many).output);
    failure(longText,append,many,initial,TextImpactError::limit);
}
