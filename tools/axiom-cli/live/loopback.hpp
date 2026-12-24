#pragma once
#include "registry.hpp"
#include <cstdint>
#include <memory>
#include <string>
namespace axiom::cli::live {
// Explicitly started listener only; binds 127.0.0.1, requires an exact Origin
// and an out-of-band token of at least 32 bytes. No credentials are logged.
class Loopback {
 public:
  Loopback(Registry& registry, std::uint16_t port, std::string origin, std::string token);
  ~Loopback();
  Loopback(const Loopback&) = delete;
  Loopback& operator=(const Loopback&) = delete;
  std::uint16_t port() const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
