#pragma once

#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/navigation_sources.hpp"
#include "canvas/render/visibility_resolver.hpp"
#include "canvas/scene/direct_render_scene.hpp"
#include "canvas/scene/scene.hpp"
#include "canvas/scene/uniform_grid_spatial_index.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "../../semantic/src/object_store_mutator.hpp"
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace canvas::render::testing {

// Static compact strokes only. Build both the bounds index and the draw
// commands from the final knots, so edits to a fixture cannot leave a stale
// world rectangle or a stale chunk selection behind.
class NavigationInkScene {
    RuntimeScene runtime_;
    Scene scene_{std::make_unique<DirectRenderScene>(), std::make_unique<UniformGridSpatialIndex>(256)};

public:
    NavigationInkScene(std::vector<semantic::ObjectRecord> strokes, std::uint64_t revision) {
        semantic::ReferenceObjectStore store;
        std::uint8_t order = 0;
        for (auto& stroke : strokes) {
            stroke.placement.order_key = semantic::OrderKey({++order});
            if (!semantic::internal::ObjectStoreMutator::insertFresh(store, stroke))
                throw std::runtime_error("insert navigation stroke");
        }
        if (!runtime_.replace({store, semantic::SemanticGeneration{revision}}))
            throw std::runtime_error("project navigation strokes");
        std::vector<SceneRecord> records;
        for (const auto& stroke : runtime_.records()) {
            const auto slot = static_cast<std::uint32_t>(records.size()+1);
            records.push_back({.objectId=stroke.objectId,
                .orderKey=SceneOrderKey(stroke.placement.order_key.bytes()),
                .kind=SceneObjectKind::kVectorStroke, .flags=SceneRecordFlags::kVisible,
                .worldBounds=stroke.worldBounds, .contentRevision=ContentRevision{1},
                .renderPayload={slot,1}, .hitGeometry={slot,1}});
        }
        if (!scene_.replace({SceneRevision{revision}, std::move(records)}))
            throw std::runtime_error("index navigation strokes");
    }

    std::vector<ReferenceTraversalEntry> entries() const {
        std::vector<ReferenceTraversalEntry> result;
        for (const auto& record : runtime_.records()) {
            result.push_back({record, true, CompactStrokeReferenceCommand{
                scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)}});
        }
        return result;
    }

    bool query(const FrameState& frame, const foundation::WorldRect& region,
               std::vector<ReferenceTraversalEntry>& entries, NavigationSourceDiagnostics& stamp) const {
        const FrameState part{frame.viewId, frame.camera, region, frame.metrics, frame.sceneGeneration,
            frame.sceneReadToken, frame.surfaceGeneration, frame.metricsGeneration, frame.frameId,
            frame.viewportClip};
        auto visible = VisibilityResolver::resolve(part, scene_, runtime_);
        if (!visible) return false;
        auto source = DirectReferenceSource::buildNavigation(frame, visible.value(), runtime_);
        if (!source) return false;
        entries = std::move(source.value().entries);
        stamp.sceneStamped = true;
        stamp.semanticGeneration = runtime_.generation().value();
        stamp.sceneRevision = visible.value().sceneReadToken.value();
        if (visible.value().backToFront.empty())
            stamp.sceneEmptyProof = NavigationSceneEmptyProof{region, stamp.semanticGeneration,
                stamp.sceneRevision, frame.viewId.value(), frame.surfaceGeneration.value(),
                frame.metricsGeneration.value()};
        return true;
    }
};

} // namespace canvas::render::testing
