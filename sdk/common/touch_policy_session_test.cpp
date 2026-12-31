#include "session.hpp"
#include <iostream>
#include <stdexcept>
using namespace canvas;
namespace {
class RasterHost final : public sdk::SessionPlatform {
  runtime::RuntimeComposition* owner_=nullptr;
 public:
  bool supportsInteractionMode() const noexcept override{return true;}
  sdk::Json open(runtime::RuntimeComposition& owner,const sdk::Json&) override {owner_=&owner;return {{"ok",owner.bindSurface(256,256)}};}
  bool resize(float w,float h,float) override{return owner_&&owner_->bindSurface(unsigned(w),unsigned(h));}
  bool lose() override{return false;}
  sdk::Json frame(bool) override{return {{"ok",owner_&&owner_->ownerPump()}};}
  bool shutdown() override{return true;}
  void release() noexcept override{owner_=nullptr;}
  std::uint64_t nowNs()const noexcept override{return 1'000'000'000;}
};
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
sdk::Json call(sdk::Session& s,sdk::Json j){return sdk::Json::parse(s.call(j.dump()));}
}
int main(){try {
  sdk::Session a(std::make_unique<RasterHost>()),b(std::make_unique<RasterHost>());
  require(call(a,{{"command","open"},{"documentId",std::string(32,'a')},{"builtinFonts",false}}).at("ok"),"open A");
  require(call(b,{{"command","open"},{"documentId",std::string(32,'b')},{"builtinFonts",false}}).at("ok"),"open B");
  const sdk::Json read={{"command","touchPolicy"},{"action","read"}};
  const auto defaults=call(a,read).at("value");
  require(defaults.at("penFingerMode")=="unified"&&defaults.at("palmMode")=="off","defaults");
  require(defaults.at("palmEraser").at("mode")=="followTool","default follows tool");
  const auto setMode=[&](sdk::Json mode) {
    return call(a,{{"command","touchPolicy"},{"action","set"},{"policy",{{"palmEraser",{{"mode",mode}}}}}});
  };
  for(const auto* mode:{"followTool","partial","object"}) {
    require(setMode(mode).at("ok") && call(a,read).at("value").at("palmEraser").at("mode")==mode,"mode round trip");
  }
  require(!setMode("unknown").at("ok").get<bool>() && !setMode(1).at("ok").get<bool>(),"invalid modes");
  const sdk::Json update={{"command","touchPolicy"},{"action","set"},{"policy",{{"penFingerMode","separated"},{"palmMode","smartEraser"},{"palmThreshold",{{"width",30},{"height",20}}}}}};
  const auto changed=call(a,update);require(changed.at("ok")&&changed.at("value").at("palmThreshold").at("width")==30,"set");
  require(changed.at("value").at("palmEraser").at("mode")=="object","patch preserves mode");
  require(call(b,read).at("value")==defaults,"instance isolation");
#if defined(AXIOM_TOUCH_ACCEPTANCE_DIAGNOSTICS)
  require(call(a,{{"command","multi"},{"action","permission"},{"mode",1}}).at("ok"),"diagnostic permission");
  const auto pointer=[&](int source,int id,int phase,int time,int x,int y,int w,int h){return call(a,{{"command","pointer"},{"source",source},{"pointer",id},{"phase",phase},{"timestampNs",time},{"x",x},{"y",y},{"width",w},{"height",h},{"geometryAvailable",w>0&&h>0}}).value("ok",false);};
  require(pointer(2,1,0,100,20,100,0,0)&&pointer(2,1,1,200,60,100,0,0),"diagnostic pen");
  require(pointer(3,2,0,300,90,40,30,20)&&pointer(3,2,1,400,90,80,30,20),"diagnostic palm");
  const auto facts=call(a,{{"command","__touchAcceptance"}}).at("value");
  require(facts.at("writers")==1&&facts.at("erasers")==1&&facts.at("contacts").size()==2,"diagnostic actual owners");
  require(pointer(3,2,3,500,90,80,30,20)&&pointer(2,1,3,600,60,100,0,0),"diagnostic cancel");
#endif
  const auto bad=call(a,{{"command","touchPolicy"},{"action","set"},{"policy",{{"palmThreshold",{{"width",0}}}}}});
  require(!bad.at("ok").get<bool>()&&call(a,read).at("value")==changed.at("value"),"invalid update atomic");
  require(call(a,{{"command","touchPolicy"},{"action","reset"}}).at("value")==defaults,"reset");
  for (const auto* mode:{"view","inspect"}) {
    sdk::Session readonly(std::make_unique<RasterHost>());
    require(call(readonly,{{"command","open"},{"documentId",std::string(32,'c')},{"builtinFonts",false},{"interactionMode",mode}}).at("ok"),"open read-only session");
    require(call(readonly,update).at("ok")&&call(readonly,read).at("value").at("palmMode")=="smartEraser","read-only session policy");
    require(call(readonly,{{"command","touchPolicy"},{"action","reset"}}).at("value")==defaults,"read-only reset");
    require(call(readonly,{{"command","close"}}).at("ok"),"close read-only session");
  }
  require(call(a,{{"command","close"}}).at("ok")&&call(b,{{"command","close"}}).at("ok"),"close");
  std::cout<<"touch policy defaults, set, validation, isolation and reset PASS\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
