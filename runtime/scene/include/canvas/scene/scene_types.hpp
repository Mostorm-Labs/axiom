#pragma once

#include "canvas/foundation/result.hpp"
#include "canvas/foundation/object_id.hpp"
#include "canvas/foundation/revision.hpp"
#include "canvas/foundation/stable_order_key.hpp"
#include "canvas/foundation/world_geometry.hpp"
#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/change_set.hpp"
#include "canvas/semantic/semantic_generation.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/scene/derived_geometry.hpp"
#include "canvas/scene/shared_scene_value.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <tuple>
#include <vector>

namespace canvas::scene { class GeometryChunkIndex; }

namespace canvas::text { struct TextLayoutSnapshot; class RichTextLayoutService; }

namespace canvas {

class IncrementalRuntimeCoordinator;

// Shared visibility epoch for the A6 prepare/publication transaction.  Scene
// and RuntimeScene may finish internal noexcept commits in sequence, but
// observers continue to see the last published generation until the
// coordinator closes the epoch.
struct ScenePublicationGate final {
    using ObservationFn = void (*)(void*) noexcept;
    semantic::SemanticGeneration previousGeneration{};
    foundation::SceneRevision previousRevision{};
    foundation::SceneRevision revision{};
    semantic::SemanticGeneration generation{};
    bool transactionActive = false;
    ObservationFn observation = nullptr;
    void* observationContext = nullptr;
};

using foundation::ContentRevision;
using foundation::ObjectId;
using foundation::SceneRevision;
using foundation::WorldPoint;
using foundation::WorldRect;

using SceneOrderKey = foundation::StableOrderKey;

struct GeometryChunk final {
    std::uint32_t index = 0;
    std::uint32_t pointOffset = 0;
    std::uint32_t pointCount = 0;
    foundation::WorldRect bounds{};
    std::string digest;
    bool operator==(const GeometryChunk&) const = default;
};

enum class SceneObjectKind : std::uint8_t {
    kShape = 1,
    kImage = 2,
    kVectorPath = 3,
    kRichText = 4,
    kVectorStroke = 5,
    kDabStroke = 6,
    kConnector = 7,
    kSticky = 8,
    kSection = 10,
    kFrame = 12,
};

// Renderer-neutral projection consumed by Scene Core and inspection tooling.
// It intentionally owns semantic values only; render payloads, frame state,
// GPU resources, and viewport state belong to later Render Core layers.
struct RuntimeSceneRecord final {
    semantic::ObjectId objectId{};
    semantic::ObjectKind kind = semantic::ObjectKind::kShape;
    std::uint32_t kindVersion = 0;
    semantic::Placement placement{};
    semantic::Transform2D transform{};
    semantic::PropertyBag properties{};
    scene::ImmutableValue<semantic::ObjectContent> content{};
    scene::SharedVector<semantic::EraseMaskRecord> eraseMasks;
    scene::DerivedGeometry derivedGeometry{};
    foundation::WorldRect geometryBounds{};
    foundation::WorldRect visualBounds{};
    foundation::WorldRect worldBounds{};
    std::string referenceGeometryDigest{};
    std::vector<semantic::ObjectId> directDependencies{};
    scene::SharedVector<GeometryChunk> geometryChunks{};
    std::shared_ptr<const text::TextLayoutSnapshot> textLayout;
    std::uint64_t hierarchyOrder = 0;

    // Disposable index metadata never participates in semantic/projection equality.
    std::shared_ptr<const scene::GeometryChunkIndex> geometryIndex{};
    bool operator==(const RuntimeSceneRecord& b) const {
        return std::tie(objectId,kind,kindVersion,placement,transform,properties,content,eraseMasks,derivedGeometry,
            geometryBounds,visualBounds,worldBounds,referenceGeometryDigest,directDependencies,geometryChunks,textLayout,hierarchyOrder)==
            std::tie(b.objectId,b.kind,b.kindVersion,b.placement,b.transform,b.properties,b.content,b.eraseMasks,b.derivedGeometry,
            b.geometryBounds,b.visualBounds,b.worldBounds,b.referenceGeometryDigest,b.directDependencies,b.geometryChunks,b.textLayout,b.hierarchyOrder);
    }
};

struct RuntimeSceneProjection final {
    semantic::SemanticGeneration generation{};
    scene::SharedVector<RuntimeSceneRecord> records;

