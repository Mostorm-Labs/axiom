#include "../src/partial_erase_geometry.hpp"
#include "canvas/interaction/eraser_session.hpp"
#include <array>
#include <cassert>
using namespace canvas;
namespace {
struct Submit final : interaction::EraseSubmitPort { interaction::SubmitResult submit(const semantic::DeleteObjectsOp& op) override {++calls;last=op;return interaction::SubmitResult::acceptedResult();} int calls=0; semantic::DeleteObjectsOp last;};
foundation::ObjectId id(std::uint64_t v){return foundation::ObjectId::fromUint64(v);}
void mixed_candidates_only_delete_ink(){
 Submit s; interaction::EraserSession e(s);
 const std::array<interaction::EraseCandidate,7> c{{
  {id(1),semantic::ObjectKind::kVectorStroke,true,false},{id(2),semantic::ObjectKind::kDabStroke,true,false},
  {id(3),semantic::ObjectKind::kShape,true,false},{id(4),semantic::ObjectKind::kRichText,true,false},
  {id(5),semantic::ObjectKind::kImage,true,false},{id(6),semantic::ObjectKind::kVectorStroke,false,false},
  {id(7),semantic::ObjectKind::kDabStroke,true,true}}};
 assert(e.begin()); assert(e.sweep(c)); assert(e.commit()); assert(s.calls==1); assert(s.last.object_ids==std::vector<foundation::ObjectId>({id(1),id(2)}));
}
void cancel_and_empty_submit_nothing(){
 Submit s; interaction::EraserSession e(s); assert(e.begin()); e.cancel(); assert(!e.commit());
 const std::array<interaction::EraseCandidate,1> c{{{id(8),semantic::ObjectKind::kConnector,true,false}}}; assert(e.begin()); assert(e.sweep(c)); assert(!e.commit()); assert(s.calls==0);
}
}
void preserve_sweep_turns(){
 std::array<foundation::WorldPoint,10> trace{{
  {1,1},{1,3},{1,5},{1,4},{1,2},{3,2},{7,2},{7,2},{8,3},{9,4}
 }};
 auto n=interaction::compactAxisAlignedEraseTrace(trace);
 assert(n==6);
 assert(trace[0].y==1 && trace[1].y==5 && trace[2].y==2);
 assert(trace[3].x==7 && trace[4].x==8 && trace[5].x==9);
}
void independent_sweep_history(){
 const std::array<foundation::WorldPoint,4> trace{{{1,0},{1,2},{1,4},{1,6}}};
 auto local=interaction::partialEraseGeometry(trace,{},9);
 assert(local);
 auto& sweep=std::get<semantic::SweptCircleMask>(*local);
 assert(sweep.segments.size()==3);
 const auto* storage=sweep.segments.data();
 auto a=interaction::singleEraseHit(id(1),std::move(*local));
 assert(std::get<semantic::SweptCircleMask>(a.masks.front().geometry).segments.data()==storage);
 auto b=interaction::singleEraseHit(id(2),a.masks.front().geometry);
 assert(a.masks==b.masks && a.object_id!=b.object_id);
 std::get<semantic::SweptCircleMask>(b.masks.front().geometry).segments.clear();
 assert(a.masks.front().geometry==*interaction::partialEraseGeometry(trace,{},9));
}
int main(){independent_sweep_history();preserve_sweep_turns();mixed_candidates_only_delete_ink();cancel_and_empty_submit_nothing();}
