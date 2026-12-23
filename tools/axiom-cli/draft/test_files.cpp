#include "draft/tools.hpp"
#include "draft/files.hpp"
#include <nlohmann/json.hpp>
#include <cassert>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
namespace fs = std::filesystem;
using Json = nlohmann::json;
using axiom::cli::draft::Tools;
Json value(const Json& r) { assert(!r.value("isError", false)); return Json::parse(r.at("content")[0].at("text").get<std::string>()); }
bool failed(const Json& r) { return r.value("isError", false); }
void write(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary); f << s; assert(f); }
std::string read(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
int main() {
  char pattern[] = "/tmp/axiom-files-test-XXXXXX";
  auto dir = fs::path(mkdtemp(pattern)); assert(!dir.empty());
  auto source = dir / "source.axiom.json", output = dir / "out.axiom.json";
  for (const auto& bad : {"../source.axiom.json", "a.txt", "x/y.axiom.json", ".axiom.json"}) {
    bool rejected = false; try { Tools t(dir.string(), bad); } catch (...) { rejected = true; } assert(rejected);
  }
  bool rejected = false; try { Tools t(dir.string(), "same.axiom.json", "same.axiom.json"); } catch (...) { rejected = true; } assert(rejected);
  Tools tools(dir.string(), "source.axiom.json", "out.axiom.json");
  Tools memory;
  assert(failed(memory.call_tool("create_board", Json::object())));
  auto memory_board = value(memory.call_tool("new_board", Json::object()));
  assert(failed(memory.call_tool("save_as", {{"revision", memory_board["revision"]}})));
  assert(value(tools.call_tool("create_board", Json::object()))["status"] == "saved");
  const auto original = read(source);
  assert(original == "{\"version\":1,\"objects\":[]}\n");
  assert(failed(tools.call_tool("create_board", Json::object())) && read(source) == original);
  auto opened = value(tools.call_tool("open_board", Json::object()));
  assert(opened["sourceVersion"] == "2cfe04b21a8053b191e93849b38f1dca4a93bdd0a829d6e3325d66d84e5ff2fe");
  assert(value(tools.call_tool("query_board", Json::object())) == opened["scene"]);
  assert(value(tools.call_tool("check_source", {{"sourceVersion", opened["sourceVersion"]}}))["matches"] == true);
  write(source, "{\"version\":1,\"objects\":[]} \n");
  assert(value(tools.call_tool("check_source", {{"sourceVersion", opened["sourceVersion"]}}))["matches"] == false);
  assert(failed(tools.call_tool("save_as", {{"revision", "stale"}})) && !fs::exists(output));
  assert(value(tools.call_tool("save_as", {{"revision", opened["revision"]}}))["status"] == "saved");
  auto saved = read(output);
  assert(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) && read(output) == saved);
  fs::remove(output);
  auto concurrent = fork(); assert(concurrent >= 0);
  if (!concurrent) _exit(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) ? 1 : 0);
  bool parent_saved = !failed(tools.call_tool("save_as", {{"revision", opened["revision"]}}));
  int child_status = 0;
  assert(waitpid(concurrent, &child_status, 0) == concurrent && WIFEXITED(child_status));
  assert(parent_saved != (WEXITSTATUS(child_status) == 0) && read(output) == saved);
  fs::remove(output); fs::create_symlink(source, output);
  assert(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) && read(source) != saved);
  fs::remove(output); fs::remove(source); fs::create_symlink(output, source);
  assert(failed(tools.call_tool("open_board", Json::object())));
  assert(failed(tools.call_tool("create_board", Json::object())));
  fs::remove(source); write(source, std::string(8u * 1024u * 1024u + 1, ' '));
  assert(failed(tools.call_tool("open_board", Json::object())));
  assert(value(tools.call_tool("query_draft", Json::object()))["revision"] == opened["revision"]);
  fs::remove(source);
  bool too_large = false;
  try { axiom::cli::draft::Files(dir.string(), "source.axiom.json", "out.axiom.json").create_output(std::string(8u * 1024u * 1024u + 1, 'x')); }
  catch (...) { too_large = true; }
  assert(too_large && !fs::exists(output));
  auto pid = fork(); assert(pid >= 0);
  if (!pid) {
    std::signal(SIGXFSZ, SIG_IGN);
    struct rlimit lim{1, 1}; if (setrlimit(RLIMIT_FSIZE, &lim)) _exit(2);
    _exit(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) ? 0 : 3);
  }
  int status = 0; assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  assert(!fs::exists(output));
  for (const auto& e : fs::directory_iterator(dir)) assert(e.path().filename().string().find(".axiom-mcp-") != 0);
  auto moved = dir.string() + "-moved", replacement = dir.string() + "-other";
  fs::rename(dir, moved); fs::create_directory(replacement); fs::create_symlink(replacement, dir);
  assert(failed(tools.call_tool("create_board", Json::object())));
  assert(!fs::exists(fs::path(replacement) / "source.axiom.json"));
  fs::remove(dir); fs::remove_all(moved); fs::remove_all(replacement);
}
