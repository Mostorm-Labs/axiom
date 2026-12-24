#pragma once
#include <nlohmann/json.hpp>
#include <memory>
#include <stdexcept>
#include <string>
namespace axiom::cli::core {
using Json = nlohmann::json;
struct Error : std::runtime_error {
  int status;
  std::string code;
  Json details;
  Error(int status, std::string code, Json details = Json::object());
};
// Values and returned bytes are owned by the caller. Calls are synchronous;
// native operations must be made on the SDK initialization owner thread.
Json parse(const std::string& data);
Json new_scene();
void validate_scene(const Json& scene);
Json query_scene(const Json& scene, const std::string& kind = "", const std::string& object_id = "");
Json patch_scene(const Json& scene, const Json& changes);
// A connection-owned, bounded render cache. Construct, use and destroy on the
// same SDK owner thread; no native handle or Runtime object crosses this API.
struct RenderResult { std::string png; std::string runtime_generation; };
class RenderSession {
 public:
  RenderSession();
  ~RenderSession();
  RenderSession(const RenderSession&) = delete;
  RenderSession& operator=(const RenderSession&) = delete;
  RenderResult render(const Json& scene, const Json& bounds, double scale = 1,
                      const std::string& assets = "");
  void reset();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
std::string render_scene(const Json& scene, const Json& bounds, double scale = 1, const std::string& assets = "");
} // namespace axiom::cli::core
