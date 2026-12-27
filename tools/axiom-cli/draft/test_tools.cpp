#undef NDEBUG
#include "draft/tools.hpp"
#include "core/scene.hpp"
#include <cassert>
#include <stdexcept>

// Minimal fake core lets the draft contract be tested independently of the SDK.
namespace axiom::cli::core {
Json parse(const std::string& data) { return Json::parse(data); }
Json new_scene() { return {{"version", 1}, {"objects", Json::array()}}; }
void validate_scene(const Json& scene) {
  for (const auto& o : scene.at("objects")) if (!o.contains("kind")) throw std::runtime_error("INVALID_OBJECT");
}
std::string render_scene(const Json&, const Json&, double, const std::string&) {
  return std::string("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\0\x20\0\0\0\x10", 24);
}
}
using axiom::cli::draft::Tools;
using Json = nlohmann::json;
Json value(const Json& r) { return Json::parse(r.at("content")[0].at("text").get<std::string>()); }
bool failed(const Json& r) { return r.value("isError", false); }
int main() {
  Tools tools;
  assert(failed(tools.call_tool("query_draft", Json::object())));
  auto initial = value(tools.call_tool("new_board", Json::object()));
  Json a = {{"id", "a"}, {"kind", "shape"}, {"value", 1}};
  Json b = {{"id", "b"}, {"kind", "text"}, {"value", 2}};
  Json changes = Json::array({{{"action", "add"}, {"after", a}}, {{"action", "add"}, {"after", b}}});
  auto applied = value(tools.call_tool("patch_board", {{"revision", initial["revision"]}, {"changes", changes}}));
  assert(applied["revision"] != initial["revision"] && applied["results"].size() == 2);
  auto before = value(tools.call_tool("query_draft", Json::object()));
  assert(failed(tools.call_tool("patch_board", {{"revision", initial["revision"]}, {"changes", changes}})));
  Json bad = a; bad["value"] = 9;
  Json after = a; after["value"] = 3;
  assert(failed(tools.call_tool("patch_board", {{"revision", before["revision"]}, {"changes", Json::array({{{"action", "update"}, {"before", a}, {"after", after}}, {{"action", "remove"}, {"before", bad}}})}})));
  assert(value(tools.call_tool("query_draft", Json::object())) == before);
  auto idem = value(tools.call_tool("patch_board", {{"revision", before["revision"]}, {"changes", changes}}));
  assert(idem["revision"] == before["revision"] && idem["results"][0]["status"] == "alreadyApplied");
  assert(failed(tools.call_tool("patch_board", {{"revision", before["revision"]}, {"changes", Json::array({{{"action", "add"}, {"after", {{"id", "invalid"}}}}})}})));
  assert(value(tools.call_tool("query_draft", Json::object())) == before);
  Json absent = {{"id", "missing"}};
  auto no_op = value(tools.call_tool("patch_board", {{"revision", before["revision"]}, {"changes", Json::array({{{"action", "remove"}, {"before", absent}}})}}));
  assert(no_op["revision"] == before["revision"] && no_op["results"][0]["status"] == "alreadyAbsent");
  assert(value(tools.call_tool("query_draft", {{"id", "b"}}))["scene"]["objects"] == Json::array({b}));
  assert(failed(tools.call_tool("render_draft", {{"bounds", Json::array({0, 0, 0, 16})}})));
  auto image = tools.call_tool("render_draft", {{"bounds", Json::array({0, 0, 32, 16})}});
  assert(!failed(image) && value(image)["width"] == 32 && value(image)["height"] == 16);
  assert(image["content"][1]["type"] == "image" && image["content"][1]["data"] == "iVBORw0KGgoAAAANSUhEUgAAACAAAAAQ");
  assert(value(tools.call_tool("query_draft", Json::object())) == before);
  auto next = value(tools.call_tool("new_board", Json::object()));
  assert(next["revision"] != before["revision"]);
}
