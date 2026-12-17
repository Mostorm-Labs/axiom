#include "session.hpp"
#include "canvas/semantic/codec.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <iostream>

using namespace canvas;
namespace {
// This host provides a real shared Runtime raster surface. It does not own
// editing or document state and is not a renderer/pressure test double.
class RasterHost final : public sdk::SessionPlatform {
    runtime::RuntimeComposition* owner_=nullptr;
public:
    sdk::Json open(runtime::RuntimeComposition& owner,const sdk::Json&) override {
        owner_=&owner;return {{"ok",owner.bindSurface(256,256)}};
    }
    bool resize(float w,float h,float) override{return owner_&&owner_->bindSurface(unsigned(w),unsigned(h));}
    bool lose() override{return false;}
    sdk::Json frame(bool) override{return {{"ok",owner_&&owner_->ownerPump()}};}
    bool shutdown() override{return true;}
    void release() noexcept override{owner_=nullptr;}
    std::uint64_t nowNs()const noexcept override{return 1'000'000'000;}
};
void require(bool v,const char* m){if(!v)throw std::runtime_error(m);}
}
int main(){
    std::vector<std::uint8_t> lastOperation;
    sdk::SessionCallbacks callbacks;callbacks.context=&lastOperation;
    callbacks.operation=[](void* context,const std::uint8_t* data,std::size_t size)noexcept{
        *static_cast<std::vector<std::uint8_t>*>(context)={data,data+size};
    };
    sdk::Session session(std::make_unique<RasterHost>(),callbacks);
    const auto call=[&](sdk::Json j){const auto reply=sdk::Json::parse(session.call(j.dump()));require(reply.value("ok",false),reply.dump().c_str());return reply;};
    call({{"command","open"},{"documentId",std::string(32,'9')},{"builtinFonts",false}});
    const auto diagnostic = [&](const char* action) {
        return call({{"command", "diagnostics"}, {"action", action}}).at("value");
    };
    const auto setPreviewColor = [&](const sdk::Json& color) {
        return call({{"command", "diagnostics"}, {"action", "setInkPreviewColor"}, {"color", color}}).at("value");
    };
    const auto initialState = call({{"command", "state"}}).at("value");
    const auto initialBrush = call({{"command", "readInkBrush"}}).at("value");
    require(initialState.at("eraserMode")==1,"the first eraser should remove whole objects");
    require(initialBrush.is_object() && initialBrush.at("size")==4 && initialBrush.at("thinning")==0 &&
            initialBrush.at("roundMode")==2, "a new SDK session starts with the fixed-width handdrawn pen");
    const auto readMode = [&] {
        return call({{"command", "boardColorMode"}, {"action", "read"}}).at("value");
    };
    const auto setMode = [&](const char* mode) {
        return call({{"command", "boardColorMode"}, {"action", "set"}, {"mode", mode}}).at("value");
    };
    require(readMode() == "light" && call({{"command","version"}}).at("features").at("boardColorMode") == 1,
            "original document colors must be the default");
    require(setMode("dark") == "dark" && setMode("dark") == "dark" && readMode() == "dark",
            "setting the same presentation mode twice must be idempotent");
    for (const auto& mode : {sdk::Json("auto"), sdk::Json(1), sdk::Json(false), sdk::Json(nullptr)}) {
        const sdk::Json request{{"command", "boardColorMode"}, {"action", "set"}, {"mode", mode}};
        require(sdk::Json::parse(session.call(request.dump())).at("code") == "INVALID_ARGUMENT",
                "unsupported board color mode accepted");
    }
    const std::vector<std::uint8_t> extraBytes{1};
    require(sdk::Json::parse(session.call(R"({"command":"boardColorMode","action":"set","mode":"light"})",
                                          extraBytes)).at("code") == "INVALID_ARGUMENT",
            "unexpected binary payload accepted");
    require(readMode() == "dark" && setMode("light") == "light" && lastOperation.empty() &&
            call({{"command","state"}}).at("value") == initialState, "color mode mutated document or camera");
    require(diagnostic("readInkPreviewColor").is_null(), "ink preview must follow committed paint by default");
    const auto tint = sdk::Json::array({.125, .75, .25, .5});
    require(setPreviewColor(tint) == tint && diagnostic("readInkPreviewColor") == tint,
            "fixed ink preview paint round trip");
    require(call({{"command","version"}}).at("features").at("inkPreviewHold") == 1 &&
            diagnostic("readInkPreviewHoldMs") == 0, "default preview hold");
    const auto hold = [](const sdk::Json& ms) {
        return sdk::Json{{"command","diagnostics"},{"action","setInkPreviewHoldMs"},{"ms",ms}};
    };
    for (const int ms : {250, 251, 1000, 0, 93})
        require(call(hold(ms)).at("value") == ms && diagnostic("readInkPreviewHoldMs") == ms,
                "preview hold round trip");
    for (const auto& invalid : sdk::Json::array({-1, 1001, 1.5, true, nullptr, "80"}))
        require(sdk::Json::parse(session.call(hold(invalid).dump())).at("code") == "INVALID_ARGUMENT",
                "invalid hold accepted");
    require(sdk::Json::parse(session.call(hold(1).dump(), extraBytes)).at("code") == "INVALID_ARGUMENT" &&
            diagnostic("readInkPreviewHoldMs") == 93 && diagnostic("readInkPreviewColor") == tint,
            "rejected hold must preserve live presentation options");
    for (const auto& invalid : {sdk::Json::array({0, 1, 0}), sdk::Json::array({0, false, 0, 1}),
                                sdk::Json::array({0, 1.1, 0, 1}), sdk::Json::array({0, 1, 0, -.01})}) {
        const auto request = sdk::Json{{"command", "diagnostics"}, {"action", "setInkPreviewColor"}, {"color", invalid}};
        const auto reply = sdk::Json::parse(session.call(request.dump()));
        require(!reply.value("ok", true) && reply.at("code") == "INVALID_ARGUMENT",
                "invalid ink preview paint must be rejected");
        require(diagnostic("readInkPreviewColor") == tint, "invalid preview setting changed paint");
    }
    require(setPreviewColor(nullptr).is_null() && diagnostic("readInkPreviewColor").is_null(),
            "captured ink preview paint round trip");
    const auto updatedState = call({{"command", "state"}}).at("value");
    for (const char* key : {"generation", "objects", "canUndo", "canRedo"})
        require(updatedState.at(key) == initialState.at(key), "preview setting changed document or history");
    require(lastOperation.empty() && call({{"command", "readInkBrush"}}).at("value") == initialBrush,
            "preview setting published an operation or changed brush defaults");
    const auto presetConfig = [&](const char* profile, unsigned revision) {
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",revision}});
        return call({{"command","readInkBrush"}}).at("value");
    };
    require(presetConfig("round-handdrawn",7)==initialBrush, "startup brush and current round preset diverged");
    auto regular=presetConfig("round-regular",5);
    require(regular.at("size")==4 && regular.at("roundMode")==1, "fixed round width");
    regular["size"]=9;
    call({{"command","control"},{"kind","inkBrush"},{"value",regular}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==9, "fixed round width override");
    const auto oldRound=presetConfig("round-handdrawn",6);
    require(oldRound.at("size")==16 && oldRound.at("thinning")==.5 &&
            presetConfig("fountain-pen-v1",9).at("size")==8 && presetConfig("pencil-compact-v1",3).at("size")==16 &&
            presetConfig("chalk-compact-v1",5).at("size")==24, "previous presets changed");
    const auto laserDefaults=presetConfig("laser-transient",3);
    require(laserDefaults.at("size")==16 && laserDefaults.at("opacity")==.75 &&
            laserDefaults.at("laserTailLength")==4000 && laserDefaults.at("laserFadeMs")==4000,
            "updated laser trail length and lifetime");
    call({{"command","control"},{"kind","eraser"},{"mode",2}});
    call({{"command","control"},{"kind","tool"},{"value",0}});
    call({{"command","control"},{"kind","tool"},{"value",2}});
    require(call({{"command","state"}}).at("value").at("eraserMode")==2, "reselecting eraser retains partial mode");
    call({{"command","control"},{"kind","eraser"},{"mode",1}});
    std::uint64_t timestamp=1'000'000;
    unsigned pointer=1;
    for(const auto profile:{"round-regular","round-handdrawn","marker-compact-v1","chalk-compact-v1","crayon-wax-v1","watercolor-lite-v1","laser-transient"}){
        const bool laser=std::string_view(profile)=="laser-transient";
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",laser?2:1}});
        const auto c=call({{"command","readInkBrush"}}).at("value");require(c.at("pressureSource")==1,"native default pressure source");
        if(laser)require(c.at("size")==16&&c.at("opacity")==.75&&c.at("laserTailLength")==1500&&
            c.at("laserFadeMs")==1500,"native laser preset defaults");
        call({{"command","control"},{"kind","inkBrush"},{"value",c}});
        const auto count=call({{"command","state"}}).at("value").at("objects");
        for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",90},{"pressure",.99},{"pressureAvailable",false}});}
        const auto state=call({{"command","state"}}).at("value");
        require(state.at("objects").get<unsigned>()==count.get<unsigned>()+(laser?0:1),"native family canonical mutation");
        const auto snapshot=call({{"command","snapshot"},{"generation",state.at("generation")},{"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}}});
        require(!session.bytes().empty()&&snapshot.contains("checkpointDigest"),"native snapshot bytes");++pointer;
    }
    // Editing public controls after selecting visual revision 2 must preserve
    // its private evaluator/resource binding through real operation encoding.
    call({{"command","control"},{"kind","preset"},{"profileId","chalk-compact-v1"},{"revision",2}});
    auto config=call({{"command","readInkBrush"}}).at("value");config["size"]=30;
    call({{"command","control"},{"kind","inkBrush"},{"value",config}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==30,"visual preset config edit rejected");
    for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",130},{"pressure",.99},{"pressureAvailable",false}});}
    const auto visual=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(visual.ok(),"visual operation encoding");
    const auto& bound=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(visual.operation.payload).object.content).stroke.config;
    require(bound.algorithmVersion==2&&bound.materialVersion==2&&bound.materialResourceId==foundation::kInkMaterialV2ResourceId,"public config edit reverted visual preset binding");
    // Real SDK decoding must admit the shared vector controls, preserve them
    // through AddStroke, and not inflate the last knot on a delayed release.
    call({{"command","control"},{"kind","preset"},{"profileId","round-handdrawn"},{"revision",2}});
    auto tuned=call({{"command","readInkBrush"}}).at("value");
    tuned["thinning"]=.99;tuned["streamline"]=.13;tuned["smoothing"]=.61;
    tuned["easing"]=1;tuned["pressureModel"]=2;
    tuned["startTaper"]=0;tuned["endTaper"]=16;tuned["startCap"]=true;tuned["endCap"]=true;
    call({{"command","control"},{"kind","inkBrush"},{"value",tuned}});
    const auto tuning=call({{"command","readInkBrush"}}).at("value");
    for(const char* key:{"thinning","streamline","smoothing","easing","pressureModel","startTaper","endTaper","startCap","endCap"})
        require(tuning.at(key)==tuned.at(key),"vector tuning readback lost a parameter");
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){timestamp+=phase==2?200'000'000:10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",phase?180:30},{"y",180},{"pressure",.5},{"pressureAvailable",false}});}
    const auto tunedOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(tunedOperation.ok(),"tuned operation encoding");
    const auto& stroke=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(tunedOperation.operation.payload).object.content).stroke;
    require(stroke.config.algorithmVersion==4&&stroke.config.signalVersion==3,"public tuning promotion missed quality evaluator");
    require(stroke.knots.back().pressure<=stroke.knots.front().pressure,"stationary release inflated pressure");

    call({{"command","control"},{"kind","preset"},{"profileId","round-handdrawn"},{"revision",7}});
    auto round=call({{"command","readInkBrush"}}).at("value");
    require(round.at("size")==4&&round.at("opacity")==1&&round.at("thinning")==0&&
        round.at("streamline")==0&&round.at("smoothing")==.5,"general round pen defaults");
    round["size"]=8;
    call({{"command","control"},{"kind","inkBrush"},{"value",round}});
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",195},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto roundOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(roundOperation.ok(),"general round pen operation encoding");
    const auto& roundConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(roundOperation.operation.payload).object.content).stroke.config;
    require(roundConfig.algorithmVersion==4&&roundConfig.size==8&&roundConfig.thinning==0&&
        std::lround(roundConfig.color[0]*255)==10&&std::lround(roundConfig.color[1]*255)==62&&
        std::lround(roundConfig.color[2]*255)==219,
        "general round pen did not retain its evaluator, width and color in AddStroke");

    call({{"command","control"},{"kind","preset"},{"profileId","highlighter-compact-v1"},{"revision",1}});
    auto highlighter=call({{"command","readInkBrush"}}).at("value");
    require(highlighter.at("family")==2&&highlighter.at("size")==24&&
        std::abs(highlighter.at("opacity").get<double>()-.45)<1e-6&&
        highlighter.at("markerAngle")==std::numbers::pi/4&&highlighter.at("markerFlatness")==.6&&
        highlighter.at("thinning")==0&&highlighter.at("streamline")==0&&highlighter.at("smoothing")==.5&&
        highlighter.at("startTaper")==0&&highlighter.at("endTaper")==0&&
        highlighter.at("startCap")==false&&highlighter.at("endCap")==false&&
        highlighter.at("pressureSource")==1&&highlighter.at("pressureModel")==2&&highlighter.at("easing")==1,
        "highlighter defaults");
    highlighter["size"]=32;
    call({{"command","control"},{"kind","inkBrush"},{"value",highlighter}});
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",220+10*phase},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto highlightOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(highlightOperation.ok(),"highlighter operation encoding");
    const auto& highlightConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(highlightOperation.operation.payload).object.content).stroke.config;
    require(highlightConfig.family==foundation::InkFamily::kMarker&&highlightConfig.algorithmVersion==4&&
        highlightConfig.size==32&&highlightConfig.markerAngle==std::numbers::pi/4&&highlightConfig.markerFlatness==.6&&
        !highlightConfig.startCap&&!highlightConfig.endCap&&std::abs(highlightConfig.opacity-.45)<1e-6&&
        std::lround(highlightConfig.color[0]*255)==255&&std::lround(highlightConfig.color[1]*255)==235&&
        std::lround(highlightConfig.color[2]*255)==59,"highlighter stroke lost its preset parameters");

    call({{"command","control"},{"kind","preset"},{"profileId","fountain-pen-v1"},{"revision",6}});
    require(call({{"command","readInkBrush"}}).at("value").at("size")==10,"existing fountain pen revision changed");
    const auto presets=call({{"command","presets"}}).at("value");
    require(std::any_of(presets.begin(),presets.end(),[](const auto& preset){
        return preset.at("profileId")=="fountain-pen-v1"&&preset.at("revision")==10;
    }),"dense fountain preset missing from the consumer catalog");
    call({{"command","control"},{"kind","preset"},{"profileId","fountain-pen-v1"},{"revision",10}});
    auto fountain=call({{"command","readInkBrush"}}).at("value");
    require(fountain.at("family")==1&&fountain.at("size")==4&&fountain.at("color")==sdk::Json::array({0,0,0,1}),
            "fountain pen defaults");
    fountain["size"]=12;
    call({{"command","control"},{"kind","inkBrush"},{"value",fountain}});
    const auto verticalPressure=[&](int startY,int stepY){
        ++pointer;
        for(unsigned i=0;i<=12;++i){
            timestamp+=10'000'000;
            call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
                {"phase",i==0?0:i==12?2:1},{"x",200},{"y",startY+int(i)*stepY},
                {"pressure",.5},{"pressureAvailable",false}});
        }
        const auto decoded=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
        require(decoded.ok(),"fountain pen operation encoding");
        const auto& stroke=std::get<semantic::CompactStrokeContent>(
            std::get<semantic::AddStrokeOp>(decoded.operation.payload).object.content).stroke;
        require(stroke.config.size==12&&stroke.config.color==std::array<double,4>{0,0,0,1}&&
                stroke.config.signalVersion==5&&stroke.knots.size()>=2,
                "fountain pen changed preset during width edit");
        return stroke.knots[stroke.knots.size()/2].pressure;
    };
    const auto down=verticalPressure(35,7), up=verticalPressure(119,-7);
    require(down>49000&&up<16000,"fountain pen downstroke must be thicker than its upstroke");

