#pragma once

#include <windows.h>
#include <appmodel.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "AxiomDemoLoopback.h"

namespace AxiomDemoCodex {

namespace fs = std::filesystem;
using AxiomDemoLive::LoopbackConfig;

inline std::wstring environment(const wchar_t* name) {
  std::wstring value(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
  if (value.empty()) return {};
  const DWORD length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
  if (!length || length >= value.size()) return {};
  value.resize(length);
  return value;
}

inline fs::path findExecutable(std::wstring_view name) {
  const auto path = environment(L"PATH");
  size_t from = 0;
  while (from < path.size()) {
    const auto end = path.find(L';', from);
    auto folder = path.substr(from, end == std::wstring::npos ? end : end - from);
    if (folder.size() >= 2 && folder.front() == L'"' && folder.back() == L'"')
      folder = folder.substr(1, folder.size() - 2);
    fs::path candidate = fs::path(folder) / name;
    std::error_code error;
    if (candidate.is_absolute() && fs::is_regular_file(candidate, error)) return candidate;
    if (end == std::wstring::npos) break;
    from = end + 1;
  }
  return {};
}

inline fs::path findCodex() {
  if (const auto exe = findExecutable(L"codex.exe"); !exe.empty()) return exe;
  // The Store desktop app can be installed without a PATH alias.
  constexpr auto family = L"OpenAI.Codex_2p2nqsd0c76g0";
  UINT32 count = 0, size = 0;
  if (GetPackagesByPackageFamily(family, &count, nullptr, &size, nullptr) != ERROR_INSUFFICIENT_BUFFER)
    return {};
  std::vector<PWSTR> packages(count);
  std::vector<wchar_t> names(size);
  if (GetPackagesByPackageFamily(family, &count, packages.data(), &size, names.data()) != ERROR_SUCCESS)
    return {};
  fs::path selected;
  UINT64 newest = 0;
  for (const auto fullName : packages) {
    UINT32 idSize = 0, pathSize = 0;
    if (PackageIdFromFullName(fullName, 0, &idSize, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
        GetPackagePathByFullName(fullName, &pathSize, nullptr) != ERROR_INSUFFICIENT_BUFFER) continue;
    std::vector<BYTE> idBytes(idSize);
    std::vector<wchar_t> install(pathSize);
    if (PackageIdFromFullName(fullName, 0, &idSize, idBytes.data()) != ERROR_SUCCESS ||
        GetPackagePathByFullName(fullName, &pathSize, install.data()) != ERROR_SUCCESS) continue;
    const auto version = reinterpret_cast<const PACKAGE_ID*>(idBytes.data())->version.Version;
    const auto candidate = fs::path(install.data()) / L"app/resources/codex.exe";
    std::error_code error;
    if (version >= newest && fs::is_regular_file(candidate, error)) {
      newest = version;
      selected = candidate;
    }
  }
  return selected;
}

inline fs::path demoDirectory() {
  std::wstring exe(32768, L'\0');
  const DWORD size = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
  if (!size || size >= exe.size()) throw std::runtime_error("CODEX_LIVE_UNAVAILABLE");
  exe.resize(size);
  return fs::path(exe).parent_path();
}

inline std::wstring windowsArgument(std::wstring_view value) {
  std::wstring quoted = L"\"";
  size_t slashes = 0;
  for (const wchar_t c : value) {
    if (c == L'\\') { ++slashes; continue; }
    quoted.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
    quoted.push_back(c);
    slashes = 0;
  }
  quoted.append(2 * slashes, L'\\');
  return quoted + L'"';
}

inline std::wstring tomlPath(const fs::path& path) {
  // Windows file names cannot contain quotes or control characters. Generic
  // separators also keep TOML from interpreting drive paths as escapes.
  return L"\"" + path.generic_wstring() + L"\"";
}

inline std::wstring codexCommand(const fs::path& exe, const fs::path& node, const fs::path& entry, const fs::path& cwd) {
  const auto mcpConfig = L"mcp_servers={axiom_live={command=" + tomlPath(node) + L",args=[" + tomlPath(entry) +
      L"],cwd=" + tomlPath(cwd) + L",env_vars=[\"AXIOM_LIVE_TOKEN\"],required=true,startup_timeout_sec=35,"
      L"default_tools_approval_mode=\"approve\",enabled_tools=[\"live_targets\",\"live_select\",\"live_read\","
      L"\"live_patch\",\"live_patch_atomic\"]}}";
  return windowsArgument(exe.native()) +
      L" --no-daemon -a never exec --json --ephemeral --ignore-user-config --ignore-rules --skip-git-repo-check"
      L" --model gpt-6.3-astra -c model_reasoning_effort=medium"
      L" --no-read-memories --no-subagents --sandbox read-only --web-search disabled"
      L" --disable shell_tool --disable hooks --disable plugins --disable apps --disable code_mode --disable mcp_connection_sharing"
      L" --disable mcp_lazy_stdio_startup -c " + windowsArgument(mcpConfig) + L" -";
}

inline std::wstring childEnvironment(const std::string& liveToken) {
  // Codex resolves the ordinary Windows user profile and existing login. Only
  // copy path and OS settings from the host plus this run's new Live token.
  std::vector<std::wstring> values;
  for (const auto name : {L"APPDATA", L"CODEX_HOME", L"COMSPEC", L"HOME", L"HOMEDRIVE", L"HOMEPATH",
                          L"LOCALAPPDATA", L"PATH", L"PATHEXT", L"PROGRAMDATA", L"ProgramFiles",
                          L"ProgramFiles(x86)", L"ProgramW6432", L"SystemDrive", L"SystemRoot", L"TEMP", L"TMP",
                          L"USERDOMAIN", L"USERNAME", L"USERPROFILE", L"WINDIR"}) {
    const auto value = environment(name);
    if (!value.empty()) values.push_back(std::wstring(name) + L"=" + value);
  }
  values.emplace_back(std::wstring(L"AXIOM_LIVE_TOKEN=") + winrt::to_hstring(liveToken).c_str());
  std::sort(values.begin(), values.end(), [](const auto& left, const auto& right) {
    return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
  });
  std::wstring block;
  for (const auto& value : values) { block += value; block.push_back(L'\0'); }
  block.push_back(L'\0');
  return block;
}

inline void pipe(winrt::handle& reader, winrt::handle& writer) {
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE read = nullptr, write = nullptr;
  if (!CreatePipe(&read, &write, &security, 32 * 1024)) throw std::runtime_error("CODEX_START_FAILED");
  reader.attach(read);
  writer.attach(write);
}

class LaunchAttributes {
 public:
  explicit LaunchAttributes(std::array<HANDLE, 2>& handles) {
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    storage_.resize(bytes);
    list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
    if (!InitializeProcThreadAttributeList(list_, 1, 0, &bytes)) throw std::runtime_error("CODEX_START_FAILED");
    if (!UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   handles.data(), sizeof(handles), nullptr, nullptr)) {
      DeleteProcThreadAttributeList(list_);
      throw std::runtime_error("CODEX_START_FAILED");
    }
  }
  ~LaunchAttributes() { DeleteProcThreadAttributeList(list_); }
  LaunchAttributes(const LaunchAttributes&) = delete;
  LPPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

 private:
  std::vector<BYTE> storage_;
  LPPROC_THREAD_ATTRIBUTE_LIST list_{};
};

class Run {
 public:
  explicit Run(std::string id) : id(std::move(id)) {}
  const std::string id;

  void stop() {
    std::lock_guard lock(mutex_);
    if (!result_.empty()) return;
    stopped_ = true;
    live_.reset();
    job_.close();
    changed_.notify_all();
  }

  bool finished() const {
    std::lock_guard lock(mutex_);
    return !result_.empty();
  }

  std::optional<LoopbackConfig> live() const {
    std::lock_guard lock(mutex_);
    return live_;
  }

  unsigned short waitReady() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [&] { return live_ || stopped_ || !result_.empty(); });
    if (live_) return live_->port;
    throw std::runtime_error(result_.empty() ? "CODEX_STOPPED" : result_ == "done" ? "CODEX_LIVE_UNAVAILABLE" : result_);
  }

