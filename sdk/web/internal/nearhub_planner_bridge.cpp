#include "importers/nearhub/nearhub_legacy.hpp"
#include <emscripten.h>
#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace {
using J=nlohmann::json;
using namespace canvas::sdk::nearhub;
std::unique_ptr<PagedInput> page;
std::string output, font;
const char* reply(J value) { output=value.dump();return output.c_str(); }
const char* failure(const char* code) { return reply({{"ok",false},{"code",code}}); }
template<class F> const char* safe(F f) {
    try {return reply(f());}
    catch(const std::invalid_argument& e) {
        const std::string code=e.what();
        const bool safeCode=!code.empty()&&code.size()<=64&&
            std::all_of(code.begin(),code.end(),[](char c){return(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';});
        return failure(safeCode?code.c_str():"INVALID_INPUT");
    } catch(...) { return failure("INTERNAL_FAILURE"); }
}
}
extern "C" {
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_begin(const char* value) {
    return safe([&] {
        if(page) throw std::invalid_argument("IMPORT_ALREADY_ACTIVE");
        font=value?value:"";
        (void)encodeCommands(Plan{},font);
        page=std::make_unique<PagedInput>();
        return J{{"ok",true},{"phase","scanning"},{"processed",0},{"total",nullptr}};
    });
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_source_begin() {
    return safe([&] {if(!page)throw std::invalid_argument("IMPORT_NOT_ACTIVE");page->beginSource();return J{{"ok",true}};});
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_source_append(const std::uint8_t* data,std::size_t size) {
    return safe([&] {
        if(!page)throw std::invalid_argument("IMPORT_NOT_ACTIVE");
        if(!data||!size)throw std::invalid_argument("INPUT_LIMIT");
        page->appendSource(std::string_view(reinterpret_cast<const char*>(data),size));
        return J{{"ok",true},{"phase","scanning"},{"processed",page->rows()},{"total",nullptr}};
    });
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_source_end() {
    return safe([&] {if(!page)throw std::invalid_argument("IMPORT_NOT_ACTIVE");page->endSource();
                     return J{{"ok",true},{"phase","scanning"},{"processed",page->rows()},{"total",nullptr}};});
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_prepare() {
    return safe([&] {
        if(!page) throw std::invalid_argument("IMPORT_NOT_ACTIVE");
        auto report=page->prepare(); auto result=J::parse(encodeCommands(report,font));
        result["report"]["converted"]=page->converted();
        return J{{"ok",true},{"report",std::move(result["report"])},{"targets",page->targetIds()}};
    });
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_next() {
    return safe([&] {
        if(!page) throw std::invalid_argument("IMPORT_NOT_ACTIVE");
        Plan chunk;EmitPhase phase=EmitPhase::all;
        if(!page->next(chunk,phase))return J{{"ok",true},{"done",true}};
        auto result=J::parse(encodeCommands(chunk,font,phase));
        return J{{"ok",true},{"done",false},{"steps",std::move(result["steps"])}};
    });
}
EMSCRIPTEN_KEEPALIVE const char* axiom_nearhub_worker_close() {
    return safe([&] {if(page)page->closeStorage();page.reset();return J{{"ok",true}};});
}
}
