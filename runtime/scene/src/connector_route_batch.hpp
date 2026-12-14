#pragma once

#include "canvas/scene/derived_geometry.hpp"

#include <memory>
#include <span>

namespace canvas::scene {
struct ConnectorRouteIndex;

// Borrows one immutable world projection for the duration of a scene compile.
// Interactive overrides must continue to use their own, unindexed jobs.
class ConnectorRouteBatch final {
public:
    ConnectorRouteBatch(std::span<const semantic::ObjectRecord> source, bool defer);
    ~ConnectorRouteBatch();
    ConnectorGeometry geometry(const semantic::ObjectRecord& connector);
private:
    std::span<const semantic::ObjectRecord> source_;
    bool defer_;
    std::unique_ptr<ConnectorRouteIndex> index_;
};
}
