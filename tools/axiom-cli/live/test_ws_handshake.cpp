#include "ws_handshake.hpp"
#include <cassert>
#include <cstring>
using namespace axiom::cli::live;
int main(){
  std::string in="GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nOrigin: https://example.test\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",out;size_t pos=0;
  FrameIO io{[&](void* p,size_t n,auto){if(n>in.size()-pos)return false;std::memcpy(p,in.data()+pos,n);pos+=n;return true;},[&](const void* p,size_t n){out.append(static_cast<const char*>(p),n);return true;}};
  assert(websocket_upgrade(io,"https://example.test",std::chrono::steady_clock::now()));
  assert(out.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")!=std::string::npos);
  pos=0;out.clear();assert(!websocket_upgrade(io,"https://wrong.test",std::chrono::steady_clock::now())&&out.empty());
  pos=0;in.insert(in.size()-2,"Origin: https://example.test\r\n");assert(!websocket_upgrade(io,"https://example.test",std::chrono::steady_clock::now()));
}
