#include "shared_host.hpp"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"CHECK failed at %s:%d: %s\n",__FILE__,__LINE__,#expr); std::abort(); } } while(false)
using namespace axiom::mcp::shared;
namespace {
void send_json(int fd,const Json& msg) { auto s=msg.dump()+"\n";CHECK(write(fd,s.data(),s.size())==static_cast<ssize_t>(s.size())); }
Json receive(int fd) { std::string line;char c;pollfd p{fd,POLLIN,0};for(;;){CHECK(poll(&p,1,7000)>0);CHECK(read(fd,&c,1)==1);if(c=='\n')break;line+=c;}return Json::parse(line); }
int listener(int& fd) {
  fd=socket(AF_INET,SOCK_STREAM,0);CHECK(fd>=0);sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  CHECK(bind(fd,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0 && listen(fd,1)==0);socklen_t n=sizeof(a);
  CHECK(getsockname(fd,reinterpret_cast<sockaddr*>(&a),&n)==0);return ntohs(a.sin_port);
}
std::string markers(const std::string& dir) {std::ifstream file(dir+"/markers");return {std::istreambuf_iterator<char>(file),{}};}
int connect_client(const std::string& dir) {
  int fd=socket(AF_UNIX,SOCK_STREAM,0);CHECK(fd>=0);sockaddr_un a{};a.sun_family=AF_UNIX;auto path=dir+"/broker.sock";
  CHECK(path.size()<sizeof(a.sun_path));std::memcpy(a.sun_path,path.c_str(),path.size()+1);CHECK(connect(fd,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);
  send_json(fd,{{"token",std::string(32,'x')}});CHECK(receive(fd)["ready"]==true);return fd;
}
}
int main(int argc,char** argv) {
  if(argc>1 && std::string(argv[1])=="--child") {
    CHECK(argc>=7);int control=-1,status=-1;bool fenced=false;
    for(int i=3;i<argc;++i) {std::string s=argv[i];if(s=="--shared-control-fd" && i+1<argc)control=std::stoi(argv[++i]);else if(s=="--shared-status-fd" && i+1<argc)status=std::stoi(argv[++i]);else if(s=="--shared-fenced")fenced=true;else CHECK(false);}
    auto dispatch=[](Session& session,const Json&)->Json {
      if(!session.attachment())session.attachment()=std::make_shared<int>(0);
      auto count=std::static_pointer_cast<int>(session.attachment());++*count;
      auto ticket=session.begin_read({"s","c","connection"});session.finish_read(ticket,ticket.valid());
      return {{"allowed",ticket.valid()},{"count",*count}};
    };
    int tcp=-1;std::string directory=argv[2];
    auto start=[&]{std::ofstream(directory+"/markers",std::ios::app)<<'T';return listener(tcp);};
    auto stop=[&]{if(tcp>=0){close(tcp);tcp=-1;}std::ofstream(directory+"/markers",std::ios::app)<<'S';};
    return run_owner(directory,{{std::string(32,'x'),{{"s","c",true,true,false}}}},fenced,control,status,dispatch,start,stop);
  }
  signal(SIGPIPE,SIG_IGN);char pattern[]="/tmp/axiom-process-XXXXXX";CHECK(mkdtemp(pattern));char* canonical=realpath(pattern,nullptr);CHECK(canonical);std::string dir(canonical);free(canonical);
  char* executable=realpath(argv[0],nullptr);CHECK(executable);std::string path(executable);free(executable);
  // A normal stop closes TCP before releasing flock; a partial startup that
  // throws must also run the stop callback and make the lock reusable.
  for(bool fail_start : {false,true}) {
    int control[2],status_pair[2];CHECK(socketpair(AF_UNIX,SOCK_STREAM,0,control)==0);CHECK(socketpair(AF_UNIX,SOCK_STREAM,0,status_pair)==0);
    send_json(control[0],{{"type","shutdown"}});int tcp=-1;bool stopped_listener=false,lock_held=false;
    auto start=[&]()->int {int port=listener(tcp);if(fail_start)throw std::runtime_error("partial");return port;};
    auto stop=[&]{if(tcp>=0){close(tcp);tcp=-1;}stopped_listener=true;try{Owner rival(dir,{{std::string(32,'x'),{{"s","c",true,false,false}}}},false,[](Session&,const Json&){return Json();});}catch(...){lock_held=true;}};
    auto result=run_owner(dir,{{std::string(32,'x'),{{"s","c",true,false,false}}}},false,control[1],status_pair[1],[](Session&,const Json&){return Json();},start,stop);
    CHECK(result==(fail_start?1:0) && stopped_listener && lock_held);
    {Owner available(dir,{{std::string(32,'x'),{{"s","c",true,false,false}}}},false,[](Session&,const Json&){return Json();});}
    close(control[0]);close(control[1]);close(status_pair[0]);close(status_pair[1]);
  }
  int input[2],output[2];CHECK(pipe(input)==0 && pipe(output)==0);pid_t supervisor=fork();CHECK(supervisor>=0);
  if(!supervisor){close(input[1]);close(output[0]);_exit(run_supervisor(path,{"--child",dir},input[0],output[1]));}
  close(input[0]);close(output[1]);auto ready=receive(output[0]);CHECK(ready["type"]=="ready" && ready["port"].get<int>()>0 && ready["restarted"]==false);pid_t first=ready["pid"];
  // Competing supervisors may not invoke TCP startup while the first owner
  // holds the flock, including during the restart backoff.
  int rival_in[2],rival_out[2];CHECK(pipe(rival_in)==0 && pipe(rival_out)==0);pid_t rival=fork();CHECK(rival>=0);
  if(!rival){close(rival_in[1]);close(rival_out[0]);_exit(run_supervisor(path,{"--child",dir},rival_in[0],rival_out[1]));}
  close(rival_in[0]);close(rival_out[1]);CHECK(receive(rival_out[0])["type"]=="restarting");
  {auto m=markers(dir);CHECK(std::count(m.begin(),m.end(),'T')==1);}
  send_json(rival_in[1],{{"type","shutdown"}});Json rival_event;do {rival_event=receive(rival_out[0]);CHECK(rival_event["type"]!="ready");}while(rival_event["type"]!="stopped");
  close(rival_in[1]);close(rival_out[0]);int rival_status;CHECK(waitpid(rival,&rival_status,0)==rival && WIFEXITED(rival_status));
  int a=connect_client(dir),b=connect_client(dir);Json read={{"jsonrpc","2.0"},{"method","read"}};
  send_json(a,read);CHECK(receive(a)["count"]==1);send_json(a,read);CHECK(receive(a)["count"]==2);send_json(b,read);CHECK(receive(b)["count"]==1);
  kill(first,SIGKILL);auto restarting=receive(output[0]);CHECK(restarting["type"]=="restarting" && restarting["attempt"]==1);
  ready=receive(output[0]);CHECK(ready["type"]=="ready" && ready["restarted"]==true && ready["port"].get<int>()>0);pid_t second=ready["pid"];CHECK(first!=second);close(a);close(b);
  {auto m=markers(dir);CHECK(std::count(m.begin(),m.end(),'T')==2);}
  int client=connect_client(dir);send_json(client,read);CHECK(receive(client)["allowed"]==false);
  send_json(input[1],{{"type","authorize"},{"requestId","bad"},{"sessionId","foreign"},{"canvasId","c"}});CHECK(receive(output[0])["type"]=="authorization-denied");
  send_json(input[1],{{"type","authorize"},{"requestId","ok"},{"sessionId","s"},{"canvasId","c"}});CHECK(receive(output[0])["type"]=="authorized");
  send_json(client,read);CHECK(receive(client)["allowed"]==true);close(client);
  send_json(input[1],{{"type","shutdown"}});CHECK(receive(output[0])["type"]=="stopped");close(input[1]);close(output[0]);int status=0;CHECK(waitpid(supervisor,&status,0)==supervisor && WIFEXITED(status) && WEXITSTATUS(status)==0);
  CHECK(kill(first,0)==-1 && errno==ESRCH);CHECK(kill(second,0)==-1 && errno==ESRCH);
  CHECK(access((dir+"/broker.sock").c_str(),F_OK)!=0);
  // If the supervisor itself dies, the exec child's control channel reaches
  // EOF and the owner exits without a detached process.
  CHECK(pipe(input)==0 && pipe(output)==0);supervisor=fork();CHECK(supervisor>=0);
  if(!supervisor){close(input[1]);close(output[0]);_exit(run_supervisor(path,{"--child",dir},input[0],output[1]));}
  close(input[0]);close(output[1]);ready=receive(output[0]);pid_t orphan_candidate=ready["pid"];
  CHECK(kill(supervisor,SIGKILL)==0);CHECK(waitpid(supervisor,&status,0)==supervisor);close(input[1]);close(output[0]);
  bool gone=false;for(int i=0;i<100;++i){if(kill(orphan_candidate,0)<0 && errno==ESRCH){gone=true;break;}poll(nullptr,0,50);}
  CHECK(gone);CHECK(access((dir+"/broker.sock").c_str(),F_OK)!=0);
  CHECK(unlink((dir+"/markers").c_str())==0);CHECK(unlink((dir+"/owner.lock").c_str())==0);CHECK(rmdir(dir.c_str())==0);
}
