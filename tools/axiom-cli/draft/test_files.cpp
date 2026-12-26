#include "draft/tools.hpp"
#include "draft/files.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#include <latch>
#include <random>
#include <thread>
#else
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); std::abort(); } } while (false)

namespace fs = std::filesystem;
using Json = nlohmann::json;
using axiom::cli::draft::Tools;
Json value(const Json& r) { CHECK(!r.value("isError", false)); return Json::parse(r.at("content")[0].at("text").get<std::string>()); }
bool failed(const Json& r) { return r.value("isError", false); }
void write(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary); f << s; CHECK(f); }
std::string read(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
int main() {
#ifdef _WIN32
  std::random_device random;
  const auto dir = fs::temp_directory_path() /
      ("axiom-files-test-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(random()));
  CHECK(fs::create_directory(dir));
  const auto dir_arg = axiom::cli::windows::utf8(dir.native());
#else
  char pattern[] = "/tmp/axiom-files-test-XXXXXX";
  const char* created = mkdtemp(pattern);
  CHECK(created != nullptr);
  auto dir = fs::path(created);
  const auto dir_arg = dir.string();
#endif
  auto source = dir / "source.axiom.json", output = dir / "out.axiom.json";
  for (const auto& bad : {"../source.axiom.json", "a.txt", "x/y.axiom.json", ".axiom.json"}) {
    bool rejected = false; try { Tools t(dir_arg, bad); } catch (...) { rejected = true; } CHECK(rejected);
  }
  bool rejected = false; try { Tools t(dir_arg, "same.axiom.json", "same.axiom.json"); } catch (...) { rejected = true; } CHECK(rejected);
#ifdef _WIN32
  rejected = false; try { Tools t(dir_arg, "same.axiom.json", "SAME.axiom.json"); } catch (...) { rejected = true; } CHECK(rejected);
#endif
  Tools tools(dir_arg, "source.axiom.json", "out.axiom.json");
  Tools memory;
  CHECK(failed(memory.call_tool("create_board", Json::object())));
  auto memory_board = value(memory.call_tool("new_board", Json::object()));
  CHECK(failed(memory.call_tool("save_as", {{"revision", memory_board["revision"]}})));
  CHECK(value(tools.call_tool("create_board", Json::object()))["status"] == "saved");
  const auto original = read(source);
  CHECK(original == "{\"version\":1,\"objects\":[]}\n");
  CHECK(failed(tools.call_tool("create_board", Json::object())) && read(source) == original);
  auto opened = value(tools.call_tool("open_board", Json::object()));
  CHECK(opened["sourceVersion"] == "2cfe04b21a8053b191e93849b38f1dca4a93bdd0a829d6e3325d66d84e5ff2fe");
  CHECK(value(tools.call_tool("query_board", Json::object())) == opened["scene"]);
  CHECK(value(tools.call_tool("check_source", {{"sourceVersion", opened["sourceVersion"]}}))["matches"] == true);
  write(source, "{\"version\":1,\"objects\":[]} \n");
  CHECK(value(tools.call_tool("check_source", {{"sourceVersion", opened["sourceVersion"]}}))["matches"] == false);
  CHECK(failed(tools.call_tool("save_as", {{"revision", "stale"}})) && !fs::exists(output));
  CHECK(value(tools.call_tool("save_as", {{"revision", opened["revision"]}}))["status"] == "saved");
  auto saved = read(output);
  CHECK(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) && read(output) == saved);
  fs::remove(output);
#ifdef _WIN32
  std::latch ready(2);
  bool other_saved = false;
  std::thread concurrent([&] {
    ready.arrive_and_wait();
    try {
      axiom::cli::draft::Files(dir_arg, "source.axiom.json", "out.axiom.json").create_output(saved);
      other_saved = true;
    } catch (const std::runtime_error& error) {
      CHECK(std::string_view(error.what()) == "OUTPUT_EXISTS");
    }
  });
  ready.arrive_and_wait();
  const bool parent_saved = !failed(tools.call_tool("save_as", {{"revision", opened["revision"]}}));
  concurrent.join();
  CHECK(parent_saved != other_saved && read(output) == saved);
  fs::remove(output);
  fs::remove(source);
  CHECK(fs::create_directory(source));
#else
  auto concurrent = fork(); CHECK(concurrent >= 0);
  if (!concurrent) _exit(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) ? 1 : 0);
  bool parent_saved = !failed(tools.call_tool("save_as", {{"revision", opened["revision"]}}));
  int child_status = 0;
  CHECK(waitpid(concurrent, &child_status, 0) == concurrent && WIFEXITED(child_status));
  CHECK(parent_saved != (WEXITSTATUS(child_status) == 0) && read(output) == saved);
  fs::remove(output); fs::create_symlink(source, output);
  CHECK(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) && read(source) != saved);
  fs::remove(output); fs::remove(source); fs::create_symlink(output, source);
#endif
  CHECK(failed(tools.call_tool("open_board", Json::object())));
  CHECK(failed(tools.call_tool("create_board", Json::object())));
  fs::remove(source); write(source, std::string(8u * 1024u * 1024u + 1, ' '));
  CHECK(failed(tools.call_tool("open_board", Json::object())));
  CHECK(value(tools.call_tool("query_draft", Json::object()))["revision"] == opened["revision"]);
  fs::remove(source);
  bool too_large = false;
  try { axiom::cli::draft::Files(dir_arg, "source.axiom.json", "out.axiom.json").create_output(std::string(8u * 1024u * 1024u + 1, 'x')); }
  catch (...) { too_large = true; }
  CHECK(too_large && !fs::exists(output));
#ifndef _WIN32
  auto pid = fork(); CHECK(pid >= 0);
  if (!pid) {
    std::signal(SIGXFSZ, SIG_IGN);
    struct rlimit lim{1, 1}; if (setrlimit(RLIMIT_FSIZE, &lim)) _exit(2);
    _exit(failed(tools.call_tool("save_as", {{"revision", opened["revision"]}})) ? 0 : 3);
  }
  int status = 0; CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
  CHECK(!fs::exists(output));
  for (const auto& e : fs::directory_iterator(dir)) CHECK(e.path().filename().string().find(".axiom-mcp-") != 0);
  auto moved = fs::path(dir).concat("-moved");
#ifdef _WIN32
  const auto replacement = dir;
  fs::rename(dir, moved);
  CHECK(fs::create_directory(replacement));
#else
  auto replacement = dir.string() + "-other";
  fs::rename(dir, moved); fs::create_directory(replacement); fs::create_symlink(replacement, dir);
#endif
  CHECK(failed(tools.call_tool("create_board", Json::object())));
  CHECK(!fs::exists(fs::path(replacement) / "source.axiom.json"));
  fs::remove(dir); fs::remove_all(moved); fs::remove_all(replacement);
}
