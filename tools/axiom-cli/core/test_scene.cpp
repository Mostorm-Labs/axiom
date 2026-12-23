#include "core/scene.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
using namespace axiom::cli::core;
static void require(bool value) { if (!value) std::abort(); }
template <typename F> static void rejects(F f, const char* code) {
  try { f(); } catch (const Error& e) { require(e.code == code); return; }
  std::abort();
}
int main() {
  auto scene = new_scene();
  validate_scene(scene);
  require(query_scene(scene).empty());
  rejects([] { parse(R"({"version":1,"version":1,"objects":[]})"); }, "DUPLICATE_KEY");
  rejects([&] { query_scene(scene, "bogus"); }, "INVALID_KIND");
  rejects([&] { patch_scene(scene, Json::array({{{"action","remove"},{"before",Json::object()}}})); }, "INVALID_CHANGE");
  require(patch_scene(scene, Json::array()) == scene);
  rejects([&] { render_scene(scene, Json::array({0,0,0,1})); }, "INVALID_BOUNDS");
#ifdef AXIOM_CLI_NATIVE
  const auto png = render_scene(scene, Json::array({0,0,16,12}));
  require(png.size() > 24 && png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0);
#else
  rejects([&] { render_scene(scene, Json::array({0,0,16,12})); }, "NATIVE_SDK_UNAVAILABLE");
#endif
  require(scene == new_scene());
  std::cout << "core ok\n";
}
