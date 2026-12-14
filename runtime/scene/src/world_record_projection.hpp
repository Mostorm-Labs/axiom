#pragma once

#include "canvas/scene/runtime_scene_projection.hpp"
#include "connector_route_batch.hpp"

namespace canvas::scene {
// The input is already in world coordinates. A connector borrows the complete
// routing context for this generation, even when only one record is evaluated.
InspectionRecord projectWorldRecord(const semantic::ObjectRecord& record,
                                    const std::vector<semantic::ObjectRecord>& source,
                                    text::RichTextLayoutService* textService, ConnectorRouteBatch& routes);
}