    [[nodiscard]] const RuntimeSceneRecord* find(semantic::ObjectId id) const noexcept {
        const auto it = std::find_if(records.begin(), records.end(),
                                     [id](const RuntimeSceneRecord& record) {
                                         return record.objectId == id;
                                     });
        return it == records.end() ? nullptr : &*it;
    }
};

// Renderer-neutral RuntimeScene facade. This declaration intentionally lives
// with the logical scene types, so consumers of this projection do not need to
// include the RF-01 render-participant interface.
struct RuntimeScenePublicationWork final {
    std::uint64_t materializationCalls=0,materializationRecords=0,bodyCloneBytes=0,maskOnlyHits=0,maskOnlyDeclines=0,bodyComparisonKnots=0,maskRecordsCopied=0;
    std::uint64_t preparationNanoseconds=0,publicationNanoseconds=0,publications=0,lookupReuses=0,metadataRowsCopied=0,payloadReuses=0,indexBuilds=0;
};
class RuntimeScene final {
  public:
    RuntimeScene() = default;
    RuntimeScenePublicationWork publicationWork()const noexcept{return _work;}
    void setTextLayoutService(text::RichTextLayoutService* service) noexcept { _textLayoutService = service; }
    void setDeferredConnectorRouting(bool defer) noexcept { deferConnectorRoutes_ = defer; }

    [[nodiscard]] semantic::SemanticGeneration generation() const noexcept {
        return _publicationGate != nullptr && _publicationGate->transactionActive
                   ? _publicationGate->previousGeneration
                   : _projection.generation;
    }
    [[nodiscard]] scene::SharedVectorView<RuntimeSceneRecord> records() const noexcept {
        return (_publicationGate != nullptr && _publicationGate->transactionActive)
            ? _stableProjection.records.read() : _projection.records.read();
    }
    [[nodiscard]] const RuntimeSceneRecord* find(semantic::ObjectId id,
                                                std::uint64_t* comparedIds = nullptr) const noexcept {
        const bool stable = _publicationGate != nullptr && _publicationGate->transactionActive;
        const auto& index = stable ? _stableLookup : _lookup;
        const auto& records = stable ? _stableProjection.records : _projection.records;
        const auto found = std::lower_bound(index.begin(), index.end(), id,
            [comparedIds](const auto& entry, semantic::ObjectId key) {
                if (comparedIds) ++*comparedIds;
                return entry.first < key;
            });
        return found != index.end() && found->first == id ? &records[found->second] : nullptr;
    }

    foundation::Result<RuntimeSceneProjection> replace(
        const semantic::SemanticReadView& post_state);
    foundation::Result<RuntimeSceneProjection> apply(
        const semantic::SemanticReadView& post_state);

  private:
    friend class IncrementalRuntimeTestAccess;
    // Stable, staged and current projections can share the same immutable ID
    // ordering until a publication actually inserts, removes or reorders rows.
    using LookupIndex = scene::SharedVector<std::pair<semantic::ObjectId, std::size_t>>;
    struct PreparedPublication final {
        RuntimeSceneProjection projection;
        LookupIndex lookup;
        bool flatIndependent = true;
        bool localized = false;
        bool maskOnlyVerified = false;
        // Unchanged root strokes whose traversal ordinals move as one block.
        std::size_t shiftedInkCount = 0;
        // Indices into the prepared projection for derived changes outside
        // the semantic change set (bounds, routing or traversal order).
        std::vector<std::size_t> derivedUpdates;
        std::optional<foundation::WorldRect> independentInkInsert = std::nullopt;
        bool fullProjectionAuthority = false;
        scene::SharedVector<RuntimeSceneRecord> changedRecords;
        // Derived-only publications retain IDs, traversal and semantic payloads.
        explicit PreparedPublication(const RuntimeScene& current)
            : projection(current._projection), lookup(current._lookup),
              flatIndependent(current._flatIndependent),
              fullProjectionAuthority(current._fullProjectionAuthority) {}
        explicit PreparedPublication(RuntimeSceneProjection value) : projection(std::move(value)) {
            const auto& records=std::as_const(projection.records);
            lookup.reserve(records.size());
            for (std::size_t i = 0; i < records.size(); ++i) {
                lookup.emplace_back(records[i].objectId, i);
                const auto& r = records[i];
                flatIndependent = flatIndependent && !r.placement.parent_id &&
                    r.kind != semantic::ObjectKind::kConnector &&
                    r.kind != semantic::ObjectKind::kGroup &&
                    r.kind != semantic::ObjectKind::kSection &&
                    r.kind != semantic::ObjectKind::kTable;
            }
            std::sort(lookup.begin(), lookup.end());
        }
    };

