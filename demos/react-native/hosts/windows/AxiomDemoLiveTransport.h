#pragma once
#include <NativeModules.h>
#include <windows.h>
#include <bcrypt.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Networking.Sockets.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Security.Cryptography.Core.h>
#include <winrt/Windows.Security.Cryptography.Certificates.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <stdexcept>
#include <utility>
#include "AxiomDemoLiveChannelState.h"
#include "AxiomDemoLiveIdentity.h"

namespace AxiomDemoLive {
using winrt::Windows::Networking::Sockets::MessageWebSocket;
using winrt::Windows::Networking::Sockets::SocketMessageType;
using winrt::Windows::Security::Cryptography::Certificates::Certificate;
using winrt::Microsoft::ReactNative::ReactPromise;

inline std::string randomId() {
  unsigned char data[16]{};
  if (BCryptGenRandom(nullptr,data,sizeof(data),BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw std::runtime_error("random");
  constexpr char digits[] = "0123456789abcdef"; std::string result; result.reserve(32);
  for (const auto byte : data) {result.push_back(digits[byte >> 4]);result.push_back(digits[byte & 15]);}
  return result;
}
inline std::string certificateHash(const Certificate& certificate) {
  using winrt::Windows::Security::Cryptography::CryptographicBuffer;
  using winrt::Windows::Security::Cryptography::Core::HashAlgorithmNames;
  using winrt::Windows::Security::Cryptography::Core::HashAlgorithmProvider;
  auto hash = HashAlgorithmProvider::OpenAlgorithm(HashAlgorithmNames::Sha256()).HashData(certificate.GetCertificateBlob());
  auto value = winrt::to_string(CryptographicBuffer::EncodeToHexString(hash));
  std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c) {return static_cast<char>(std::tolower(c));});
  return value;
}

struct LiveSession : std::enable_shared_from_this<LiveSession> {
  explicit LiveSession(std::string value) : token(std::move(value)), epoch(*state.begin()) {}
  const std::string token;
  ChannelState state;
  const uint64_t epoch;
  std::atomic<bool> stopped{false}, reading{false};
  std::mutex mutex;
  std::condition_variable changed;
  MessageWebSocket socket{nullptr};
  winrt::Windows::Foundation::IAsyncAction connecting{nullptr};

  void stop() noexcept {
    if (stopped.exchange(true)) return;
    state.stop();
    MessageWebSocket old{nullptr}; winrt::Windows::Foundation::IAsyncAction action{nullptr};
    {std::lock_guard<std::mutex> lock(mutex); old=socket; action=connecting;}
    try {if (action) action.Cancel();} catch (...) {}
    try {if (old) old.Close();} catch (...) {}
    state.closed(epoch); changed.notify_all();
  }
  void install(const MessageWebSocket& value) {
    const auto weak = weak_from_this();
    value.MessageReceived([weak](auto const&, auto const& args) {
      const auto self = weak.lock(); if (!self || self->stopped) return;
      try {
        if (args.MessageType() != SocketMessageType::Utf8 || !args.IsMessageComplete()) {self->stop();return;}
        auto reader = args.GetDataReader(); reader.UnicodeEncoding(winrt::Windows::Storage::Streams::UnicodeEncoding::Utf8);
        const auto length = reader.UnconsumedBufferLength();
        if (length > ChannelState::maxMessage) {self->stop();return;}
        auto message = winrt::to_string(reader.ReadString(length));
        ChannelState::Receive accepted;
        {std::lock_guard<std::mutex> lock(self->mutex); accepted=self->state.receive(self->epoch,std::move(message));}
        if (accepted != ChannelState::Receive::accepted) {self->stop();return;}
        self->changed.notify_one();
      } catch (...) {self->stop();}
    });
    value.Closed([weak](auto const&, auto const&) {if (const auto self=weak.lock()) self->stop();});
    std::lock_guard<std::mutex> lock(mutex);
    if (stopped) throw std::runtime_error("stopped");
    socket=value;
  }
};
}

// Private Demo module: connection IDs are opaque random strings, never pointers.
REACT_MODULE(AxiomDemoLiveTransport)
struct AxiomDemoLiveTransport {
  using Session = AxiomDemoLive::LiveSession;
  using Promise = winrt::Microsoft::ReactNative::ReactPromise<std::string>;
  std::mutex mutex;
  std::shared_ptr<Session> current;
  ~AxiomDemoLiveTransport() {if (current) current->stop();}

