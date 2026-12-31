#include "canvas/interaction/touch_stabilizer.hpp"
#include <cassert>
using namespace canvas;
using namespace canvas::interaction;
input::PointerSample sample(std::uint64_t id,input::PointerPhase phase,float w,float h,std::uint64_t seq){
 input::PointerSample s{};s.key={1,id,1};s.phase=phase;s.sequence=seq;s.timestampNs=seq*1000000;
 s.capabilities.tool=input::PointerTool::kFinger;s.contact={w,h,0,true};return s;
}
int main(){
 TouchPolicy p;p.palmMode=PalmMode::kSmartEraser;TouchStabilizer stable;
 auto down=sample(1,input::PointerPhase::kDown,8,7,1);assert(stable.submit(down,p).empty());
 auto move=sample(1,input::PointerPhase::kMove,30,20,2);assert(stable.submit(move,p).empty());
 move.sequence=3;move.timestampNs=3000000;const auto palm=stable.submit(move,p);
 assert(palm.size()==3&&palm[0].classified&&palm[0].kind==TouchContactKind::kPalm);
 TouchPolicy off;assert(stable.submit(sample(9,input::PointerPhase::kDown,3,3,9),off).size()==1);
 TouchPolicy separated;separated.penFingerMode=PenFingerMode::kSeparated;
 assert(stable.submit(sample(2,input::PointerPhase::kDown,3,3,10),separated).empty());
 const auto pen=stable.submit(sample(2,input::PointerPhase::kMove,3,3,11),off);
 assert(pen.size()==2&&pen[0].kind==TouchContactKind::kPen&&pen[0].policy.penFingerMode==PenFingerMode::kSeparated);
 assert(stable.submit(sample(3,input::PointerPhase::kDown,8,8,12),p).empty());
 assert(stable.submit(sample(4,input::PointerPhase::kDown,8,8,13),p).empty());
 assert(stable.submit(sample(3,input::PointerPhase::kMove,8,8,14),p).empty());
 const auto chord=stable.submit(sample(4,input::PointerPhase::kMove,8,8,15),p);
 assert(chord.size()==4&&chord[0].sample.phase==input::PointerPhase::kDown&&chord[1].sample.phase==input::PointerPhase::kDown);
 assert(stable.submit(sample(5,input::PointerPhase::kDown,8,8,16),p).empty());
 auto cancel=sample(5,input::PointerPhase::kCancel,8,8,17);assert(stable.submit(cancel,p).empty());
 auto missing=sample(6,input::PointerPhase::kDown,30,20,18);missing.contact.available=false;assert(stable.submit(missing,p).size()==1);
}
