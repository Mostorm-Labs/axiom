#include "trusted_live.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
#include <sys/random.h>
#include <unistd.h>

namespace axiom::mcp::trusted_live {
namespace {
std::string new_handle() {
  unsigned char bytes[16];
  if (getentropy(bytes, sizeof(bytes)) != 0) return {};
  constexpr char hex[] = "0123456789abcdef";
  std::string out; out.reserve(sizeof(bytes) * 2);
  for (unsigned char b : bytes) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
  return out;
}
bool string_id(const Json& v, size_t max) { return v.is_string() && trust::valid_id(v.get_ref<const std::string&>(), max); }
} // namespace

struct Host::State {
  explicit State(axiom::cli::live::Registry& r) : registry(r) {}
  axiom::cli::live::Registry& registry;
  trust::Authority authority;
  std::mutex gate;
  bool active = true;
  std::uint64_t epoch = 0;
  std::vector<std::weak_ptr<Session>> sessions;
  std::vector<std::shared_ptr<Session>> fence_locked(const std::string* device, const trust::Board* board);
  void disconnect_fenced(const std::vector<std::shared_ptr<Session>>& sessions);
};
struct Session::Impl {
  std::shared_ptr<Host::State> host;
  std::unique_ptr<trust::Authority::Connection> tls;
  std::string handle;
  std::function<bool(const Json&)> send;
  std::function<void()> close;
  std::atomic<bool> live{true};
  std::atomic<bool> closed{false};
  std::atomic<int> stage{0}; // new, registering, active
  // Access only while host->gate is held.
  bool bound = false;
  trust::Board board;
  void fence() {
    live.store(false);
    if (!closed.exchange(true)) { try { close(); } catch (...) {} }
  }
};

std::vector<std::shared_ptr<Session>> Host::State::fence_locked(const std::string* device, const trust::Board* board) {
  std::vector<std::shared_ptr<Session>> out;
  for (auto it = sessions.begin(); it != sessions.end();) {
    auto session = it->lock();
    if (!session) { it = sessions.erase(it); continue; }
    ++it;
    auto& p = *session->impl_;
    if (device && p.tls->device() != *device) continue;
    if (board && p.bound && (p.board.session != board->session || p.board.canvas != board->canvas)) continue;
    // Make all matching sessions unavailable before releasing the policy gate.
    p.live.store(false);
    out.push_back(std::move(session));
  }
  return out;
}
void Host::State::disconnect_fenced(const std::vector<std::shared_ptr<Session>>& list) {
  for (const auto& session : list) session->disconnect();
}
Host::Host(axiom::cli::live::Registry& registry) : state_(std::make_shared<State>(registry)) {}
Host::~Host() {
  std::vector<std::shared_ptr<Session>> list;
  { std::lock_guard lock(state_->gate); state_->active = false; list = state_->fence_locked(nullptr, nullptr); }
  state_->disconnect_fenced(list);
}
bool Host::pair(const std::string& device, const std::string& pem) {
  std::lock_guard lock(state_->gate);
  if (!state_->active || !state_->authority.pair(device, pem)) return false;
  ++state_->epoch;
  return true;
}
bool Host::rotate(const std::string& device, const std::string& pem) {
  std::vector<std::shared_ptr<Session>> list;
  { std::lock_guard lock(state_->gate);
    if (!state_->active || !state_->authority.rotate(device, pem)) return false;
    ++state_->epoch; list = state_->fence_locked(&device, nullptr);
  }
  state_->disconnect_fenced(list); return true;
}
void Host::revoke_device(const std::string& device) {
  std::vector<std::shared_ptr<Session>> list;
  { std::lock_guard lock(state_->gate); state_->authority.revoke_device(device); ++state_->epoch; list = state_->fence_locked(&device, nullptr); }
  state_->disconnect_fenced(list);
}
bool Host::grant(const std::string& device, const trust::Board& board, bool read, bool write) {
  std::vector<std::shared_ptr<Session>> list;
  { std::lock_guard lock(state_->gate);
    if (!state_->active || !state_->authority.grant(device, board, read, write)) return false;
    ++state_->epoch; list = state_->fence_locked(&device, &board);
  }
  state_->disconnect_fenced(list); return true;
}
void Host::revoke_board(const std::string& device, const trust::Board& board) {
  std::vector<std::shared_ptr<Session>> list;
  { std::lock_guard lock(state_->gate); state_->authority.revoke_board(device, board); ++state_->epoch; list = state_->fence_locked(&device, &board); }
  state_->disconnect_fenced(list);
}
std::shared_ptr<Session> Host::accept(int fd, const std::string& cert, const std::string& key,
                                      std::function<bool(const Json&)> send, std::function<void()> close) {
  if (!send || !close) return {};
  std::uint64_t epoch;
  { std::lock_guard lock(state_->gate); if (!state_->active) return {}; epoch = state_->epoch; }
  auto tls = state_->authority.accept(fd, cert, key);
  auto handle = new_handle();
  if (!tls || handle.empty()) return {};
  auto p = std::make_unique<Session::Impl>();
  p->host = state_; p->tls = std::move(tls); p->handle = std::move(handle); p->send = std::move(send); p->close = std::move(close);
  auto session = std::shared_ptr<Session>(new Session(std::move(p)));
  { std::lock_guard lock(state_->gate);
    if (!state_->active || state_->epoch != epoch) { session->impl_->fence(); return {}; }
    auto& sessions = state_->sessions;
    sessions.erase(std::remove_if(sessions.begin(), sessions.end(), [](const auto& weak) { return weak.expired(); }), sessions.end());
    sessions.push_back(session);
  }
  return session;
}
Session::Session(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Session::~Session() { impl_->fence(); }
ssl_st* Session::ssl() const { return impl_->tls->ssl(); }
bool Session::register_frame(const Json& frame) {
  int expected = 0;
  if (!impl_->stage.compare_exchange_strong(expected, 1)) { disconnect(); return false; }
  try {
    static const std::set<std::string> keys = {"jsonrpc", "id", "method", "params"};
    if (!frame.is_object() || frame.size() != 4) throw 0;
    for (auto it = frame.begin(); it != frame.end(); ++it) if (!keys.count(it.key())) throw 0;
    if (frame.at("jsonrpc") != "2.0" || frame.at("method") != "session.register" || !string_id(frame.at("id"), 128)) throw 0;
    Json registration = frame.at("params");
    if (!registration.is_object() || !registration.contains("protocol") || registration.at("protocol") != "axiom-live-trusted/1" ||
        !registration.contains("sessionId") || !string_id(registration["sessionId"], 256) ||
        !registration.contains("canvasId") || !string_id(registration["canvasId"], 256)) throw 0;
    registration.erase("protocol");
    {
      std::lock_guard lock(impl_->host->gate);
      if (!impl_->host->active || !impl_->live.load()) throw 0;
      impl_->board = {registration["sessionId"].get<std::string>(), registration["canvasId"].get<std::string>()};
      impl_->bound = true;
    }
    std::weak_ptr<Session> weak = shared_from_this();
    axiom::cli::live::Connection connection;
    connection.handle = impl_->handle;
    connection.peer_id = impl_->tls->device();
    connection.send = [weak](const Json& message) { auto p = weak.lock(); return p && p->impl_->live.load() && p->impl_->send(message); };
    connection.close = [weak] { if (auto p = weak.lock()) p->impl_->fence(); };
    connection.policy.is_live = [weak](const std::string& handle) { auto p = weak.lock(); return p && p->impl_->handle == handle && p->impl_->live.load(); };
    connection.policy.authorize = [weak](const std::string& handle, const std::string& session, const std::string& canvas, const std::string& action) {
      auto p = weak.lock();
      if (!p || p->impl_->handle != handle || !p->impl_->live.load()) return false;
      trust::Action a;
      if (action == "register") a = trust::Action::Register;
      else if (action == "read") a = trust::Action::Read;
      else if (action == "write") a = trust::Action::Write;
      else return false;
      return p->impl_->tls->allowed({session, canvas}, a);
    };
    auto target = impl_->host->registry.register_connection(std::move(connection), registration);
    Json ack = {{"jsonrpc", "2.0"}, {"id", frame["id"]}, {"result", {{"protocol", "axiom-live-trusted/1"}, {"connectionId", target["connectionId"]}}}};
    if (!impl_->live.load() || !impl_->send(ack) || !impl_->live.load()) throw 0;
    impl_->host->registry.activate(impl_->handle);
    if (!impl_->live.load()) throw 0;
    impl_->stage.store(2);
    return true;
  } catch (...) { disconnect(); return false; }
}
void Session::response(const Json& frame) {
  if (!impl_->live.load() || impl_->stage.load() != 2) { disconnect(); return; }
  impl_->host->registry.response(impl_->handle, frame);
}
void Session::disconnect() {
  impl_->fence();
  impl_->host->registry.disconnect(impl_->handle);
}
} // namespace axiom::mcp::trusted_live
