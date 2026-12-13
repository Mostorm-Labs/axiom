#pragma once
#include <filesystem>
namespace canvas::runtime {class RuntimeCompositionCore;}
namespace canvas::platform {
inline bool bindHostTextFonts(runtime::RuntimeCompositionCore&,const std::filesystem::path&,const std::filesystem::path&){return false;}
}
