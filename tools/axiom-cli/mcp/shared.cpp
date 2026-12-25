#include "shared.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <poll.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

namespace axiom::mcp::shared {
namespace {
using Board = std::pair<std::string, std::string>;
using Key = std::tuple<std::string, std::string, std::string>;
constexpr size_t limit = 8u * 1024u * 1024u;
bool id(const std::string& s) { return !s.empty() && s.size() <= 256; }
bool valid(const Target& t) { return id(t.session) && id(t.canvas) && id(t.connection); }
Board board(const Target& t) { return {t.session, t.canvas}; }
Key key(const Target& t) { return {t.session, t.canvas, t.connection}; }
struct Gate {
  std::mutex mutex;
  bool fenced;
  std::map<Board, std::uint64_t> epochs;
  std::map<Board, bool> authorized;
};
bool equal_secret(const std::string& a, const std::string& b) {
  size_t n = std::max(a.size(), b.size());
  size_t difference = a.size() ^ b.size();
  for (size_t i = 0; i < n; ++i)
    difference |= (i < a.size() ? static_cast<unsigned char>(a[i]) : 0) ^
                  (i < b.size() ? static_cast<unsigned char>(b[i]) : 0);
  return difference == 0;
}
bool write_all(int fd, const std::string& s) {
  size_t pos = 0;
  while (pos < s.size()) {
#ifdef MSG_NOSIGNAL
    auto n = send(fd, s.data() + pos, s.size() - pos, MSG_NOSIGNAL);
#else
    auto n = send(fd, s.data() + pos, s.size() - pos, 0);
#endif
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    pos += static_cast<size_t>(n);
  }
  return true;
}
bool line(int fd, std::string& buffer, std::string& out, bool auth) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  for (;;) {
    auto end = buffer.find('\n');
    if (end != std::string::npos) {
      if (end > limit) return false;
      out = buffer.substr(0, end); buffer.erase(0, end + 1); return true;
    }
    if (buffer.size() > limit) return false;
    if (auth) {
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
      if (ms <= 0) return false;
      pollfd p{fd, POLLIN, 0}; int ready;
      do { ready = poll(&p, 1, static_cast<int>(ms)); } while (ready < 0 && errno == EINTR);
      if (ready <= 0) return false;
    }
    char chunk[4096]; auto n = recv(fd, chunk, sizeof(chunk), 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    buffer.append(chunk, static_cast<size_t>(n));
  }
}
} // namespace

struct Session::State {
  std::shared_ptr<Gate> gate;
  Grant grant;
  std::map<Key, std::pair<std::uint64_t,std::string>> reads;
  std::shared_ptr<void> attachment;
};
Session::Session(std::shared_ptr<State> state) : state_(std::move(state)) {}
std::shared_ptr<void>& Session::attachment() { return state_->attachment; }
bool Session::allow(const Target& t, const std::string& action) {
  if (!valid(t) || (action != "read" && action != "write" && action != "revoke")) return false;
  if (action == "write") return begin_write(t).valid();
  std::lock_guard lock(state_->gate->mutex);
  auto& g = *state_->gate;
  auto b = board(t);
  if (g.fenced && !g.authorized[b]) return false;
  bool permitted = false;
  for (const auto& x : state_->grant.targets)
    if (x.session == t.session && x.canvas == t.canvas &&
        ((action == "read" && x.read) || (action == "write" && x.write) || (action == "revoke" && x.revoke))) permitted = true;
  if (!permitted) return false;
  return true;
}
Session::WriteTicket Session::begin_write(const Target& t, const std::string& kind) {
  if (!valid(t) || (kind != "scene" && kind != "project")) return {};
  std::lock_guard lock(state_->gate->mutex);
  auto& g = *state_->gate; auto b = board(t);
  if (g.fenced && !g.authorized[b]) return {};
  bool permitted = false;
  for (const auto& x : state_->grant.targets)
    if (x.session == t.session && x.canvas == t.canvas && x.write) permitted = true;
  if (!permitted) return {};
  auto it = state_->reads.find(key(t));
  if (it == state_->reads.end()) return {};
  auto [epoch,read_kind] = it->second; state_->reads.erase(it);
  if (kind != read_kind) return {};
  if (epoch != g.epochs[b]) return {};
  WriteTicket ticket; ticket.target_ = t; ticket.epoch_ = epoch; ticket.valid_ = true; ticket.issuer_ = state_;
  return ticket;
}
bool Session::validate_write(const WriteTicket& ticket) const {
  if (!ticket.valid_ || ticket.issuer_.lock().get() != state_.get() || !valid(ticket.target_)) return false;
  std::lock_guard lock(state_->gate->mutex);
  auto& g = *state_->gate; auto b = board(ticket.target_);
  return (!g.fenced || g.authorized[b]) && g.epochs[b] == ticket.epoch_;
}
Session::ReadTicket Session::begin_read(const Target& t, const std::string& kind) {
  if (!valid(t) || (kind != "scene" && kind != "project")) return {};
  std::lock_guard lock(state_->gate->mutex);
  auto& g = *state_->gate; auto b = board(t);
  if (g.fenced && !g.authorized[b]) return {};
  bool permitted = false;
  for (const auto& x : state_->grant.targets)
    if (x.session == t.session && x.canvas == t.canvas && x.read) permitted = true;
  if (!permitted) return {};
  state_->reads.erase(key(t));
  ReadTicket ticket;
  ticket.target_ = t; ticket.kind_ = kind; ticket.epoch_ = g.epochs[b]; ticket.valid_ = true; ticket.issuer_ = state_;
  return ticket;
}
void Session::finish_read(const ReadTicket& ticket, bool succeeded) {
  if (!ticket.valid_ || !succeeded || ticket.issuer_.lock().get() != state_.get() || !valid(ticket.target_)) return;
  std::lock_guard lock(state_->gate->mutex);
  auto& g = *state_->gate; auto b = board(ticket.target_);
  if ((!g.fenced || g.authorized[b]) && g.epochs[b] == ticket.epoch_)
    state_->reads[key(ticket.target_)] = {ticket.epoch_,ticket.kind_};
}

struct Owner::Impl {
  struct Client { int fd = -1; std::atomic<bool> done{false}; std::thread thread; };
  int dir = -1, lock = -1, listener = -1;
  bool bound = false;
  std::string socket_path;
  std::shared_ptr<Gate> gate = std::make_shared<Gate>();
  std::vector<Grant> grants;
  Dispatch dispatch;
  std::atomic<bool> stopping{false};
  std::thread acceptor;
  std::mutex clients_mutex;
  std::vector<std::shared_ptr<Client>> clients;
  ~Impl() { stop(); }
  void run_client(const std::shared_ptr<Client>& client) {
    int fd = client->fd;
    std::string buffer, input;
    try {
      if (!line(fd, buffer, input, true)) throw std::runtime_error("auth");
      Json msg = Json::parse(input);
      if (!msg.is_object() || msg.size() != 1 || !msg.contains("token") || !msg["token"].is_string()) throw std::runtime_error("auth");
      std::string token = msg["token"].get<std::string>();
      const Grant* grant = nullptr;
      for (const auto& candidate : grants) if (equal_secret(token, candidate.token)) grant = &candidate;
      if (!grant) throw std::runtime_error("auth");
      auto state = std::make_shared<Session::State>(); state->gate = gate; state->grant = *grant;
      Session session(state);
      if (!write_all(fd, "{\"ready\":true}\n")) throw std::runtime_error("closed");
      while (!stopping && line(fd, buffer, input, false)) {
        msg = Json::parse(input);
        if (!msg.is_object() || msg.value("jsonrpc", std::string()) != "2.0") break;
        Json response = dispatch(session, msg);
        if (!response.is_null()) {
          auto wire = response.dump();
          if (wire.size() > limit || !write_all(fd, wire + "\n")) break;
        }
      }
    } catch (...) { }
    shutdown(fd, SHUT_RDWR);
    { std::lock_guard guard(clients_mutex); close(fd); client->fd = -1; }
    client->done = true;
  }
  void run() {
    while (!stopping) {
      pollfd p{listener, POLLIN, 0}; int n = poll(&p, 1, 100);
      if (n < 0 && errno != EINTR) break;
      {
        std::lock_guard guard(clients_mutex);
        for (auto it = clients.begin(); it != clients.end();) {
          if ((*it)->done) { (*it)->thread.join(); it = clients.erase(it); } else ++it;
        }
      }
      if (n <= 0 || !(p.revents & POLLIN) || stopping) continue;
      int fd = accept(listener, nullptr, nullptr);
      if (fd < 0) continue;
      fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
      int yes = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
      auto client = std::make_shared<Client>(); client->fd = fd;
      std::lock_guard guard(clients_mutex);
      if (stopping || clients.size() >= 32) { close(fd); continue; }
      clients.push_back(client);
      client->thread = std::thread([this, client] { run_client(client); });
    }
  }
  void stop() {
    if (stopping.exchange(true)) return;
    if (listener >= 0) shutdown(listener, SHUT_RDWR);
    if (acceptor.joinable()) acceptor.join();
    {
      std::lock_guard guard(clients_mutex);
      for (const auto& c : clients) if (c->fd >= 0) shutdown(c->fd, SHUT_RDWR);
    }
    for (const auto& c : clients) if (c->thread.joinable()) c->thread.join();
    clients.clear();
    if (listener >= 0) { close(listener); listener = -1; }
    if (bound && dir >= 0) { unlinkat(dir, "broker.sock", 0); bound = false; }
    if (lock >= 0) { close(lock); lock = -1; }
    if (dir >= 0) { close(dir); dir = -1; }
  }
};

Owner::Owner(const std::string& directory, std::vector<Grant> grants, bool fenced, Dispatch dispatch)
    : impl_(std::make_unique<Impl>()) {
  auto& p = *impl_;
  if (directory.empty() || directory.front() != '/' || !dispatch || grants.empty() || grants.size() > 32) throw std::runtime_error("IPC_CONFIG_INVALID");
  char resolved[PATH_MAX];
  if (!realpath(directory.c_str(), resolved) || directory != resolved) throw std::runtime_error("IPC_DIRECTORY_INVALID");
  p.dir = open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  struct stat st{};
  if (p.dir < 0 || fstat(p.dir, &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 0077)) throw std::runtime_error("IPC_DIRECTORY_INVALID");
  for (size_t i = 0; i < grants.size(); ++i) {
    auto& grant = grants[i];
    if (grant.token.size() < 32 || grant.token.size() > 4096 || grant.targets.size() > 128) throw std::runtime_error("IPC_CONFIG_INVALID");
    for (size_t j = 0; j < i; ++j) if (equal_secret(grant.token, grants[j].token)) throw std::runtime_error("IPC_CONFIG_INVALID");
    for (const auto& target : grant.targets) {
      if (!id(target.session) || !id(target.canvas) || !(target.read || target.write || target.revoke)) throw std::runtime_error("IPC_CONFIG_INVALID");
      p.gate->epochs[{target.session, target.canvas}] = 1;
    }
  }
  p.grants = std::move(grants); p.dispatch = std::move(dispatch); p.gate->fenced = fenced;
  p.lock = openat(p.dir, "owner.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (p.lock < 0 || fstat(p.lock, &st) || !S_ISREG(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 0077) || st.st_nlink != 1 || flock(p.lock, LOCK_EX | LOCK_NB)) throw std::runtime_error("IPC_OWNER_BUSY");
  if (fstatat(p.dir, "broker.sock", &st, AT_SYMLINK_NOFOLLOW) == 0) {
    if (!S_ISSOCK(st.st_mode) || st.st_uid != getuid() || unlinkat(p.dir, "broker.sock", 0)) throw std::runtime_error("IPC_SOCKET_INVALID");
  } else if (errno != ENOENT) throw std::runtime_error("IPC_SOCKET_INVALID");
  p.socket_path = directory + "/broker.sock";
  sockaddr_un address{}; address.sun_family = AF_UNIX;
  if (p.socket_path.size() >= sizeof(address.sun_path)) throw std::runtime_error("IPC_DIRECTORY_INVALID");
  std::memcpy(address.sun_path, p.socket_path.c_str(), p.socket_path.size() + 1);
  p.listener = socket(AF_UNIX, SOCK_STREAM, 0);
  if (p.listener < 0) throw std::runtime_error("IPC_LISTEN_FAILED");
  fcntl(p.listener, F_SETFD, FD_CLOEXEC);
  if (bind(p.listener, reinterpret_cast<sockaddr*>(&address), sizeof(address))) throw std::runtime_error("IPC_LISTEN_FAILED");
  p.bound = true;
  if (fchmodat(p.dir, "broker.sock", 0600, 0) || listen(p.listener, 32)) throw std::runtime_error("IPC_LISTEN_FAILED");
  p.acceptor = std::thread([&p] { p.run(); });
}
Owner::~Owner() = default;
bool Owner::authorize(const std::string& session, const std::string& canvas) {
  std::lock_guard lock(impl_->gate->mutex);
  Board b{session, canvas}; auto it = impl_->gate->epochs.find(b);
  if (it == impl_->gate->epochs.end() || it->second == UINT64_MAX) return false;
  ++it->second; impl_->gate->authorized[b] = true; return true;
}
void Owner::stop() { impl_->stop(); }
} // namespace axiom::mcp::shared
