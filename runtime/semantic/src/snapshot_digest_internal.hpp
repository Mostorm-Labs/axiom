#pragma once

#include <array>
#include <cstdint>
#include <optional>

#if defined(CANVAS_SEMANTIC_PROTOBUF)
namespace auditoryworks::axiom::v1 { class DocumentSnapshot; }
namespace canvas::semantic::internal {

// Computes a digest over a wire value only; this does not validate or admit a
// snapshot. Callers must enforce version, capability and graph requirements.
[[nodiscard]] std::optional<std::array<std::uint8_t, 32>> snapshotDigest(
    const auditoryworks::axiom::v1::DocumentSnapshot&, bool checkpoint);

} // namespace canvas::semantic::internal
#endif