  std::shared_ptr<Session> lookup(const std::string& token) {
    std::lock_guard<std::mutex> lock(mutex);
    return current && current->token == token ? current : nullptr;
  }
  REACT_METHOD(newId)
  void newId(Promise promise) noexcept {
    try {promise.Resolve(AxiomDemoLive::randomId());} catch (...) {promise.Reject("LIVE_RANDOM_UNAVAILABLE");}
  }
  // Until proxy/redirect behavior is qualified on Windows, the Demo must not
  // claim that this transport is restricted to loopback.
  REACT_METHOD(capabilities)
  void capabilities(Promise promise) noexcept {
    promise.Resolve(R"({"verifiedTls":true,"protectedPrivateKey":true,"loopbackOnly":false})");
  }
  static winrt::fire_and_forget connect(std::shared_ptr<Session> session, std::string client,
      std::string server, unsigned short port, Promise promise) {
    try {
      co_await winrt::resume_background();
      if (!AxiomDemoLive::validFingerprint(client) || !AxiomDemoLive::validFingerprint(server) ||
          !AxiomDemoLive::hasNonExportableClientCertificate(client) || session->stopped) throw std::runtime_error("certificate");
      using namespace winrt::Windows::Security::Cryptography::Certificates;
      CertificateQuery query; query.StoreName(L"MY"); query.IncludeDuplicates(true);
      auto certificates = co_await CertificateStores::FindAllAsync(query);
      Certificate selected{nullptr};
      for (const auto& item : certificates) {
        if (AxiomDemoLive::certificateHash(item) != client) continue;
        if (selected || !item.IsPerUser() || !item.HasPrivateKey() || item.StoreName() != L"MY")
          throw std::runtime_error("ambiguous certificate");
        selected=item;
      }
      if (!selected || session->stopped || !AxiomDemoLive::hasNonExportableClientCertificate(client)) throw std::runtime_error("certificate");
      AxiomDemoLive::MessageWebSocket socket;
      socket.Control().MessageType(AxiomDemoLive::SocketMessageType::Utf8);
      socket.Control().MaxMessageSize(static_cast<uint32_t>(AxiomDemoLive::ChannelState::maxMessage));
      socket.Control().ClientCertificate(selected);
      session->install(socket);
      const auto uri = winrt::Windows::Foundation::Uri(L"wss://127.0.0.1:" + std::to_wstring(port) + L"/axiom");
      const auto action = socket.ConnectAsync(uri);
      {std::lock_guard<std::mutex> lock(session->mutex);session->connecting=action;if (session->stopped) action.Cancel();}
      co_await action;
      const auto peer = socket.Information().ServerCertificate();
      if (session->stopped || !peer || AxiomDemoLive::certificateHash(peer) != server ||
          !session->state.connected(session->epoch)) throw std::runtime_error("peer");
      promise.Resolve(session->token);
    } catch (...) {session->stop();promise.Reject("LIVE_CONNECT_FAILED");}
  }
  REACT_METHOD(open)
  void open(std::string token, std::string client, std::string server, double port, Promise promise) noexcept {
    try {
      if (token.size() != 32 || !std::all_of(token.begin(),token.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}) ||
          !std::isfinite(port) || port < 1 || port > 65535 || std::floor(port) != port) throw std::runtime_error("argument");
      std::shared_ptr<Session> session;
      {std::lock_guard<std::mutex> lock(mutex);
       if (current && !current->stopped) throw std::runtime_error("busy");
       session=std::make_shared<Session>(std::move(token));current=session;}
      connect(session,std::move(client),std::move(server),static_cast<unsigned short>(port),promise);
    } catch (...) {promise.Reject("LIVE_CONNECT_FAILED");}
  }
  static winrt::fire_and_forget waitMessage(std::shared_ptr<Session> session, Promise promise) {
    try {
      co_await winrt::resume_background();
      if (session->reading.exchange(true)) throw std::runtime_error("busy");
      std::string result;
      {std::unique_lock<std::mutex> lock(session->mutex);
       for (;;) {
         if (auto message=session->state.next(session->epoch)) {result="m"+*message;break;}
         if (session->stopped) {result="c";break;}
         if (session->changed.wait_for(lock,std::chrono::seconds(30)) == std::cv_status::timeout) {result="i";break;}
       }}
      session->reading=false;promise.Resolve(result);
    } catch (...) {session->reading=false;session->stop();promise.Reject("LIVE_RECEIVE_FAILED");}
  }
  REACT_METHOD(receive)
  void receive(std::string token, Promise promise) noexcept {
    const auto session=lookup(token);if (!session) {promise.Reject("LIVE_UNAVAILABLE");return;} waitMessage(session,promise);
  }
  static winrt::fire_and_forget writeMessage(std::shared_ptr<Session> session, std::string value,
      winrt::Microsoft::ReactNative::ReactPromise<void> promise) {
    try {
      co_await winrt::resume_background();
      if (!session->state.beginSend(session->epoch,value.size())) throw std::runtime_error("unavailable");
      AxiomDemoLive::MessageWebSocket socket{nullptr};{std::lock_guard<std::mutex> lock(session->mutex);socket=session->socket;}
      if (!socket || session->stopped) throw std::runtime_error("closed");
      winrt::Windows::Storage::Streams::DataWriter writer(socket.OutputStream());
      writer.UnicodeEncoding(winrt::Windows::Storage::Streams::UnicodeEncoding::Utf8);
      writer.WriteString(winrt::to_hstring(value));co_await writer.StoreAsync();writer.DetachStream();
      if (!session->state.endSend(session->epoch)) throw std::runtime_error("stopped");
      promise.Resolve();
    } catch (...) {session->stop();promise.Reject("LIVE_SEND_FAILED");}
  }
  REACT_METHOD(send)
  void send(std::string token, std::string value, winrt::Microsoft::ReactNative::ReactPromise<void> promise) noexcept {
    const auto session=lookup(token);if (!session) {promise.Reject("LIVE_UNAVAILABLE");return;}
    writeMessage(session,std::move(value),promise);
  }
  REACT_METHOD(close)
  void close(std::string token, winrt::Microsoft::ReactNative::ReactPromise<void> promise) noexcept {
    const auto session=lookup(token);if (session) session->stop();promise.Resolve();
  }
};
