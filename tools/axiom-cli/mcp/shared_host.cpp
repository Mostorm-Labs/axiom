#include "shared_host.hpp"
#include "supervisor.hpp"

#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>

extern char** environ;
namespace axiom::mcp::shared {
namespace {
constexpr int child_control = 198, child_status = 199;
struct Fd {
  int value = -1;
  Fd() = default;
  explicit Fd(int fd) : value(fd) {}
  ~Fd() { if (value >= 0) close(value); }
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  int release() { int fd = value; value = -1; return fd; }
};
bool cloexec(int fd) { return fcntl(fd,F_SETFD,FD_CLOEXEC) == 0; }
Child spawn_owner(const std::string& executable, const std::vector<std::string>& owner_arguments, bool fenced) {
  int sockets[2], statuses[2];
  if (socketpair(AF_UNIX,SOCK_STREAM,0,sockets)) throw std::runtime_error("SHARED_SPAWN_FAILED");
  Fd parent(sockets[0]), child(sockets[1]);
  if (socketpair(AF_UNIX,SOCK_STREAM,0,statuses)) throw std::runtime_error("SHARED_SPAWN_FAILED");
  Fd status_parent(statuses[0]), status_child(statuses[1]);
  if (!cloexec(parent.value) || !cloexec(child.value) || !cloexec(status_parent.value) || !cloexec(status_child.value)) throw std::runtime_error("SHARED_SPAWN_FAILED");
  // Duplicate sources beyond both fixed child descriptors to avoid collisions
  // with inherited descriptor numbers when applying spawn file actions.
  Fd control_source(fcntl(child.value,F_DUPFD_CLOEXEC,200));
  Fd status_source(fcntl(status_child.value,F_DUPFD_CLOEXEC,200));
  if (control_source.value < 0 || status_source.value < 0) throw std::runtime_error("SHARED_SPAWN_FAILED");
  std::vector<std::string> strings{executable};
  strings.insert(strings.end(),owner_arguments.begin(),owner_arguments.end());
  strings.insert(strings.end(),{"--shared-control-fd",std::to_string(child_control),"--shared-status-fd",std::to_string(child_status)});
  if (fenced) strings.push_back("--shared-fenced");
  std::vector<char*> argv; for (auto& s : strings) argv.push_back(s.data()); argv.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions)) throw std::runtime_error("SHARED_SPAWN_FAILED");
  int error = posix_spawn_file_actions_addclose(&actions,parent.value);
  if (!error) error = posix_spawn_file_actions_addclose(&actions,status_parent.value);
  if (!error) error = posix_spawn_file_actions_adddup2(&actions,control_source.value,child_control);
  if (!error) error = posix_spawn_file_actions_adddup2(&actions,status_source.value,child_status);
  if (!error) error = posix_spawn_file_actions_addclose(&actions,control_source.value);
  if (!error) error = posix_spawn_file_actions_addclose(&actions,status_source.value);
  pid_t pid = -1;
  if (!error) error = posix_spawn(&pid,executable.c_str(),&actions,nullptr,argv.data(),environ);
  posix_spawn_file_actions_destroy(&actions);
  if (error) throw std::runtime_error("SHARED_SPAWN_FAILED");
  return {pid,parent.release(),status_parent.release()};
}
bool send_status(int fd,const Json& message) {
  auto wire=message.dump()+"\n"; size_t pos=0;
  while(pos<wire.size()) {
#ifdef MSG_NOSIGNAL
    auto n=send(fd,wire.data()+pos,wire.size()-pos,MSG_NOSIGNAL);
#else
    auto n=send(fd,wire.data()+pos,wire.size()-pos,0);
#endif
    if(n<0 && errno==EINTR) continue;
    if(n<=0) return false;
    pos+=static_cast<size_t>(n);
  }
  return true;
}
bool control_id(const Json& value) { return value.is_string() && !value.get_ref<const std::string&>().empty() && value.get_ref<const std::string&>().size() <= 256; }
}
int run_supervisor(const std::string& executable,const std::vector<std::string>& owner_arguments,int control_input_fd,int status_output_fd) {
  if (executable.empty() || executable.front()!='/' || control_input_fd<0 || status_output_fd<0) return 1;
  return supervise([&](bool fenced){return spawn_owner(executable,owner_arguments,fenced);},control_input_fd,status_output_fd);
}
int run_owner(const std::string& directory,std::vector<Grant> grants,bool fenced,int control_fd,int status_fd,Owner::Dispatch dispatch,std::function<int()> start_loopback,std::function<void()> stop_loopback) {
  if(control_fd<0 || status_fd<0 || !start_loopback || !stop_loopback) return 1;
#ifdef SO_NOSIGPIPE
  int yes=1; setsockopt(status_fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
#endif
  try {
    Owner owner(directory,std::move(grants),fenced,std::move(dispatch));
    struct StopListener {
      const std::function<void()>& stop;
      ~StopListener() { stop(); }
    } stop_listener{stop_loopback};
    int actual_port=start_loopback();
    if(actual_port<=0 || actual_port>65535) return 1;
    if(!send_status(status_fd,{{"type","ready"},{"port",actual_port}})) return 1;
    std::string buffer;
    for (;;) {
      char bytes[1024]; auto n=read(control_fd,bytes,sizeof(bytes));
      if(n<0 && errno==EINTR) continue;
      if(n<0) return 1;
      if(n==0) break;
      buffer.append(bytes,static_cast<size_t>(n));
      if(buffer.size()>4096) return 1;
      for (;;) {
        auto end=buffer.find('\n'); if(end==std::string::npos) break;
        auto line=buffer.substr(0,end); buffer.erase(0,end+1);
        auto msg=Json::parse(line,nullptr,false);
        if(msg.is_object() && msg.size()==1 && msg.value("type",std::string())=="shutdown") return 0;
        if(!msg.is_object() || msg.size()!=4 || !msg.contains("type") || msg["type"]!="authorize" ||
           !msg.contains("requestId") || !control_id(msg["requestId"]) || !msg.contains("sessionId") || !control_id(msg["sessionId"]) ||
           !msg.contains("canvasId") || !control_id(msg["canvasId"])) {
          if(!send_status(status_fd,{{"type","invalid-control"}})) return 1;
          continue;
        }
        bool ok=owner.authorize(msg["sessionId"].get<std::string>(),msg["canvasId"].get<std::string>());
        Json result={{"type",ok?"authorized":"authorization-denied"},{"requestId",msg["requestId"]}};
        if(ok) {result["sessionId"]=msg["sessionId"];result["canvasId"]=msg["canvasId"];}
        if(!send_status(status_fd,result)) return 1;
      }
    }
    return 0;
  } catch (...) { return 1; }
}
}
