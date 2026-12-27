#pragma once

#include "canvas/scene/scene_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace canvas {

struct SceneQuery final {
    WorldRect worldRect;
};

struct SceneQueryDiagnostics final {
    std::uint64_t candidatesExamined = 0;
    std::uint64_t visibleRecords = 0;
};

struct SceneQueryResult final {
    SceneRevision revision;
    std::vector<ObjectId> backToFront;
    SceneQueryDiagnostics diagnostics;
};

enum class HitTestKindMask : std::uint32_t {
    kNone = 0,
    kShape = 1U << 0U,
    kImage = 1U << 1U,
    kVectorPath = 1U << 2U,
    kRichText = 1U << 3U,
    kVectorStroke = 1U << 4U,
    kDabStroke = 1U << 5U,
    kConnector = 1U << 6U,
    kSticky = 1U << 7U,
    kSection = 1U << 8U,
    kFrame = 1U << 9U,
    kAll = 0x3ff,
};

struct HitTestFilter final {
    HitTestKindMask kinds = HitTestKindMask::kAll;
    bool includeLocked = false;
};

struct HitTestRequest final {
    WorldPoint worldPoint;
    float tolerance = 0.0F;
    HitTestFilter filter;
    std::size_t maximumResults = 1U;
    // Point selection refines ink at the display pixel; other queries use their common tolerance.
    std::optional<float> inkTolerance = std::nullopt;
};

struct HitTestDiagnostics final {
    std::uint64_t candidatesExamined = 0;
    std::uint64_t candidatesReturned = 0;
    std::uint64_t candidatesAfterFilter = 0;
    std::uint64_t preciseTests = 0;
    std::uint64_t preciseHits = 0;
};

struct HitTestResult final {
    SceneRevision revision;
    std::vector<ObjectId> frontToBack;
    HitTestDiagnostics diagnostics;
};

} // namespace canvas