    unsigned latestPencilRevision=0;
    for(const auto& preset:presets){
        if(preset.at("profileId")=="pencil-compact-v1")
            latestPencilRevision=std::max(latestPencilRevision,preset.at("revision").get<unsigned>());
    }
    call({{"command","control"},{"kind","preset"},{"profileId","pencil-compact-v1"},{"revision",latestPencilRevision}});
    ++pointer;
    for(unsigned i=0;i<=10;++i){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",i==0?0:i==10?2:1},{"x",20+20*i},{"y",155},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto fastPencilOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(fastPencilOperation.ok(),"fast graphite stroke operation encoding");
    const auto& fastPencil=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(fastPencilOperation.operation.payload).object.content).stroke;
    require(fastPencil.config.materialResourceId==foundation::kInkPencilGraphiteResourceId&&
        fastPencil.config.size==12&&fastPencil.config.thinning==1&&fastPencil.config.minWidthRatio==.1&&
        fastPencil.config.maxWidthRatio==1,"default fast pencil stroke changed its graphite material or nominal width range");
    require(fastPencil.knots.size()>2&&fastPencil.knots.back().pressure>=13107,
        "fast default Pencil collapses below the simulated pressure floor");

    call({{"command","control"},{"kind","preset"},{"profileId","pencil-compact-v1"},{"revision",2}});
    auto pencil=call({{"command","readInkBrush"}}).at("value");
    require(pencil.at("size")==16&&pencil.at("thinning")==1&&pencil.at("minWidthRatio")==.1&&
        pencil.at("maxWidthRatio")==1&&pencil.at("pressureModel")==2,"historical pencil defaults");
    pencil["minWidthRatio"]=.25;pencil["maxWidthRatio"]=3;
    call({{"command","control"},{"kind","inkBrush"},{"value",pencil}});
    const auto adjustedPencil=call({{"command","readInkBrush"}}).at("value");
    require(adjustedPencil.at("minWidthRatio")==.25&&adjustedPencil.at("maxWidthRatio")==3,"pencil limits lost in readback");
    ++pointer;
    for(unsigned phase:{0U,1U,2U}){
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
            {"phase",phase},{"x",30+40*phase},{"y",175},{"pressure",.5},{"pressureAvailable",false}});
    }
    const auto pencilOperation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(pencilOperation.ok(),"graphite operation encoding");
    const auto& pencilConfig=std::get<semantic::CompactStrokeContent>(
        std::get<semantic::AddStrokeOp>(pencilOperation.operation.payload).object.content).stroke.config;
    require(pencilConfig.materialResourceId==foundation::kInkPencilGraphiteResourceId&&
        pencilConfig.minWidthRatio==.25&&pencilConfig.maxWidthRatio==3,"pencil tuning lost its captured graphite binding");
    pencil["maxWidthRatio"]=.2;
    const auto invalidPencil=sdk::Json::parse(session.call(sdk::Json{{"command","control"},{"kind","inkBrush"},{"value",pencil}}.dump()));
    require(!invalidPencil.value("ok",true)&&call({{"command","readInkBrush"}}).at("value")==adjustedPencil,
        "inverted pencil limits changed live config");
    pencil["maxWidthRatio"]=3.01;
    require(!sdk::Json::parse(session.call(sdk::Json{{"command","control"},{"kind","inkBrush"},{"value",pencil}}.dump())).value("ok",true),
        "accepted pencil maximum beyond three times the size");
    pencil["minWidthRatio"]=0;pencil["maxWidthRatio"]=0;
    call({{"command","control"},{"kind","inkBrush"},{"value",pencil}});
    require(call({{"command","readInkBrush"}}).at("value").at("maxWidthRatio")==0,"zero pencil width limit rejected");

    for(unsigned revision:{6U,7U,8U}){
        call({{"command","control"},{"kind","preset"},{"profileId","crayon-wax-v1"},{"revision",revision}});
        auto wax=call({{"command","readInkBrush"}}).at("value");
        require(wax.at("size")== (revision==8 ? 18 : 16),"crayon preset default width");
        wax["size"]=24;
        wax["thinning"]=.5;
        call({{"command","control"},{"kind","inkBrush"},{"value",wax}});
        ++pointer;
        for(unsigned phase:{0U,1U,2U}){
            timestamp+=10'000'000;
            call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},
                {"x",30+40*phase},{"y",210},{"pressure",.5},{"pressureAvailable",false}});
        }
        const auto operation=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
        require(operation.ok(),"wax operation encoding");
        const auto& bound=std::get<semantic::CompactStrokeContent>(
            std::get<semantic::AddStrokeOp>(operation.operation.payload).object.content).stroke.config;
        const auto material=revision>=7?foundation::kInkMottledCrayonResourceId:foundation::kInkDryEdgeCrayonResourceId;
        require(bound.materialResourceId==material&&bound.thinning==.5,"SDK config edit discarded the selected crayon material");
        require(std::lround(bound.color[0]*255)==224&&std::lround(bound.color[1]*255)==49&&
            std::lround(bound.color[2]*255)==49,"crayon did not retain default red in AddStroke");
    }
    for(const auto profile:{"chalk-compact-v1","watercolor-lite-v1"}){
        const bool chalk=std::string_view(profile)=="chalk-compact-v1";
        call({{"command","control"},{"kind","preset"},{"profileId",profile},{"revision",chalk?6:4}});
        auto config=call({{"command","readInkBrush"}}).at("value");config["thinning"]=.4;config["streamline"]=.2;
        call({{"command","control"},{"kind","inkBrush"},{"value",config}});
        ++pointer;for(unsigned phase:{0U,1U,2U}){timestamp+=10'000'000;call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},{"phase",phase},{"x",30+40*phase},{"y",210},{"pressure",.5},{"pressureAvailable",false}});}
        const auto decoded=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);require(decoded.ok(),"drywet operation codec");
        const auto& bound=std::get<semantic::CompactStrokeContent>(std::get<semantic::AddStrokeOp>(decoded.operation.payload).object.content).stroke.config;
        require(bound.algorithmVersion==6&&bound.materialVersion==(chalk?7:10)&&bound.thinning==.4,
                "SDK lost pressure texture evaluator");
        if(chalk)require(bound.size==12&&std::lround(bound.color[0]*255)==47&&std::lround(bound.color[1]*255)==158&&
            std::lround(bound.color[2]*255)==68,"chalk did not retain default green in AddStroke");
        else require(std::lround(bound.color[0]*255)==115&&std::lround(bound.color[1]*255)==185&&
            std::lround(bound.color[2]*255)==239,"watercolor did not retain default light blue in AddStroke");
    }
    const auto before=call({{"command","state"}}).at("value").at("generation");
    const auto rejected=sdk::Json::parse(session.call(R"({"command":"control","kind":"inkBrush","value":{"family":7}})"));
    require(!rejected.value("ok",true)&&call({{"command","state"}}).at("value").at("generation")==before,"invalid native config mutated document");
    const auto stateNow=[&] {return call({{"command","state"}}).at("value");};
    require(call({{"command","version"}}).at("features").at("clearInk")==1, "missing ink clear support");
    for (unsigned size : {24,40,56,72,80}) {
        call({{"command","control"},{"kind","eraser"},{"mode",2},{"diameter",size}});
        require(stateNow().at("eraserDiameter")==size, "eraser diameter did not round trip");
    }
    call({{"command","control"},{"kind","eraser"},{"mode",1}});
    require(stateNow().at("eraserDiameter")==80 && stateNow().at("generation")==before, "mode reset diameter or edited board");
    const auto inkCount=stateNow().at("inkStrokeCount").get<unsigned>();
    require(inkCount>1 && stateNow().at("objects")==inkCount, "committed vector and material ink count");
    call({{"command","control"},{"kind","shape"},{"value",0}});
    ++pointer;
    for (unsigned phase:{0U,1U,2U}) {
        timestamp+=10'000'000;
        call({{"command","pointer"},{"source",1},{"pointer",pointer},{"timestampNs",timestamp},
              {"phase",phase},{"x",15+55*phase},{"y",25+30*phase},{"pressure",.5}});
        if(!phase)require(!sdk::Json::parse(session.call(R"({"command":"control","kind":"clearInk"})")).at("ok").get<bool>(),
                          "clear accepted while drawing");
    }
    require(stateNow().at("objects")==inkCount+1,"missing non-ink object");
    call({{"command","control"},{"kind","clearInk"}});
    const auto cleared=stateNow();
    require(cleared.at("objects")==1 && cleared.at("inkStrokeCount")==0,"clear must preserve non-ink objects");
    const auto deletion=semantic::SemanticCodec::decodeProtobufOperation(lastOperation);
    require(deletion.ok() && std::get<semantic::DeleteObjectsOp>(deletion.operation.payload).object_ids.size()==inkCount,
            "clear must commit one deletion of ink only");
    call({{"command","control"},{"kind","clearInk"}});
    require(stateNow().at("generation")==cleared.at("generation"), "empty clear changed history");
    call({{"command","control"},{"kind","undo"}});
    require(stateNow().at("objects")==inkCount+1 && stateNow().at("inkStrokeCount")==inkCount, "undo did not restore all ink");
    call({{"command","control"},{"kind","redo"}});
    require(stateNow().at("objects")==1 && stateNow().at("inkStrokeCount")==0, "redo affected other objects");
    call({{"command","close"}});
    std::cout<<"InkV2NativeSession: brush presets, default simulated, real ingress, snapshot, invalid rejection PASS\n";
}
