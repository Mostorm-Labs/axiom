#pragma once
#include "canvas/foundation/world_geometry.hpp"
#include "canvas/semantic/object_content.hpp"
#include "canvas/semantic/object_record.hpp"
#include "canvas/runtime/connector_route.hpp"
#include <array>
#include <optional>
#include <span>
#include <vector>
#include <variant>
namespace canvas::scene {
struct TriangleGeometry final { foundation::WorldPoint top{}, right{}, left{}; foundation::WorldRect bounds{}; bool operator==(const TriangleGeometry& o) const { return top.x==o.top.x&&top.y==o.top.y&&right.x==o.right.x&&right.y==o.right.y&&left.x==o.left.x&&left.y==o.left.y&&bounds==o.bounds; } };
struct ConnectorGeometry final {
    foundation::WorldPoint start{}, end{};
    std::vector<foundation::WorldPoint> route{};
    bool arrow_end=false;
    runtime::ConnectorRouteStatus status = runtime::ConnectorRouteStatus::kReady;
    runtime::ConnectorRouteWork work{};
    foundation::WorldRect searchedDomain{};
    std::uint32_t algorithmRevision = 14;
    std::vector<foundation::WorldRect> sketchObstacles{};
    bool arrow_start=false;
    bool curved=false;
    double bend=0, markerWidth=4;
    semantic::ConnectorDecorationValue startMarker=semantic::ConnectorDecorationValue::kNone;
    semantic::ConnectorDecorationValue endMarker=semantic::ConnectorDecorationValue::kNone;
    [[nodiscard]] semantic::ConnectorDecorationValue marker(bool atStart) const noexcept {
        const auto typed = atStart ? startMarker : endMarker;
        return typed == semantic::ConnectorDecorationValue::kNone && (atStart ? arrow_start : arrow_end)
            ? semantic::ConnectorDecorationValue::kArrow : typed;
    }
    [[nodiscard]] bool showsWarning() const noexcept {
        return status!=runtime::ConnectorRouteStatus::kReady && status!=runtime::ConnectorRouteStatus::kPending;
    }
    bool sameRouteGeometry(const ConnectorGeometry& o) const {
        if (start.x != o.start.x || start.y != o.start.y || end.x != o.end.x ||
            end.y != o.end.y || sketchObstacles != o.sketchObstacles || arrow_start != o.arrow_start || arrow_end != o.arrow_end || status != o.status ||
            curved != o.curved || bend != o.bend || markerWidth != o.markerWidth ||
            startMarker != o.startMarker || endMarker != o.endMarker || algorithmRevision != o.algorithmRevision ||
            searchedDomain != o.searchedDomain || route.size() != o.route.size()) return false;
        for (std::size_t i=0; i<route.size(); ++i)
            if (route[i].x != o.route[i].x || route[i].y != o.route[i].y) return false;
        return true;
    }
    bool operator==(const ConnectorGeometry& o) const {
        return work == o.work && sameRouteGeometry(o);
    }
};
[[nodiscard]] foundation::WorldPoint connectorMiddlePoint(const ConnectorGeometry&) noexcept;
struct ConnectorMarkerGeometry final {
    std::array<foundation::WorldPoint, 24> points{};
    std::size_t count=0;
    bool filled=false;
    double inset=0;
};
[[nodiscard]] ConnectorMarkerGeometry connectorMarkerGeometry(const ConnectorGeometry&, bool atStart) noexcept;
[[nodiscard]] std::vector<foundation::WorldPoint> connectorShaft(const ConnectorGeometry&);

struct ArrowHeadGeometry final { foundation::WorldPoint tip{}, left{}, right{}; };
[[nodiscard]] inline double sectionTitleHeight(const semantic::SectionContent& section) noexcept {
    return section.title.empty() ? 0.0 : section.header_height;
}
[[nodiscard]] inline semantic::Rect2 sectionTitleBounds(const semantic::SectionContent& section) noexcept {
    const auto& b = section.boundary;
    const double height = sectionTitleHeight(section);
    return {b.x, b.y - height, b.width, height};
}
struct SectionBoundaryGeometry final { foundation::WorldRect boundary{}; float titleHeight{}; bool operator==(const SectionBoundaryGeometry&) const = default; };
// Local solved Frame rectangle; width/height are derived, never canonical.
struct FrameBoundaryGeometry final { double width = 0, height = 0; bool operator==(const FrameBoundaryGeometry&) const = default; };
using DerivedGeometry = std::variant<std::monostate, TriangleGeometry, ConnectorGeometry, SectionBoundaryGeometry, FrameBoundaryGeometry>;
[[nodiscard]] DerivedGeometry deriveGeometry(const semantic::ObjectRecord&) noexcept;
[[nodiscard]] std::optional<TriangleGeometry> triangleGeometry(const semantic::ShapeContent&) noexcept;
[[nodiscard]] std::optional<ConnectorGeometry> connectorGeometry(
    const semantic::ObjectRecord& connector,
    const std::vector<semantic::ObjectRecord>& obstacles = {}, bool defer = false) noexcept;
[[nodiscard]] std::optional<ConnectorGeometry> connectorGeometry(
    const semantic::ConnectorContent&, const semantic::PropertyBag&) noexcept;
[[nodiscard]] bool pointInTriangle(foundation::WorldPoint, const TriangleGeometry&, float tolerance=0.0F) noexcept;
[[nodiscard]] float distanceToSegment(foundation::WorldPoint, foundation::WorldPoint, foundation::WorldPoint) noexcept;
[[nodiscard]] bool pointOnConnector(foundation::WorldPoint, const ConnectorGeometry&, float tolerance) noexcept;
[[nodiscard]] bool pointOnArrowHead(foundation::WorldPoint, const ConnectorGeometry&, float tolerance) noexcept;
// The route used for painting, picking and copying. start/end remain the resolved logical anchors.
[[nodiscard]] ConnectorGeometry connectorDisplayRoute(const semantic::ObjectRecord&, ConnectorGeometry);
[[nodiscard]] std::optional<ConnectorGeometry> stagedConnectorRoute(const semantic::ObjectRecord&,
    std::vector<semantic::ObjectRecord> graph, bool defer = false);
[[nodiscard]] ArrowHeadGeometry arrowHead(const ConnectorGeometry&, bool atStart = false) noexcept;
inline constexpr double connectorNominalArrowLength = 12;
inline constexpr double connectorBendClearance = 4;
inline constexpr double connectorTipGap = 4;
[[nodiscard]] double connectorAnchorInsetFraction(double boardLength, double localLength, bool bentArrow) noexcept;
[[nodiscard]] double connectorArrowLength(double segmentLength, std::size_t vertices, bool twoArrows) noexcept;
// Decorated endpoint vertices stop at the base of the corresponding arrow.
// The visible route itself still runs to the tips for grips, copying and readback.
[[nodiscard]] foundation::WorldPoint connectorShaftVertex(std::span<const foundation::WorldPoint> route,
    std::size_t index, bool startArrow, bool endArrow) noexcept;
}
