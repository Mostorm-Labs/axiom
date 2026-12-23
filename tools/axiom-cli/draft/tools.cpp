#include "draft/tools.hpp"
#include "draft/files.hpp"
#include "core/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>

namespace axiom::cli::draft {
using Json = nlohmann::json;
namespace {
Json text_result(const Json& value) {
  return {{"content", Json::array({{{"type", "text"}, {"text", value.dump()}}})}};
}
Json error_result(const std::string& code) {
  return {{"isError", true}, {"content", Json::array({{{"type", "text"}, {"text", code}}})}};
}
[[noreturn]] void reject(const char* code) { throw std::runtime_error(code); }
void object_args(const Json& a) { if (!a.is_object()) reject("INVALID_ARGUMENTS"); }
std::string base64(const std::string& bytes) {
  static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const auto a = static_cast<unsigned char>(bytes[i]);
    const auto b = i + 1 < bytes.size() ? static_cast<unsigned char>(bytes[i + 1]) : 0;
    const auto c = i + 2 < bytes.size() ? static_cast<unsigned char>(bytes[i + 2]) : 0;
    out.push_back(alphabet[a >> 2]); out.push_back(alphabet[((a & 3) << 4) | (b >> 4)]);
    out.push_back(i + 1 < bytes.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=');
    out.push_back(i + 2 < bytes.size() ? alphabet[c & 63] : '=');
  }
  return out;
}
std::uint32_t be32(const std::string& s, std::size_t p) {
  std::uint32_t n = 0;
  for (std::size_t i = 0; i < 4; ++i) n = (n << 8) | static_cast<unsigned char>(s[p + i]);
  return n;
}
Json schema(Json properties, Json required = Json::array()) {
  return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}};
}
}
Tools::Tools() {
  // Opaque revisions are unique across instances as well as across new_board.
  std::random_device source;
  std::ostringstream out;
  for (int i = 0; i < 8; ++i) out << std::hex << source() << '-';
  nonce_ = out.str();
}
Tools::Tools(const std::string& directory, const std::string& target, const std::string& output) : Tools() {
  files_ = std::make_unique<Files>(directory, target, output);
}
Tools::~Tools() = default;
void Tools::fresh_revision() {
  if (next_ == std::numeric_limits<std::uint64_t>::max()) reject("REVISION_EXHAUSTED");
  revision_ = nonce_ + std::to_string(++next_);
}
Json Tools::list_tools() const {
  return Json::array({
    {{"name", "create_board"}, {"description", "Create the explicitly granted target as an empty file; never replace."}, {"inputSchema", schema(Json::object())}},
    {{"name", "query_board"}, {"description", "Read and validate the explicitly granted target file."}, {"inputSchema", schema({{"id", {{"type", "string"}}}})}},
    {{"name", "new_board"}, {"description", "Start a new in-memory Scene JSON draft."}, {"inputSchema", schema(Json::object())}},
    {{"name", "open_board"}, {"description", "Read the authorized target into a new in-memory draft."}, {"inputSchema", schema(Json::object())}},
    {{"name", "check_source"}, {"description", "Compare the authorized source file bytes with the version returned by open_board; this is not an atomic replacement lease."}, {"inputSchema", schema({{"sourceVersion", {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}}}, Json::array({"sourceVersion"}))}},
    {{"name", "query_draft"}, {"description", "Read the in-memory draft, optionally filtered by object ID."}, {"inputSchema", schema({{"id", {{"type", "string"}}}})}},
    {{"name", "patch_board"}, {"description", "Atomically edit the draft using its current revision and complete before values."}, {"inputSchema", schema({{"revision", {{"type", "string"}}}, {"changes", {{"type", "array"}, {"maxItems", 4096}, {"items", Json::object()}}}}, Json::array({"revision", "changes"}))}},
    {{"name", "save_as"}, {"description", "Write the draft to the separately authorized output name, only if it does not exist."}, {"inputSchema", schema({{"revision", {{"type", "string"}}}}, Json::array({"revision"}))}},
    {{"name", "render_draft"}, {"description", "Render an isolated draft snapshot as PNG without modifying the draft."}, {"inputSchema", schema({{"bounds", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 4}, {"maxItems", 4}}}, {"scale", {{"type", "number"}, {"exclusiveMinimum", 0}}}}, Json::array({"bounds"}))}}
  });
}
Json Tools::call_tool(const std::string& name, const Json& args) {
  try { return invoke(name, args); }
  catch (const core::Error& e) { return error_result(e.code); }
  catch (const std::exception& e) { return error_result(e.what()); }
}
Json Tools::invoke(const std::string& name, const Json& args) {
  object_args(args);
  if (name == "create_board" || name == "query_board" || name == "open_board" || name == "check_source") {
    if (!files_) reject("FILE_ACCESS_NOT_AUTHORIZED");
    if (name == "create_board") {
      files_->create_source("{\"version\":1,\"objects\":[]}\n");
      return text_result({{"status", "saved"}});
    }
    if (name == "check_source") {
      if (!args.contains("sourceVersion") || !args["sourceVersion"].is_string()) reject("INVALID_ARGUMENTS");
      const auto requested = args["sourceVersion"].get<std::string>();
      if (requested.size() != 64 || requested.find_first_not_of("0123456789abcdef") != std::string::npos) reject("INVALID_ARGUMENTS");
    }
    if (name == "query_board" && args.contains("id") && !args["id"].is_string()) reject("INVALID_ARGUMENTS");
    const auto bytes = files_->read();
    Json loaded = core::parse(bytes);
    core::validate_scene(loaded);
    if (name == "check_source") {
      const auto current = Files::version(bytes);
      return text_result({{"matches", current == args["sourceVersion"].get<std::string>()}, {"sourceVersion", current}});
    }
    if (name == "query_board") {
      if (args.contains("id")) {
        Json filtered = Json::array();
        for (const auto& object : loaded["objects"]) if (object["id"] == args["id"]) filtered.push_back(object);
        loaded["objects"] = std::move(filtered);
      }
      return text_result(loaded);
    }
    const auto source_version = Files::version(bytes);
    fresh_revision(); render_session_.reset(); scene_ = std::move(loaded);
    return text_result({{"scene", scene_}, {"revision", revision_}, {"sourceVersion", source_version}});
  }
  if (name == "new_board") {
    Json candidate = core::new_scene();
    fresh_revision(); render_session_.reset(); scene_ = std::move(candidate);
    return text_result({{"scene", scene_}, {"revision", revision_}});
  }
  if (name != "query_draft" && name != "patch_board" && name != "render_draft" && name != "save_as") reject("UNKNOWN_TOOL");
  if (scene_.is_null()) reject("NO_OPEN_BOARD");
  if (name == "save_as") {
    if (!args.contains("revision") || !args["revision"].is_string()) reject("INVALID_ARGUMENTS");
    if (args["revision"] != revision_) reject("STALE");
    if (!files_) reject("OUTPUT_NOT_AUTHORIZED");
    files_->create_output(scene_.dump(2) + "\n");
    return text_result({{"status", "saved"}});
  }
  if (name == "query_draft") {
    Json result = scene_;
    if (args.contains("id")) {
      if (!args["id"].is_string()) reject("INVALID_ARGUMENTS");
      Json filtered = Json::array();
      for (const auto& object : scene_["objects"]) if (object["id"] == args["id"]) filtered.push_back(object);
      result["objects"] = std::move(filtered);
    }
    return text_result({{"scene", result}, {"revision", revision_}});
  }
  if (name == "patch_board") {
    if (!args.contains("revision") || !args["revision"].is_string() || !args.contains("changes") || !args["changes"].is_array() || args["changes"].size() > 4096) reject("INVALID_ARGUMENTS");
    if (args["revision"] != revision_) reject("STALE");
    Json candidate = scene_, results = Json::array(); bool changed = false;
    auto& objects = candidate["objects"];
    for (const auto& change : args["changes"]) {
      if (!change.is_object() || !change.contains("action") || !change["action"].is_string()) reject("INVALID_PATCH");
      const auto action = change["action"].get<std::string>();
      if (action != "add" && action != "update" && action != "remove") reject("INVALID_PATCH");
      const char* key = action == "add" ? "after" : "before";
      if (!change.contains(key) || !change[key].is_object() || !change[key].contains("id") || !change[key]["id"].is_string()) reject("INVALID_PATCH");
      const auto& wanted = change[key];
      if (action == "update" && (!change.contains("after") || !change["after"].is_object() || !change["after"].contains("id") || change["after"]["id"] != wanted["id"])) reject("INVALID_PATCH");
      auto it = std::find_if(objects.begin(), objects.end(), [&](const Json& o) { return o["id"] == wanted["id"]; });
      std::string status;
      if (action == "add") {
        if (it != objects.end()) { if (*it != change["after"]) reject("CONFLICT"); status = "alreadyApplied"; }
        else { objects.push_back(change["after"]); status = "applied"; }
      } else if (it == objects.end()) {
        if (action != "remove") reject("CONFLICT"); status = "alreadyAbsent";
      } else if (action == "update" && *it == change["after"]) status = "alreadyApplied";
      else {
        if (*it != wanted) reject("CONFLICT");
        if (action == "remove") objects.erase(it); else *it = change["after"];
        status = "applied";
      }
      if (status == "applied") changed = true;
      results.push_back({{"id", wanted["id"]}, {"status", status}});
    }
    core::validate_scene(candidate);
    if (changed) { fresh_revision(); scene_ = std::move(candidate); }
    return text_result({{"revision", revision_}, {"results", results}});
  }
  if (!args.contains("bounds") || !args["bounds"].is_array() || args["bounds"].size() != 4) reject("INVALID_BOUNDS");
  std::array<double, 4> bounds{};
  for (std::size_t i = 0; i < 4; ++i) {
    if (!args["bounds"][i].is_number()) reject("INVALID_BOUNDS");
    bounds[i] = args["bounds"][i].get<double>();
    if (!std::isfinite(bounds[i])) reject("INVALID_BOUNDS");
  }
  if (bounds[2] <= bounds[0] || bounds[3] <= bounds[1]) reject("INVALID_BOUNDS");
  if (args.contains("scale") && !args["scale"].is_number()) reject("INVALID_SCALE");
  double scale = args.value("scale", 1.0);
  if (!std::isfinite(scale) || scale <= 0) reject("INVALID_SCALE");
  auto rendered = render_session_.render(scene_, args["bounds"], scale);
  const auto& png = rendered.png;
  if (png.size() < 24 || png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) != 0 || png.compare(12, 4, "IHDR") != 0 || be32(png, 8) != 13 || !be32(png, 16) || !be32(png, 20)) { render_session_.reset(); reject("SDK_INVALID_PNG"); }
  Json result = text_result({{"revision", revision_}, {"runtimeGeneration", rendered.runtime_generation}, {"width", be32(png, 16)}, {"height", be32(png, 20)}, {"mimeType", "image/png"}});
  result["content"].push_back({{"type", "image"}, {"mimeType", "image/png"}, {"data", base64(png)}});
  return result;
}
}
