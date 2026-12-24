#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include "AxiomDemoLiveChannelState.h"
#include "AxiomDemoLiveCallbackFence.h"
#include "AxiomDemoLiveIdentity.h"
#include "AxiomDemoLoopback.h"

namespace AxiomDemoLive {
inline std::string randomId() {
  unsigned char data[16]{};
  if (BCryptGenRandom(nullptr,data,sizeof(data),BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw std::runtime_error("random");
  constexpr char digits[] = "0123456789abcdef";std::string value;value.reserve(32);
  for (const auto byte : data) {value.push_back(digits[byte >> 4]);value.push_back(digits[byte & 15]);}
  return value;
}

inline bool matchesLoopbackProof(HINTERNET request, const std::string& token, const std::string& nonce) {
  wchar_t proof[65]{};
  DWORD size = sizeof(proof);
  if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, L"X-Axiom-RNW-Proof", proof, &size, WINHTTP_NO_HEADER_INDEX) ||
      std::wstring_view(proof).size() != 64) return false;
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) return false;
  auto message = "axiom-rnw-live/1:" + nonce;
  std::array<unsigned char, 32> digest{};
  const NTSTATUS hashed = BCryptHash(algorithm, reinterpret_cast<PUCHAR>(const_cast<char*>(token.data())), static_cast<ULONG>(token.size()),
    reinterpret_cast<PUCHAR>(message.data()), static_cast<ULONG>(message.size()), digest.data(), static_cast<ULONG>(digest.size()));
  BCryptCloseAlgorithmProvider(algorithm, 0);
  if (hashed < 0) return false;
  constexpr wchar_t hex[] = L"0123456789abcdef";
  unsigned mismatch = 0;
  for (size_t i = 0; i < digest.size(); ++i) {
    mismatch |= static_cast<unsigned>(proof[i * 2] ^ hex[digest[i] >> 4]);
    mismatch |= static_cast<unsigned>(proof[i * 2 + 1] ^ hex[digest[i] & 15]);
  }
  return mismatch == 0;
}

struct LiveSession;
// WinHTTP owns each context until HANDLE_CLOSING, including cancellation.
struct CallbackContext {std::shared_ptr<LiveSession> session;bool websocket;};
struct Completion {DWORD status{};DWORD bytes{};WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};};

struct LiveSession : std::enable_shared_from_this<LiveSession> {
  LiveSession(std::string value,std::string clientValue,std::string serverValue,unsigned short portValue)
      : token(std::move(value)),client(std::move(clientValue)),server(std::move(serverValue)),port(portValue),epoch(*state.begin()) {}
  LiveSession(std::string value, const LoopbackConfig& config)
      : token(std::move(value)),localCredential(config.credential),port(config.port),epoch(*state.begin()) {}
  const std::string token,client,server;
  const std::string localCredential;
  const unsigned short port;
  ChannelState state;
  CallbackFence callbacks;
  const uint64_t epoch;
  std::atomic<bool> stopping{false},reading{false};
  std::mutex mutex;
  std::condition_variable changed;
  std::deque<Completion> completions;
  std::array<char,65536> input{};
  std::string assembled, outgoing;
  DWORD ignoredBytes{};
  WINHTTP_WEB_SOCKET_BUFFER_TYPE ignoredType{};
  bool ready=false,requestStarted=false,sendPending=false,sendCompleted=false;
  std::atomic<bool> finished{false};

