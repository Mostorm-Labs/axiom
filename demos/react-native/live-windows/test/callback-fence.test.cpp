#include "../../hosts/windows/AxiomDemoLiveCallbackFence.h"
#include <cassert>
#include <chrono>
#include <thread>

int main() {
  using namespace std::chrono_literals;
  AxiomDemoLive::CallbackFence fence;
  assert(fence.wait(1ms)); assert(!fence.release());
  fence.add(); fence.add(); assert(!fence.wait(1ms));
  std::thread completion([&fence] {assert(fence.release());});completion.join();
  assert(!fence.wait(1ms)); assert(fence.release()); assert(fence.wait(1ms));
  assert(!fence.release());
}
