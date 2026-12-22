#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/scene/testing/fake_render_scene.hpp"
#include "canvas/scene/testing/fake_spatial_index.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "incremental_runtime_full_oracle_adapter.hpp"
#include "object_store_mutator.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <vector>

namespace {
// The fixture uses IDs 1..9. Preserve the real projection in the Scene
// participant so it can publish dependent geometry on the next delta.
canvas::SceneRecord record(const canvas::InspectionRecord& source) {
    const auto slot = source.objectId.bytes[0];
    const bool group = source.kind == canvas::semantic::ObjectKind::kGroup;
    return canvas::SceneRecord{
        .objectId = source.objectId,
        .orderKey = canvas::SceneOrderKey(slot),
        .kind = group ? canvas::SceneObjectKind::kShape : static_cast<canvas::SceneObjectKind>(source.kind),
        .flags = group ? canvas::SceneRecordFlags::kNone : canvas::SceneRecordFlags::kVisible,
        .worldBounds = source.worldBounds,
        .contentRevision = canvas::ContentRevision(1),
        .renderPayload = canvas::RenderPayloadRef{slot, 1},
        .hitGeometry = canvas::HitGeometryRef{slot, 1},
        .localTransform = source.transform,
        .derivedGeometry = source.derivedGeometry,
        .properties = source.properties,
        .hierarchyOrder = source.hierarchyOrder,
    };
}

canvas::semantic::ObjectRecord semanticRecord(canvas::semantic::ObjectKind kind,
                                              std::uint64_t id,
                                              std::uint64_t seed) {
    canvas::semantic::ObjectRecord object;
    object.id = canvas::semantic::ObjectId::fromUint64(id);
    object.kind = kind;
    object.kind_version = 1;
    object.placement.order_key = canvas::semantic::OrderKey(
        std::vector<std::uint8_t>{static_cast<std::uint8_t>((id + seed) & 0xffU)});
    object.transform.tx = static_cast<double>((id + seed) % 17U);
    switch (kind) {
    case canvas::semantic::ObjectKind::kShape:
        object.content = canvas::semantic::ShapeContent{1, 10.0, 20.0}; break;
    case canvas::semantic::ObjectKind::kImage:
        object.content = canvas::semantic::ImageContent{.width = 11.0, .height = 12.0}; break;
    case canvas::semantic::ObjectKind::kVectorPath:
        object.content = canvas::semantic::VectorPathContent{}; break;
    case canvas::semantic::ObjectKind::kRichText:
        object.content = canvas::semantic::RichTextContent{}; break;
    case canvas::semantic::ObjectKind::kVectorStroke:
        object.content = canvas::semantic::VectorStrokeContent{}; break;
    case canvas::semantic::ObjectKind::kDabStroke:
        object.content = canvas::semantic::DabStrokeContent{}; break;
    case canvas::semantic::ObjectKind::kConnector:
        object.content = canvas::semantic::ConnectorContent{
            {canvas::semantic::FreePointEndpoint{{1, 2}}},
            {canvas::semantic::AttachedEndpoint{canvas::semantic::ObjectId::fromUint64(1),
                                               canvas::semantic::StablePortAnchor{4}}}};
        break;
    case canvas::semantic::ObjectKind::kSticky:
        object.content = canvas::semantic::StickyContent{13.0, 14.0}; break;
    case canvas::semantic::ObjectKind::kGroup:
        object.content = canvas::semantic::GroupContent{}; break;
    default:
        std::abort(); // The nine-kind fixture has no other producers.
    }
    return object;
}

bool equivalent(const canvas::RuntimeSceneRecord& actual,
                const canvas::testing::FullOracleRecord& expected) {
    return actual.objectId == expected.objectId && actual.kind == expected.kind &&
           actual.kindVersion == expected.kindVersion && actual.placement == expected.placement &&
           actual.transform == expected.transform && actual.properties == expected.properties &&
           actual.content == expected.content && actual.eraseMasks == expected.eraseMasks &&
           actual.geometryBounds == expected.geometryBounds &&
           actual.visualBounds == expected.visualBounds && actual.worldBounds == expected.worldBounds &&
           actual.directDependencies == expected.directDependencies;
}

class Compiler final : public canvas::ISemanticSceneCompiler {
  public:
    explicit Compiler(bool failIncremental = false) : failIncremental_(failIncremental) {}
    canvas::foundation::Result<canvas::CompiledSceneSnapshot> compileFull(
        const canvas::semantic::SemanticReadView& view) const override {
        using Result = canvas::foundation::Result<canvas::CompiledSceneSnapshot>;
        const auto full = canvas::FullSceneCompiler::compile(view);
        if (!full) return Result::failure(full.error());
        canvas::CompiledSceneSnapshot snapshot{canvas::SceneRevision(view.generation().value()), {}};
        for (const auto& row : full.value().records) snapshot.records.push_back(record(row));
        return Result::success(std::move(snapshot));
    }
    canvas::foundation::Result<canvas::CompiledSceneDelta> compilePreparedDelta(
        const canvas::semantic::SemanticReadView& view, const canvas::semantic::ChangeSet& changes,
        std::span<const canvas::RuntimeSceneRecord> affected, const canvas::SceneReadView& published) const override {
        auto delta = compileDelta(view, changes);
        if (!delta) return delta;
        for (const auto& row : affected) {
            const auto* previous = published.find(row.objectId);
            if (!previous) {
                const auto full = canvas::FullSceneCompiler::compile(view);
                if (!full) return canvas::foundation::Result<canvas::CompiledSceneDelta>::failure(full.error());
                const auto it = std::find_if(full.value().records.begin(), full.value().records.end(),
                    [&](const auto& candidate) { return candidate.objectId == row.objectId; });
                if (it == full.value().records.end()) return canvas::foundation::Result<canvas::CompiledSceneDelta>::failure(
                    {canvas::foundation::ErrorCode::kMissingObject, "Missing insertion target"});
                delta.value().mutations.push_back({canvas::SceneMutationKind::kInsert, row.objectId, std::nullopt, record(*it)});
                continue;
            }
            auto next = *previous;
            next.worldBounds = row.worldBounds;
            next.localTransform = row.transform;
            next.derivedGeometry = row.derivedGeometry;
            next.contentRevision = canvas::ContentRevision(view.generation().value());
            delta.value().mutations.push_back({canvas::SceneMutationKind::kUpdate, row.objectId, *previous, next});
        }
        return delta;
    }
    canvas::foundation::Result<canvas::CompiledSceneDelta> compileDelta(
        const canvas::semantic::SemanticReadView&,
        const canvas::semantic::ChangeSet& changes) const override {
        if (failIncremental_) {
            return canvas::foundation::Result<canvas::CompiledSceneDelta>::failure(
                {canvas::foundation::ErrorCode::kRequiresFullRebuild, "unsafe incremental"});
        }
        const auto beforeRevision = canvas::SceneRevision(changes.beforeGeneration().value());
        const auto afterRevision = canvas::SceneRevision(changes.afterGeneration().value());
        return canvas::foundation::Result<canvas::CompiledSceneDelta>::success(
            canvas::CompiledSceneDelta{
                .beforeRevision = beforeRevision,
                .afterRevision = afterRevision,
                .mutations = {},
                .hints = std::nullopt,
            });
    }

