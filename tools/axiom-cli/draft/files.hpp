#pragma once
#include <cstdint>
#include <string>
#ifdef _WIN32
#include "core/windows_io.hpp"
#endif

namespace axiom::cli::draft {
// A grant is fixed at startup. No tool accepts a path from a client.
class Files {
 public:
  Files(const std::string& directory, const std::string& target, const std::string& output);
  std::string read() const;
  void create_source(const std::string& bytes) const;
  void create_output(const std::string& bytes) const;
  static std::string version(const std::string& bytes);
 private:
#ifdef _WIN32
  windows::FileHandle open_directory() const;
  std::wstring directory_;
  FILE_ID_INFO directory_id_{};
#else
  int open_directory() const;
  std::string directory_;
  std::uint64_t device_, inode_;
#endif
  void create(const std::string& name, const std::string& bytes) const;
  std::string target_, output_;
};
}
