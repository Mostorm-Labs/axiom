#include "registry.hpp"
#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <vector>
#include <unistd.h>
#include <sys/random.h>

namespace axiom::cli::live {
namespace {
[[noreturn]] void fail(const char* reason) { throw std::runtime_error(reason); }
bool utf16_limit(const std::string& s, std::size_t max_units) {
  std::size_t units = 0;
  for (std::size_t i = 0; i < s.size();) {
    auto c = static_cast<unsigned char>(s[i++]); unsigned code = 0; std::size_t extra = 0;
    if (c < 0x80) code = c;
    else if (c >= 0xc2 && c <= 0xdf) { code = c & 0x1f; extra = 1; }
    else if (c >= 0xe0 && c <= 0xef) { code = c & 0x0f; extra = 2; }
    else if (c >= 0xf0 && c <= 0xf4) { code = c & 7; extra = 3; }
    else return false;
    if (extra > s.size() - i) return false;
    for (std::size_t n=0; n<extra; ++n) { auto next=static_cast<unsigned char>(s[i++]); if ((next & 0xc0) != 0x80) return false; code=(code<<6)|(next&0x3f); }
    if ((extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    units += code > 0xffff ? 2 : 1; if (units > max_units) return false;
  }
  return true;
}
bool id(const Json& v) { return v.is_string() && !v.get_ref<const std::string&>().empty() && utf16_limit(v.get_ref<const std::string&>(),256); }
bool name(const Json& v) { return v.is_string() && utf16_limit(v.get_ref<const std::string&>(),256); }
const std::set<std::string> methods = {"scene.read", "scene.import", "scene.patch", "scene.patchAtomic", "scene.screenshot", "document.basis", "document.query", "document.createShape", "document.transform", "document.managedInfo", "document.managedSave"};
bool write_method(const std::string& m) { return m == "scene.import" || m == "scene.patch" || m == "scene.patchAtomic" || m == "document.createShape" || m == "document.transform" || m == "document.managedSave"; }
std::string random_id() {
  unsigned char bytes[16];
  if (getentropy(bytes, sizeof(bytes)) != 0) fail("LIVE_RANDOM_FAILED");
  static constexpr char hex[] = "0123456789abcdef";
  std::string out; out.reserve(32);
  for (auto b : bytes) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
  return out;
}
using Key = std::pair<std::string, std::string>;
Key key(const Json& j) { return {j.at("sessionId").get<std::string>(), j.at("canvasId").get<std::string>()}; }
bool valid_target(const Json& j) {
  return j.is_object() && j.size() == 3 && j.contains("sessionId") && id(j["sessionId"]) && j.contains("canvasId") && id(j["canvasId"]) && j.contains("connectionId") && id(j["connectionId"]);
}
} // namespace
struct Registry::Impl {
  struct Pending { std::string id, method; bool write = false, done = false, timed_out = false; Json result; std::string error; std::condition_variable cv; };
  struct Peer { Connection connection; Json registration, target; bool ready = false; bool revoked = false; Json basis; bool has_basis = false; std::string basis_method; std::shared_ptr<Pending> pending; };
  mutable std::mutex mutex;
  std::map<Handle, std::shared_ptr<Peer>> handles;
  std::map<Key, std::shared_ptr<Peer>> peers;
  std::map<Key, std::string> owners;
  std::set<Key> revoked;
  std::set<Handle> used_handles;
  bool read_only;
  std::chrono::milliseconds timeout;
  explicit Impl(bool ro, std::chrono::milliseconds t) : read_only(ro), timeout(t) {}
  bool allowed(const Peer& p, const char* action) const {
    if (p.revoked) return false;
    if (p.connection.peer_id.empty()) return true;
    try {
      const auto& c = p.connection;
      return c.policy.is_live && c.policy.authorize && c.policy.is_live(c.handle) &&
        c.policy.authorize(c.handle, p.target["sessionId"].get<std::string>(), p.target["canvasId"].get<std::string>(), "register") &&
        (std::string(action) == "register" || c.policy.authorize(c.handle, p.target["sessionId"].get<std::string>(), p.target["canvasId"].get<std::string>(), action));
    } catch (...) { return false; }
  }
  void drop(std::shared_ptr<Peer> p) {
    if (p->revoked) return;
    p->revoked = true;
    auto k = key(p->target); auto it = peers.find(k);
    if (it != peers.end() && it->second == p) peers.erase(it);
    handles.erase(p->connection.handle);
    if (p->pending) {
      auto q = p->pending;
      if (!q->timed_out) { q->error = q->write ? "LIVE_WRITE_OUTCOME_UNKNOWN" : "LIVE_TARGET_UNAVAILABLE"; q->done = true; q->cv.notify_all(); }
      p->pending.reset();
    }
    try { if (p->connection.close) p->connection.close(); } catch (...) {}
  }
  std::shared_ptr<Peer> find(const Json& target, const char* action = "read") const {
    if (!valid_target(target)) fail("LIVE_TARGET_UNAVAILABLE");
    auto it = peers.find(key(target));
    if (it == peers.end() || !it->second->ready || it->second->target != target || !allowed(*it->second, action)) fail("LIVE_TARGET_UNAVAILABLE");
    return it->second;
  }
};
Registry::Registry(bool ro, std::chrono::milliseconds timeout) : impl_(std::make_unique<Impl>(ro, timeout)) { if (timeout.count() <= 0) fail("LIVE_CONFIG_INVALID"); }
Registry::~Registry() {
  std::lock_guard lock(impl_->mutex);
  while (!impl_->handles.empty()) impl_->drop(impl_->handles.begin()->second);
}
Json Registry::register_connection(Connection c, const Json& r) {
  if (c.handle.empty() || !c.send || !c.close || (!c.peer_id.empty() && (!c.policy.is_live || !c.policy.authorize))) fail("LIVE_CONFIG_INVALID");
  if (!r.is_object()) fail("LIVE_TARGET_INVALID");
  static const std::set<std::string> keys = {"sessionId", "canvasId", "generation", "capabilities", "sessionName", "canvasName"};
  for (auto it = r.begin(); it != r.end(); ++it) if (!keys.count(it.key())) fail("LIVE_TARGET_INVALID");
  if (!r.contains("sessionId") || !id(r["sessionId"]) || !r.contains("canvasId") || !id(r["canvasId"]) || !r.contains("generation") || !id(r["generation"]) ||
      !r.contains("capabilities") || !r["capabilities"].is_array() || r["capabilities"].size() > methods.size() ||
      (r.contains("sessionName") && !name(r["sessionName"])) || (r.contains("canvasName") && !name(r["canvasName"]))) fail("LIVE_TARGET_INVALID");
  std::set<std::string> caps;
  for (const auto& cap : r["capabilities"]) { if (!cap.is_string() || !methods.count(cap.get<std::string>()) || !caps.insert(cap.get<std::string>()).second) fail("LIVE_TARGET_INVALID"); }
  auto p = std::make_shared<Impl::Peer>(); p->connection = std::move(c); p->registration = r;
  p->target = {{"sessionId",r["sessionId"]},{"canvasId",r["canvasId"]},{"connectionId",random_id()}};
  std::lock_guard lock(impl_->mutex);
  auto k = key(p->target); auto owner = impl_->owners.find(k); auto previous = impl_->peers.find(k);
  if (impl_->handles.size() >= 16 || impl_->used_handles.size() >= 4096 || impl_->used_handles.count(p->connection.handle) || impl_->revoked.count(k) ||
      (owner != impl_->owners.end() && owner->second != p->connection.peer_id) ||
      (previous != impl_->peers.end() && previous->second->connection.peer_id != p->connection.peer_id) || !impl_->allowed(*p, "register")) fail("LIVE_TARGET_UNAVAILABLE");
  impl_->used_handles.insert(p->connection.handle); impl_->handles.emplace(p->connection.handle,p);
  return p->target;
}
void Registry::activate(const Handle& h) {
  std::lock_guard lock(impl_->mutex); auto it = impl_->handles.find(h);
  if (it == impl_->handles.end() || it->second->ready) fail("LIVE_TARGET_UNAVAILABLE");
  auto p = it->second; auto k = key(p->target); auto owner = impl_->owners.find(k); auto old = impl_->peers.find(k);
  if (!impl_->allowed(*p,"register") || impl_->revoked.count(k) || (owner != impl_->owners.end() && owner->second != p->connection.peer_id) ||
      (old != impl_->peers.end() && old->second->connection.peer_id != p->connection.peer_id)) { impl_->drop(p); fail("LIVE_TARGET_UNAVAILABLE"); }
  if (old != impl_->peers.end()) impl_->drop(old->second);
  if (!p->connection.peer_id.empty()) impl_->owners.emplace(k,p->connection.peer_id);
  p->ready = true; impl_->peers[k] = p;
}
void Registry::disconnect(const Handle& h) { std::lock_guard lock(impl_->mutex); auto it = impl_->handles.find(h); if (it != impl_->handles.end()) impl_->drop(it->second); }
void Registry::revoke_device(const std::string& peer_id) {
  if (peer_id.empty()) return;
  std::lock_guard lock(impl_->mutex); std::vector<std::shared_ptr<Impl::Peer>> found;
  for (auto& [h,p] : impl_->handles) if (p->connection.peer_id == peer_id) found.push_back(p);
  for (auto& p : found) impl_->drop(p);
}
void Registry::revoke(const Json& target) {
  std::lock_guard lock(impl_->mutex); auto p = impl_->find(target); impl_->revoked.insert(key(target)); impl_->drop(p);
}
Json Registry::targets() const {
  std::lock_guard lock(impl_->mutex); Json a = Json::array();
  for (const auto& [k,p] : impl_->peers) if (p->ready && impl_->allowed(*p,"read")) a.push_back(p->target);
  return a;
}
Json Registry::sessions() const {
  std::lock_guard lock(impl_->mutex); std::map<std::string,Json> groups;
  for (const auto& [k,p] : impl_->peers) if (p->ready && impl_->allowed(*p,"read")) {
    Json canvas = {{"target",p->target},{"capabilities",p->registration["capabilities"]}};
    for (auto n : {"sessionName", "canvasName"}) if (p->registration.contains(n)) canvas[n] = p->registration[n];
    auto& group = groups[k.first]; if (group.is_null()) group = Json::array(); group.push_back(canvas);
  }
  Json result = Json::array(); for (auto& [s,a] : groups) result.push_back({{"sessionId",s},{"canvases",a}}); return result;
}
Json Registry::select(const Json& target) const { std::lock_guard lock(impl_->mutex); return impl_->find(target)->target; }
void Registry::response(const Handle& h, const Json& m) {
  std::lock_guard lock(impl_->mutex); auto it = impl_->handles.find(h); if (it == impl_->handles.end()) return;
  auto p = it->second; auto q = p->pending;
  if (!p->ready || !m.is_object() || m.value("jsonrpc",std::string()) != "2.0" || !m.contains("id") || !m["id"].is_string() || m.contains("method") || m.contains("result") == m.contains("error")) { impl_->drop(p); return; }
  if (!q || m["id"] != q->id) return;
  p->pending.reset(); if (q->timed_out) return;
  if (!impl_->allowed(*p,q->write ? "write" : "read")) q->error = q->write ? "LIVE_WRITE_OUTCOME_UNKNOWN" : "LIVE_TARGET_UNAVAILABLE";
  else if (m.contains("error")) q->error = q->write ? "LIVE_WRITE_OUTCOME_UNKNOWN" : "LIVE_AGENT_ERROR";
  else {
    q->result = m["result"];
    if ((q->method == "scene.read" || q->method == "document.basis") && q->result.is_object() && q->result.contains("basis") && q->result["basis"].is_object()) { p->basis = q->result["basis"]; p->has_basis = true; p->basis_method=q->method; }
  }
  q->done = true; q->cv.notify_all();
}
Json Registry::call(const Json& target, const std::string& method, const Json& arguments) {
  std::unique_lock lock(impl_->mutex); bool write = write_method(method); auto p = impl_->find(target,write ? "write" : "read");
  if (!methods.count(method) || std::find(p->registration["capabilities"].begin(),p->registration["capabilities"].end(),Json(method)) == p->registration["capabilities"].end()) fail("LIVE_CAPABILITY_UNSUPPORTED");
  if (write && impl_->read_only) fail("LIVE_ACCESS_DENIED");
  if (p->pending) fail("LIVE_BUSY_NOT_DISPATCHED");
  if (!arguments.is_object() || arguments.contains("target")) fail("LIVE_TARGET_INVALID");
  if (write && (!p->has_basis || p->basis_method != (method.rfind("document.",0)==0?"document.basis":"scene.read"))) fail("LIVE_READ_REQUIRED_NOT_DISPATCHED");
  if (write && (!arguments.contains("basis") || arguments["basis"] != p->basis)) fail("LIVE_BASIS_MISMATCH_NOT_DISPATCHED");
  auto q = std::make_shared<Impl::Pending>(); q->id = random_id(); q->method = method; q->write = write;
  Json params = arguments; params["target"] = p->target;
  Json message = {{"jsonrpc","2.0"},{"id",q->id},{"method",method},{"params",params}};
  if (message.dump().size() > 12u*1024u*1024u) fail("LIVE_LIMIT_EXCEEDED");
  if (write || method == "scene.read" || method == "document.basis") p->has_basis = false;
  p->pending = q;
  bool sent = false; try { sent = p->connection.send(message); } catch (...) {}
  if (!sent) { impl_->drop(p); }
  if (!q->cv.wait_for(lock,impl_->timeout,[&]{ return q->done; })) { q->timed_out = true; fail(write ? "LIVE_WRITE_OUTCOME_UNKNOWN" : "LIVE_TIMEOUT"); }
  if (!q->error.empty()) throw std::runtime_error(q->error);
  return q->result;
}
} // namespace axiom::cli::live
