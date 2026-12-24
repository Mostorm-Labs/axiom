#include "ws_frames.hpp"
#include <cstdint>
#include <vector>
namespace axiom::cli::live {
bool read_client_frame(const FrameIO& io,unsigned char& opcode,std::string& data,std::chrono::steady_clock::time_point deadline) {
  if (!io.read) return false;
  unsigned char h[2]; if(!io.read(h,2,deadline))return false;
  if((h[0]&0x70) || !(h[1]&0x80))return false;
  bool fin=h[0]&0x80; opcode=h[0]&15; if(!fin || (opcode!=1 && opcode!=8 && opcode!=9 && opcode!=10))return false;
  std::uint64_t n=h[1]&127;
  if(n==126) {unsigned char b[2];if(!io.read(b,2,deadline))return false;n=(unsigned(b[0])<<8)|b[1];if(n<126)return false;}
  else if(n==127) {unsigned char b[8];if(!io.read(b,8,deadline) || (b[0]&0x80))return false;n=0;for(auto x:b)n=(n<<8)|x;if(n<=65535)return false;}
  if(n>max_websocket_message || (opcode>=8 && n>125))return false;
  unsigned char mask[4];if(!io.read(mask,4,deadline))return false;
  data.resize(static_cast<size_t>(n));if(n&&!io.read(data.data(),data.size(),deadline))return false;
  for(size_t i=0;i<data.size();++i)data[i]^=mask[i%4];return true;
}
bool write_server_frame(const FrameIO& io,unsigned char opcode,const std::string& data) {
  if(!io.write || (opcode!=1 && opcode!=8 && opcode!=9 && opcode!=10) || data.size()>max_websocket_message || (opcode>=8 && data.size()>125))return false;
  std::vector<unsigned char> head{static_cast<unsigned char>(0x80|opcode)};auto n=data.size();
  if(n<126)head.push_back(static_cast<unsigned char>(n));
  else if(n<=65535) {head.push_back(126);head.push_back(static_cast<unsigned char>(n>>8));head.push_back(static_cast<unsigned char>(n));}
  else {head.push_back(127);for(int i=7;i>=0;--i)head.push_back(static_cast<unsigned char>(static_cast<std::uint64_t>(n)>>(i*8)));}
  return io.write(head.data(),head.size()) && io.write(data.data(),data.size());
}
}
