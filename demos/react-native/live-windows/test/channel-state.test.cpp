#include "../../hosts/windows/AxiomDemoLiveChannelState.h"
#include <cassert>
#include <string>
#include <thread>

int main() {
  using AxiomDemoLive::ChannelState;
  ChannelState state;
  const auto first = state.begin(); assert(first && !state.begin());
  assert(!state.connected(*first + 1)); assert(state.connected(*first));
  assert(state.receive(*first,"one") == ChannelState::Receive::accepted);
  assert(state.receive(*first + 1,"foreign") == ChannelState::Receive::stale);
  assert(state.next(*first) == "one"); assert(!state.next(*first));
  assert(state.beginSend(*first,2)); assert(!state.beginSend(*first,2));
  assert(state.endSend(*first)); assert(!state.endSend(*first));
  assert(!state.beginSend(*first,ChannelState::maxMessage + 1));
  std::thread stop([&state] {state.stop();}); stop.join();
  assert(!state.beginSend(*first,2)); assert(!state.endSend(*first));
  assert(state.receive(*first,"late") == ChannelState::Receive::stale);
  assert(!state.begin()); assert(state.closed(*first));
  const auto second = state.begin(); assert(second && *second != *first);
  assert(!state.connected(*first)); assert(state.connected(*second));
  assert(!state.closed(*first));
  for (size_t i = 0; i < ChannelState::maxQueuedMessages; ++i)
    assert(state.receive(*second,"x") == ChannelState::Receive::accepted);
  assert(state.receive(*second,"x") == ChannelState::Receive::overflow);
  assert(!state.next(*second)); assert(!state.begin()); assert(state.closed(*second));
  const auto third = state.begin(); assert(third && state.connected(*third));
  assert(state.receive(*third,std::string(ChannelState::maxMessage + 1,'x')) == ChannelState::Receive::overflow);
  assert(state.closed(*third));
}
