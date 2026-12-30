#pragma once
#include "canvas/semantic/erase_mask.hpp"
#include "canvas/semantic/operation_payload.hpp"
#include <utility>
#include "canvas/foundation/world_geometry.hpp"
#include <algorithm>
#include <span>
#include <optional>
#include <cmath>
#include <limits>
namespace canvas::interaction {
// initializer_list elements are const. Move the owned segments directly into
// the one record instead of deep-copying them again for every target.
inline semantic::EraseMaskAddItem singleEraseHit(foundation::ObjectId id, semantic::EraseMaskGeometry geometry) {
    semantic::EraseMaskAddItem item{id, {}};
    item.masks.push_back({{}, std::move(geometry)});
    return item;
}

inline std::size_t compactAxisAlignedEraseTrace(std::span<foundation::WorldPoint> trace) noexcept {
    const auto between = [](auto a, auto b, auto c) {
        return (a <= b && b <= c) || (a >= b && b >= c);
    };
    std::size_t kept = 0;
    for (const auto point : trace) {
        if (kept >= 2) {
            const auto& a = trace[kept - 2];
            const auto& b = trace[kept - 1];
            if ((a.x == b.x && b.x == point.x && between(a.y,b.y,point.y)) ||
                            (a.y == b.y && b.y == point.y && between(a.x,b.x,point.x))) --kept;
        }
        trace[kept++] = point;
    }
    return kept;
}

inline semantic::EraseCubicSegment partialEraseWorldSegment(
    foundation::WorldPoint a, foundation::WorldPoint b, double radius) noexcept {
    return {{{a.x, a.y}, radius}, {{b.x, b.y}, radius},
            {a.x + (b.x - a.x) / 3.0F, a.y + (b.y - a.y) / 3.0F},
            {a.x + (b.x - a.x) * 2.0F / 3.0F, a.y + (b.y - a.y) * 2.0F / 3.0F}};
}

inline std::optional<foundation::WorldRect> partialEraseWorldHull(std::span<const foundation::WorldPoint> trace,
                                                     double radius) noexcept {
 if (trace.empty() || !std::isfinite(radius) || radius <= 0) return {};
 double left=trace.front().x, top=trace.front().y, right=left, bottom=top;
 for (std::size_t i=1; i<trace.size(); ++i) {
  const auto segment = partialEraseWorldSegment(trace[i-1], trace[i], radius);
  for (const auto point : {segment.p0.position, segment.p1.position, segment.control1, segment.control2}) {
   if (!std::isfinite(point.x) || !std::isfinite(point.y)) return {};
   left=std::min(left,point.x); top=std::min(top,point.y);
   right=std::max(right,point.x); bottom=std::max(bottom,point.y);
  }
 }
 const auto infinity=std::numeric_limits<float>::infinity();
 const foundation::WorldRect bounds{std::nextafter(float(left-radius),-infinity),
                                    std::nextafter(float(top-radius),-infinity),
                                    std::nextafter(float(right+radius),infinity),
                                    std::nextafter(float(bottom+radius),infinity)};
 return bounds.isFiniteAndOrdered() ? std::optional{bounds} : std::nullopt;
}

inline std::optional<double> partialEraseSimilarityScale(const semantic::Transform2D& t) {
    const double x = std::hypot(t.a,t.b), y = std::hypot(t.c,t.d), scale = std::max(x,y);
    if (std::isfinite(x) && std::isfinite(y) && scale > 0 && std::abs(x-y) <= 1e-12 * scale &&
        std::abs((t.a/scale)*(t.c/scale) + (t.b/scale)*(t.d/scale)) <= 1e-12)
        return x;
    return {};
}
inline std::optional<semantic::EraseCubicSegment> partialEraseSimilaritySegment(
    foundation::WorldPoint a,foundation::WorldPoint b,const semantic::Transform2D& transform,double radius){
 const double determinant=transform.a*transform.d-transform.b*transform.c;
 const double scale=std::hypot(transform.a,transform.b);
 if(!std::isfinite(determinant)||determinant==0||!std::isfinite(scale)||scale==0)return {};
 const auto local=[&](semantic::Vec2 point){const auto x=point.x-transform.tx,y=point.y-transform.ty;return semantic::Vec2{(transform.d*x-transform.c*y)/determinant,(transform.a*y-transform.b*x)/determinant};};
 const auto world = partialEraseWorldSegment(a, b, radius);
 return semantic::EraseCubicSegment{{local(world.p0.position),radius/scale},{local(world.p1.position),radius/scale},
                                    local(world.control1),local(world.control2)};
}
// A single-point tap is a placeholder, not a prefix of the first drag.
// The caller owns an append-only world trace and an unchanged similarity pose.
inline bool extendPartialEraseSweep(semantic::SweptCircleMask& sweep,
                                   std::span<const foundation::WorldPoint> trace,
                                   std::size_t previousSamples,
                                   const semantic::Transform2D& pose, double radius) {
    if (trace.empty() || trace.size() < previousSamples) return false;
    if (previousSamples == trace.size()) return true;
    if (trace.size() == 1) {
        const auto tap = partialEraseSimilaritySegment(trace.front(), trace.front(), pose, radius);
        if (!tap) return false;
        sweep.segments.push_back(*tap);
        return true;
    }
    if (previousSamples == 1) sweep.segments.clear();
    for (auto i = std::max<std::size_t>(previousSamples, 1); i < trace.size(); ++i) {
        const auto segment = partialEraseSimilaritySegment(trace[i-1], trace[i], pose, radius);
        if (!segment) return false;
        sweep.segments.push_back(*segment);
    }
    return true;
}

// Same local mask for live presentation and the canonical AddEraseMasks commit.
inline std::optional<semantic::EraseMaskGeometry> partialEraseGeometry(
    std::span<const foundation::WorldPoint> trace, const semantic::Transform2D& transform, double radius) {
    if(trace.empty())return std::nullopt;
      const double determinant = transform.a * transform.d - transform.b * transform.c;
      if (!std::isfinite(determinant) || determinant == 0.0) return std::nullopt;
      const auto localPoint = [&](const semantic::Vec2& point) {
        const double x = point.x - transform.tx;
        const double y = point.y - transform.ty;
        return semantic::Vec2{(transform.d * x - transform.c * y) / determinant,
                              (transform.a * y - transform.b * x) / determinant};
      };
      // EraseMaskGeometry is object-local. The retained trace and preview
      // are world-space; convert at this operation construction boundary.
      semantic::EraseMaskGeometry geometry;
      if (const auto scale = partialEraseSimilarityScale(transform)) {
        semantic::SweptCircleMask swept;
        swept.segments.reserve(std::max<std::size_t>(1, trace.size() - 1));
        for (std::size_t i = 1; i < trace.size(); ++i) {
          swept.segments.push_back(partialEraseWorldSegment(trace[i - 1U], trace[i], radius));
        }
        if (swept.segments.empty()) {
          swept.segments.push_back(partialEraseWorldSegment(trace.front(), trace.front(), radius));
        }
        for (auto& segment : swept.segments) {
          segment.p0.position = localPoint(segment.p0.position);
          segment.p1.position = localPoint(segment.p1.position);
          segment.control1 = localPoint(segment.control1);
          segment.control2 = localPoint(segment.control2);
          segment.p0.radius /= *scale;
          segment.p1.radius /= *scale;
        }
        geometry = std::move(swept);
      } else {
        // A world circle is an ellipse in a nonuniformly scaled/sheared
        // object's local space. Use the existing FilledPathMask variant for
        // the inverse-mapped union of round caps and connecting rectangles.
        // Never approximate it with a single local radius.
        semantic::FilledPathMask filled;
        auto& commands = filled.path.commands;
        commands.reserve(6 * trace.size() + 5 * (trace.size() - 1));
        constexpr double kCircleControl = 0.5522847498307936;
        for (const auto& point : trace) {
          const double x = point.x, y = point.y;
          const double k = radius * kCircleControl;
          commands.push_back(semantic::MoveTo{localPoint({x + radius, y})});
          commands.push_back(semantic::CubicTo{localPoint({x + radius, y + k}),
              localPoint({x + k, y + radius}), localPoint({x, y + radius})});
          commands.push_back(semantic::CubicTo{localPoint({x - k, y + radius}),
              localPoint({x - radius, y + k}), localPoint({x - radius, y})});
          commands.push_back(semantic::CubicTo{localPoint({x - radius, y - k}),
              localPoint({x - k, y - radius}), localPoint({x, y - radius})});
          commands.push_back(semantic::CubicTo{localPoint({x + k, y - radius}),
              localPoint({x + radius, y - k}), localPoint({x + radius, y})});
          commands.push_back(semantic::ClosePath{});
        }
        for (std::size_t i = 1; i < trace.size(); ++i) {
          const auto& a = trace[i - 1U];
          const auto& b = trace[i];
          const double dx = static_cast<double>(b.x) - a.x;
          const double dy = static_cast<double>(b.y) - a.y;
          const double length = std::hypot(dx, dy);
          if (length == 0.0) continue;
          const double nx = -dy * radius / length, ny = dx * radius / length;
          commands.push_back(semantic::MoveTo{localPoint({a.x + nx, a.y + ny})});
          commands.push_back(semantic::LineTo{localPoint({a.x - nx, a.y - ny})});
          commands.push_back(semantic::LineTo{localPoint({b.x - nx, b.y - ny})});
          commands.push_back(semantic::LineTo{localPoint({b.x + nx, b.y + ny})});
          commands.push_back(semantic::ClosePath{});
        }
        geometry = std::move(filled);
      }
    return geometry;
}
}
