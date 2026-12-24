#include "ws_handshake.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif
namespace axiom::cli::live {
namespace {
std::string base64(const unsigned char* data,size_t n) {
  static constexpr char tab[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";std::string out;out.reserve((n+2)/3*4);
  for(size_t i=0;i<n;i+=3){unsigned v=unsigned(data[i])<<16;if(i+1<n)v|=unsigned(data[i+1])<<8;if(i+2<n)v|=data[i+2];out+=tab[(v>>18)&63];out+=tab[(v>>12)&63];out+=i+1<n?tab[(v>>6)&63]:'=';out+=i+2<n?tab[v&63]:'=';}return out;
}
std::string accept_key(const std::string& key){std::string data=key+"258EAFA5-E914-47DA-95CA-C5AB0DC85B11";unsigned char digest[20];
#ifdef __APPLE__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
CC_SHA1(data.data(),static_cast<CC_LONG>(data.size()),digest);
#pragma clang diagnostic pop
#else
SHA1(reinterpret_cast<const unsigned char*>(data.data()),data.size(),digest);
#endif
return base64(digest,sizeof(digest));}
std::string lower(std::string s){for(char& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}
std::string trim(std::string s){auto first=s.find_first_not_of(" \t");if(first==std::string::npos)return {};auto last=s.find_last_not_of(" \t");return s.substr(first,last-first+1);}
}
bool websocket_upgrade(const FrameIO& io,const std::string& origin,std::chrono::steady_clock::time_point deadline){
  if(!io.read||!io.write)return false;std::string request;char ch;
  while(request.size()<8192 && request.find("\r\n\r\n")==std::string::npos){if(!io.read(&ch,1,deadline))return false;request+=ch;}
  if(request.size()>=8192||request.substr(0,16)!="GET / HTTP/1.1\r\n"||request.substr(request.size()-4)!="\r\n\r\n")return false;
  std::map<std::string,std::string> headers;size_t pos=16;
  while(pos<request.size()-2){auto e=request.find("\r\n",pos);if(e==std::string::npos)return false;if(e==pos)break;auto line=request.substr(pos,e-pos);auto colon=line.find(':');if(colon==std::string::npos)return false;auto k=lower(line.substr(0,colon));if(k.empty()||headers.count(k))return false;headers[k]=trim(line.substr(colon+1));pos=e+2;}
  auto k=headers["sec-websocket-key"];
  if((!origin.empty() && headers["origin"]!=origin)||lower(headers["upgrade"])!="websocket"||lower(headers["connection"]).find("upgrade")==std::string::npos||headers["sec-websocket-version"]!="13"||k.size()!=24||k.substr(22)!="=="||!std::all_of(k.begin(),k.begin()+22,[](unsigned char x){return std::isalnum(x)||x=='+'||x=='/';}))return false;
  auto response=std::string("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ")+accept_key(k)+"\r\n\r\n";
  return io.write(response.data(),response.size());
}
}
