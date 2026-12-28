#undef NDEBUG
#include "draft/tools.hpp"
#include <cassert>
#include <fstream>
#include <iostream>

using Json = nlohmann::json;
Json value(const Json& result) { return Json::parse(result.at("content")[0].at("text").get<std::string>()); }
int main(int argc, char** argv) {
  assert(argc == 2);
  std::ifstream input(argv[1]); Json scene; input >> scene;
  axiom::cli::draft::Tools tools;
  auto initial = value(tools.call_tool("new_board", Json::object()));
  Json changes = Json::array();
  for (const auto& object : scene.at("objects")) changes.push_back({{"action", "add"}, {"after", object}});
  auto patch = tools.call_tool("patch_board", {{"revision", initial["revision"]}, {"changes", changes}});
  if (patch.value("isError", false)) { std::cerr << patch.dump() << '\n'; return 1; }
  auto before = value(tools.call_tool("query_draft", Json::object()));
  auto image = tools.call_tool("render_draft", {{"bounds", Json::array({0, 0, 300, 150})}});
  if (image.value("isError", false)) { std::cerr << image.dump() << '\n'; return 1; }
  assert(value(image)["revision"] == before["revision"] && value(image)["width"] == 300 && value(image)["height"] == 150);
  assert(image["content"][1]["mimeType"] == "image/png");
  assert(value(tools.call_tool("query_draft", Json::object())) == before);
}
