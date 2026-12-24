#pragma once
#include <NativeModules.h>
#include <winrt/base.h>
#include "AxiomDemoCodexProcess.h"
#include "AxiomDemoLiveWinHttp.h"

REACT_MODULE(AxiomDemoLiveTransport)
struct AxiomDemoLiveTransport {
  using Session=AxiomDemoLive::LiveSession;
  using Promise=winrt::Microsoft::ReactNative::ReactPromise<std::string>;
  using PromptRun=AxiomDemoCodex::Run;
  using PortPromise=winrt::Microsoft::ReactNative::ReactPromise<double>;
  std::mutex mutex;std::shared_ptr<Session> current;
  std::shared_ptr<PromptRun> promptRun;
  ~AxiomDemoLiveTransport() {
    if (promptRun) promptRun->stop();
    if (current) current->stop();
  }
  std::shared_ptr<Session> lookup(const std::string& token) {
    std::lock_guard<std::mutex> lock(mutex);return current && current->token == token ? current : nullptr;
  }
  REACT_METHOD(newId)
  void newId(Promise promise) noexcept {try {promise.Resolve(AxiomDemoLive::randomId());} catch (...) {promise.Reject("LIVE_RANDOM_UNAVAILABLE");}}
  // Windows compilation and callback-lifetime verification are still required.
  REACT_METHOD(capabilities)
  void capabilities(Promise promise) noexcept {promise.Resolve(R"({"verifiedTls":true,"protectedPrivateKey":true,"loopbackOnly":false})");}
  REACT_CONSTANT(localPort)
  int localPort = AxiomDemoLive::loopbackConfig() ? AxiomDemoLive::loopbackConfig()->port : 0;
  REACT_CONSTANT(drawProgress)
  bool drawProgress = AxiomDemoLive::loopbackConfig() && !AxiomDemoCodex::environment(L"AXIOM_RNW_DRAW_PROGRESS").empty();
  REACT_METHOD(readDrawProgress)
  void readDrawProgress(Promise promise) noexcept {
    try {
      if (!drawProgress) {promise.Resolve(""); return;}
      const auto path = AxiomDemoCodex::environment(L"AXIOM_RNW_DRAW_PROGRESS");
      const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (handle == INVALID_HANDLE_VALUE) {promise.Resolve(""); return;}
      winrt::handle file{handle};
      std::array<char, 4096> bytes{};
      DWORD read = 0;
      if (!ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read == bytes.size()) {
        promise.Resolve("");
        return;
      }
      promise.Resolve(std::string(bytes.data(), read));
    } catch (...) {promise.Resolve("");}
  }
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
  void launch(const std::shared_ptr<Session>& value, Promise promise, const std::shared_ptr<PromptRun>& prompt = {}) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if ((current && !current->finished) || (prompt && prompt != promptRun) ||
          (!prompt && promptRun && !promptRun->finished())) throw std::runtime_error("busy");
      current=value;
    }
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
  std::shared_ptr<PromptRun> findPrompt(const std::string& id) {
    std::lock_guard lock(mutex);
    return promptRun && promptRun->id == id ? promptRun : nullptr;
  }
  static winrt::fire_and_forget runPrompt(std::shared_ptr<PromptRun> run, std::string prompt, std::string liveToken) {
    co_await winrt::resume_background();
    run->execute(prompt, liveToken);
  }
  static winrt::fire_and_forget waitPromptReady(std::shared_ptr<PromptRun> run, PortPromise promise) {
    try {
      co_await winrt::resume_background();
      promise.Resolve(run->waitReady());
    } catch (const std::exception& error) { promise.Reject(error.what()); }
  }
  REACT_METHOD(startPrompt)
  void startPrompt(std::string id, std::string prompt, PortPromise promise) noexcept {
    try {
      if (!validToken(id) || prompt.empty() || prompt.size() > 8192) {
        promise.Reject("CODEX_REQUEST_FAILED");
        return;
      }
      auto run = std::make_shared<PromptRun>(std::move(id));
      auto liveToken = AxiomDemoLive::randomId() + AxiomDemoLive::randomId();
      {
        std::lock_guard lock(mutex);
        if ((promptRun && !promptRun->finished()) || (current && !current->finished)) {
          promise.Reject("CODEX_BUSY");
          return;
        }
        promptRun = run;
      }
      runPrompt(run, std::move(prompt), std::move(liveToken));
      waitPromptReady(run, promise);
    } catch (...) { promise.Reject("CODEX_START_FAILED"); }
  }
  REACT_METHOD(readPromptCredential)
  void readPromptCredential(std::string id, Promise promise) noexcept {
    const auto run = findPrompt(id);
    const auto config = run ? run->live() : std::nullopt;
    if (config) promise.Resolve(config->credential);
    else promise.Reject("LIVE_CONFIG_INVALID");
  }
  REACT_METHOD(openPrompt)
  void openPrompt(std::string token, std::string id, Promise promise) noexcept {
    try {
      const auto run = findPrompt(id);
      const auto config = run ? run->live() : std::nullopt;
      if (!config || !validToken(token)) throw std::runtime_error("argument");
      launch(std::make_shared<Session>(std::move(token), *config), promise, run);
    } catch (...) { promise.Reject("LIVE_CONNECT_FAILED"); }
  }
  static winrt::fire_and_forget waitPromptResult(std::shared_ptr<PromptRun> run, Promise promise) {
    co_await winrt::resume_background();
    promise.Resolve(run->waitResult());
  }
  REACT_METHOD(waitPrompt)
  void waitPrompt(std::string id, Promise promise) noexcept {
    if (const auto run = findPrompt(id)) waitPromptResult(run, promise);
    else promise.Reject("CODEX_STOPPED");
  }
  REACT_METHOD(stopPrompt)
  void stopPrompt(std::string id) noexcept {
    if (const auto run = findPrompt(id)) run->stop();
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
