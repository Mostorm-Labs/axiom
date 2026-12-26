#include "session.hpp"
#include <iostream>
#include <stdexcept>

using namespace canvas;
namespace {
class Host final : public sdk::SessionPlatform {
  runtime::RuntimeComposition* runtime_=nullptr;
 public:
  sdk::Json open(runtime::RuntimeComposition& runtime,const sdk::Json&) override {
    runtime_=&runtime;return {{"ok",runtime.bindSurface(256,256)}};
  }
  bool resize(float w,float h,float) override {return runtime_&&runtime_->bindSurface(unsigned(w),unsigned(h));}
  bool lose() override {return false;}
  sdk::Json frame(bool) override {return {{"ok",runtime_&&runtime_->ownerPump()}};}
  bool shutdown() override {return true;}
  void release() noexcept override {runtime_=nullptr;}
  std::uint64_t nowNs() const noexcept override {return 1000000000;}
};
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
}
int main() {
 try {
  sdk::Session session(std::make_unique<Host>(),{});
  const auto call=[&](const sdk::Json& input){return sdk::Json::parse(session.call(input.dump()));};
  require(call({{"command","open"},{"documentId",std::string(32,'a')},{"builtinFonts",false}}).value("ok",false),"open");
  const auto basis=[&]{const auto s=call({{"command","state"}}).at("value");
    return sdk::Json{{"documentId",s.at("documentId")},{"target",s.at("target")},{"generation",s.at("generation")}};};
  const std::string group(31,'0');const auto groupId=group+"1";
  require(!call({{"command","beginIntentGroup"},{"groupId",groupId},{"basis",basis()}}).value("ok",true),"permission denied");
  require(call({{"command","multi"},{"action","permission"},{"mode",1}}).value("ok",false),"permission");
  std::vector<std::string> ids;
  for(int x:{10,70,130}) {
    auto r=call({{"command","createShape"},{"kind","rectangle"},{"bounds",{{"x",x},{"y",20},{"width",30},{"height",30}}}});
    require(r.value("ok",false),"create shape");ids.push_back(r.at("objectId"));
  }
  auto oldBasis=basis();auto foreign=oldBasis;foreign["target"]["viewEpoch"]="999";
  require(call({{"command","beginIntentGroup"},{"groupId",groupId},{"basis",foreign}}).value("code",std::string{})=="STALE","foreign basis");
  require(call({{"command","beginIntentGroup"},{"groupId",groupId},{"basis",oldBasis}}).value("ok",false),"begin group");
  const std::string batch1=group+"2",batch2=group+"3";
  const auto preview=call({{"command","previewGroupTransformObjects"},{"basis",oldBasis},{"groupId",groupId},{"batchId",batch1},
                           {"objectIds",{ids[0]}},{"matrix",{1,0,0,1,5,0}}});
  require(preview.value("ok",false) && preview.at("changed")==true && !preview.contains("commit") &&
          preview.at("preview")[0].at("matrix")[4]==15 && basis()==oldBasis,"preview must not commit");
  require(call({{"command","readIntentGroup"},{"groupId",groupId},{"basis",basis()}}).at("value").at("batches").empty(),"preview group empty");
  const auto noChange=call({{"command","groupTransformObjects"},{"basis",oldBasis},{"groupId",groupId},{"batchId",group+"7"},
                            {"objectIds",{ids[0]}},{"matrix",{1,0,0,1,0,0}}});
  require(noChange.value("ok",false) && noChange.at("changed")==false && basis()==oldBasis,"no-op batch");
  const auto grouped=[&](const std::string& batch,const std::string& id) {
    return call({{"command","groupTransformObjects"},{"basis",basis()},{"groupId",groupId},{"batchId",batch},
                 {"objectIds",{id}},{"matrix",{1,0,0,1,5,0}}});};
  require(grouped(batch1,ids[0]).value("changed",false),"first batch");
  require(call({{"command","transformObjects"},{"generation",basis().at("generation")},{"objectIds",{ids[2]}},
                {"matrix",{1,0,0,1,10,0}}}).value("changed",false),"interleaved edit");
  require(grouped(batch2,ids[1]).value("changed",false),"second batch");
  const auto shape=sdk::Json{{"id",group+"5"},{"kind","shape"},{"transform",{1,0,0,1,190,20}},
    {"shape","rectangle"},{"width",30},{"height",30},{"style",{{"fill",{1,1,1,1}},{"stroke",{0,0,0,1}},
    {"fillEnabled",true},{"strokeEnabled",true},{"strokeWidth",1},{"opacity",1}}}};
  require(call({{"command","groupInsertSceneShapes"},{"groupId",groupId},{"batchId",group+"6"},
                {"basis",basis()},{"objects",{shape}}}).value("changed",false),"group shape insertion");
  const auto status=call({{"command","readIntentGroup"},{"groupId",groupId},{"basis",basis()}}).at("value");
  require(status.at("batches").size()==4 && status.at("batches")[0].at("batchId")==group+"7" &&
          status.at("batches")[0].at("commits").empty() && status.at("batches")[1].at("batchId")==batch1 &&
          status.at("batches")[2].at("batchId")==batch2 && status.at("historyApplied")==true,"recover committed range");
  const auto beforeDuplicate=basis();
  require(!grouped(batch1,ids[0]).value("ok",true) && basis()==beforeDuplicate,"duplicate batch");
  require(!grouped(group+"7",ids[0]).value("ok",true) && basis()==beforeDuplicate,"duplicate no-op batch");
  const auto x=[&](const std::string& id){return call({{"command","readShape"},{"objectId",id}}).at("value").at("transform")[4].get<double>();};
  require(call({{"command","control"},{"kind","undo"}}).value("ok",false),"group undo");
  require(x(ids[0])==10 && x(ids[1])==70 && x(ids[2])==140 &&
          call({{"command","state"}}).at("value").at("objects")==3,"undo preserves interleaved edit");
  require(call({{"command","control"},{"kind","redo"}}).value("ok",false),"group redo");
  require(x(ids[0])==15 && x(ids[1])==75 && x(ids[2])==140 &&
          call({{"command","state"}}).at("value").at("objects")==4,"redo group");
  require(call({{"command","finishIntentGroup"},{"groupId",groupId},{"basis",basis()}}).value("ok",false),"finish");
  require(call({{"command","readIntentGroup"},{"groupId",groupId},{"basis",basis()}}).at("value").at("closed")==true,"finished status");
  require(!grouped(group+"4",ids[0]).value("ok",true),"finished group rejected");
  require(call({{"command","close"}}).value("ok",false),"close");
  std::cout<<"W16 native Session group PASS\n";
 } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