  void stop() noexcept {
    try {std::lock_guard<std::mutex> lock(mutex);stopping=true;state.stop();}
    catch (...) {stopping=true;state.stop();}
    changed.notify_all();
  }
  void post(Completion value) noexcept {
    try {
      {std::lock_guard<std::mutex> lock(mutex);
       if (stopping) return;
       if (completions.size() >= 128) {stopping=true;state.stop();}
       else completions.push_back(value);}
      changed.notify_all();
    } catch (...) {stop();}
  }
  static void CALLBACK callback(HINTERNET, DWORD_PTR context, DWORD status, void* info, DWORD length) noexcept {
    auto* owner = reinterpret_cast<CallbackContext*>(context);
    if (!owner) return;
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
      const auto session=owner->session;delete owner;session->callbacks.release();return;
    }
    if (status != WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE && status != WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE &&
        status != WINHTTP_CALLBACK_STATUS_READ_COMPLETE && status != WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE &&
        status != WINHTTP_CALLBACK_STATUS_REQUEST_ERROR && status != WINHTTP_CALLBACK_STATUS_SECURE_FAILURE) return;
    if ((owner->websocket && (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE || status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE)) ||
        (!owner->websocket && (status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE || status == WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE))) {
      owner->session->stop();return;
    }
    Completion result{};result.status=status;
    if (status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE || status == WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE) {
      if (!info || length < sizeof(WINHTTP_WEB_SOCKET_STATUS)) {owner->session->stop();return;}
      const auto* detail=static_cast<WINHTTP_WEB_SOCKET_STATUS*>(info);
      result.bytes=detail->dwBytesTransferred;result.type=detail->eBufferType;
    }
    owner->session->post(result);
  }
  bool waitFor(DWORD expected) {
    std::unique_lock<std::mutex> lock(mutex);
    if (!changed.wait_for(lock,std::chrono::seconds(10),[&]{return stopping || !completions.empty();}) || stopping) return false;
    const auto item=completions.front();completions.pop_front();return item.status == expected;
  }
  bool startReceive(HINTERNET socket) noexcept {
    return WinHttpWebSocketReceive(socket,input.data(),static_cast<DWORD>(input.size()),&ignoredBytes,&ignoredType) == NO_ERROR;
  }
  CallbackContext* attach(HINTERNET request) {
    auto context=std::make_unique<CallbackContext>(CallbackContext{shared_from_this(),false});
    callbacks.add();
    DWORD_PTR value=reinterpret_cast<DWORD_PTR>(context.get());
    if (!WinHttpSetOption(request,WINHTTP_OPTION_CONTEXT_VALUE,&value,sizeof(value))) {callbacks.release();return nullptr;}
    return context.release();
  }
  void run() noexcept {
    HINTERNET session=nullptr,connection=nullptr,request=nullptr,socket=nullptr;
    PCCERT_CONTEXT clientCert=nullptr,serverCert=nullptr;
    try {
      const bool local = !localCredential.empty();
      if (!port || stopping) throw std::runtime_error("argument");
      if (!local) {
        if (!validFingerprint(client) || !validFingerprint(server)) throw std::runtime_error("argument");
        clientCert=acquireNonExportableClientCertificate(client);if (!clientCert) throw std::runtime_error("certificate");
      }
      session=WinHttpOpen(L"Axiom Demo Live",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,local ? WINHTTP_FLAG_ASYNC : WINHTTP_FLAG_SECURE_DEFAULTS);
      if (!session || !WinHttpSetTimeouts(session,5000,5000,5000,5000)) throw std::runtime_error("session");
      if (WinHttpSetStatusCallback(session,callback,WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
          WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SECURE_FAILURE,0) == WINHTTP_INVALID_STATUS_CALLBACK)
        throw std::runtime_error("callback");
      connection=WinHttpConnect(session,L"127.0.0.1",port,0);if (!connection) throw std::runtime_error("connection");
      request=WinHttpOpenRequest(connection,L"GET",local ? L"/" : L"/axiom",nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,local ? 0 : WINHTTP_FLAG_SECURE);if (!request) throw std::runtime_error("request");
      auto* requestContext=attach(request);if (!requestContext) throw std::runtime_error("request context");
      DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
      if (!WinHttpSetOption(request,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects)) ||
          !WinHttpSetOption(request,WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)) throw std::runtime_error("option");
      std::wstring headers;
      std::string nonce;
      if (local) {
        DWORD features = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof(features))) throw std::runtime_error("option");
        nonce = randomId();
        headers = L"Origin: http://axiom-rnw.invalid\r\nX-Axiom-RNW-Nonce: " + std::wstring(nonce.begin(), nonce.end()) + L"\r\n";
      } else if (!WinHttpSetOption(request,WINHTTP_OPTION_CLIENT_CERT_CONTEXT,const_cast<PCERT_CONTEXT>(clientCert),sizeof(CERT_CONTEXT))) {
        throw std::runtime_error("certificate");
      }
      if (stopping || !WinHttpSendRequest(request,local ? headers.c_str() : WINHTTP_NO_ADDITIONAL_HEADERS,
          static_cast<DWORD>(headers.size()),WINHTTP_NO_REQUEST_DATA,0,0,
          reinterpret_cast<DWORD_PTR>(requestContext))) throw std::runtime_error("send request");
      {std::lock_guard<std::mutex> lock(mutex);requestStarted=true;}changed.notify_all();
      if (!waitFor(WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE) ||
          !WinHttpReceiveResponse(request,nullptr) || !waitFor(WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE)) throw std::runtime_error("handshake");
      DWORD status=0,size=sizeof(status);
      if (!WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,
          &status,&size,WINHTTP_NO_HEADER_INDEX) || status != 101) throw std::runtime_error("status");
      if (local) {
        if (!matchesLoopbackProof(request, localCredential, nonce)) throw std::runtime_error("peer");
      } else {
        size=sizeof(serverCert);
        if (!WinHttpQueryOption(request,WINHTTP_OPTION_SERVER_CERT_CONTEXT,&serverCert,&size) ||
            !certificateMatches(serverCert,server)) throw std::runtime_error("peer");
      }
      auto socketContext=std::make_unique<CallbackContext>(CallbackContext{shared_from_this(),true});
      callbacks.add();
      socket=WinHttpWebSocketCompleteUpgrade(request,reinterpret_cast<DWORD_PTR>(socketContext.get()));
      if (!socket) {callbacks.release();throw std::runtime_error("upgrade");}
      socketContext.release();
      if (stopping || !state.connected(epoch) || !startReceive(socket)) throw std::runtime_error("receive");
      {std::lock_guard<std::mutex> lock(mutex);ready=true;}changed.notify_all();
      while (!stopping) {
        Completion event{};bool send=false;
        {std::unique_lock<std::mutex> lock(mutex);
         changed.wait(lock,[&]{return stopping || !completions.empty() || (!outgoing.empty() && !sendPending);});
         if (stopping) break;
         if (!completions.empty()) {event=completions.front();completions.pop_front();}
         else {sendPending=true;send=true;}}
        if (send) {
          if (WinHttpWebSocketSend(socket,WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                outgoing.data(),static_cast<DWORD>(outgoing.size())) != NO_ERROR) break;
        } else if (event.status == WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE) {
          {std::lock_guard<std::mutex> lock(mutex);
           if (!sendPending || event.bytes != outgoing.size() ||
               event.type != WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || !state.endSend(epoch)) break;
           outgoing.clear();sendPending=false;sendCompleted=true;}
          changed.notify_all();
        } else if (event.status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) {
          if (event.bytes > input.size() || (event.type != WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE &&
              event.type != WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) || event.bytes > ChannelState::maxMessage - assembled.size()) break;
          assembled.append(input.data(),event.bytes);
          if (event.type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
            if (!assembled.empty() && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,assembled.data(),
                  static_cast<int>(assembled.size()),nullptr,0) == 0) break;
            {std::lock_guard<std::mutex> lock(mutex);
             if (state.receive(epoch,std::move(assembled)) != ChannelState::Receive::accepted) break;assembled.clear();}
            changed.notify_all();
          }
          if (!startReceive(socket)) break;
        } else {break;}
      }
    } catch (...) {}
    stop();
    // No WinHTTP call is in progress on this worker when handles are closed.
    // Pending callbacks retain this object until each HANDLE_CLOSING callback.
    if (socket) WinHttpCloseHandle(socket);
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    if (serverCert) CertFreeCertificateContext(serverCert);
    if (clientCert) CertFreeCertificateContext(clientCert);
    state.closed(epoch);
    {std::lock_guard<std::mutex> lock(mutex);finished=true;}changed.notify_all();
  }
};
}
