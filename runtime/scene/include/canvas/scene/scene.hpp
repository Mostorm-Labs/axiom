#pragma once

#include "canvas/foundation/result.hpp"
#include "canvas/scene/scene_change_journal.hpp"
#include "canvas/scene/render_scene.hpp"
#include "canvas/scene/scene_frame.hpp"
#include "canvas/scene/scene_query.hpp"
#include "canvas/scene/scene_record_store.hpp"
#include "canvas/scene/scene_types.hpp"
#include "canvas/scene/scene_commit_input.hpp"
#include "canvas/scene/spatial_index.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace canvas {

struct SceneApplyReceipt final {
    SceneRevision beforeRevision;
    SceneRevision afterRevision;
    std::uint64_t recordsTouched = 0;
    std::uint64_t renderNodesTouched = 0;
    std::uint64_t spatialRecordsTouched = 0;
    DamageSet damage;
};

struct SceneCommitDiagnostics final {
    std::uint64_t transactionCount = 0;
    std::uint64_t publishedSnapshotReuseCount = 0;
    std::uint64_t publicationSortCount = 0;
    std::uint64_t boundsReuseCount = 0;
    std::uint8_t recordStoreStage = 0;
    std::uint8_t renderSceneStage = 0;
    std::uint8_t spatialIndexStage = 0;
    std::uint8_t damageStage = 0;
    std::uint8_t revisionStage = 0;
};

struct SceneInvalidationOutput final {
    SceneRevision generation{};
    std::vector<DamageRect> rects;
    bool fullScene = false;
};

class SceneReadView final {
  public:
    [[nodiscard]] SceneRevision revision() const {
        return _revision;
    }
    [[nodiscard]] std::span<const SceneRecord> records() const {
        return _records;
    }

    [[nodiscard]] const SceneRecord* find(ObjectId objectId) const;

  private:
    friend class Scene;

    SceneReadView(SceneRevision revision, std::span<const SceneRecord> records)
        : _revision(revision), _records(records) {}

    SceneReadView(SceneRevision revision,scene::SharedVectorView<SceneRecord> records)
        :_revision(revision),_owned(std::move(records)),_records(_owned.data(),_owned.size()){}

    SceneRevision _revision;
    scene::SharedVectorView<SceneRecord> _owned;
    std::span<const SceneRecord> _records;
};

class Scene final {
  public:
    Scene(std::unique_ptr<IRenderScene> renderScene, std::unique_ptr<ISpatialIndex> spatialIndex);

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    [[nodiscard]] SceneRevision revision() const {
        return _publicationGate != nullptr && _publicationGate->transactionActive
                   ? _publicationGate->previousRevision : _revision;
    }
    [[nodiscard]] semantic::SemanticGeneration semanticGeneration() const {
        return _publicationGate != nullptr && _publicationGate->transactionActive
                   ? _publicationGate->previousGeneration : _semanticGeneration;
    }
    [[nodiscard]] SceneReadView read() const {
        if (_publicationGate != nullptr && _publicationGate->transactionActive) {
            return SceneReadView(_publicationGate->previousRevision, _stablePublishedRecords.read());
        }
        if(_publishedSnapshotValid)return SceneReadView(_revision,_publishedRecords.read());
        return SceneReadView(_revision,_records.records());
    }

    foundation::Result<SceneApplyReceipt> replace(CompiledSceneSnapshot snapshot);
    foundation::Result<SceneApplyReceipt> apply(CompiledSceneDelta delta);

    foundation::Result<SceneQueryResult> query(const SceneQuery& query) const;
    foundation::Result<HitTestResult> hitTest(const HitTestRequest& request) const;
    foundation::Result<SceneDrawList> buildDrawList(const SceneQueryResult& visible) const;
    foundation::Result<SceneFrameInput> buildFrame(const SceneQuery& query,
                                                    SceneRevision afterExclusive) const;

    [[nodiscard]] DamageSet collectDamage(SceneRevision afterExclusive,
                                          SceneRevision throughInclusive) const;
    void compactDamageThrough(SceneRevision revision);

    [[nodiscard]] WorldRect publishedBounds() const noexcept {
        return (_publicationGate != nullptr && _publicationGate->transactionActive)
                   ? _stablePublishedBounds : _publishedBounds;
    }
    [[nodiscard]] SceneRevision invalidationGeneration() const noexcept {
        return (_publicationGate != nullptr && _publicationGate->transactionActive)
                   ? _stableInvalidationGeneration : _invalidationGeneration;
    }
    [[nodiscard]] const SceneInvalidationOutput& invalidationOutput() const noexcept {
        return (_publicationGate != nullptr && _publicationGate->transactionActive)
                   ? _stablePublishedInvalidation : _publishedInvalidation;
    }

