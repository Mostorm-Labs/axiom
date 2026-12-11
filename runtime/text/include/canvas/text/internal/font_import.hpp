#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace canvas::text::internal {
// Inspect a single SFNT face using the same regular face required by the editor.
[[nodiscard]] std::optional<std::string> inspectImportFont(std::span<const std::uint8_t> bytes);
}
