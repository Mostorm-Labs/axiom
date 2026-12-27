#pragma once

#include "canvas/foundation/result.hpp"
#include "canvas/scene/scene_binding.hpp"
#include "canvas/semantic/change_set.hpp"
#include "canvas/semantic/semantic_read_view.hpp"

#include <cstdint>
#include <vector>

namespace canvas::scene::internal { class FirstFrameRead; }
namespace canvas::interaction { class CanvasEditingRuntime; }
namespace canvas {

enum class RuntimeUpdateDisposition : std::uint8_t {
    kIncremental,
    kRecovery,
};

enum class RuntimeCheckpoint : std::uint8_t {
    kBeforeRuntimePrepare,
    kAfterRuntimePrepare,
    kBeforeBoundsPrepare,
    kAfterBoundsPrepare,
    kBeforeSpatialPrepare,
    kAfterSpatialPrepare,
    kBeforeInvalidationFinalization,
    kAfterInvalidationFinalization,
    kBeforePublication,
    kAfterPublication,
    kBeforeRecordPrepare,
    kAfterRecordPrepare,
    kBeforeRenderPrepare,
    kAfterRenderPrepare,
    kBeforeDamagePrepare,
    kAfterDamagePrepare,
    kBeforeSnapshotPrepare,
    kAfterSnapshotPrepare,
};

struct RuntimeUpdatePlan final {
    semantic::SemanticGeneration beforeGeneration{};
    semantic::SemanticGeneration afterGeneration{};
    RuntimeUpdateDisposition disposition = RuntimeUpdateDisposition::kIncremental;
    bool requiresFullRebuild = false;
    std::vector<semantic::ObjectId> affectedObjects;
};

class IncrementalRuntimeCoordinator final {
  public:
    explicit IncrementalRuntimeCoordinator(SceneBinding& binding) noexcept : binding_(binding) {
        runtimeScene_._fullProjectionAuthority = true;
        runtimeScene_.setPublicationGate(&publicationGate_);
        binding_.setPublicationGate(&publicationGate_);
    }

    [[nodiscard]] foundation::Result<RuntimeUpdatePlan> plan(
        const semantic::SemanticReadView& postState,
        const semantic::ChangeSet& changes) const;

    foundation::Result<SceneSyncReceipt> apply(
        const ISemanticSceneCompiler& compiler,
        const SceneCommitInput& input);

    foundation::Result<SceneSyncReceipt> recover(
        const ISemanticSceneCompiler& compiler,
        const SceneCommitInput& input);

    // Private product-owned preparation for one explicit local intent. No
    // canonical or visible Scene state changes until commitIntent().
    [[nodiscard]] bool prepareIntent(const ISemanticSceneCompiler& compiler,
                                     const SceneCommitInput& input);
    [[nodiscard]] bool intentBasisMatches() const noexcept;
    void commitIntent() noexcept;
    void abortIntent() noexcept;

    [[nodiscard]] const RuntimeScene& runtimeScene() const noexcept {
        return runtimeScene_;
    }
    void setTextLayoutService(text::RichTextLayoutService* service) noexcept {
        textLayoutService_ = service; runtimeScene_.setTextLayoutService(service);
    }
    // Derived resource refresh uses the already-published read projection;
    // it never reads or writes the canonical document or manufactures an Operation.
    foundation::Result<SceneSyncReceipt> refreshTextResources();
    void setDeferredConnectorRouting(bool defer) noexcept {
        deferConnectorRoutes_ = defer; runtimeScene_.setDeferredConnectorRouting(defer);
    }
    foundation::Result<SceneSyncReceipt> publishConnectorRoutes(
        std::span<const std::pair<semantic::ObjectId, scene::ConnectorGeometry>> routes,
        semantic::SemanticGeneration generation);
    [[nodiscard]] bool publicationObservationCoherent() const noexcept {
        return publicationObservationCoherent_;
    }

  private:
    friend class interaction::CanvasEditingRuntime;
    [[nodiscard]] bool prepareFirstFrameCompensation(const scene::internal::FirstFrameRead&) noexcept;
    [[nodiscard]] bool prepareComponentProjection(const ISemanticSceneCompiler&, const semantic::ObjectStore&,
        const semantic::ResourceManifest&, semantic::SemanticGeneration) noexcept;
    [[nodiscard]] bool prepareProjectedIntent(const ISemanticSceneCompiler&, const SceneCommitInput&, bool recovery,
        const semantic::ObjectRecord* frame = nullptr, double width = 0, double height = 0,
        const semantic::ObjectRecord* child = nullptr, double childWidth = 0, double childHeight = 0);
    [[nodiscard]] bool prepareThemeProjection(const ISemanticSceneCompiler&, const SceneCommitInput&,
        const semantic::ObjectRecord* frame, double width, double height,
        const semantic::ObjectRecord* child = nullptr, double childWidth = 0, double childHeight = 0);
    [[nodiscard]] bool prepareFirstFrameIntent(const scene::internal::FirstFrameRead&);
    // Synchronous owner-only reservation for verified flat design graphs.
    [[nodiscard]] bool prepareFirstFrameRecovery(const semantic::ObjectRecord*,
        const semantic::DesignStateV1&, const semantic::ResourceManifest&, semantic::DocumentId,
        semantic::SemanticGeneration, std::uint64_t resourceEpoch, std::uint64_t manifestRevision) noexcept;
    friend class IncrementalRuntimeTestAccess;
    using TestPublicationObserver = void (*)(void*) noexcept;
    void setTestPublicationObserver(TestPublicationObserver observer, void* context) noexcept {
        testPublicationObserver_ = observer;
        testPublicationObserverContext_ = context;
    }

    void setCheckpointFailure(RuntimeCheckpoint checkpoint) noexcept {
        checkpointFailure_ = checkpoint;
    }
    void clearCheckpointFailure() noexcept { checkpointFailure_.reset(); }
    void corruptRuntimeProjectionForTest() noexcept {
        runtimeScene_.corruptForTest();
    }
    [[nodiscard]] bool checkpointFails(RuntimeCheckpoint checkpoint) const noexcept {
        if (testCheckpointObserver_) testCheckpointObserver_(testCheckpointObserverContext_, checkpoint);
        return checkpointFailure_.has_value() && *checkpointFailure_ == checkpoint;
    }
    static bool transactionCheckpoint(void* context, std::uint8_t checkpoint) noexcept;
    static void publishPending(void* context) noexcept;
    static void observePublication(void* context) noexcept;
    void abortPublication() noexcept;

    SceneBinding& binding_;
    RuntimeScene runtimeScene_;
    text::RichTextLayoutService* textLayoutService_ = nullptr;
    std::optional<RuntimeCheckpoint> checkpointFailure_;
    std::optional<RuntimeScene::PreparedPublication> pendingPublication_;
    std::optional<RuntimeScene::PreparedPublication> intentRuntime_;
    std::unique_ptr<Scene::PreparedIntent> intentScene_;
    ScenePublicationGate publicationGate_;
    semantic::SemanticGeneration pendingGeneration_{};
    SceneRevision pendingRevision_{};
    std::uint64_t publicationObservations_ = 0;
    bool publicationObservationCoherent_ = true;
    bool deferConnectorRoutes_ = false;
    TestPublicationObserver testPublicationObserver_ = nullptr;
    void* testPublicationObserverContext_ = nullptr;
    void (*testCheckpointObserver_)(void*, RuntimeCheckpoint) noexcept = nullptr;
    void* testCheckpointObserverContext_ = nullptr;
};

} // namespace canvas