    foundation::Result<SceneApplyReceipt> replace(const SceneCommitInput& input,
                                                  CompiledSceneSnapshot snapshot);
    foundation::Result<SceneApplyReceipt> apply(const SceneCommitInput& input,
                                                CompiledSceneDelta delta);

    [[nodiscard]] SceneCommitDiagnostics commitDiagnostics() const {
        return _commitDiagnostics;
    }
    [[nodiscard]] DamageDiagnostics damageDiagnostics() const {
        return _changeJournal.diagnostics();
    }

  private:
    using TransactionCheckpointFn = bool (*)(void*, std::uint8_t) noexcept;
    using PublicationFn = void (*)(void*) noexcept;
    friend class SceneBinding;
    friend class IncrementalRuntimeCoordinator;

    struct PreparedIntent final {
        SceneRevision basis;
        semantic::SemanticGeneration basisGeneration;
        SceneRecordStore::PreparedUpdate records;
        std::unique_ptr<IPreparedRenderSceneUpdate> render;
        std::unique_ptr<IPreparedSpatialUpdate> spatial;
        PreparedDamage damage;
        scene::SharedVector<SceneRecord> publishedRecords;
        WorldRect bounds;
        SceneInvalidationOutput invalidation;
        SceneRevision revision;
        semantic::SemanticGeneration generation;
    };
    foundation::Result<std::unique_ptr<PreparedIntent>> prepareIntent(
        CompiledSceneSnapshot snapshot, semantic::SemanticGeneration generation,
        TransactionCheckpointFn checkpoint, void* checkpointContext, bool recovery = false);
    [[nodiscard]] bool intentBasisMatches(const PreparedIntent&) const noexcept;
    void commitIntent(std::unique_ptr<PreparedIntent>) noexcept;

    void setPublicationGate(ScenePublicationGate* gate) noexcept { _publicationGate = gate; }
    bool stagePublicationSnapshot(std::span<const SceneRecord> records);
    bool stagePublicationSnapshot(scene::SharedVector<SceneRecord> records)noexcept{_stagedPublishedRecords=std::move(records);return true;}
    void publishStagedSnapshot() noexcept;
    void clearPendingPublication() noexcept {
        _stagedPublishedRecords.clear();
        _pendingInvalidation = {};
        _pendingBoundsStaged = false;
    }
    void stageBounds(WorldRect bounds, SceneRevision revision) noexcept {
        if (!_pendingBoundsStaged) {
            _pendingBounds = bounds;
        } else {
            _pendingBounds = foundation::unionRects(_pendingBounds, bounds);
        }
        _pendingInvalidationGeneration = revision;
        _pendingBoundsStaged = true;
    }
    void finalizeInvalidation(SceneRevision revision) noexcept {
        _pendingInvalidationGeneration = revision;
    }
    void stageInvalidation(SceneInvalidationOutput output) {
        _pendingInvalidation = std::move(output);
    }
    void stageSemanticGeneration(semantic::SemanticGeneration generation) noexcept {
        _pendingSemanticGeneration = generation;
    }

    foundation::Result<SceneApplyReceipt> applyPreparedDelta(
        CompiledSceneDelta delta,
        TransactionCheckpointFn checkpoint,
        void* checkpointContext,
        PublicationFn publish,
        void* publishContext);

    SceneRecordStore _records;
    std::unique_ptr<IRenderScene> _renderScene;
    std::unique_ptr<ISpatialIndex> _spatialIndex;
    SceneChangeJournal _changeJournal;
    SceneRevision _revision;
    semantic::SemanticGeneration _semanticGeneration{};
    semantic::SemanticGeneration _publishedSemanticGeneration{};
    SceneCommitDiagnostics _commitDiagnostics;
    ScenePublicationGate* _publicationGate = nullptr;
    scene::SharedVector<SceneRecord> _publishedRecords;
    scene::SharedVector<SceneRecord> _stablePublishedRecords;
    scene::SharedVector<SceneRecord> _stagedPublishedRecords;
    bool _publishedSnapshotValid = false;
    WorldRect _publishedBounds{};
    WorldRect _stablePublishedBounds{};
    SceneRevision _invalidationGeneration{};
    SceneRevision _stableInvalidationGeneration{};
    SceneInvalidationOutput _publishedInvalidation{};
    SceneInvalidationOutput _stablePublishedInvalidation{};
    SceneInvalidationOutput _pendingInvalidation{};
    semantic::SemanticGeneration _pendingSemanticGeneration{};
    bool _pendingBoundsStaged = false;
    WorldRect _pendingBounds{};
    SceneRevision _pendingInvalidationGeneration{};
};

} // namespace canvas