    friend class IncrementalRuntimeCoordinator;

    void setPublicationGate(ScenePublicationGate* gate) noexcept { _publicationGate = gate; }

    foundation::Result<PreparedPublication> prepare(
        const semantic::SemanticReadView& post_state) const;
    foundation::Result<PreparedPublication> prepareIncremental(
        const semantic::SemanticReadView& post_state,
        const semantic::ChangeSet& changes) const;
    foundation::Result<PreparedPublication> prepareDependentEdit(
        const semantic::SemanticReadView& post_state,
        const semantic::ChangeSet& changes) const;
    foundation::Result<PreparedPublication> prepare(
        RuntimeSceneProjection projection) const;
    void reusePayloads(RuntimeSceneProjection&) const;
    void publish(PreparedPublication publication) noexcept;
    void corruptForTest() noexcept {
        _projection.generation = semantic::SemanticGeneration(0);
    }

    mutable RuntimeScenePublicationWork _work;
    RuntimeScenePublicationWork _reportedWork;
    RuntimeSceneProjection _projection;
    RuntimeSceneProjection _stableProjection;
    LookupIndex _lookup;
    LookupIndex _stableLookup;
    bool _flatIndependent = true;
    bool _fullProjectionAuthority = false;
    ScenePublicationGate* _publicationGate = nullptr;
    text::RichTextLayoutService* _textLayoutService = nullptr;
    bool deferConnectorRoutes_ = false;
};

// Unverified Frame input produces no records, including otherwise valid siblings.
[[nodiscard]] RuntimeSceneProjection projectRuntimeScene(
    std::span<const semantic::ObjectRecord> source,
    semantic::SemanticGeneration generation = {}, text::RichTextLayoutService* textService = nullptr, bool deferRoutes = false);

enum class SceneRecordFlags : std::uint32_t {
    kNone = 0,
    kVisible = 1U << 0U,
    kLocked = 1U << 1U,
    kHitTestable = 1U << 2U,
};

struct RenderPayloadRef final {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;

    bool operator==(const RenderPayloadRef&) const = default;
};

struct HitGeometryRef final {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;

    bool operator==(const HitGeometryRef&) const = default;
};

enum class InvalidationHintFlags : std::uint32_t {
    kNone = 0,
    kLayoutChanged = 1U << 0U,
    kResourceChanged = 1U << 1U,
    kOrderChanged = 1U << 2U,
};

struct InvalidationHints final {
    std::optional<WorldRect> worldDirty;
    InvalidationHintFlags flags = InvalidationHintFlags::kNone;
    // A hint is trusted only when both stamps match the delta that carries it.
    std::optional<SceneRevision> beforeRevision;
    std::optional<SceneRevision> afterRevision;
};

struct SceneRecord final {
    ObjectId objectId;
    SceneOrderKey orderKey;
    SceneObjectKind kind = SceneObjectKind::kShape;
    SceneRecordFlags flags = SceneRecordFlags::kNone;
    WorldRect worldBounds;
    ContentRevision contentRevision;
    RenderPayloadRef renderPayload;
    HitGeometryRef hitGeometry;
    semantic::Transform2D localTransform{};
    scene::DerivedGeometry derivedGeometry{};
    semantic::PropertyBag properties{};
    std::uint64_t hierarchyOrder = 0;

    bool operator==(const SceneRecord&) const = default;
};

enum class SceneMutationKind : std::uint8_t {
    kInsert,
    kUpdate,
    kRemove,
};

struct SceneMutation final {
    SceneMutationKind kind = SceneMutationKind::kInsert;
    ObjectId objectId;
    std::optional<SceneRecord> before;
    std::optional<SceneRecord> after;
};

struct CompiledSceneSnapshot final {
    SceneRevision sourceRevision;
    std::vector<SceneRecord> records;
};

struct CompiledSceneDelta final {
    SceneRevision beforeRevision;
    SceneRevision afterRevision;
    std::vector<SceneMutation> mutations;
    std::optional<InvalidationHints> hints;
};

} // namespace canvas
