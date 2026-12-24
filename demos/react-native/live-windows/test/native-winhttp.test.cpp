#include "../../hosts/windows/AxiomDemoLiveWinHttp.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

// With no arguments this tests fail-closed setup and never opens a socket.
// Optional integration uses already-provisioned certificates and a loopback
// fixture; it never installs trust or changes system proxy configuration.
int main(int argc,char** argv) {
  const bool integration=argc==5;
  if (argc!=1 && !integration) return 2;
  const std::string mode=integration?argv[1]:"--expect-fail";
  if (mode!="--expect-fail" && mode!="--expect-open" && mode!="--echo" && mode!="--disconnect" && mode!="--cancel") return 2;
  const std::string client=integration?argv[2]:"invalid",server=integration?argv[3]:"invalid";
  const long parsed=integration?std::strtol(argv[4],nullptr,10):1;
  if (parsed<1 || parsed>65535) return 2;
  auto session=std::make_shared<AxiomDemoLive::LiveSession>("test",client,server,static_cast<unsigned short>(parsed));
  std::thread worker([session]{session->run();});
  if (mode=="--cancel") {
    bool pending=false;
    {std::unique_lock<std::mutex> lock(session->mutex);
     if (session->changed.wait_for(lock,std::chrono::seconds(10),[&]{return session->requestStarted||session->finished.load();}))
       pending=session->requestStarted && !session->finished.load();}
    session->stop();worker.join();
    return pending && session->callbacks.wait(std::chrono::seconds(10)) ? 0 : 1;
  }
  bool ready=false;
  {std::unique_lock<std::mutex> lock(session->mutex);
   if (!session->changed.wait_for(lock,std::chrono::seconds(20),[&]{return session->ready||session->finished.load();})) {
     lock.unlock();session->stop();worker.join();return 3;
   }
   ready=session->ready;}
  bool passed=(mode=="--expect-fail")?!ready:ready;
  if (ready && mode=="--disconnect") {
    std::unique_lock<std::mutex> lock(session->mutex);
    passed=session->changed.wait_for(lock,std::chrono::seconds(15),[&]{return session->finished.load();});
  }
  if (ready && mode=="--echo") {
    const std::string payload="axiom-loopback-probe";
    if (!session->state.beginSend(session->epoch,payload.size())) passed=false;
    else {
      std::unique_lock<std::mutex> lock(session->mutex);session->sendCompleted=false;session->outgoing=payload;session->changed.notify_all();
      if (!session->changed.wait_for(lock,std::chrono::seconds(10),[&]{return session->sendCompleted||session->stopping.load();}) || !session->sendCompleted) passed=false;
      std::string received;
      while (passed && received.empty() && !session->stopping) {
        if (auto message=session->state.next(session->epoch)) received=*message;
        else if (session->changed.wait_for(lock,std::chrono::seconds(10))==std::cv_status::timeout) passed=false;
      }
      if (received!=payload) passed=false;
    }
  }
  session->stop();worker.join();
  if (!session->callbacks.wait(std::chrono::seconds(10))) passed=false;
  if (!passed) {std::cerr << "WinHTTP isolated check failed\n";return 1;}
  return 0;
}
