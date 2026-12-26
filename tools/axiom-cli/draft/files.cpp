#include "draft/files.hpp"
#include "canvas/semantic/internal/sha256.hpp"

#include <stdexcept>
#ifdef _WIN32
#include <cstring>
#include <filesystem>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <memory>
#include <random>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace axiom::cli::draft {
namespace {
constexpr std::size_t limit = 8u * 1024u * 1024u;
[[noreturn]] void fail(const char* code) { throw std::runtime_error(code); }
#ifndef _WIN32
struct Fd {
  int value;
  explicit Fd(int v) : value(v) {}
  ~Fd() { if (value >= 0) close(value); }
  Fd(const Fd&) = delete;
};
#endif
bool valid_name(const std::string& name) {
  constexpr auto suffix = ".axiom.json";
  constexpr std::size_t n = 11;
  if (name.size() <= n || name.compare(name.size() - n, n, suffix) != 0) return false;
  for (std::size_t i = 0; i < name.size() - n; ++i) {
    char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  }
  return true;
}
#ifdef _WIN32
bool same_id(const FILE_ID_INFO& a, const FILE_ID_INFO& b) {
  return a.VolumeSerialNumber == b.VolumeSerialNumber &&
      std::memcmp(a.FileId.Identifier, b.FileId.Identifier, sizeof(a.FileId.Identifier)) == 0;
}

struct FileState {
  FILE_ID_INFO id;
  FILE_BASIC_INFO basic;
  FILE_STANDARD_INFO standard;
};

bool file_state(HANDLE file, FileState& state) {
  FILE_ATTRIBUTE_TAG_INFO attributes{};
  return GetFileType(file) == FILE_TYPE_DISK &&
      GetFileInformationByHandleEx(file, FileAttributeTagInfo, &attributes, sizeof(attributes)) &&
      !(attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
      GetFileInformationByHandleEx(file, FileIdInfo, &state.id, sizeof(state.id)) &&
      GetFileInformationByHandleEx(file, FileBasicInfo, &state.basic, sizeof(state.basic)) &&
      GetFileInformationByHandleEx(file, FileStandardInfo, &state.standard, sizeof(state.standard));
}

bool same_file_state(const FileState& a, const FileState& b) {
  return same_id(a.id, b.id) && a.standard.EndOfFile.QuadPart == b.standard.EndOfFile.QuadPart &&
      a.basic.LastWriteTime.QuadPart == b.basic.LastWriteTime.QuadPart &&
      a.basic.ChangeTime.QuadPart == b.basic.ChangeTime.QuadPart;
}
#else
bool same_file_state(const struct stat& a, const struct stat& b) {
#ifdef __APPLE__
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
      a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec &&
      a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
#else
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
      a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
      a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
#endif
}
#endif
}
#ifdef _WIN32
namespace win = axiom::cli::windows;

Files::Files(const std::string& directory, const std::string& target, const std::string& output)
    : target_(target), output_(output) {
  if (!valid_name(target) || (!output.empty() && !valid_name(output))) fail("INVALID_AUTHORIZATION");
  if (!output.empty() &&
      CompareStringOrdinal(win::wide(target).c_str(), -1, win::wide(output).c_str(), -1, TRUE) == CSTR_EQUAL)
    fail("INVALID_AUTHORIZATION");
  const auto path = win::wide(directory);
  if (!std::filesystem::path(path).is_absolute()) fail("INVALID_AUTHORIZATION");
  const auto dir = win::open_directory(path, true);
  if (!dir || !GetFileInformationByHandleEx(dir.get(), FileIdInfo, &directory_id_, sizeof(directory_id_)))
    fail("INVALID_AUTHORIZATION");
  directory_ = win::final_path(dir.get());
  if (directory_.empty()) fail("INVALID_AUTHORIZATION");
}

win::FileHandle Files::open_directory() const {
  auto dir = win::open_directory(directory_);
  FILE_ID_INFO id{};
  if (!dir || !GetFileInformationByHandleEx(dir.get(), FileIdInfo, &id, sizeof(id)) || !same_id(id, directory_id_))
    fail("AUTHORIZED_DIRECTORY_CHANGED");
  return dir;
}

std::string Files::read() const {
  const auto dir = open_directory();
  const auto name = win::wide(target_);
  const auto file = win::open_relative(dir.get(), name, FILE_READ_DATA | FILE_READ_ATTRIBUTES);
  if (!file) fail("FILE_READ_ERROR");
  FileState before{}, after{}, named{};
  if (!file_state(file.get(), before)) fail("INVALID_FILE");
  const auto size = before.standard.EndOfFile.QuadPart;
  if (size < 0 || static_cast<std::uint64_t>(size) > limit) fail("FILE_TOO_LARGE");
  std::string bytes;
  const auto result = win::read_bounded(file.get(), limit, bytes);
  if (result == win::ReadResult::too_large) fail("FILE_TOO_LARGE");
  if (result != win::ReadResult::ok) fail("FILE_READ_ERROR");
  const auto current = win::open_relative(dir.get(), name, FILE_READ_ATTRIBUTES);
  if (!current || !file_state(file.get(), after) || !file_state(current.get(), named) ||
      !same_file_state(before, after) || !same_file_state(after, named)) fail("SOURCE_CHANGED");
  const auto verify = open_directory();
  return bytes;
}

void Files::create(const std::string& name, const std::string& bytes) const {
  if (bytes.size() > limit) fail("FILE_TOO_LARGE");
  const auto dir = open_directory();
  win::PendingOutput output(dir.get(), L".axiom-mcp-");
  if (!output || !output.write_and_flush(bytes)) fail("FILE_WRITE_ERROR");
  const auto verify = open_directory();
  const auto result = output.publish(verify.get(), win::wide(name));
  if (win::already_exists(result)) fail("OUTPUT_EXISTS");
  if (result != ERROR_SUCCESS) fail("FILE_WRITE_ERROR");
}
#else
Files::Files(const std::string& directory, const std::string& target, const std::string& output)
    : target_(target), output_(output) {
  if (directory.empty() || directory[0] != '/' || !valid_name(target) ||
      (!output.empty() && (!valid_name(output) || output == target))) fail("INVALID_AUTHORIZATION");
  std::unique_ptr<char, decltype(&std::free)> resolved(realpath(directory.c_str(), nullptr), &std::free);
  if (!resolved) fail("INVALID_AUTHORIZATION");
  directory_ = resolved.get();
  Fd fd(open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
  struct stat info{};
  if (fd.value < 0 || fstat(fd.value, &info) || !S_ISDIR(info.st_mode)) fail("INVALID_AUTHORIZATION");
  device_ = info.st_dev; inode_ = info.st_ino;
}
int Files::open_directory() const {
  int fd = open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) fail("AUTHORIZED_DIRECTORY_CHANGED");
  struct stat info{};
  if (fstat(fd, &info) || !S_ISDIR(info.st_mode) || std::uint64_t(info.st_dev) != device_ || std::uint64_t(info.st_ino) != inode_) {
    close(fd); fail("AUTHORIZED_DIRECTORY_CHANGED");
  }
  return fd;
}
std::string Files::read() const {
  Fd dir(open_directory());
  Fd fd(openat(dir.value, target_.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
  if (fd.value < 0) fail("FILE_READ_ERROR");
  struct stat before{}, after{}, named{};
  if (fstat(fd.value, &before) || !S_ISREG(before.st_mode)) fail("INVALID_FILE");
  if (before.st_size < 0 || std::uint64_t(before.st_size) > limit) fail("FILE_TOO_LARGE");
  std::string bytes; char buffer[16384];
  for (;;) {
    auto n = ::read(fd.value, buffer, sizeof(buffer));
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) fail("FILE_READ_ERROR");
    if (!n) break;
    if (bytes.size() + std::size_t(n) > limit) fail("FILE_TOO_LARGE");
    bytes.append(buffer, std::size_t(n));
  }
  if (fstat(fd.value, &after) || fstatat(dir.value, target_.c_str(), &named, AT_SYMLINK_NOFOLLOW) ||
      !same_file_state(before, after) || !same_file_state(after, named)) fail("SOURCE_CHANGED");
  Fd verify(open_directory());
  return bytes;
}
void Files::create(const std::string& name, const std::string& bytes) const {
  if (bytes.size() > limit) fail("FILE_TOO_LARGE");
  Fd dir(open_directory());
  std::random_device random;
  std::string temp;
  int raw = -1;
  for (int i = 0; i < 100; ++i) {
    temp = ".axiom-mcp-" + std::to_string(random()) + "-" + std::to_string(random());
    raw = openat(dir.value, temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (raw >= 0 || errno != EEXIST) break;
  }
  if (raw < 0) fail("FILE_WRITE_ERROR");
  Fd fd(raw);
  struct Cleanup { int dir; const std::string& name; ~Cleanup() { unlinkat(dir, name.c_str(), 0); } } cleanup{dir.value, temp};
  std::size_t pos = 0;
  while (pos < bytes.size()) {
    auto n = write(fd.value, bytes.data() + pos, bytes.size() - pos);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) fail("FILE_WRITE_ERROR");
    pos += std::size_t(n);
  }
  if (fsync(fd.value)) fail("FILE_WRITE_ERROR");
  if (close(fd.value)) { fd.value = -1; fail("FILE_WRITE_ERROR"); }
  fd.value = -1;
  Fd verify(open_directory());
  if (linkat(dir.value, temp.c_str(), dir.value, name.c_str(), 0)) {
    if (errno == EEXIST) fail("OUTPUT_EXISTS");
    fail("FILE_WRITE_ERROR");
  }
}
#endif
void Files::create_source(const std::string& bytes) const { create(target_, bytes); }
void Files::create_output(const std::string& bytes) const {
  if (output_.empty()) fail("OUTPUT_NOT_AUTHORIZED");
  create(output_, bytes);
}
std::string Files::version(const std::string& bytes) {
  auto digest = canvas::semantic::internal::sha256({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
  static constexpr char hex[] = "0123456789abcdef";
  std::string result; result.reserve(64);
  for (auto b : digest) { result += hex[b >> 4]; result += hex[b & 15]; }
  return result;
}
}
