#include "draft/files.hpp"
#include "canvas/semantic/internal/sha256.hpp"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <memory>
#include <random>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace axiom::cli::draft {
namespace {
constexpr std::size_t limit = 8u * 1024u * 1024u;
[[noreturn]] void fail(const char* code) { throw std::runtime_error(code); }
struct Fd {
  int value;
  explicit Fd(int v) : value(v) {}
  ~Fd() { if (value >= 0) close(value); }
  Fd(const Fd&) = delete;
};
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
}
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
