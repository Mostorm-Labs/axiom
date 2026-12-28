#undef NDEBUG
#include "trust.hpp"
#include <openssl/pem.h>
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

using namespace axiom::mcp::trust;
static std::string readfile(const std::string& p) { std::ifstream f(p); std::ostringstream s; s << f.rdbuf(); return s.str(); }
struct Client {
  int fd = -1;
  SSL_CTX* ctx = nullptr;
  SSL* ssl = nullptr;
  ~Client() { SSL_free(ssl); SSL_CTX_free(ctx); if (fd >= 0) close(fd); }
};
struct Pair { int fd = -1; std::unique_ptr<Authority::Connection> server; std::unique_ptr<Client> client; ~Pair() { server.reset(); if (fd >= 0) close(fd); } };

static void timeouts(int fd) { timeval tv{3, 0}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)); }
static std::unique_ptr<Pair> connect(Authority& authority, const std::string& dir, const std::string& client_name,
                                      const std::string& server_pin = "server") {
  int listener = socket(AF_INET, SOCK_STREAM, 0); assert(listener >= 0);
  sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
  assert(listen(listener, 1) == 0);
  socklen_t size = sizeof(addr); assert(getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &size) == 0);
  auto future = std::async(std::launch::async, [=] {
    auto client = std::make_unique<Client>();
    client->ctx = SSL_CTX_new(TLS_client_method()); assert(client->ctx);
    assert(SSL_CTX_set_min_proto_version(client->ctx, TLS1_2_VERSION));
    SSL_CTX_set_verify(client->ctx, SSL_VERIFY_PEER, nullptr);
    assert(X509_STORE_set_flags(SSL_CTX_get_cert_store(client->ctx), X509_V_FLAG_PARTIAL_CHAIN));
    assert(SSL_CTX_load_verify_locations(client->ctx, (dir + "/" + server_pin + ".crt").c_str(), nullptr));
    if (!client_name.empty()) {
      assert(SSL_CTX_use_certificate_file(client->ctx, (dir + "/" + client_name + ".crt").c_str(), SSL_FILETYPE_PEM));
      assert(SSL_CTX_use_PrivateKey_file(client->ctx, (dir + "/" + client_name + ".key").c_str(), SSL_FILETYPE_PEM));
    }
    client->fd = socket(AF_INET, SOCK_STREAM, 0); assert(client->fd >= 0); timeouts(client->fd);
    assert(::connect(client->fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
    client->ssl = SSL_new(client->ctx); assert(client->ssl); assert(SSL_set_fd(client->ssl, client->fd));
    if (SSL_connect(client->ssl) != 1) return std::unique_ptr<Client>{};
    return client;
  });
  auto result = std::make_unique<Pair>();
  result->fd = ::accept(listener, nullptr, nullptr); close(listener); assert(result->fd >= 0); timeouts(result->fd);
  result->server = authority.accept(result->fd, dir + "/server.crt", dir + "/server.key");
  result->client = future.get();
  return result;
}
static void exchange(Pair& p, const std::string& expected) {
  assert(p.server && p.client);
  assert(SSL_write(p.client->ssl, expected.data(), static_cast<int>(expected.size())) == static_cast<int>(expected.size()));
  char buf[256]{}; int n = SSL_read(p.server->ssl(), buf, sizeof(buf));
  assert(n == static_cast<int>(expected.size()) && std::string(buf, n) == expected);
  assert(SSL_write(p.server->ssl(), buf, n) == n);
  n = SSL_read(p.client->ssl, buf, sizeof(buf)); assert(n == static_cast<int>(expected.size()) && std::string(buf, n) == expected);
}
int main(int argc, char** argv) {
  std::signal(SIGPIPE, SIG_IGN);
  assert(axiom::mcp::trust::valid_id(std::string(256, 'a')));
  assert(!axiom::mcp::trust::valid_id(std::string(257, 'a')));
  std::string chinese; for (int i = 0; i < 256; ++i) chinese += "板";
  assert(axiom::mcp::trust::valid_id(chinese));
  assert(!axiom::mcp::trust::valid_id(chinese + "板"));
  assert(!axiom::mcp::trust::valid_id("\xC0\x80"));
  assert(argc == 2); const std::string dir = argv[1];
  Authority auth; Board a{"session", "a"}, b{"session", "b"};
  assert(!auth.pair("bad", "not a certificate"));
  assert(!auth.pair("expired", readfile(dir + "/expired.crt")));
  assert(auth.pair("device-a", readfile(dir + "/a.crt")));
  assert(!auth.pair("duplicate", readfile(dir + "/a.crt")));
  assert(auth.pair("device-b", readfile(dir + "/b.crt")));
  assert(auth.pair("wrong-purpose", readfile(dir + "/wrong-eku.crt")));
  assert(auth.grant("device-a", a, true, true)); assert(auth.grant("device-b", b, true, true));
  assert(!auth.grant("device-a", {"", "b"}, true, true));
  assert(!connect(auth, dir, "unknown")->server);
  assert(!connect(auth, dir, "wrong-eku")->server);
  assert(!connect(auth, dir, "")->server);
  assert(!connect(auth, dir, "a", "unknown")->server);
  auto pa = connect(auth, dir, "a"), pb = connect(auth, dir, "b");
  assert(pa->server && pb->server && pa->server->device() == "device-a" && pb->server->device() == "device-b");
  assert(pa->server->allowed(a, Action::Register) && pa->server->allowed(a, Action::Read) && pa->server->allowed(a, Action::Write));
  assert(!pa->server->allowed(b, Action::Register) && !pb->server->allowed(a, Action::Read));
  exchange(*pa, "board-a read/write"); exchange(*pb, "board-b read/write");
  auth.revoke_board("device-a", a);
  assert(!pa->server->allowed(a, Action::Register) && !pa->server->allowed(a, Action::Read) && !pa->server->allowed(a, Action::Write));
  assert(pb->server->allowed(b, Action::Write)); exchange(*pb, "board-b remains available");
  assert(auth.grant("device-a", a, true, false));
  assert(pa->server->allowed(a, Action::Read) && !pa->server->allowed(a, Action::Write));
  assert(auth.rotate("device-a", readfile(dir + "/rotated.crt")));
  assert(!pa->server->allowed(a, Action::Read));
  assert(!connect(auth, dir, "a")->server);
  auto rotated = connect(auth, dir, "rotated");
  assert(rotated->server && rotated->server->allowed(a, Action::Read) && !rotated->server->allowed(a, Action::Write));
  exchange(*rotated, "reauthenticated");
  auth.revoke_device("device-a");
  assert(!rotated->server->allowed(a, Action::Read));
  assert(!connect(auth, dir, "rotated")->server);
  assert(pb->server->allowed(b, Action::Read));
  std::cout << "mTLS, pinning, board grants, rotation, reconnect and revocation passed\n";
}
