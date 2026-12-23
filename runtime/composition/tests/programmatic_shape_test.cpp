#include "canvas/interaction/canvas_editing_runtime.hpp"
#include <limits>
#include <stdexcept>
using namespace canvas;
class InspectShape final : public interaction::CanvasEditingRuntime {
 public:
  auto objects() const { return semanticObjects_.allObjects(); }
  auto roots() const { return semanticObjects_.children(std::nullopt); }
};
int main() {
  InspectShape runtime;
  if (!runtime.bindSurface(400,300) || !runtime.setSelectionMode(true)) throw std::runtime_error("setup");
  runtime::CanvasAppearance style;
  style.fill = {.8F,.9F,1,1};
  const auto shape=runtime.createProgrammaticShape(1, 20,30,120,60,style);
  auto before=runtime.objects();
  if (!shape || before.size()!=1 || before.front().id!=*shape || before.front().kind!=semantic::ObjectKind::kShape ||
      std::get<semantic::ShapeContent>(before.front().content).width!=120 || runtime.selectedObjectCount()!=0 ||
      !runtime.selectionMode()) throw std::runtime_error("shape creation or selection isolation");
  if (!runtime.selectAtViewPoint(40,50) || runtime.selectedObjectCount()!=1) throw std::runtime_error("selection setup");
  const auto second=runtime.createProgrammaticShape(2, 200,30,100,60,style);
  if (!second || !runtime.selectedObjectRecord() || runtime.selectedObjectRecord()->id!=*shape)
    throw std::runtime_error("shape changed active selection");
  const auto two=runtime.objects();
  semantic::Transform2D delta;delta.tx=20;
  const std::vector<foundation::ObjectId> ids{*second};
  const auto moved=runtime.transformProgrammaticObjects(ids,delta,runtime.semanticGeneration().value());
  if (!moved || !*moved || !runtime.selectedObjectRecord() || runtime.selectedObjectRecord()->id!=*shape ||
      runtime.objects()==two) throw std::runtime_error("ID transform did not preserve selection");
  const auto movedObjects=runtime.objects();
  if (!runtime.undo() || runtime.objects()!=two || !runtime.redo() || runtime.objects()!=movedObjects ||
      !runtime.undo() || runtime.objects()!=two) throw std::runtime_error("ID transform history");
  const auto unchanged=runtime.transformProgrammaticObjects(ids,{},runtime.semanticGeneration().value());
  if (!unchanged || *unchanged || runtime.objects()!=two) throw std::runtime_error("identity transform should not commit");
  if (runtime.transformProgrammaticObjects(ids,delta,0) || runtime.objects()!=two)
    throw std::runtime_error("stale transform mutated document");
  const auto removed=runtime.deleteProgrammaticObjects(ids,runtime.semanticGeneration().value());
  if (!removed || !*removed || runtime.objects()!=before || !runtime.selectedObjectRecord() ||
      runtime.selectedObjectRecord()->id!=*shape) throw std::runtime_error("ID delete disturbed unrelated selection");
  if (!runtime.undo() || runtime.objects()!=two) throw std::runtime_error("ID delete undo");
  if (runtime.createProgrammaticShape(1, 0,0,-1,60,style) ||
      runtime.createProgrammaticShape(1, std::numeric_limits<double>::quiet_NaN(),0,1,1,style) || runtime.objects()!=two)
    throw std::runtime_error("invalid shape mutated document");
  if (!runtime.undo() || runtime.objects()!=before || !runtime.redo() || runtime.objects()!=two)
    throw std::runtime_error("shape history");
  const auto third=runtime.createProgrammaticShape(1,20,150,60,40,style);
  const auto fourth=runtime.createProgrammaticShape(1,100,150,60,40,style);
  if (!third || !fourth) throw std::runtime_error("group setup");
  const auto ungrouped=runtime.objects();
  runtime::SectionIntent group;group.action=runtime::SectionAction::kGroup;
  group.objects={*third,*fourth};group.expectedSemanticGeneration=runtime.semanticGeneration().value();
  const auto grouped=runtime.executeProgrammaticGroup(group);
  if(grouped.failure!=runtime::SectionFailure::kNone || grouped.objectId.isZero() ||
     runtime.objects().size()!=ungrouped.size()+1 || !runtime.selectedObjectRecord() ||
     runtime.selectedObjectRecord()->id!=*shape) throw std::runtime_error("ID group disturbed unrelated selection");
  if(!runtime.undo() || runtime.objects()!=ungrouped) throw std::runtime_error("ID group undo");
  const auto prior=runtime.roots();
  const auto ordered=runtime.orderProgrammaticObjects({*second,*third},true);
  const auto front=runtime.roots();
  if(!ordered||!*ordered||front[front.size()-2].id!=*second||front.back().id!=*third ||
     !runtime.selectedObjectRecord()||runtime.selectedObjectRecord()->id!=*shape) throw std::runtime_error("order front or isolation");
  const auto noOrder=runtime.orderProgrammaticObjects({*third,*second},true);
  if(!noOrder||*noOrder||runtime.roots()!=front)throw std::runtime_error("order no-op");
  if(!runtime.undo()||runtime.roots()!=prior||!runtime.redo()||runtime.roots()!=front)throw std::runtime_error("order undo redo");
  const auto back=runtime.orderProgrammaticObjects({*second,*third},false);
  if(!back||!*back||runtime.roots()[0].id!=*second||runtime.roots()[1].id!=*third)throw std::runtime_error("order back");
  const auto beforeStyle=runtime.objects();
  runtime::AppearancePatch stylePatch;stylePatch.opacity=.4;
  const auto styled=runtime.styleProgrammaticObjects({*second,*third},stylePatch);
  const auto afterStyle=runtime.objects();
  if(!styled||!*styled||afterStyle==beforeStyle||!runtime.selectedObjectRecord()||runtime.selectedObjectRecord()->id!=*shape)
    throw std::runtime_error("style change or isolation");
  const auto sameStyle=runtime.styleProgrammaticObjects({*second,*third},stylePatch);
  if(!sameStyle||*sameStyle||runtime.objects()!=afterStyle)throw std::runtime_error("style no-op");
  stylePatch.opacity=2;
  if(runtime.styleProgrammaticObjects({*second,*third},stylePatch)||runtime.objects()!=afterStyle)throw std::runtime_error("invalid style mutated");
  if(!runtime.undo()||runtime.objects()!=beforeStyle||!runtime.redo()||runtime.objects()!=afterStyle)throw std::runtime_error("style undo redo");
}
