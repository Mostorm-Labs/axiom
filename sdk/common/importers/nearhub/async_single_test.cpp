#include "async_single.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using canvas::sdk::nearhub::AsyncSingle;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
AsyncSingle::Result wait(AsyncSingle& worker) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        if (auto result = worker.take()) return std::move(*result);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error("worker timeout");
}
}
int main() {
    try {
        const std::string batch = R"({"version":1,"rows":[{"status":1,"data":{"id":"shape","name":"displayGraphics","x":0,"y":0,"width":100,"height":40,"item":{"id":0},"bgColor":"{\"placeIndex\":11}","lineColor":"{\"placeIndex\":0}"}}]})";
        const auto bytes = [](const std::string& value) { return std::vector<std::uint8_t>(value.begin(), value.end()); };
        AsyncSingle worker("");
        require(worker.append(bytes(batch)), "append not admitted");
        require(!worker.append(bytes(batch)) && !worker.finish(), "single-slot backpressure lost");
        const auto appended = wait(worker);
        require(appended.kind == AsyncSingle::Result::Kind::append && appended.rows == 1,
                "append result");
        require(worker.finish(), "finish not admitted");
        const auto report = wait(worker);
        require(report.kind == AsyncSingle::Result::Kind::report && report.plan.at("report").at("converted") == 1,
                "worker report");
        const auto chunk = wait(worker);
        require(chunk.kind == AsyncSingle::Result::Kind::chunk && !chunk.plan.at("steps").empty(),
                "worker chunk");
        require(wait(worker).kind == AsyncSingle::Result::Kind::done, "worker completion");
        AsyncSingle oneCall("");
        require(oneCall.once(bytes(batch)), "one-shot not admitted");
        require(wait(oneCall).kind == AsyncSingle::Result::Kind::report, "one-shot report");
        require(wait(oneCall).kind == AsyncSingle::Result::Kind::chunk, "one-shot chunk");
        require(wait(oneCall).kind == AsyncSingle::Result::Kind::done, "one-shot completion");
        AsyncSingle malformed("");
        require(malformed.append(bytes("{")), "malformed input not admitted");
        require(wait(malformed).kind == AsyncSingle::Result::Kind::failed, "malformed input not reported");
        // Destruction never joins the worker or leaves it with a Session pointer.
        for (int i = 0; i < 100; ++i) {
            AsyncSingle cancelled("");
            require(cancelled.append(bytes(batch)), "cancel input not admitted");
            cancelled.cancel();
        }
        std::cout << "single-source native worker, backpressure and cancellation passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
