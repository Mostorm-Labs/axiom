#include "canvas/interaction/touch_policy.hpp"
#include <cassert>
#include <limits>
using namespace canvas;
int main() {
  input::PointerSample sample{};sample.capabilities.tool=input::PointerTool::kFinger;
  interaction::TouchPolicy policy;
  using K=interaction::TouchContactKind;
  for (auto pen : {interaction::PenFingerMode::kUnified,interaction::PenFingerMode::kSeparated})
    for (auto palm : {interaction::PalmMode::kOff,interaction::PalmMode::kReject,interaction::PalmMode::kSmartEraser}) {
      policy.penFingerMode=pen;policy.palmMode=palm;
      sample.contact={3,3,0,true};assert(interaction::classifyTouchContact(sample,policy)==K::kPen);
      for (auto box : {input::ContactGeometry{4,3,0,true},input::ContactGeometry{3,4,0,true},input::ContactGeometry{2,8,0,true}}) {
        sample.contact=box;assert(interaction::classifyTouchContact(sample,policy)==K::kFinger);
      }
      sample.contact={30,20,0,true};assert(interaction::classifyTouchContact(sample,policy)==(palm==interaction::PalmMode::kOff?K::kFinger:K::kPalm));
      sample.contact.available=false;assert(interaction::classifyTouchContact(sample,policy)==K::kFinger);
      sample.contact={std::numeric_limits<float>::quiet_NaN(),20,0,true};assert(interaction::classifyTouchContact(sample,policy)==K::kFinger);
      sample.contact={0,20,0,true};assert(interaction::classifyTouchContact(sample,policy)==K::kFinger);
      sample.capabilities.tool=input::PointerTool::kPen;sample.contact={30,20,0,true};assert(interaction::classifyTouchContact(sample,policy)==K::kPen);
      sample.capabilities.tool=input::PointerTool::kUnknown;assert(interaction::classifyTouchContact(sample,policy)==K::kOther);
      sample.capabilities.tool=input::PointerTool::kFinger;
    }
}
