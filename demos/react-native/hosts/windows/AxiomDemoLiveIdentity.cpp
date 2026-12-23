#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <ncrypt.h>
#include <winhttp.h>
#endif
#include "AxiomDemoLiveIdentity.h"
#include <array>
#include <cstring>
#include <vector>

namespace AxiomDemoLive {
bool validFingerprint(const std::string& value) noexcept {
  if (value.size() != 64) return false;
  for (const auto c : value) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

#ifdef _WIN32
namespace {
struct Store {
  HCERTSTORE handle{};
  ~Store() { if (handle) CertCloseStore(handle, 0); }
};
struct Certificate {
  PCCERT_CONTEXT handle{};
  ~Certificate() { if (handle) CertFreeCertificateContext(handle); }
};
struct Key {
  NCRYPT_KEY_HANDLE handle{};
  bool owned{};
  ~Key() { if (handle && owned) NCryptFreeObject(handle); }
};
struct Internet {
  HINTERNET handle{};
  ~Internet() { if (handle) WinHttpCloseHandle(handle); }
};

bool clientUsage(PCCERT_CONTEXT cert) {
  DWORD length = 0;
  if (!CertGetEnhancedKeyUsage(cert, 0, nullptr, &length) || length < sizeof(CERT_ENHKEY_USAGE)) return false;
  std::vector<BYTE> buffer(length);
  auto* usage = reinterpret_cast<PCERT_ENHKEY_USAGE>(buffer.data());
  if (!CertGetEnhancedKeyUsage(cert, 0, usage, &length)) return false;
  for (DWORD i = 0; i < usage->cUsageIdentifier; ++i)
    if (usage->rgpszUsageIdentifier[i] && std::strcmp(usage->rgpszUsageIdentifier[i], szOID_PKIX_KP_CLIENT_AUTH) == 0) return true;
  return false;
}

bool matches(PCCERT_CONTEXT cert, const std::string& expected) noexcept {
  std::array<BYTE, 32> digest{};
  DWORD length = static_cast<DWORD>(digest.size());
  if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr, cert->pbCertEncoded,
                             cert->cbCertEncoded, digest.data(), &length) || length != digest.size()) return false;
  constexpr char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < digest.size(); ++i)
    if (expected[2*i] != hex[digest[i] >> 4] || expected[2*i+1] != hex[digest[i] & 15]) return false;
  return true;
}
}

bool selectIdentity(const std::string& fingerprint, Store& store, Certificate& cert, Key& key) {
    store.handle = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
      CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG | CERT_STORE_READONLY_FLAG, L"MY");
    if (!store.handle) return false;
    PCCERT_CONTEXT cursor = nullptr;
    while ((cursor = CertEnumCertificatesInStore(store.handle, cursor)) != nullptr) {
      if (!matches(cursor, fingerprint)) continue;
      if (cert.handle) {CertFreeCertificateContext(cursor);return false;}
      cert.handle = CertDuplicateCertificateContext(cursor);
      if (!cert.handle) {CertFreeCertificateContext(cursor);return false;}
    }
    if (!cert.handle || CertVerifyTimeValidity(nullptr, cert.handle->pCertInfo) != 0 || !clientUsage(cert.handle)) return false;
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE acquired = 0;
    DWORD kind = 0; BOOL release = FALSE;
    if (!CryptAcquireCertificatePrivateKey(cert.handle,
          CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_COMPARE_KEY_FLAG | CRYPT_ACQUIRE_SILENT_FLAG,
          nullptr, &acquired, &kind, &release)) return false;
    if (kind != CERT_NCRYPT_KEY_SPEC) {
      if (release) CryptReleaseContext(static_cast<HCRYPTPROV>(acquired), 0);
      return false;
    }
    key.handle = static_cast<NCRYPT_KEY_HANDLE>(acquired); key.owned = release != FALSE;
    DWORD policy = 0, length = 0;
    return NCryptGetProperty(key.handle, NCRYPT_EXPORT_POLICY_PROPERTY, reinterpret_cast<PBYTE>(&policy),
      sizeof(policy), &length, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS && length == sizeof(policy) && policy == 0;
}

bool hasNonExportableClientCertificate(const std::string& fingerprint) noexcept {
  if (!validFingerprint(fingerprint)) return false;
  try { Store store; Certificate cert; Key key; return selectIdentity(fingerprint,store,cert,key); }
  catch (...) { return false; }
}

PCCERT_CONTEXT acquireNonExportableClientCertificate(const std::string& fingerprint) noexcept {
  if (!validFingerprint(fingerprint)) return nullptr;
  try {Store store; Certificate cert; Key key;
    if (!selectIdentity(fingerprint,store,cert,key)) return nullptr;
    return CertDuplicateCertificateContext(cert.handle);
  } catch (...) {return nullptr;}
}

bool certificateMatches(PCCERT_CONTEXT certificate, const std::string& fingerprint) noexcept {
  return certificate && validFingerprint(fingerprint) && matches(certificate,fingerprint);
}

bool probeLoopbackTls(const std::string& clientFingerprint, const std::string& serverFingerprint,
                      const std::wstring& host, unsigned short port) noexcept {
  if (!validFingerprint(clientFingerprint) || !validFingerprint(serverFingerprint) ||
      (host != L"localhost" && host != L"127.0.0.1") || port == 0) return false;
  try {
    Store store; Certificate client; Key key;
    if (!selectIdentity(clientFingerprint,store,client,key)) return false;
    Internet session{WinHttpOpen(L"Axiom Demo Live preflight", WINHTTP_ACCESS_TYPE_NO_PROXY,
      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.handle || !WinHttpSetTimeouts(session.handle,5000,5000,5000,5000)) return false;
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    if (!WinHttpSetOption(session.handle, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) return false;
    Internet connection{WinHttpConnect(session.handle,host.c_str(),port,0)};
    if (!connection.handle) return false;
    Internet request{WinHttpOpenRequest(connection.handle,L"GET",L"/axiom",nullptr,
      WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};
    if (!request.handle) return false;
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.handle,WINHTTP_OPTION_REDIRECT_POLICY,&redirect,sizeof(redirect)) ||
        !WinHttpSetOption(request.handle,WINHTTP_OPTION_CLIENT_CERT_CONTEXT,
          const_cast<PCERT_CONTEXT>(client.handle),sizeof(CERT_CONTEXT)) ||
        !WinHttpSetOption(request.handle,WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)) return false;
    if (!WinHttpSendRequest(request.handle,WINHTTP_NO_ADDITIONAL_HEADERS,0,
          WINHTTP_NO_REQUEST_DATA,0,0,0) || !WinHttpReceiveResponse(request.handle,nullptr)) return false;
    DWORD status = 0, statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle,WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
          WINHTTP_HEADER_NAME_BY_INDEX,&status,&statusSize,WINHTTP_NO_HEADER_INDEX) || status != 101) return false;
    Certificate server;
    DWORD size = sizeof(server.handle);
    if (!WinHttpQueryOption(request.handle,WINHTTP_OPTION_SERVER_CERT_CONTEXT,&server.handle,&size) ||
        !server.handle || !matches(server.handle,serverFingerprint)) return false;
    Internet socket{WinHttpWebSocketCompleteUpgrade(request.handle,0)};
    if (!socket.handle) return false;
    return WinHttpWebSocketClose(socket.handle,WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS,nullptr,0) == NO_ERROR;
  } catch (...) { return false; }
}
#else
bool hasNonExportableClientCertificate(const std::string&) noexcept { return false; }
bool probeLoopbackTls(const std::string&, const std::string&, const std::wstring&, unsigned short) noexcept { return false; }
#endif
}
