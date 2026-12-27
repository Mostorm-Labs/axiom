#pragma once

#include "session.hpp"

namespace canvas::sdk {

std::span<const std::uint8_t> startupFontBytes(std::string_view hash);
bool bindStartupFonts(runtime::RuntimeComposition&, bool alreadyConfigured = false);

class FontTransport final {
  public:
    Json call(runtime::RuntimeComposition&, const Json&, std::vector<std::uint8_t>);

  private:
    // A single bounded upload per Session for bridges carrying small byte arrays.
    foundation::ObjectId uploading_{};
    std::vector<std::uint8_t> upload_;
};

} // namespace canvas::sdk