  std::string waitResult() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [&] { return !result_.empty(); });
    return result_;
  }

  void execute(const std::string& prompt, const std::string& liveToken) noexcept {
    std::optional<Workspace> workspace;
    std::string result;
    try {
      if (environment(L"AXIOM_RNW_CODEX_DIAGNOSTICS") == L"1") {
        diagnostics_.open(fs::temp_directory_path() / ("axiom-rnw-turn-" + id + ".log"), std::ios::app);
      }
      trace("starting");
      result = launch(prompt, liveToken, workspace);
    }
    catch (const std::exception& error) {
      const std::string_view code = error.what();
      result = code == "CODEX_NOT_FOUND" || code == "CODEX_LIVE_UNAVAILABLE" ? code : "CODEX_START_FAILED";
    } catch (...) { result = "CODEX_START_FAILED"; }
    std::lock_guard lock(mutex_);
    job_.close();
    live_.reset();
    workspace.reset();
    result_ = stopped_ ? "CODEX_STOPPED" : std::move(result);
    trace(result_);
    changed_.notify_all();
  }

 private:
  // Only fixed labels, elapsed milliseconds, process IDs and exit codes.
  void trace(std::string_view phase, DWORD value = 0) noexcept {
    if (diagnostics_.is_open()) {
      diagnostics_ << GetTickCount64() - startTime_ << ' ' << GetCurrentProcessId() << ' ' << phase << ' ' << value << std::endl;
    }
  }

  struct Workspace {
    fs::path folder;
    fs::path ready;
    explicit Workspace(const std::string& id) : folder(fs::temp_directory_path() / ("axiom-rnw-codex-" + id)),
        ready(folder / "axiom-live.port") {
      if (!fs::create_directory(folder)) throw std::runtime_error("CODEX_START_FAILED");
    }
    ~Workspace() {
      std::error_code error;
      fs::remove(ready, error);
      fs::remove(folder, error);
    }
  };

  static unsigned short readPort(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::array<char, 6> bytes{};
    file.read(bytes.data(), bytes.size());
    const auto length = file.gcount();
    if (length < 1 || length > 5) return 0;
    unsigned short port = 0;
    const auto [end, error] = std::from_chars(bytes.data(), bytes.data() + length, port);
    return error == std::errc{} && end == bytes.data() + length ? port : 0;
  }

  std::string launch(const std::string& prompt, const std::string& liveToken, std::optional<Workspace>& workspace) {
    using namespace std::chrono;
    const auto codex = findCodex();
    if (codex.empty()) return "CODEX_NOT_FOUND";
    const auto tools = demoDirectory() / L"CodexLive";
    const auto entry = tools / L"dist/rnw-prompt-stdio.mjs";
    auto node = tools / L"node.exe";
    if (!fs::is_regular_file(node)) node = findExecutable(L"node.exe");
    if (node.empty() || !fs::is_regular_file(entry) || !fs::is_regular_file(tools / L"dist/live-rpc.js") ||
        !fs::is_regular_file(tools / L"dist/live-stdio.js") ||
        !fs::is_regular_file(tools / L"node_modules/@modelcontextprotocol/sdk/package.json") ||
        !fs::is_regular_file(tools / L"node_modules/zod/package.json")) return "CODEX_MISSING_RUNTIME";
    workspace.emplace(id);
    auto command = codexCommand(codex, node, entry, workspace->folder);
    auto environmentBlock = childEnvironment(liveToken);

    winrt::handle inputReader, inputWriter, outputReader, outputWriter;
    pipe(inputReader, inputWriter);
    pipe(outputReader, outputWriter);
    if (!SetHandleInformation(inputWriter.get(), HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(outputReader.get(), HANDLE_FLAG_INHERIT, 0)) return "CODEX_START_FAILED";
    std::array<HANDLE, 2> inherited{inputReader.get(), outputWriter.get()};
    LaunchAttributes attributes(inherited);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = inputReader.get();
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = outputWriter.get();
    startup.lpAttributeList = attributes.get();
    winrt::handle process;
    {
      std::lock_guard lock(mutex_);
      if (stopped_) return "CODEX_STOPPED";
      job_.attach(CreateJobObjectW(nullptr, nullptr));
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
      limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      if (!job_ || !SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return "CODEX_START_FAILED";
      PROCESS_INFORMATION child{};
      if (!CreateProcessW(codex.c_str(), command.data(), nullptr, nullptr, TRUE,
                         CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                         environmentBlock.data(), workspace->folder.c_str(), &startup.StartupInfo, &child))
        return "CODEX_START_FAILED";
      process.attach(child.hProcess);
      trace("started", child.dwProcessId);
      winrt::handle thread{child.hThread};
      if (!AssignProcessToJobObject(job_.get(), process.get())) {
        TerminateProcess(process.get(), 1);
        return "CODEX_START_FAILED";
      }
      if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) return "CODEX_START_FAILED";
    }
    inputReader.close();
    outputWriter.close();
    DWORD written = 0;
    if (!WriteFile(inputWriter.get(), prompt.data(), static_cast<DWORD>(prompt.size()), &written, nullptr) ||
        written != prompt.size()) return "CODEX_START_FAILED";
    inputWriter.close();

    const auto started = steady_clock::now();
    bool ready = false, loginRequired = false, network = false, limited = false, contextExceeded = false;
    bool firstRead = false, firstPatch = false, requestFailed = false, completed = false;
    std::string tail;
    for (;;) {
      // Match bounded fragments across pipe reads. Discard all text.
      DWORD available = 0;
      if (PeekNamedPipe(outputReader.get(), nullptr, 0, nullptr, &available, nullptr) && available) {
        char buffer[4096];
        DWORD read = 0;
        if (ReadFile(outputReader.get(), buffer, std::min<DWORD>(available, sizeof(buffer)), &read, nullptr)) {
          tail.append(buffer, read);
          loginRequired = loginRequired || tail.find("Not logged in") != std::string::npos ||
              tail.find("not logged in") != std::string::npos || tail.find("401 Unauthorized") != std::string::npos ||
              tail.find("refresh token") != std::string::npos;
          const auto contains = [&](std::string_view key) {return tail.find(key) != std::string::npos;};
          if (!firstRead && contains("\"tool\":\"live_read\"")) { trace("read-request"); firstRead = true; }
          if (!firstPatch && contains("\"tool\":\"live_patch")) { trace("patch-request"); firstPatch = true; }
          if (!requestFailed && contains("\"type\":\"turn.failed\"")) { trace("turn-failed"); requestFailed = true; }
          if (!completed && contains("\"type\":\"turn.completed\"")) { trace("turn-completed"); completed = true; }
          if (!network && (contains("stream disconnected") || contains("error sending request") ||
              contains("connection reset") || contains("connection was closed") || contains("Reconnecting...") ||
              contains("failed to connect") || contains("timed out"))) {
            network = true;
            trace("network-error");
          }
          if (!limited && (contains("usage limit") || contains("rate limit") || contains("429 Too Many Requests"))) {
            limited = true;
            trace("usage-limit");
          }
          if (!contextExceeded && (contains("context_length_exceeded") || contains("context window"))) {
            contextExceeded = true;
            trace("context-limit");
          }
          if (tail.size() > 128) tail.erase(0, tail.size() - 128);
        }
      }
      if (!ready) {
        if (const auto port = readPort(workspace->ready)) {
          std::lock_guard lock(mutex_);
          if (stopped_) return "CODEX_STOPPED";
          live_ = LoopbackConfig{port, liveToken};
          trace("mcp-ready", port);
          ready = true;
          changed_.notify_all();
        }
      }
      const DWORD wait = WaitForSingleObject(process.get(), available ? 0 : 40);
      if (wait == WAIT_OBJECT_0 && !available) {
        // A final turn event can arrive between the previous peek and process exit.
        if (PeekNamedPipe(outputReader.get(), nullptr, 0, nullptr, &available, nullptr) && available) continue;
        DWORD exitCode = 0;
        if (!GetExitCodeProcess(process.get(), &exitCode)) return "CODEX_START_FAILED";
        trace("exited", exitCode);
        if (exitCode == 0 && ready && completed && !requestFailed) return "done";
        if (loginRequired) return "CODEX_SIGN_IN_REQUIRED";
        if (limited) return "CODEX_LIMIT";
        if (contextExceeded) return "CODEX_CONTEXT";
        if (network) return "CODEX_NETWORK";
        return ready ? "CODEX_REQUEST_FAILED" : "CODEX_LIVE_UNAVAILABLE";
      }
      if (wait == WAIT_FAILED) return "CODEX_START_FAILED";
      const auto elapsed = steady_clock::now() - started;
      if ((!ready && elapsed > seconds(40)) || elapsed > minutes(5))
        return loginRequired ? "CODEX_SIGN_IN_REQUIRED" : "CODEX_TIMEOUT";
    }
  }

  mutable std::mutex mutex_;
  const ULONGLONG startTime_ = GetTickCount64();
  std::ofstream diagnostics_;
  std::condition_variable changed_;
  winrt::handle job_;
  std::optional<LoopbackConfig> live_;
  std::string result_;
  bool stopped_ = false;
};

}  // namespace AxiomDemoCodex
