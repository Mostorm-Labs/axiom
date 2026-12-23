#include "../../hosts/windows/AxiomDemoLiveCallbackFence.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <atomic>

int main() {
  using namespace std::chrono_literals;
  AxiomDemoLive::CallbackFence fence;
  assert(fence.wait(1ms)); assert(!fence.release());
  fence.add(); fence.add(); assert(!fence.wait(1ms));
  std::thread completion([&fence] {assert(fence.release());});completion.join();
  assert(!fence.wait(1ms)); assert(fence.release()); assert(fence.wait(1ms));
  assert(!fence.release());
  // A waiter cannot report a drained transport while either callback context
  // is still alive, including when both final callbacks run concurrently.
  for (int i = 0; i < 100; ++i) {
    fence.add(); fence.add();
    std::atomic<bool> proceed{false};
    std::thread a([&] {while (!proceed.load()) std::this_thread::yield(); assert(fence.release());});
    std::thread b([&] {while (!proceed.load()) std::this_thread::yield(); assert(fence.release());});
    assert(!fence.wait(1ms));
    proceed = true;
    assert(fence.wait(1s));
    a.join(); b.join();
    assert(!fence.release());
  }
}
