#include "registry.hpp"
#include <cassert>
#include <atomic>
#include <condition_variable>
#include <future>
#include <mutex>
#include <stdexcept>
#include <vector>
using namespace axiom::cli::live;
using namespace std::chrono_literals;
struct Wire {
  std::mutex m; std::condition_variable cv; std::vector<Json> sent; std::atomic<bool> closed{false};
  Connection connection(std::string handle, std::string peer = {}, Policy policy = {}) {
    return {handle, peer, [this](const Json& j) { std::lock_guard l(m); sent.push_back(j); cv.notify_all(); return true; }, [this] { closed = true; }, policy};
  }
  Json next(size_t n) { std::unique_lock l(m); assert(cv.wait_for(l,2s,[&] { return sent.size() > n; })); return sent[n]; }
};
template<class F> void error(F f, const char* expected) { try { f(); assert(false); } catch (const std::runtime_error& e) { assert(std::string(e.what()) == expected); } }
Json reg(std::string s, std::string c) { return {{"sessionId",s},{"canvasId",c},{"generation","g"},{"capabilities",Json::array({"scene.read","scene.patch"})},{"canvasName","same"}}; }
int main() {
  Wire a,b,c; std::atomic<bool> can_read{true}, can_write{true}, live{true};
  Policy policy{[&](const Handle&) { return live.load(); }, [&](const Handle&,const std::string&,const std::string&,const std::string& action) { return action == "register" || (action == "read" ? can_read.load() : can_write.load()); }};
  Registry registry(false,150ms);
  auto t = registry.register_connection(a.connection("a","device-a",policy),reg("one","canvas"));
  auto t2 = registry.register_connection(b.connection("b"),reg("two","canvas"));
  assert(registry.targets().empty()); registry.activate("a"); registry.activate("b"); assert(registry.targets().size() == 2);
  assert(registry.sessions().size() == 2 && registry.select(t) == t);
  error([&]{registry.register_connection(c.connection("c","device-b",policy),reg("one","canvas"));},"LIVE_TARGET_UNAVAILABLE");
  error([&]{registry.call(t,"scene.patch",{{"basis",Json::object()},{"changes",Json::array()}});},"LIVE_READ_REQUIRED_NOT_DISPATCHED");
  auto read = std::async(std::launch::async,[&]{return registry.call(t,"scene.read");}); auto msg = a.next(0);
  error([&]{registry.call(t,"scene.read");},"LIVE_BUSY_NOT_DISPATCHED");
  Json basis = {{"stamp",{{"generation","9007199254740993"},{"id","x"}}}};
  registry.response("a",{{"jsonrpc","2.0"},{"id",msg["id"]},{"result",{{"basis",basis},{"scene",Json::object()}}}}); assert(read.get()["basis"] == basis);
  error([&]{registry.call(t,"scene.patch",{{"basis",Json::object()},{"changes",Json::array()}});},"LIVE_BASIS_MISMATCH_NOT_DISPATCHED");
  error([&]{registry.call(t,"scene.patchAtomic",{{"basis",basis},{"changes",Json::array()}});},"LIVE_CAPABILITY_UNSUPPORTED");
  can_write = false; error([&]{registry.call(t,"scene.patch",{{"basis",basis},{"changes",Json::array()}});},"LIVE_TARGET_UNAVAILABLE"); can_write = true;
  auto patch = std::async(std::launch::async,[&]{try {registry.call(t,"scene.patch",{{"basis",basis},{"changes",Json::array()}});} catch (const std::runtime_error& e) {return std::string(e.what());} return std::string();});
  auto sent = a.next(1); assert(patch.get() == "LIVE_WRITE_OUTCOME_UNKNOWN"); error([&]{registry.call(t,"scene.read");},"LIVE_BUSY_NOT_DISPATCHED");
  registry.response("a",{{"jsonrpc","2.0"},{"id",sent["id"]},{"result",Json::object()}});
  error([&]{registry.call(t,"scene.patch",{{"basis",basis},{"changes",Json::array()}});},"LIVE_READ_REQUIRED_NOT_DISPATCHED");
  auto reread = std::async(std::launch::async,[&]{return registry.call(t,"scene.read");}); auto reread_msg = a.next(2);
  registry.response("a",{{"jsonrpc","2.0"},{"id",reread_msg["id"]},{"result",{{"basis",basis},{"scene",Json::object()}}}}); assert(reread.get()["basis"] == basis);
  auto partial = std::async(std::launch::async,[&]{return registry.call(t,"scene.patch",{{"basis",basis},{"changes",Json::array()}});}); auto partial_msg = a.next(3);
  Json partial_result = {{"status","failed"},{"results",Json::array({{{"status","applied"}}})},{"failed",{{"index",1},{"outcome","unknown"}}},{"remainingFrom",2}};
  registry.response("a",{{"jsonrpc","2.0"},{"id",partial_msg["id"]},{"result",partial_result}}); assert(partial.get() == partial_result);
  error([&]{registry.call(t,"scene.patch",{{"basis",basis},{"changes",Json::array()}});},"LIVE_READ_REQUIRED_NOT_DISPATCHED");
  { std::lock_guard l(a.m); assert(a.sent.size() == 4); }
  auto replacement = registry.register_connection(c.connection("c","device-a",policy),reg("one","canvas"));
  assert(registry.select(t) == t); registry.activate("c"); assert(a.closed && registry.select(replacement) == replacement);
  error([&]{registry.select(t);},"LIVE_TARGET_UNAVAILABLE");
  can_read = false; error([&]{registry.select(replacement);},"LIVE_TARGET_UNAVAILABLE"); assert(registry.targets().size() == 1); can_read = true;
  registry.revoke(replacement); assert(c.closed); error([&]{registry.select(replacement);},"LIVE_TARGET_UNAVAILABLE");
  assert(registry.select(t2) == t2);
}
