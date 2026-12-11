#pragma once
#include "native_session.hpp"
#include <filesystem>
namespace canvas::sdk {
// Borrowed CAMetalLayer handles are retained by providers for the binding.
std::unique_ptr<NativeSessionPlatform> makeMetalNativePlatform(const NativeView&,
                                                              const std::filesystem::path&);
}
