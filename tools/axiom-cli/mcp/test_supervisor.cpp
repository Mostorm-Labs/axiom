#include "supervisor.hpp"
#include <nlohmann/json.hpp>
#include <cassert>
#include <cerrno>
#include <csignal>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>
using namespace axiom::mcp::shared;
using Json = nlohmann::json;
int main() {
  int input[2], output[2]; assert(pipe(input) == 0 && pipe(output) == 0);
  pid_t supervisor = fork(); assert(supervisor >= 0);
  if (!supervisor) {
    close(input[1]); close(output[0]);
    auto spawn = [](bool fenced) {
      int control[2], status[2]; assert(socketpair(AF_UNIX,SOCK_STREAM,0,control) == 0); assert(pipe(status) == 0);
      pid_t pid = fork(); assert(pid >= 0);
      if (!pid) {
        close(control[0]); close(status[0]);
        auto ready = Json({{"type","ready"},{"fenced",fenced}}).dump() + "\n";
        assert(write(status[1],ready.data(),ready.size()) == static_cast<ssize_t>(ready.size()));
        poll(nullptr,0,50); _exit(1);
      }
      close(control[1]); close(status[1]); return Child{pid,control[0],status[0]};
    };
    int result = supervise(spawn,input[0],output[1],{5,5,80,100}); _exit(result);
  }
  close(input[0]); close(output[1]);
  int ready = 0, restarting = 0; bool exhausted = false, stopped = false;
  std::string buffer; char c;
  while (read(output[0],&c,1) == 1) {
    if (c != '\n') { buffer += c; continue; }
    auto event = Json::parse(buffer); buffer.clear();
    if (event["type"] == "ready") { assert(event["fenced"] == (ready != 0)); ++ready; }
    if (event["type"] == "restarting") {
      assert(event["attempt"] == restarting + 1); assert(event["delayMs"] == (5 << restarting)); ++restarting;
    }
    if (event["type"] == "restart-exhausted") exhausted = true;
    if (event["type"] == "stopped") { stopped = true; break; }
  }
  close(input[1]); close(output[0]); int status = 0; assert(waitpid(supervisor,&status,0) == supervisor);
  assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  assert(ready == 6 && restarting == 5 && exhausted && stopped);

  // Closing supervisor input closes the child control channel and reaps it.
  assert(pipe(input) == 0 && pipe(output) == 0); supervisor=fork(); assert(supervisor>=0);
  if(!supervisor) {
    close(input[1]); close(output[0]);
    auto spawn=[](bool) {
      int control[2],status_pipe[2];assert(socketpair(AF_UNIX,SOCK_STREAM,0,control)==0);assert(pipe(status_pipe)==0);
      auto pid=fork();assert(pid>=0);
      if(!pid) {
        close(control[0]);close(status_pipe[0]);const std::string ready="{\"type\":\"ready\"}\n";
        assert(write(status_pipe[1],ready.data(),ready.size())==static_cast<ssize_t>(ready.size()));
        char c;std::string line;
        while(read(control[1],&c,1)>0) {
          if(c!='\n'){line+=c;continue;}
          auto command=Json::parse(line);line.clear();assert(command["type"]=="authorize" && command["requestId"]=="r");
          const std::string reply="{\"type\":\"authorized\",\"requestId\":\"r\"}\n";
          assert(write(status_pipe[1],reply.data(),reply.size())==static_cast<ssize_t>(reply.size()));
        }
        _exit(0);
      }
      close(control[1]);close(status_pipe[1]);return Child{pid,control[0],status_pipe[0]};
    };
    _exit(supervise(spawn,input[0],output[1],{5,5,80,1000}));
  }
  close(input[0]);close(output[1]);buffer.clear();pid_t child=-1;
  while(read(output[0],&c,1)==1) {if(c!='\n'){buffer+=c;continue;}auto event=Json::parse(buffer);buffer.clear();if(event["type"]=="ready"){child=event["pid"].get<pid_t>();break;}}
  assert(child>0);
  auto control=Json({{"type","authorize"},{"requestId","r"},{"sessionId","s"},{"canvasId","c"}}).dump()+"\n";
  assert(write(input[1],control.data(),control.size())==static_cast<ssize_t>(control.size()));
  bool authorized=false;
  while(read(output[0],&c,1)==1) {if(c!='\n'){buffer+=c;continue;}auto event=Json::parse(buffer);buffer.clear();if(event["type"]=="authorized"){authorized=event["requestId"]=="r";break;}}
  assert(authorized);close(input[1]);
  while(read(output[0],&c,1)==1){if(c!='\n'){buffer+=c;continue;}auto event=Json::parse(buffer);buffer.clear();if(event["type"]=="stopped")break;}
  close(output[0]);assert(waitpid(supervisor,&status,0)==supervisor);assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
  assert(kill(child,0)==-1 && errno==ESRCH);
}
