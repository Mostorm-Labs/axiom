#include "supervisor.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>

namespace axiom::mcp::shared {
namespace {
using Json = nlohmann::json;
bool write_bytes(int fd, const std::string& bytes, bool socket) {
  size_t pos = 0;
  while (pos < bytes.size()) {
    ssize_t n;
    if (socket) {
#ifdef MSG_NOSIGNAL
      n = send(fd,bytes.data()+pos,bytes.size()-pos,MSG_NOSIGNAL);
#else
      n = send(fd,bytes.data()+pos,bytes.size()-pos,0);
#endif
    } else n = write(fd,bytes.data()+pos,bytes.size()-pos);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    pos += static_cast<size_t>(n);
  }
  return true;
}
void close_child(Child& c) { if (c.control >= 0) close(c.control); if (c.status >= 0) close(c.status); c.control = c.status = -1; }
void terminate(Child& c, unsigned deadline_ms) {
  if (c.pid <= 0) { close_child(c); return; }
  if (c.control >= 0) { close(c.control); c.control = -1; }
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(deadline_ms);
  int status = 0;
  for (;;) {
    pid_t done = waitpid(c.pid,&status,WNOHANG);
    if (done == c.pid || (done < 0 && errno == ECHILD)) break;
    if (std::chrono::steady_clock::now() >= deadline) { kill(c.pid,SIGKILL); while (waitpid(c.pid,&status,0)<0 && errno==EINTR) {} break; }
    poll(nullptr,0,10);
  }
  c.pid = -1; close_child(c);
}
bool read_lines(int fd, std::string& buffer, const std::function<bool(const std::string&)>& fn) {
  char bytes[4096]; ssize_t n = read(fd,bytes,sizeof(bytes));
  if (n < 0 && errno == EINTR) return true;
  if (n <= 0) return false;
  buffer.append(bytes,static_cast<size_t>(n));
  if (buffer.size() > 4096) return false;
  for (;;) {
    auto end = buffer.find('\n'); if (end == std::string::npos) break;
    std::string line = buffer.substr(0,end); buffer.erase(0,end+1);
    if (!fn(line)) return false;
  }
  return true;
}
}
int supervise(const std::function<Child(bool)>& spawn, int input, int output, SupervisorOptions options) {
  if (!spawn || input < 0 || output < 0 || !options.initial_delay_ms || !options.max_delay_ms) return 1;
  Child child; unsigned restarts = 0; bool stopping = false, ready = false, broken_status = false;
  auto channel_deadline = std::chrono::steady_clock::now();
  std::string controls, events;
  auto emit = [&](const Json& event) { return write_bytes(output,event.dump()+"\n",false); };
  auto launch = [&]() -> bool {
    try { child = spawn(restarts != 0); } catch (...) { child = {}; }
    if (child.pid <= 0 || child.control < 0 || child.status < 0) { terminate(child,options.shutdown_ms); return false; }
#ifdef SO_NOSIGPIPE
    int yes = 1; setsockopt(child.control,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
#endif
    ready = false; broken_status = false; events.clear(); return true;
  };
  if (!launch()) return 1;
  while (!stopping) {
    pollfd fds[2]{{input,POLLIN,0},{child.status,POLLIN,0}};
    int count = poll(fds,2,50);
    if (count < 0 && errno != EINTR) break;
    if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
      if (!read_lines(input,controls,[&](const std::string& line) {
        Json msg = Json::parse(line,nullptr,false);
        if (!msg.is_object() || !msg.contains("type") || !msg["type"].is_string()) return emit({{"type","invalid-control"}});
        if (msg.size() == 1 && msg["type"] == "shutdown") { stopping = true; return true; }
        if (msg.size() != 4 || msg["type"] != "authorize" || !msg.contains("requestId") || !msg["requestId"].is_string() ||
            !msg.contains("sessionId") || !msg["sessionId"].is_string() || !msg.contains("canvasId") || !msg["canvasId"].is_string()) return emit({{"type","invalid-control"}});
        if (!ready || !write_bytes(child.control,line+"\n",true)) return emit({{"type","authorization-unavailable"},{"requestId",msg["requestId"]}});
        return true;
      })) stopping = true;
    }
    if (!stopping && (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
      if (!read_lines(child.status,events,[&](const std::string& line) {
        Json msg = Json::parse(line,nullptr,false);
        if (!msg.is_object() || !msg.contains("type") || !msg["type"].is_string()) return false;
        if (msg["type"] == "ready") { ready = true; msg["restarted"] = restarts != 0; msg["pid"] = child.pid; }
        return emit(msg);
      })) {
        // Give a cleanly exiting child time to finish, then fence one that
        // remains alive without a usable status channel.
        close(child.status); child.status = -1;
        if (child.control >= 0) shutdown(child.control,SHUT_RDWR);
        ready = false; broken_status = true;
        channel_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options.shutdown_ms);
      }
    }
    if (broken_status && std::chrono::steady_clock::now() >= channel_deadline) kill(child.pid,SIGKILL);
    int status = 0; pid_t exited = waitpid(child.pid,&status,WNOHANG);
    if (exited == child.pid) {
      close_child(child); child.pid = -1; ready = false;
      if (WIFEXITED(status) && WEXITSTATUS(status) == 0) break;
      bool launched = false;
      while (restarts < options.max_restarts) {
        unsigned delay = options.initial_delay_ms;
        for (unsigned i = 0; i < restarts && delay < options.max_delay_ms; ++i)
          delay = delay > options.max_delay_ms / 2 ? options.max_delay_ms : delay * 2;
        delay = std::min(delay,options.max_delay_ms); ++restarts;
        if (!emit({{"type","restarting"},{"attempt",restarts},{"delayMs",delay}})) break;
        // Bound restart rate even when the control input is continuously ready.
        // Pending control messages are consumed after the new owner is started.
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay);
        while (std::chrono::steady_clock::now() < until) {
          auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
          poll(nullptr,0,static_cast<int>(std::max<std::int64_t>(1,remaining)));
        }
        if (launch()) { launched = true; break; }
      }
      if (!launched) { emit({{"type","restart-exhausted"}}); break; }
    } else if (exited < 0 && errno != EINTR) break;
  }
  terminate(child,options.shutdown_ms); emit({{"type","stopped"}}); return 0;
}
}
