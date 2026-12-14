#pragma once
#include "canvas/scene/derived_geometry.hpp"
#include <memory>
#include <span>
#include <unordered_map>
namespace canvas::scene {
// Resolve the same target perimeter as routing, in board coordinates.
std::optional<foundation::WorldPoint> connectorAnchorPoint(const semantic::ObjectRecord& worldTarget,
    const semantic::AnchorRef&, foundation::WorldPoint towards);
struct ConnectorPerimeterHit {
    semantic::AutoPerimeterAnchor anchor;
    foundation::WorldPoint point;
    bool inside;
};
std::optional<ConnectorPerimeterHit> nearestConnectorPerimeter(const semantic::ObjectRecord& worldTarget,
                                                               foundation::WorldPoint pointer);
// Owner-thread job. The immutable source span must outlive the job; cancel
// before replacing it. No background callbacks or canonical mutations.
class ConnectorRouteJob final {
public:
    using Overrides = std::unordered_map<semantic::ObjectId, semantic::ObjectRecord, foundation::ObjectIdHash>;
    // Overrides, when supplied, share the lifetime and immutability requirement of the source.
    ConnectorRouteJob(const semantic::ObjectRecord&, std::span<const semantic::ObjectRecord>,
                      const Overrides* overrides = nullptr);
    [[nodiscard]] ConnectorGeometry geometry(bool deferOrthogonal);
    ~ConnectorRouteJob();
    ConnectorRouteJob(ConnectorRouteJob&&) noexcept;
    ConnectorRouteJob& operator=(ConnectorRouteJob&&) noexcept;
    ConnectorRouteJob(const ConnectorRouteJob&) = delete;
    ConnectorRouteJob& operator=(const ConnectorRouteJob&) = delete;
    // One quantum: at most 1024 examined records/expansions and 8192 predicates.
    runtime::ConnectorRouteStatus advance();
    void cancel() noexcept;
    [[nodiscard]] const ConnectorGeometry& result() const noexcept;
private:
    friend class ConnectorRouteBatch;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
