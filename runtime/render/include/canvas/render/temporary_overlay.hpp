#pragma once
#include "canvas/semantic/semantic_geometry.hpp"
#include "canvas/render/internal/temporary_outline.hpp"
#include "canvas/semantic/object_record.hpp"
#include "canvas/foundation/object_id.hpp"
#include <optional>
#include <cstdint>
#include <memory>
#include <vector>

namespace canvas::text { struct TextLayoutSnapshot; }
namespace canvas::render {
// A local contour and its object-to-world transform, private to presentation.
struct TemporaryContour final {
    semantic::VectorPathGeometry path;
    semantic::Transform2D transform;
    double ovalWidth = 0, ovalHeight = 0;
    std::shared_ptr<const internal::TemporaryNativeOutline> nativeOutline;
};
// Viewport-only presentation values; never included in the canonical plan.
struct TemporaryBounds final {
    double left, top, right, bottom;
    std::uint32_t color;
    bool cursor = false;
    std::shared_ptr<const text::TextLayoutSnapshot> label;
    std::shared_ptr<const TemporaryContour> contour = {};
    std::optional<foundation::ObjectId> target = std::nullopt;
    std::uint32_t lane = 0;
};
using TemporaryBoundsList = std::vector<TemporaryBounds>;
} // namespace canvas::render
