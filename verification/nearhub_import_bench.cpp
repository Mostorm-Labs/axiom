#include "session.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using canvas::sdk::Json;
using Clock = std::chrono::steady_clock;
class RasterHost final : public canvas::sdk::SessionPlatform {
    canvas::runtime::RuntimeComposition* owner_ = nullptr;
  public:
    Json open(canvas::runtime::RuntimeComposition& owner, const Json&) override {
        owner_ = &owner;
        return {{"ok", owner.bindSurface(512, 512)}};
    }
    bool resize(float w, float h, float) override {
        return owner_ && owner_->bindSurface(static_cast<unsigned>(w), static_cast<unsigned>(h));
    }
    bool lose() override { return false; }
    Json frame(bool) override { return {{"ok", owner_ && owner_->ownerPump()}}; }
    bool shutdown() override { return true; }
    void release() noexcept override { owner_ = nullptr; }
    std::uint64_t nowNs() const noexcept override { return 1000000000; }
};
Json call(canvas::sdk::Session& session, const Json& request, std::string_view payload = {}) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(payload.data());
    auto result = Json::parse(session.call(request.dump(), {data, payload.size()}));
    if (!result.value("ok", false)) throw std::runtime_error(result.dump());
    return result;
}
Json action(canvas::sdk::Session& session, const char* verb, std::string_view payload = {}) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(payload.data());
    auto result = Json::parse(session.importLegacyAction(verb, {data, payload.size()}));
    if (!result.value("ok", false)) throw std::runtime_error(result.dump());
    return result;
}
double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
} // namespace
int main(int argc, char** argv) {
    try {
        const int count = argc == 2 ? std::stoi(argv[1]) : 1000;
        if (count < 1 || count > 10000) throw std::invalid_argument("count must be 1..10000");
        std::vector<std::string> batches;
        for (int base = 0; base < count; base += 25) {
            auto rows = Json::array();
            for (int i = base; i < std::min(count, base + 25); ++i) {
                Json data = {{"id", "synthetic-" + std::to_string(i)}, {"name", "displayGraphics"},
                    {"x", i % 100 * 12}, {"y", i / 100 * 12}, {"width", 10}, {"height", 10},
                    {"item", {{"id", 0}}}, {"bgColor", R"({"placeIndex":11})"},
                    {"lineColor", R"({"placeIndex":0})"}, {"zIndex", i + 1}};
                rows.push_back({{"status", 1}, {"data", std::move(data)}, {"sourceOrdinal", std::to_string(i)}});
            }
            batches.push_back(Json{{"version", 1}, {"rows", std::move(rows)}}.dump());
        }
        canvas::sdk::Session session(std::make_unique<RasterHost>());
        const std::string id(32, 'f');
        call(session, {{"command", "open"}, {"documentId", id}});
        auto started = Clock::now();
        action(session, "beginStream");
        for (const auto& batch : batches) action(session, "scanAppend", batch);
        action(session, "finishScan");
        const auto scan = Clock::now() - started;
        Clock::duration replay{}, submit{};
        for (int pass = 0; pass < 4; ++pass) {
            auto t = Clock::now(); action(session, "beginPass"); replay += Clock::now() - t;
            for (const auto& batch : batches) {
                t = Clock::now(); action(session, "append", batch); replay += Clock::now() - t;
                for (int step = 0; step < 10000; ++step) {
                    t = Clock::now(); auto result = action(session, "step"); submit += Clock::now() - t;
                    if (result.value("phase", "") == "readyForBatch") break;
                    if (step == 9999) throw std::runtime_error("batch did not drain");
                }
            }
            t = Clock::now(); auto result = action(session, "finishPass"); replay += Clock::now() - t;
            if (pass == 3 && result.at("report").at("converted") != count)
                throw std::runtime_error("converted count mismatch");
        }
        auto state = call(session, {{"command", "state"}}).at("value");
        if (state.at("objects") != count) throw std::runtime_error("object count mismatch");
        started = Clock::now();
        call(session, {{"command", "exportImage"}, {"options", {{"format", "png"}, {"scale", 1},
            {"padding", 0}, {"background", Json::array({1,1,1,1})},
            {"bounds", Json::array({0,0,1200,1200})}}}});
        const auto render = Clock::now() - started;
        const Json frontier = Json::array({8,1,16,1,24,1});
        started = Clock::now();
        const auto saved = call(session, {{"command", "snapshot"}, {"generation", state.at("generation")},
            {"documentRevision", "1"}, {"recoveryFrontier", frontier}});
        const auto view = session.bytes();
        const std::vector<std::uint8_t> bytes(view.begin(), view.end());
        const auto snapshot = Clock::now() - started;
        const Json metadata = {{"documentRevision", "1"}, {"recoveryFrontier", frontier},
                               {"checkpointDigest", saved.at("checkpointDigest")}, {"resourceBinding", "1"}};
        started = Clock::now();
        call(session, {{"command", "close"}});
        const auto opened = Json::parse(session.call(Json{{"command", "open"}, {"documentId", id},
                                                         {"restore", metadata}}.dump(), bytes));
        if (!opened.value("ok", false)) throw std::runtime_error("restore failed");
        const auto reloaded = call(session, {{"command", "state"}}).at("value").at("objects").get<int>();
        const auto reopen = Clock::now() - started;
        if (reloaded != count) throw std::runtime_error("reload count mismatch");
        call(session, {{"command", "close"}});
        std::cout << Json{{"rows", count}, {"batchesPerPass", batches.size()}, {"scanMs", ms(scan)},
                          {"replayPlanningMs", ms(replay)}, {"commitStepMs", ms(submit)},
                          {"renderMs", ms(render)}, {"snapshotMs", ms(snapshot)}, {"reopenMs", ms(reopen)},
                          {"reloadedObjects", reloaded}}.dump() << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
