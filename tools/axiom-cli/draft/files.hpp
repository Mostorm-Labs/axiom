#pragma once
#include <cstdint>
#include <string>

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
  int open_directory() const;
  void create(const std::string& name, const std::string& bytes) const;
  std::string directory_, target_, output_;
  std::uint64_t device_, inode_;
};
}
