#define NOMINMAX
#include <axiom/axiom.hpp>
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
using J=axiom::Json;
static void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static void pump(){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}Sleep(1);}
static std::span<const uint8_t> bytes(const std::string& s){return {reinterpret_cast<const uint8_t*>(s.data()),s.size()};}
static J raw(axiom_runtime runtime,uint32_t action,const std::string& input={}){
    axiom_buffer out=0;require(axiom_import_legacy_json(runtime,action,reinterpret_cast<const uint8_t*>(input.data()),input.size(),nullptr,0,&out)==AXIOM_OK && out,"C import transport");
    size_t size=0;require(axiom_buffer_size(out,&size)==AXIOM_OK,"C output size");std::string text(size,'\0');size_t copied=0;
    require(axiom_buffer_copy(out,text.data(),text.size(),&copied)==AXIOM_OK && copied==size,"C output copy");
    require(axiom_buffer_release(out)==AXIOM_OK,"C output release");auto result=J::parse(text);require(result.value("ok",false),"C semantic error");return result;
}
static J wait(axiom::Runtime& runtime,bool input){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(45);
    while(std::chrono::steady_clock::now()<deadline){pump();auto p=runtime.importLegacyJson(axiom::LegacyImportAction::progress);
        if(input ? p.value("readyForInput",false) : p.value("phase",std::string{})=="completed")return p;}
    throw std::runtime_error("import progress timeout");
}
static J row(int i){return {{"status",1},{"data",{{"id","shape-"+std::to_string(i)},{"name","displayGraphics"},{"x",i%40*15},{"y",i/40*15},{"width",10},{"height",10},{"item",{{"id",0}}},{"bgColor",R"({"placeIndex":11})"},{"lineColor",R"({"placeIndex":0})"},{"unused",std::string(256,'x')}}}};}
int main(){
    const HWND parent=CreateWindowExW(0,L"STATIC",L"Axiom SDK test",WS_OVERLAPPEDWINDOW,0,0,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!parent)return 2;
    try {
        axiom::Options options{parent};options.open={{"documentId","11111111111111111111111111111111"}};
        {
            axiom::Runtime probe(options);const auto version=probe.invoke("version").value;
            if(version.at("features").value("nearhubLegacyImport",0)==0){require(probe.close(),"close feature probe");DestroyWindow(parent);std::puts("SKIP importer disabled");return 0;}
            require(probe.close(),"close feature probe");
        }
        J frontier=J::array({8,1,16,1,24,1});axiom::Response snapshot;
        {
            axiom::Runtime runtime(options);runtime.permission(1);
            const auto source=J{{"version",1},{"rows",J::array({row(0)})}}.dump();
            runtime.importLegacyJson(axiom::LegacyImportAction::once,bytes(source));auto p=wait(runtime,false);
            require(p.at("report").at("converted")==1 && runtime.state().at("objects")==1,"one-shot import");
            snapshot=runtime.snapshot({{"generation",runtime.state().at("generation")},{"documentRevision","1"},{"recoveryFrontier",frontier}});
            require(!snapshot.bytes.empty(),"binary snapshot");require(runtime.close(),"close original");
        }
        {
            auto restore=options;restore.snapshot=snapshot.bytes;restore.open["restore"]={{"documentRevision","1"},{"recoveryFrontier",frontier},{"checkpointDigest",snapshot.value.at("checkpointDigest")},{"resourceBinding","1"}};
            axiom::Runtime runtime(restore);runtime.permission(1);require(runtime.state().at("objects")==1,"snapshot reload");
            bool rejected=false;try{runtime.importLegacyJson(axiom::LegacyImportAction::begin);}catch(const axiom::Error&){rejected=true;}
            require(rejected,"duplicate import accepted");require(runtime.close(),"close restored");
        }
        {
            auto fresh=options;fresh.open["documentId"]="22222222222222222222222222222222";axiom::Runtime runtime(fresh);runtime.permission(1);
            J rows=J::array();for(int i=0;i<1000;++i)rows.push_back(row(i));const auto source=J{{"version",1},{"rows",std::move(rows)}}.dump();
            require(source.size()>262144,"fixture does not cross internal byte boundary");raw(runtime.handle(),AXIOM_LEGACY_BEGIN);raw(runtime.handle(),AXIOM_LEGACY_APPEND,source);
            wait(runtime,true);raw(runtime.handle(),AXIOM_LEGACY_FINISH);const auto result=wait(runtime,false);
            require(result.at("report").at("converted")==1000 && runtime.state().at("objects")==1000,"large C import");require(runtime.close(),"close large");
        }
        {
            auto fresh=options;fresh.open["documentId"]="33333333333333333333333333333333";axiom::Runtime runtime(fresh);runtime.permission(1);
            const auto stale=runtime.handle();runtime.importLegacyJson(axiom::LegacyImportAction::begin);runtime.importLegacyJson(axiom::LegacyImportAction::cancel);
            bool blocked=false;try{runtime.snapshot({{"generation","0"},{"documentRevision","1"},{"recoveryFrontier",frontier}});}catch(const axiom::Error&){blocked=true;}
            require(blocked,"cancelled staging snapshot accepted");runtime.abandon();axiom_buffer output=0;
            require(axiom_import_legacy_json(stale,AXIOM_LEGACY_PROGRESS,nullptr,0,nullptr,0,&output)==AXIOM_INVALID_HANDLE && !output,"stale handle accepted");
            axiom::Runtime retry(fresh);retry.permission(1);const auto source=J{{"version",1},{"rows",J::array({row(1)})}}.dump();
            retry.importLegacyJson(axiom::LegacyImportAction::once,bytes(source));wait(retry,false);require(retry.state().at("objects")==1,"cancel retry");require(retry.close(),"close retry");
        }
        DestroyWindow(parent);std::puts("PASS once=1 cAppend=1000 snapshotReload=1 duplicateRejected=1 cancelRetry=1 staleRejected=1");return 0;
    } catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());DestroyWindow(parent);return 1;}
}
