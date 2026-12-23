#include "shared.hpp"
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstring>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace axiom::mcp::shared;
namespace {
int connect_to(const std::string& path) {
  int fd = socket(AF_UNIX, SOCK_STREAM, 0); assert(fd >= 0);
  sockaddr_un a{}; a.sun_family = AF_UNIX;
  assert(path.size() < sizeof(a.sun_path)); std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
  assert(connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
  timeval timeout{3,0}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  return fd;
}
void send_line(int fd, const Json& j) { auto s = j.dump() + "\n"; assert(send(fd, s.data(), s.size(), 0) == static_cast<ssize_t>(s.size())); }
Json receive(int fd) {
  std::string s; char c;
  while (recv(fd, &c, 1, 0) == 1 && c != '\n') s += c;
  assert(!s.empty()); return Json::parse(s);
}
int client(const std::string& path, const std::string& token) {
  int fd = connect_to(path); send_line(fd, {{"token",token}}); assert(receive(fd).at("ready") == true); return fd;
}
bool request(int fd, const std::string& op, const Target& t) {
  send_line(fd, {{"jsonrpc","2.0"},{"op",op},{"session",t.session},{"canvas",t.canvas},{"connection",t.connection}});
  return receive(fd).at("allowed").get<bool>();
}
}
int main() {
  char temp[] = "/tmp/axiom-shared-XXXXXX"; assert(mkdtemp(temp));
  char* canonical = realpath(temp, nullptr); assert(canonical); std::string dir(canonical); free(canonical);
  const auto socket_path = dir + "/broker.sock";
  const std::string read_token(32,'r'), write_token(32,'w');
  std::vector<Grant> grants{{read_token,{{"s","c",true,false,false}}}, {write_token,{{"s","c",true,true,false}}}};
  Target target{"s","c","connection-1"};
  std::mutex mutex; std::condition_variable cv; bool entered = false, proceed = false;
  bool writing = false, finish_write = false, written = false;
  std::atomic<int> mutations{0};
  auto dispatch = [&](Session& s, const Json& request) -> Json {
    Target t{request.at("session"),request.at("canvas"),request.at("connection")};
    auto op = request.at("op").get<std::string>();
    if (op == "read" || op == "slow-read") {
      auto ticket = s.begin_read(t);
      if (op == "slow-read") {
        std::unique_lock guard(mutex); entered = true; cv.notify_all(); cv.wait(guard,[&]{return proceed;});
      }
      s.finish_read(ticket, true); return {{"allowed",ticket.valid()}};
    }
    if (op == "slow-write") {
      if (!s.allow(t,"write")) return {{"allowed",false}};
      std::unique_lock guard(mutex); writing = true; cv.notify_all();
      cv.wait(guard,[&]{return finish_write;});
      ++mutations; written = true; cv.notify_all();
      return {{"allowed",true}};
    }
    return {{"allowed",s.allow(t,op)}};
  };
  {
    Owner owner(dir,grants,true,dispatch);
    bool busy = false;
    try { Owner second(dir,grants,true,dispatch); } catch (const std::exception&) { busy = true; }
    assert(busy);
    int denied = connect_to(socket_path); send_line(denied,{{"token",std::string(32,'x')}});
    char c; assert(recv(denied,&c,1,0) == 0); close(denied);
    int reader = client(socket_path,read_token), writer = client(socket_path,write_token);
    assert(!request(reader,"read",target)); assert(!request(writer,"read",target));
    assert(!owner.authorize("foreign","c")); assert(owner.authorize("s","c"));
    assert(request(reader,"read",target)); assert(!request(reader,"write",target));
    assert(!request(writer,"write",target)); assert(request(writer,"read",target));
    assert(!request(writer,"write",Target{"s","c","foreign-connection"}));
    assert(request(writer,"write",target)); assert(!request(writer,"write",target));
    assert(request(writer,"read",target)); assert(owner.authorize("s","c"));
    assert(!request(writer,"write",target));
    send_line(writer,{{"jsonrpc","2.0"},{"op","slow-read"},{"session","s"},{"canvas","c"},{"connection","connection-1"}});
    { std::unique_lock guard(mutex); cv.wait(guard,[&]{return entered;}); }
    assert(owner.authorize("s","c"));
    { std::lock_guard guard(mutex); proceed = true; } cv.notify_all();
    assert(receive(writer).at("allowed") == true); assert(!request(writer,"write",target));
    assert(request(writer,"read",target)); assert(request(writer,"write",target));
    assert(!request(writer,"read",Target{"s","foreign","connection-1"}));
    assert(request(writer,"read",target));
    send_line(writer,{{"jsonrpc","2.0"},{"op","slow-write"},{"session","s"},{"canvas","c"},{"connection","connection-1"}});
    { std::unique_lock guard(mutex); cv.wait(guard,[&]{return writing;}); }
    close(writer); // The result is unknown to this client; do not resend it.
    { std::lock_guard guard(mutex); finish_write = true; } cv.notify_all();
    { std::unique_lock guard(mutex); cv.wait(guard,[&]{return written;}); }
    writer = client(socket_path,write_token);
    assert(!request(writer,"write",target)); assert(request(writer,"read",target));
    assert(mutations == 1);
    owner.stop(); close(reader); close(writer);
  }
  struct stat st{}; assert(lstat(socket_path.c_str(),&st) != 0);
  // A replacement is fenced again even after the previous owner authorized.
  {
    Owner replacement(dir,grants,true,dispatch); int fd = client(socket_path,write_token);
    assert(!request(fd,"read",target)); assert(replacement.authorize("s","c"));
    assert(!request(fd,"write",target)); assert(request(fd,"read",target));
    assert(request(fd,"write",target)); close(fd);
  }
  unlink((dir + "/owner.lock").c_str()); assert(rmdir(dir.c_str()) == 0);
}
