#pragma once
#include <nlohmann/json.hpp>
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
std::string render_scene(const Json& scene, const Json& bounds, double scale = 1, const std::string& assets = "");
} // namespace axiom::cli::core
