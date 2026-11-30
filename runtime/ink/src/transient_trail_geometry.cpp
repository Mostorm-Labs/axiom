#include "canvas/ink/transient_trail_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace canvas::ink {
namespace {
FadingTrailPoint interpolate(const FadingTrailPoint& a, const FadingTrailPoint& b, double ratio) {
    const auto weight = static_cast<float>(ratio);
    return {std::lerp(a.x, b.x, ratio), std::lerp(a.y, b.y, ratio),
            std::lerp(a.width, b.width, weight), std::lerp(a.opacity, b.opacity, weight)};
}

double distance(const FadingTrailPoint& a, const FadingTrailPoint& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

void appendDistinct(std::vector<FadingTrailPoint>& points, const FadingTrailPoint& point) {
    if (!points.empty() && distance(points.back(), point) < 1e-5)
        points.back() = point;
    else
        points.push_back(point);
}
}

std::vector<FadingTrailPoint> tessellateFadingTrail(
    const FadingTrailPreview& trail, double pixelsPerUnit) {
    std::vector<FadingTrailPoint> knots;
    knots.reserve(trail.points.size());
    for (const auto& point : trail.points) appendDistinct(knots, point);
    if (knots.size() < 3 || trail.cornerReach <= 0) return knots;

    constexpr std::size_t kMaxPoints = 3072;
    constexpr double kTolerancePx = .3;
    const auto pointsPerCorner = (kMaxPoints - 2) / (knots.size() - 2);
    if (pointsPerCorner < 3) return knots;
    const auto maxSegments = static_cast<double>(std::min<std::size_t>(12, pointsPerCorner - 1));

    std::vector<FadingTrailPoint> curve;
    curve.reserve(std::min(kMaxPoints, knots.size() * 3));
    curve.push_back(knots.front());
    double incoming = distance(knots[0], knots[1]);
    for (std::size_t i = 1; i + 1 < knots.size(); ++i) {
        const auto& corner = knots[i];
        const double outgoing = distance(corner, knots[i + 1]);
        // Round inside this corner, leaving room for the next corner on the same edge.
        const double reach = std::min(trail.cornerReach, .45 * std::min(incoming, outgoing));
        const auto start = interpolate(corner, knots[i - 1], reach / incoming);
        const auto end = interpolate(corner, knots[i + 1], reach / outgoing);
        incoming = outgoing;
        const double deviationPx = .5 * distance(corner, interpolate(start, end, .5)) * pixelsPerUnit;
        if (deviationPx <= kTolerancePx || distance(start, end) <= .25 * reach) {
            // Keep subpixel bends and reversals on their original route.
            curve.push_back(corner);
            continue;
        }
        const auto segments = static_cast<std::size_t>(std::clamp(
            std::ceil(std::sqrt(deviationPx / kTolerancePx)), 2.0, maxSegments));
        appendDistinct(curve, start);
        for (std::size_t j = 1; j <= segments; ++j) {
            const double ratio = static_cast<double>(j) / segments;
            appendDistinct(curve, interpolate(interpolate(start, corner, ratio),
                interpolate(corner, end, ratio), ratio));
        }
    }
    appendDistinct(curve, knots.back());
    return curve;
}
} // namespace canvas::ink
