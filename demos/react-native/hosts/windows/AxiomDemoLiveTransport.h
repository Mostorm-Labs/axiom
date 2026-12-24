#pragma once
#include <NativeModules.h>
#include <winrt/base.h>
#include "AxiomDemoLiveWinHttp.h"

REACT_MODULE(AxiomDemoLiveTransport)
struct AxiomDemoLiveTransport {
  using Session=AxiomDemoLive::LiveSession;
  using Promise=winrt::Microsoft::ReactNative::ReactPromise<std::string>;
  std::mutex mutex;std::shared_ptr<Session> current;
  ~AxiomDemoLiveTransport() {if (current) current->stop();}
  std::shared_ptr<Session> lookup(const std::string& token) {
    std::lock_guard<std::mutex> lock(mutex);return current && current->token == token ? current : nullptr;
  }
  REACT_METHOD(newId)
  void newId(Promise promise) noexcept {try {promise.Resolve(AxiomDemoLive::randomId());} catch (...) {promise.Reject("LIVE_RANDOM_UNAVAILABLE");}}
  // Windows compilation and callback-lifetime verification are still required.
  REACT_METHOD(capabilities)
  void capabilities(Promise promise) noexcept {promise.Resolve(R"({"verifiedTls":true,"protectedPrivateKey":true,"loopbackOnly":false})");}
  REACT_CONSTANT(localPort)
  double localPort = AxiomDemoLive::loopbackConfig() ? AxiomDemoLive::loopbackConfig()->port : 0;
  REACT_METHOD(readLocalCredential)
  void readLocalCredential(Promise promise) noexcept {
    const auto& config = AxiomDemoLive::loopbackConfig();
    if (config) promise.Resolve(config->credential);
    else promise.Reject("LIVE_CONFIG_INVALID");
  }
  static winrt::fire_and_forget waitOpen(std::shared_ptr<Session> session, Promise promise) {
    try {co_await winrt::resume_background();bool connected=false;
      {std::unique_lock<std::mutex> lock(session->mutex);
       session->changed.wait(lock,[&]{return session->ready || session->finished;});
       connected=session->ready && !session->stopping;}
      if (!connected) throw std::runtime_error("closed");promise.Resolve(session->token);
    } catch (...) {session->stop();promise.Reject("LIVE_CONNECT_FAILED");}
  }
  void launch(const std::shared_ptr<Session>& value, Promise promise) {
    {std::lock_guard<std::mutex> lock(mutex);if (current && !current->finished) throw std::runtime_error("busy");current=value;}
    std::thread worker;
    try {worker=std::thread([value]{value->run();});worker.detach();}
    catch (...) {value->stop();if (worker.joinable()) worker.join();
      else {value->finished=true;value->changed.notify_all();}throw;}
    waitOpen(value,promise);
  }
  static bool validToken(const std::string& token) {
    return token.size() == 32 && token.find_first_not_of("0123456789abcdef") == std::string::npos;
  }
  REACT_METHOD(open)
  void open(std::string token,std::string client,std::string server,double port,Promise promise) noexcept {
    try {
      if (!validToken(token) || !std::isfinite(port) || port<1 || port>65535 || std::floor(port)!=port) throw std::runtime_error("argument");
      launch(std::make_shared<Session>(std::move(token),std::move(client),std::move(server),static_cast<unsigned short>(port)), promise);
    } catch (...) {promise.Reject("LIVE_CONNECT_FAILED");}
  }
  REACT_METHOD(openLocal)
  void openLocal(std::string token, Promise promise) noexcept {
    try {
      const auto& config = AxiomDemoLive::loopbackConfig();
      if (!config || !validToken(token)) throw std::runtime_error("argument");
      launch(std::make_shared<Session>(std::move(token), *config), promise);
    } catch (...) {promise.Reject("LIVE_CONNECT_FAILED");}
  }
  static winrt::fire_and_forget waitMessage(std::shared_ptr<Session> session,Promise promise) {
    try {co_await winrt::resume_background();if (session->reading.exchange(true)) throw std::runtime_error("busy");
      std::string result;{std::unique_lock<std::mutex> lock(session->mutex);for (;;) {
        if (auto message=session->state.next(session->epoch)) {result="m"+*message;break;}
        if (session->stopping) {result="c";break;}
        if (session->changed.wait_for(lock,std::chrono::seconds(30)) == std::cv_status::timeout) {result="i";break;}
      }}session->reading=false;promise.Resolve(result);
    } catch (...) {session->reading=false;session->stop();promise.Reject("LIVE_RECEIVE_FAILED");}
  }
  REACT_METHOD(receive)
  void receive(std::string token,Promise promise) noexcept {const auto value=lookup(token);if (!value) {promise.Reject("LIVE_UNAVAILABLE");return;}waitMessage(value,promise);}
  static winrt::fire_and_forget waitSend(std::shared_ptr<Session> session,std::string message,
      winrt::Microsoft::ReactNative::ReactPromise<void> promise) {
    try {co_await winrt::resume_background();if (!session->state.beginSend(session->epoch,message.size()) || message.empty()) throw std::runtime_error("send");
      {std::unique_lock<std::mutex> lock(session->mutex);session->sendCompleted=false;session->outgoing=std::move(message);session->changed.notify_all();
       session->changed.wait(lock,[&]{return session->sendCompleted || session->stopping;});
       if (!session->sendCompleted || session->stopping) throw std::runtime_error("closed");}promise.Resolve();
    } catch (...) {session->stop();promise.Reject("LIVE_SEND_FAILED");}
  }
  REACT_METHOD(send)
  void send(std::string token,std::string message,winrt::Microsoft::ReactNative::ReactPromise<void> promise) noexcept {
    const auto value=lookup(token);if (!value) {promise.Reject("LIVE_UNAVAILABLE");return;}waitSend(value,std::move(message),promise);
  }
  static winrt::fire_and_forget waitClose(std::shared_ptr<Session> session,winrt::Microsoft::ReactNative::ReactPromise<void> promise) {
    try {co_await winrt::resume_background();session->stop();
      {std::unique_lock<std::mutex> lock(session->mutex);
       if (!session->changed.wait_for(lock,std::chrono::seconds(10),[&]{return session->finished.load();})) throw std::runtime_error("close timeout");}
      if (!session->callbacks.wait(std::chrono::seconds(10))) throw std::runtime_error("callback timeout");
      promise.Resolve();
    } catch (...) {promise.Reject("LIVE_CLOSE_FAILED");}
  }
  REACT_METHOD(close)
  void close(std::string token,winrt::Microsoft::ReactNative::ReactPromise<void> promise) noexcept {
    const auto value=lookup(token);if (!value) {promise.Resolve();return;}value->stop();waitClose(value,promise);
  }
};
