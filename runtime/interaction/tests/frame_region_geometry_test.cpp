#include "canvas/interaction/region_selection_geometry.hpp"
#include "canvas/scene/scene_types.hpp"

#include <array>
#include <cstdlib>
#include <iostream>

int main() {
    using namespace canvas;
    using namespace canvas::interaction;
    semantic::ObjectRecord object;
    object.id = semantic::ObjectId::fromUint64(1);
    object.kind = semantic::ObjectKind::kFrame;
    object.kind_version = 1;
    object.content = semantic::FrameContentV1{};
    RuntimeSceneRecord projection;
    projection.objectId = object.id;
    projection.kind = object.kind;
    projection.transform = {1, 1, -1, 1, 0, 0};
    projection.derivedGeometry = scene::FrameBoundaryGeometry{40, 20};
    const std::array<RegionPoint, 4> inside{{{9,19},{11,19},{11,21},{9,21}}};
    const std::array<RegionPoint, 4> aabbOnly{{{34,4},{36,4},{36,6},{34,6}}};
    const auto region = [&](const auto& points) { return intersectSelectionRegion(object, points, &projection); };
    if (region(inside) != RegionIntersection::kHit || region(aabbOnly) != RegionIntersection::kMiss ||
        intersectSelectionRegion(object, inside) != RegionIntersection::kInvalid) return EXIT_FAILURE;
    projection.objectId = semantic::ObjectId::fromUint64(2);
    if (region(inside) != RegionIntersection::kInvalid) return EXIT_FAILURE;
    projection.objectId = object.id;
    projection.derivedGeometry = scene::FrameBoundaryGeometry{0, 20};
    if (region(inside) != RegionIntersection::kMiss) return EXIT_FAILURE;
    projection.derivedGeometry = scene::FrameBoundaryGeometry{40, 20};
    projection.transform = {1, 0, 0, 0, 0, 0};
    if (region(inside) != RegionIntersection::kMiss) return EXIT_FAILURE;
    std::cout << "Injected Frame region geometry: passed; no Runtime admission\n";
    return EXIT_SUCCESS;
}
