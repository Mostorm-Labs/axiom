#pragma once

#include "canvas/scene/incremental_runtime_coordinator.hpp"

namespace canvas {

class IncrementalRuntimeTestAccess final {
  public:
    static void failAt(IncrementalRuntimeCoordinator& coordinator,
                       RuntimeCheckpoint checkpoint) noexcept {
        coordinator.setCheckpointFailure(checkpoint);
    }
    static void clear(IncrementalRuntimeCoordinator& coordinator) noexcept {
        coordinator.clearCheckpointFailure();
    }
    static void observeCheckpoints(IncrementalRuntimeCoordinator& coordinator,
        void (*observer)(void*, RuntimeCheckpoint) noexcept, void* context) noexcept {
        coordinator.testCheckpointObserver_ = observer;
        coordinator.testCheckpointObserverContext_ = context;
    }
    static void corrupt(IncrementalRuntimeCoordinator& coordinator) noexcept {
        coordinator.corruptRuntimeProjectionForTest();
    }
    // Negative-path fixture only; does not manufacture an owner capability.
    static bool prepareRecoveryForRejection(IncrementalRuntimeCoordinator& coordinator,
        const semantic::ObjectRecord* object, const semantic::DesignStateV1& state,
        const semantic::ResourceManifest& manifest, semantic::DocumentId document,
        semantic::SemanticGeneration generation) noexcept {
        return coordinator.prepareFirstFrameRecovery(object, state, manifest, document,
                                                      generation, 0, manifest.manifest_revision);
    }
    static void observe(IncrementalRuntimeCoordinator& coordinator,
                        IncrementalRuntimeCoordinator::TestPublicationObserver observer,
                        void* context) noexcept {
        coordinator.setTestPublicationObserver(observer, context);
    }
};

} // namespace canvas
