#include "trust.hpp"

#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include <array>
#include <cctype>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace axiom::mcp::trust {
namespace {
using Cert = std::shared_ptr<X509>;
using Fingerprint = std::array<unsigned char, 32>;
using BoardKey = std::pair<std::string, std::string>;
struct Grant { bool read; bool write; };
struct Device { Cert cert; Fingerprint fingerprint; std::map<BoardKey, Grant> grants; };

bool valid_board(const Board& b) { return valid_id(b.session) && valid_id(b.canvas); }
bool current(X509* cert) {
  return cert && X509_cmp_current_time(X509_get0_notBefore(cert)) < 0 &&
         X509_cmp_current_time(X509_get0_notAfter(cert)) > 0;
}
Cert parse(const std::string& pem) {
  if (pem.empty() || pem.size() > 65536) return {};
  std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
  if (!bio) return {};
  Cert cert(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr), X509_free);
  if (!cert || !current(cert.get()) || X509_check_ca(cert.get()) != 0) return {};
  char c;
  while (BIO_read(bio.get(), &c, 1) == 1) if (!std::isspace(static_cast<unsigned char>(c))) return {};
  return cert;
}
bool fingerprint(X509* cert, Fingerprint& out) {
  unsigned int n = 0;
  return X509_digest(cert, EVP_sha256(), out.data(), &n) == 1 && n == out.size();
}
} // namespace