  private:
    bool failIncremental_ = false;
};
} // namespace

int main() {
    // A new root vector path in a routed scene must have the same geometry,
    // ordering and dependent connector route as the authoritative full build.
    for (const auto routing : {canvas::semantic::ConnectorRouting::kStraight,
                               canvas::semantic::ConnectorRouting::kOrthogonal,
                               canvas::semantic::ConnectorRouting::kCurved}) {
      for (const bool nested : {false, true}) {
       for (const std::uint64_t pathId : {8, 11}) {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        auto target = semanticRecord(semantic::ObjectKind::kShape, 1, 0);
        auto wire = semanticRecord(semantic::ObjectKind::kConnector, 7, 0);
        std::get<semantic::ConnectorContent>(wire.content).routing = routing;
        wire.kind_version = semantic::connectorKindVersion(routing);
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, target) ||
            !semantic::internal::ObjectStoreMutator::insertFresh(store, wire)) return EXIT_FAILURE;
        const auto group = semanticRecord(semantic::ObjectKind::kGroup, 9, 0);
        auto child = semanticRecord(semantic::ObjectKind::kShape, 10, 0);
        child.placement.parent_id = group.id;
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, group) ||
            !semantic::internal::ObjectStoreMutator::insertFresh(store, child)) return EXIT_FAILURE;
        auto before = semantic::SemanticReadView(store, semantic::SemanticGeneration(1));
        Scene scene(std::make_unique<testing::FakeRenderScene>(), std::make_unique<testing::FakeSpatialIndex>());
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        if (!runtime.recover(Compiler{}, SceneCommitInput(semantic::SemanticGeneration(1), before))) return EXIT_FAILURE;
        auto path = semanticRecord(semantic::ObjectKind::kVectorPath, pathId, 0);
        if (nested) path.placement.parent_id = group.id;
        std::get<semantic::VectorPathContent>(path.content).geometry.commands = {
            semantic::MoveTo{.point={2, 2}}, semantic::LineTo{.end={15, 15}}};
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, path)) return EXIT_FAILURE;
        auto after = semantic::SemanticReadView(store, semantic::SemanticGeneration(2));
        auto changes = semantic::ChangeSet::fromChanges(semantic::SemanticGeneration(1), semantic::SemanticGeneration(2),
            {{path.id, semantic::SemanticChangeFlags::kCreated, {}}});
        auto applied = runtime.apply(Compiler{}, SceneCommitInput(semantic::SemanticGeneration(1),
                                      semantic::SemanticGeneration(2), after, &changes));
        const auto expectedDisposition = nested ? SceneSyncDisposition::kRebuiltFull : SceneSyncDisposition::kAppliedIncremental;
        if (!applied || applied.value().disposition != expectedDisposition) {
            std::cerr << "vector path insertion used an unexpected projection path\n"; return EXIT_FAILURE;
        }
        const auto full = FullSceneCompiler::compile(after);
        if (!full || full.value().records.size() != runtime.runtimeScene().records().size()) return EXIT_FAILURE;
        for (const auto& expected : full.value().records) {
            const auto* actual = runtime.runtimeScene().find(expected.objectId);
            if (!actual || actual->geometryBounds != expected.geometryBounds ||
                actual->visualBounds != expected.visualBounds || actual->worldBounds != expected.worldBounds ||
                actual->derivedGeometry != expected.derivedGeometry || actual->directDependencies != expected.directDependencies ||
                actual->hierarchyOrder != expected.hierarchyOrder) {
                std::cerr << "vector path insertion diverged from full projection routing=" << static_cast<int>(routing)
                          << " nested=" << nested << " path=" << pathId
                          << " object=" << static_cast<unsigned>(expected.objectId.bytes[0])
                          << " order=" << (actual ? actual->hierarchyOrder : 0) << "/" << expected.hierarchyOrder
                          << " geometry=" << (actual && actual->derivedGeometry == expected.derivedGeometry)
                          << " bounds=" << (actual && actual->worldBounds == expected.worldBounds) << "\n";
                return EXIT_FAILURE;
            }
        }
       }
      }
    }
    for (std::uint64_t seed = 11; seed <= 13; ++seed) {
        canvas::semantic::ReferenceObjectStore store;
        for (std::uint64_t id = 1; id <= 9; ++id) {
            if (!canvas::semantic::internal::ObjectStoreMutator::insertFresh(
                    store, semanticRecord(static_cast<canvas::semantic::ObjectKind>(id), id, seed))) {
                return EXIT_FAILURE;
            }
        }
        const canvas::semantic::SemanticReadView view(store, canvas::semantic::SemanticGeneration(1));
        const auto oracle = canvas::testing::compileFullOracle(view);
        if (!oracle.valid || oracle.records.size() != 9) return EXIT_FAILURE;
        canvas::Scene scene(std::make_unique<canvas::testing::FakeRenderScene>(),
                            std::make_unique<canvas::testing::FakeSpatialIndex>());
        canvas::SceneBinding binding(scene);
        canvas::IncrementalRuntimeCoordinator runtime(binding);
        const canvas::SceneCommitInput seedInput(canvas::semantic::SemanticGeneration(1), view);
        if (!runtime.recover(Compiler{}, seedInput)) return EXIT_FAILURE;
        const auto wireId = canvas::semantic::ObjectId::fromUint64(7);
        const auto* wire = runtime.runtimeScene().find(wireId);
        if (!wire) return EXIT_FAILURE;
        const auto oldBounds = wire->geometryBounds;
        for (std::uint64_t step = 2; step <= 1002; ++step) {
            const auto before = canvas::semantic::SemanticGeneration(step - 1);
            const auto after = canvas::semantic::SemanticGeneration(step);
            std::vector<canvas::semantic::ObjectSemanticChange> edits;
            if (step == 1002) {
                // Only the target changes. The attached connector's display
                // route and expanded bounds must follow in this publication.
                auto target = semanticRecord(canvas::semantic::ObjectKind::kShape, 1, seed);
                target.transform.tx += 60;
                if (!canvas::semantic::internal::ObjectStoreMutator::replaceExisting(store, target))
                    return EXIT_FAILURE;
                edits.push_back({target.id, canvas::semantic::SemanticChangeFlags::kTransform, {}});
            }
            const auto changes = canvas::semantic::ChangeSet::fromChanges(before, after, std::move(edits));
            const auto incrementalView = canvas::semantic::SemanticReadView(store, after);
            const canvas::SceneCommitInput input(before, after, incrementalView, &changes);
            const auto applied = runtime.apply(Compiler{}, input);
            if (!applied || applied.value().disposition != canvas::SceneSyncDisposition::kAppliedIncremental) {
                std::cerr << "R07 apply failure seed=" << seed << " step=" << step;
                if (!applied) std::cerr << " code=" << static_cast<int>(applied.error().code) << " msg=" << applied.error().message;
                std::cerr << "\n";
                return EXIT_FAILURE;
            }
            const auto reference = canvas::testing::compileFullOracle(incrementalView);
            if (!reference.valid || reference.generation != after ||
                reference.records.size() != runtime.runtimeScene().records().size()) {
                std::cerr << "R07 mismatch seed=" << seed << " step=" << step << "\n";
                return EXIT_FAILURE;
            }
            const auto publishedScene = scene.read();
            for (const auto& expected : reference.records) {
                const auto* actual = runtime.runtimeScene().find(expected.objectId);
                const auto* published = publishedScene.find(expected.objectId);
                if (!actual || !equivalent(*actual, expected) || !published ||
                    published->worldBounds != expected.worldBounds) {
                    std::cerr << "R07 record divergence seed=" << seed << " step=" << step
                              << " object_byte0=" << static_cast<unsigned>(expected.objectId.bytes[0]) << "\n";
                    return EXIT_FAILURE;
                }
            }
        }
        if (runtime.runtimeScene().find(wireId)->geometryBounds == oldBounds) return EXIT_FAILURE;
    }

    // Incremental staging must consume the canonical ChangeSet and preserve
    // unaffected published records instead of rebuilding from the entire view.
    {
        canvas::semantic::ReferenceObjectStore store;
        const auto first = semanticRecord(canvas::semantic::ObjectKind::kShape, 1, 41);
        const auto second = semanticRecord(canvas::semantic::ObjectKind::kImage, 2, 41);
        if (!canvas::semantic::internal::ObjectStoreMutator::insertFresh(store, first) ||
            !canvas::semantic::internal::ObjectStoreMutator::insertFresh(store, second)) {
            return EXIT_FAILURE;
        }
        const auto seedView = canvas::semantic::SemanticReadView(
            store, canvas::semantic::SemanticGeneration(1));
        const auto view = canvas::semantic::SemanticReadView(
            store, canvas::semantic::SemanticGeneration(2));
        const auto changes = canvas::semantic::ChangeSet::fromChanges(
            canvas::semantic::SemanticGeneration(1), canvas::semantic::SemanticGeneration(2),
            {canvas::semantic::ObjectSemanticChange{
                .object_id = second.id,
                .flags = canvas::semantic::SemanticChangeFlags::kTransform,
                .changed_fields = {7U}}});
        canvas::Scene scene(std::make_unique<canvas::testing::FakeRenderScene>(),
                            std::make_unique<canvas::testing::FakeSpatialIndex>());
        canvas::SceneBinding binding(scene);
        canvas::IncrementalRuntimeCoordinator runtime(binding);
        const canvas::SceneCommitInput seedInput(
            canvas::semantic::SemanticGeneration(1), seedView);
        if (!runtime.recover(Compiler{}, seedInput)) return EXIT_FAILURE;
        const auto before = runtime.runtimeScene().find(first.id);
        if (before == nullptr) return EXIT_FAILURE;
        const auto beforeId = before->objectId;
        const auto input = canvas::SceneCommitInput(
            canvas::semantic::SemanticGeneration(1),
            canvas::semantic::SemanticGeneration(2), view, &changes);
        const auto applied = runtime.apply(Compiler{}, input);
        if (!applied || runtime.runtimeScene().generation() != canvas::semantic::SemanticGeneration(2) ||
            runtime.runtimeScene().find(first.id) == nullptr ||
            runtime.runtimeScene().find(first.id)->objectId != beforeId) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}
