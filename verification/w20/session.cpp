// Test the Session decoder directly, including requests that the JS adapters
// refuse locally. Use only Session commands after mounting a raster surface.
#include "session.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace canvas;
using sdk::Json;
struct Surface final : sdk::SessionPlatform {
    Json open(runtime::RuntimeComposition& owner, const Json&) override {
        return {{"ok",owner.bindSurface(256,256)}};
    }
    bool resize(float,float,float) override { return false; }
    bool lose() override { return false; }
    Json frame(bool) override { return {{"ok",false}}; }
    bool shutdown() override { return true; }
    void release() noexcept override {}
    std::uint64_t nowNs() const noexcept override { return 1; }
};
void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}
void exercise(Json theme) {
    const std::string document(32,'d');
    auto session = std::make_unique<sdk::Session>(std::make_unique<Surface>());
    const auto send = [&](Json request, std::string failure = "", std::span<const std::uint8_t> data = {}) {
        const auto result = Json::parse(session->call(request.dump(),data));
        check(failure.empty() ? result.at("ok") == true :
            result.at("ok") == false && result.at("code") == failure,request.dump()+" "+result.dump());
        return result;
    };
    const auto attach = [&] {
        send({{"command","multi"},{"action","permission"},{"mode",1}});
        send({{"command","data"},{"action","attach"}});
    };
    const auto basis = [&] {
        const auto s = send({{"command","state"}}).at("value");
        return Json{{"documentId",document},{"generation",s.at("generation")},{"target",s.at("target")}};
    };
    const auto grant = [&] {
        return send({{"command","readTemplatePermission"},{"basis",basis()}}).at("value");
    };
    send({{"command","open"},{"documentId",document}});
    attach();
    const auto creation = send({{"command","instantiateTemplate"},{"basis",basis()},{"permissionRevision",grant()},
        {"template",{{"kind","rectangle"},{"width",80},{"height",48}}},{"theme",theme}}).at("value");
    auto inspect = [&] {
        return send({{"command","readTemplateInstance"},{"basis",basis()},{"permissionRevision",grant()},
                     {"instanceId",creation.at("instanceId")}}).at("value");
    };
    const Json set{{"op","setOpacity"},{"target",creation.at("materializedId")},{"value",1}};
    Json run{{"command","runTemplateScript"},{"creation",creation},{"permissionRevision",grant()},
             {"basis",basis()},{"budget",0},{"script",{set}}};
    send(run,"BUDGET_EXCEEDED");
    run["budget"] = 1;
    run["script"].push_back(set);
    send(run,"BUDGET_EXCEEDED");
    run["script"] = Json::array({set});
    run["script"][0]["op"] = "sourceOpacity";
    send(run,"PERMISSION_DENIED");
    run["script"][0] = set;
    check(basis() == run.at("basis") && inspect().at("overridden") == false,"partial write");
    send(run);
    check(inspect().at("overridden") == true && inspect().at("opacity") == 1,"explicit equal");
    send(run,"STALE");
    run["basis"] = basis();
    run["script"][0] = {{"op","clearOpacity"},{"target",creation.at("materializedId")}};
    send(run);
    check(inspect().at("overridden") == false,"clear");
    run["basis"] = basis();
    run["script"][0] = set;
    run["script"][0]["value"] = 0;
    send(run);
    auto value = inspect();
    check(value.at("generation") == "4" && value.at("opacity") == 0 && value.at("sourceOpacity") == 1 &&
          value.at("theme") == theme && value.at("overridden") == true,"effective value");
    const Json frontier = {8,1,16,1,24,4};
    const auto saved = send({{"command","snapshot"},{"generation","4"},{"documentRevision","4"},
                             {"recoveryFrontier",frontier}});
    const std::vector<std::uint8_t> bytes(session->bytes().begin(),session->bytes().end());
    const auto latest = send({{"command","data"},{"action","status"}}).at("value").at("latest");
    send({{"command","data"},{"action","release"},{"packet",latest}});
    send({{"command","close"}});
    session = std::make_unique<sdk::Session>(std::make_unique<Surface>());
    send({{"command","open"},{"documentId",document},{"restore",{{"documentRevision","4"},
          {"recoveryFrontier",frontier},{"checkpointDigest",saved.at("checkpointDigest")},{"resourceBinding","1"}}}},
          "",bytes);
    attach();
    value["generation"] = "0";
    check(inspect() == value,"reopened mapping or values");
    send({{"command","close"}});
    std::cout << value.dump() << '\n';
}
}

int main() try {
    exercise({1,0,0,1});
    exercise({0,0,1,1});
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
