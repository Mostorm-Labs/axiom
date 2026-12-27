#undef NDEBUG
#include "trusted_websocket.hpp"
#include <openssl/ssl.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cassert>
#include <csignal>
#include <fstream>
#include <future>
#include <iostream>
#include <sstream>
#include <thread>

using namespace axiom::mcp::trusted_live;
using axiom::mcp::trust::Board;
using axiom::cli::live::Registry;
static std::string file(const std::string& p) { std::ifstream f(p); std::ostringstream s; s << f.rdbuf(); return s.str(); }
static void timeouts(int fd) { timeval t{3, 0}; assert(!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t))); assert(!setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t))); }
static bool read_all(SSL* ssl, void* data, size_t size) {
  auto p = static_cast<char*>(data); while (size) { int n = SSL_read(ssl, p, static_cast<int>(size)); if (n <= 0) return false; p += n; size -= n; } return true;
}
static bool write_all(SSL* ssl, const void* data, size_t size) {
  auto p = static_cast<const char*>(data); while (size) { int n = SSL_write(ssl, p, static_cast<int>(size)); if (n <= 0) return false; p += n; size -= n; } return true;
}
struct Peer {
  SSL_CTX* ctx = nullptr; SSL* ssl = nullptr; int fd = -1; std::future<bool> server;
  ~Peer() { if (fd >= 0) shutdown(fd, SHUT_RDWR); SSL_free(ssl); SSL_CTX_free(ctx); if (fd >= 0) close(fd); if (server.valid()) server.wait(); }
  bool send_text(std::string s) {
    assert(s.size() < 65536);
    unsigned char head[8] = {0x81, 0, 0, 0, 1, 2, 3, 4}; size_t h = 0;
    if (s.size() < 126) { head[1] = 0x80 | static_cast<unsigned char>(s.size()); h = 2; }
    else { head[1] = 0xfe; head[2] = static_cast<unsigned char>(s.size() >> 8); head[3] = static_cast<unsigned char>(s.size()); h = 4; }
    head[h] = 1; head[h+1] = 2; head[h+2] = 3; head[h+3] = 4;
    for (size_t i = 0; i < s.size(); ++i) s[i] ^= head[h + i%4];
    return write_all(ssl, head, h+4) && write_all(ssl, s.data(), s.size());
  }
  bool send(const Json& json) { return send_text(json.dump()); }
  Json receive() {
    unsigned char h[2]; if (!read_all(ssl, h, 2)) return {};
    assert(h[0] == 0x81 && !(h[1] & 0x80)); size_t n = h[1];
    if (n == 126) { unsigned char b[2]; assert(read_all(ssl,b,2)); n = (size_t(b[0]) << 8) | b[1]; }
    assert(n < 65536); std::string data(n, '\0'); assert(read_all(ssl, data.data(), n)); return Json::parse(data);
  }
};
static std::unique_ptr<Peer> connect(Host& host, const std::string& dir, const std::string& name, const std::string& origin = "https://local.test") {
  int listener = socket(AF_INET, SOCK_STREAM, 0); assert(listener >= 0);
  sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(!bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))); assert(!listen(listener, 1));
  socklen_t len = sizeof(addr); assert(!getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len));
  auto peer = std::make_unique<Peer>();
  peer->server = std::async(std::launch::async, [&host, dir, listener] {
    int fd = accept(listener, nullptr, nullptr); close(listener); assert(fd >= 0); timeouts(fd);
    bool ok = serve_websocket(host, fd, dir + "/server.crt", dir + "/server.key", "https://local.test"); close(fd); return ok;
  });
  peer->ctx = SSL_CTX_new(TLS_client_method()); assert(peer->ctx);
  SSL_CTX_set_verify(peer->ctx, SSL_VERIFY_PEER, nullptr);
  assert(X509_STORE_set_flags(SSL_CTX_get_cert_store(peer->ctx), X509_V_FLAG_PARTIAL_CHAIN));
  assert(SSL_CTX_load_verify_locations(peer->ctx, (dir + "/server.crt").c_str(), nullptr));
  assert(SSL_CTX_use_certificate_file(peer->ctx, (dir + "/" + name + ".crt").c_str(), SSL_FILETYPE_PEM));
  assert(SSL_CTX_use_PrivateKey_file(peer->ctx, (dir + "/" + name + ".key").c_str(), SSL_FILETYPE_PEM));
  peer->fd = socket(AF_INET, SOCK_STREAM, 0); assert(peer->fd >= 0); timeouts(peer->fd);
  assert(!::connect(peer->fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)));
  peer->ssl = SSL_new(peer->ctx); assert(peer->ssl && SSL_set_fd(peer->ssl, peer->fd));
  if (SSL_connect(peer->ssl) != 1) return peer;
  const std::string request = "GET / HTTP/1.1\r\nHost: local.test\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nOrigin: " + origin + "\r\n\r\n";
  if (!write_all(peer->ssl, request.data(), request.size())) return peer;
  std::string response; char c;
  while (response.size() < 8192 && response.find("\r\n\r\n") == std::string::npos && read_all(peer->ssl, &c, 1)) response += c;
  if (!response.empty()) assert(response.find("HTTP/1.1 101") == 0);
  return peer;
}
struct Manual {
  std::unique_ptr<Peer> peer;
  std::shared_ptr<Session> session;
  int accepted = -1;
  ~Manual() { if (session) session->disconnect(); session.reset(); if (accepted >= 0) close(accepted); }
};
static std::unique_ptr<Manual> manual(Host& host, const std::string& dir,
                                      std::function<bool(const Json&)> send) {
  int listener = socket(AF_INET, SOCK_STREAM, 0); assert(listener >= 0);
  sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(!bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))); assert(!listen(listener,1));
  socklen_t len = sizeof(addr); assert(!getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&len));
  auto accepted = std::make_shared<std::promise<int>>(); auto descriptor = accepted->get_future();
  auto result = std::make_unique<Manual>(); result->peer = std::make_unique<Peer>();
  auto server = std::async(std::launch::async,[&host, dir, listener, accepted, send] {
    int fd = accept(listener,nullptr,nullptr); close(listener); assert(fd >= 0); timeouts(fd); accepted->set_value(fd);
    return host.accept(fd,dir+"/server.crt",dir+"/server.key",send,[fd] { shutdown(fd,SHUT_RDWR); });
  });
  auto& peer = *result->peer;
  peer.ctx = SSL_CTX_new(TLS_client_method()); assert(peer.ctx);
  SSL_CTX_set_verify(peer.ctx,SSL_VERIFY_PEER,nullptr);
  assert(X509_STORE_set_flags(SSL_CTX_get_cert_store(peer.ctx),X509_V_FLAG_PARTIAL_CHAIN));
  assert(SSL_CTX_load_verify_locations(peer.ctx,(dir+"/server.crt").c_str(),nullptr));
  assert(SSL_CTX_use_certificate_file(peer.ctx,(dir+"/a.crt").c_str(),SSL_FILETYPE_PEM));
  assert(SSL_CTX_use_PrivateKey_file(peer.ctx,(dir+"/a.key").c_str(),SSL_FILETYPE_PEM));
  peer.fd = socket(AF_INET,SOCK_STREAM,0); assert(peer.fd >= 0); timeouts(peer.fd);
  assert(!::connect(peer.fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)));
  peer.ssl = SSL_new(peer.ctx); assert(peer.ssl && SSL_set_fd(peer.ssl,peer.fd) && SSL_connect(peer.ssl) == 1);
  result->accepted = descriptor.get(); result->session = server.get(); assert(result->session); return result;
}
static Json registration(const std::string& board, Json extra = Json::object()) {
  Json p = {{"protocol","axiom-live-trusted/1"}, {"sessionId","session"}, {"canvasId",board}, {"generation","g1"}, {"capabilities",{"scene.read","scene.patch"}}};
  p.update(extra); return {{"jsonrpc","2.0"}, {"id","register"}, {"method","session.register"}, {"params",p}};
}
static Json register_peer(Peer& peer, const std::string& board) {
  assert(peer.send(registration(board))); auto ack = peer.receive(); assert(ack["result"]["protocol"] == "axiom-live-trusted/1");
  return {{"sessionId","session"}, {"canvasId",board}, {"connectionId",ack["result"]["connectionId"]}};
}
static Json call(Registry& registry, Peer& peer, const Json& target, const std::string& method, const Json& args, int value) {
  auto pending = std::async(std::launch::async, [&] { return registry.call(target, method, args); });
  auto request = peer.receive(); assert(request["method"] == method);
  Json result = {{"basis",{{"value",value}}}, {"value",value}};
  assert(peer.send({{"jsonrpc","2.0"}, {"id",request["id"]}, {"result",result}}));
  return pending.get();
}
int main(int argc, char** argv) {
  assert(argc == 2); std::signal(SIGPIPE, SIG_IGN); std::string dir = argv[1];
  {
    Registry staged; Host h(staged); Board board{"session","a"};
    assert(h.pair("device-a",file(dir+"/a.crt")) && h.grant("device-a",board,true,true));
    std::promise<void> entered; std::promise<bool> finish; auto wait = finish.get_future().share();
    auto p = manual(h,dir,[&](const Json&) { entered.set_value(); return wait.get(); });
    auto registered = std::async(std::launch::async,[&] { return p->session->register_frame(registration("a")); });
    entered.get_future().wait(); assert(staged.targets().empty()); finish.set_value(false);
    assert(!registered.get() && staged.targets().empty());
  }
  {
    Registry staged; Host h(staged); Board board{"session","a"};
    assert(h.pair("device-a",file(dir+"/a.crt")) && h.grant("device-a",board,true,true));
    std::promise<void> entered; std::promise<bool> finish; auto wait = finish.get_future().share();
    auto p = manual(h,dir,[&](const Json&) { entered.set_value(); return wait.get(); });
    auto registered = std::async(std::launch::async,[&] { return p->session->register_frame(registration("a")); });
    entered.get_future().wait(); assert(staged.targets().empty());
    h.revoke_board("device-a",board); finish.set_value(true);
    assert(!registered.get() && staged.targets().empty());
  }
  Registry registry(false, std::chrono::seconds(3)); Host host(registry);
  assert(host.pair("device-a",file(dir+"/a.crt"))); assert(host.pair("device-b",file(dir+"/b.crt")));
  Board a{"session","a"}, b{"session","b"}, c{"session","c"};
  assert(host.grant("device-a",a,true,true)); assert(host.grant("device-b",b,true,true)); assert(host.grant("device-a",c,true,true));
  { auto bad = connect(host, dir, "unknown"); assert(!bad->server.get()); }
  { auto bad = connect(host, dir, "a", "https://wrong.test"); assert(!bad->server.get()); }
  { auto spoof = connect(host, dir, "b"); assert(spoof->send(registration("a"))); assert(spoof->receive().is_null()); assert(!spoof->server.get()); }
  { auto spoof = connect(host, dir, "a"); assert(spoof->send(registration("a", {{"peerId","device-b"}}))); assert(spoof->receive().is_null()); assert(!spoof->server.get()); }
  { auto bad = connect(host, dir, "a"); assert(bad->send_text("{\"jsonrpc\":\"2.0\",\"jsonrpc\":\"2.0\"}")); assert(bad->receive().is_null()); assert(!bad->server.get()); }
  auto pa = connect(host,dir,"a"), pb = connect(host,dir,"b"), pc = connect(host,dir,"a");
  auto ta = register_peer(*pa,"a"), tb = register_peer(*pb,"b"), tc = register_peer(*pc,"c");
  // Wait for activation after the acknowledgement has been delivered.
  for (int i = 0; i < 100 && registry.targets().size() != 3; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(registry.targets().size() == 3);
  auto ar = call(registry,*pa,ta,"scene.read",Json::object(),1);
  auto br = call(registry,*pb,tb,"scene.read",Json::object(),2);
  call(registry,*pa,ta,"scene.patch",{{"basis",ar["basis"]}},3);
  call(registry,*pb,tb,"scene.patch",{{"basis",br["basis"]}},4);
  ar = call(registry,*pa,ta,"scene.read",Json::object(),3);
  br = call(registry,*pb,tb,"scene.read",Json::object(),4);
  assert(ar["value"] == 3 && br["value"] == 4);
  auto pending = std::async(std::launch::async, [&] { try { registry.call(ta,"scene.patch",{{"basis",ar["basis"]}}); return std::string("unexpected"); } catch (const std::exception& e) { return std::string(e.what()); } });
  assert(pa->receive()["method"] == "scene.patch"); host.revoke_board("device-a",a);
  assert(pending.get() == "LIVE_WRITE_OUTCOME_UNKNOWN");
  assert(registry.targets().size() == 2 && registry.select(tb) == tb && registry.select(tc) == tc);
  try { registry.select(ta); assert(false); } catch (const std::exception&) {}
  assert(call(registry,*pb,tb,"scene.read",Json::object(),4)["value"] == 4);
  assert(call(registry,*pc,tc,"scene.read",Json::object(),5)["value"] == 5);
  assert(host.grant("device-a",a,true,true));
  auto reconnect = connect(host,dir,"a"); auto next = register_peer(*reconnect,"a"); assert(next != ta);
  for (int i=0; i<100 && registry.targets().size()!=3; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  try { registry.call(next,"scene.patch",{{"basis",ar["basis"]}}); assert(false); }
  catch (const std::exception& e) { assert(std::string(e.what()) == "LIVE_READ_REQUIRED_NOT_DISPATCHED"); }
  assert(host.rotate("device-a",file(dir+"/rotated.crt")));
  try { registry.select(next); assert(false); } catch (const std::exception&) {}
  { auto old = connect(host,dir,"a"); assert(!old->server.get()); }
  auto rotated = connect(host,dir,"rotated"); auto fresh = register_peer(*rotated,"a"); assert(fresh != next);
  for (int i=0; i<100 && registry.targets().size()!=2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(call(registry,*rotated,fresh,"scene.read",Json::object(),3)["value"] == 3);
  assert(registry.select(tb) == tb);
  std::cout << "trusted WebSocket mTLS registration, two-board dispatch, revoke and rotation passed\n";
}