bool valid_id(const std::string& s, std::size_t max_units) {
  if (s.empty()) return false;
  std::size_t units = 0;
  for (std::size_t i = 0; i < s.size();) {
    auto c = static_cast<unsigned char>(s[i++]); unsigned code = 0; std::size_t extra = 0;
    if (c < 0x80) code = c;
    else if (c >= 0xc2 && c <= 0xdf) { code = c & 0x1f; extra = 1; }
    else if (c >= 0xe0 && c <= 0xef) { code = c & 0x0f; extra = 2; }
    else if (c >= 0xf0 && c <= 0xf4) { code = c & 7; extra = 3; }
    else return false;
    if (extra > s.size() - i) return false;
    for (std::size_t n = 0; n < extra; ++n) { auto b = static_cast<unsigned char>(s[i++]); if ((b & 0xc0) != 0x80) return false; code = (code << 6) | (b & 0x3f); }
    if ((extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    units += code > 0xffff ? 2 : 1;
    if (units > max_units) return false;
  }
  return true;
}

struct Authority::State {
  std::mutex mutex;
  std::map<std::string, std::shared_ptr<Device>> devices;
};
struct Authority::Connection::Impl {
  std::shared_ptr<State> state;
  std::shared_ptr<Device> identity;
  std::string device;
  SSL* ssl = nullptr;
  ~Impl() { SSL_free(ssl); }
};

Authority::Authority() : state_(std::make_shared<State>()) {}
Authority::~Authority() {
  std::lock_guard lock(state_->mutex);
  state_->devices.clear();
}
bool Authority::pair(const std::string& name, const std::string& pem) {
  auto cert = parse(pem);
  Fingerprint fp{};
  if (!valid_id(name) || !cert || !fingerprint(cert.get(), fp)) return false;
  std::lock_guard lock(state_->mutex);
  if (state_->devices.count(name)) return false;
  for (const auto& [_, device] : state_->devices) if (device->fingerprint == fp) return false;
  auto device = std::make_shared<Device>();
  device->cert = std::move(cert); device->fingerprint = fp;
  state_->devices.emplace(name, std::move(device));
  return true;
}
bool Authority::rotate(const std::string& name, const std::string& pem) {
  auto cert = parse(pem);
  Fingerprint fp{};
  if (!valid_id(name) || !cert || !fingerprint(cert.get(), fp)) return false;
  std::lock_guard lock(state_->mutex);
  auto it = state_->devices.find(name);
  if (it == state_->devices.end() || it->second->fingerprint == fp) return false;
  for (const auto& [_, device] : state_->devices) if (device->fingerprint == fp) return false;
  auto next = std::make_shared<Device>();
  next->cert = std::move(cert); next->fingerprint = fp; next->grants = it->second->grants;
  it->second = std::move(next);
  return true;
}
void Authority::revoke_device(const std::string& name) {
  std::lock_guard lock(state_->mutex); state_->devices.erase(name);
}
bool Authority::grant(const std::string& name, const Board& board, bool read, bool write) {
  if (!valid_board(board) || (!read && !write)) return false;
  std::lock_guard lock(state_->mutex);
  auto it = state_->devices.find(name);
  if (it == state_->devices.end()) return false;
  it->second->grants[{board.session, board.canvas}] = {read, write};
  return true;
}
void Authority::revoke_board(const std::string& name, const Board& board) {
  std::lock_guard lock(state_->mutex);
  auto it = state_->devices.find(name);
  if (it != state_->devices.end()) it->second->grants.erase({board.session, board.canvas});
}
std::unique_ptr<Authority::Connection> Authority::accept(int fd, const std::string& cert_file, const std::string& key_file) {
  if (fd < 0) return {};
  std::vector<std::pair<std::string, std::shared_ptr<Device>>> snapshot;
  {
    std::lock_guard lock(state_->mutex);
    for (const auto& item : state_->devices) snapshot.push_back(item);
  }
  if (snapshot.empty()) return {};
  std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> ctx(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
  if (!ctx) return {};
  // Never prompt on the CLI's protocol stdin for an encrypted private key.
  SSL_CTX_set_default_passwd_cb(ctx.get(), [](char*, int, int, void*) { return 0; });
  if (SSL_CTX_set_min_proto_version(ctx.get(), TLS1_2_VERSION) != 1 ||
      SSL_CTX_use_certificate_chain_file(ctx.get(), cert_file.c_str()) != 1 ||
      SSL_CTX_use_PrivateKey_file(ctx.get(), key_file.c_str(), SSL_FILETYPE_PEM) != 1 ||
      SSL_CTX_check_private_key(ctx.get()) != 1) return {};
  SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
  X509_STORE* store = SSL_CTX_get_cert_store(ctx.get());
  if (X509_STORE_set_flags(store, X509_V_FLAG_PARTIAL_CHAIN) != 1) return {};
  for (const auto& [_, device] : snapshot)
    if (X509_STORE_add_cert(store, device->cert.get()) != 1) return {};
  std::unique_ptr<SSL, decltype(&SSL_free)> ssl(SSL_new(ctx.get()), SSL_free);
  if (!ssl || SSL_set_fd(ssl.get(), fd) != 1 || SSL_accept(ssl.get()) != 1 ||
      SSL_get_verify_result(ssl.get()) != X509_V_OK) return {};
  Cert peer(SSL_get1_peer_certificate(ssl.get()), X509_free);
  Fingerprint fp{};
  if (!peer || !current(peer.get()) || !fingerprint(peer.get(), fp)) return {};
  for (const auto& [name, device] : snapshot) {
    if (device->fingerprint != fp) continue;
    std::lock_guard lock(state_->mutex);
    auto it = state_->devices.find(name);
    if (it == state_->devices.end() || it->second != device) return {};
    auto impl = std::make_unique<Connection::Impl>();
    impl->state = state_; impl->identity = device; impl->device = name; impl->ssl = ssl.release();
    return std::unique_ptr<Connection>(new Connection(std::move(impl)));
  }
  return {};
}
Authority::Connection::Connection(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Authority::Connection::~Connection() = default;
const std::string& Authority::Connection::device() const { return impl_->device; }
ssl_st* Authority::Connection::ssl() const { return impl_->ssl; }
bool Authority::Connection::allowed(const Board& board, Action action) const {
  if (!valid_board(board) || !current(impl_->identity->cert.get())) return false;
  std::lock_guard lock(impl_->state->mutex);
  auto it = impl_->state->devices.find(impl_->device);
  if (it == impl_->state->devices.end() || it->second != impl_->identity) return false;
  auto grant = it->second->grants.find({board.session, board.canvas});
  if (grant == it->second->grants.end()) return false;
  switch (action) {
    case Action::Register: return true;
    case Action::Read: return grant->second.read;
    case Action::Write: return grant->second.write;
  }
  return false;
}
} // namespace axiom::mcp::trust
