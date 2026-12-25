#include "ws_frames.hpp"
#include <cassert>
#include <cstring>
using namespace axiom::cli::live;
int main() {
  std::string in("\x81\x82\x01\x02\x03\x04\x69\x6b",8),out; size_t pos=0;
  FrameIO io{[&](void* p,size_t n,auto){if(n>in.size()-pos)return false;std::memcpy(p,in.data()+pos,n);pos+=n;return true;},[&](const void* p,size_t n){out.append(static_cast<const char*>(p),n);return true;}};
  unsigned char op=0;std::string data;
  assert(read_client_frame(io,op,data,std::chrono::steady_clock::now()) && op==1 && data=="hi");
  assert(write_server_frame(io,1,"ok") && out==std::string("\x81\x02ok",4));
  in=std::string("\x81\x02hi",4);pos=0;assert(!read_client_frame(io,op,data,std::chrono::steady_clock::now()));
  in=std::string("\x01\x80\0\0\0\0",6);pos=0;assert(!read_client_frame(io,op,data,std::chrono::steady_clock::now()));
  assert(!write_server_frame(io,9,std::string(126,'x')));
}
