#include "canvas/scene/incremental_runtime_coordinator.hpp"
#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/scene/testing/fake_render_scene.hpp"
#include "canvas/scene/testing/fake_spatial_index.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/interaction/internal/intent_scene_changes.hpp"
#include "incremental_runtime_full_oracle_adapter.hpp"
#include "incremental_runtime_test_access.hpp"
#include "object_store_mutator.hpp"

#include <algorithm>
#include <array>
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
    // Inject inputs only to force rejection after participant preparation;
    // this is not a recovery proof or a successful semantic undo.
    {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        const auto item = semanticRecord(semantic::ObjectKind::kShape, 1, 0);
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, item)) return EXIT_FAILURE;
        auto renderer = std::make_unique<testing::FakeRenderScene>(); auto* render = renderer.get();
        auto indexer = std::make_unique<testing::FakeSpatialIndex>(); auto* index = indexer.get();
        Scene scene(std::move(renderer), std::move(indexer));
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        const semantic::SemanticReadView view(store, semantic::SemanticGeneration(1));
        if (!runtime.recover(Compiler{}, SceneCommitInput(view.generation(), view))) return EXIT_FAILURE;
        const auto oldRevision = scene.revision(); const auto oldRender = render->stateDigest();
        const auto oldIndex = index->stateDigest(); const auto* oldRecord = runtime.runtimeScene().find(item.id);
        if (!oldRecord) return EXIT_FAILURE;
        const auto oldBody = oldRecord->content.shared();
        semantic::DesignStateV1 retired; semantic::internal::IdentityRecord identity;
        identity.key = {semantic::internal::IdentityScope::kDocument, semantic::ObjectId::fromUint64(3), {}, {}};
        identity.role = identity.origin.initial_role = semantic::internal::IdentityRole::kObject;
        identity.origin.creation_operation = semantic::OperationId{semantic::ObjectId::fromUint64(4)};
        identity.retired_by = semantic::OperationId{semantic::ObjectId::fromUint64(5)};
        retired.document_identities.push_back(identity);
        semantic::ResourceManifest manifest;
        const semantic::DocumentId document{semantic::ObjectId::fromUint64(6)};
        std::array<std::size_t, 18> checkpoints{};
        IncrementalRuntimeTestAccess::observeCheckpoints(runtime, +[](void* context, RuntimeCheckpoint checkpoint) noexcept {
            auto& counts = *static_cast<std::array<std::size_t, 18>*>(context);
            const auto i = static_cast<std::size_t>(checkpoint);
            if (i < counts.size()) ++counts[i];
        }, &checkpoints);
        const auto count = [&](RuntimeCheckpoint checkpoint) { return checkpoints[static_cast<std::size_t>(checkpoint)]; };
        IncrementalRuntimeTestAccess::failAt(runtime, RuntimeCheckpoint::kAfterSpatialPrepare);
        if (IncrementalRuntimeTestAccess::prepareRecoveryForRejection(runtime, nullptr, retired, manifest, document, view.generation()))
            return EXIT_FAILURE;
        if (count(RuntimeCheckpoint::kBeforeSpatialPrepare) != 1 ||
            count(RuntimeCheckpoint::kAfterSpatialPrepare) != 1 ||
            count(RuntimeCheckpoint::kBeforeInvalidationFinalization) != 0) {
            std::cerr << "recovery checkpoint sequence before/after/next: "
                      << count(RuntimeCheckpoint::kBeforeSpatialPrepare) << '/'
                      << count(RuntimeCheckpoint::kAfterSpatialPrepare) << '/'
                      << count(RuntimeCheckpoint::kBeforeInvalidationFinalization) << '\n';
            return EXIT_FAILURE;
        }
        if (scene.revision() != oldRevision || scene.semanticGeneration() != view.generation() ||
            runtime.runtimeScene().generation() != view.generation() ||
            render->stateDigest() != oldRender || index->stateDigest() != oldIndex ||
            !runtime.runtimeScene().find(item.id) || runtime.runtimeScene().find(item.id)->content.shared() != oldBody)
            return EXIT_FAILURE;
        IncrementalRuntimeTestAccess::clear(runtime);
        // Same injected Scene inputs, with no fault, must advance past the
        // checkpoint. Abort the prepared values: no owner proof exists here.
        checkpoints.fill(0);
        const bool preparedControl = IncrementalRuntimeTestAccess::prepareRecoveryForRejection(
            runtime, nullptr, retired, manifest, document, view.generation());
        if (!preparedControl ||
            count(RuntimeCheckpoint::kAfterSpatialPrepare) != 1 ||
            count(RuntimeCheckpoint::kBeforeInvalidationFinalization) != 1 || !runtime.intentBasisMatches()) {
            std::cerr << "recovery control prepared/after/next: " << preparedControl << '/'
                      << count(RuntimeCheckpoint::kAfterSpatialPrepare) << '/'
                      << count(RuntimeCheckpoint::kBeforeInvalidationFinalization) << '\n';
            return EXIT_FAILURE;
        }
        runtime.abortIntent();
        if (scene.revision() != oldRevision || scene.semanticGeneration() != view.generation() ||
            runtime.runtimeScene().generation() != view.generation() || render->stateDigest() != oldRender ||
            index->stateDigest() != oldIndex || !runtime.runtimeScene().find(item.id) ||
            runtime.runtimeScene().find(item.id)->content.shared() != oldBody) return EXIT_FAILURE;
        checkpoints.fill(0);
        retired.version = 2;
        const bool invalidPrepared = IncrementalRuntimeTestAccess::prepareRecoveryForRejection(
            runtime, nullptr, retired, manifest, document, view.generation());
        if (invalidPrepared || std::any_of(checkpoints.begin(), checkpoints.end(), [](std::size_t n) { return n != 0; })) {
            std::cerr << "version 2 recovery accepted or reached a checkpoint\n";
            return EXIT_FAILURE;
        }
        if (scene.revision() != oldRevision || scene.semanticGeneration() != view.generation() ||
            runtime.runtimeScene().generation() != view.generation() ||
            render->stateDigest() != oldRender || index->stateDigest() != oldIndex ||
            !runtime.runtimeScene().find(item.id) || runtime.runtimeScene().find(item.id)->content.shared() != oldBody)
            return EXIT_FAILURE;
        IncrementalRuntimeTestAccess::observeCheckpoints(runtime, nullptr, nullptr);
    }
    // Inject an ordinary staged store to exercise the existing intent owner
    // path.  This is not a committed design transaction or a Frame admission.
    {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        auto item = semanticRecord(semantic::ObjectKind::kShape, 1, 0);
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, item)) return EXIT_FAILURE;
        Scene scene(std::make_unique<testing::FakeRenderScene>(), std::make_unique<testing::FakeSpatialIndex>());
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        const semantic::SemanticReadView before(store, semantic::SemanticGeneration(1));
        if (!runtime.recover(Compiler{}, SceneCommitInput(before.generation(), before))) return EXIT_FAILURE;
        const auto oldRevision = scene.revision();
        item.transform.tx += 20;
        if (!semantic::internal::ObjectStoreMutator::replaceExisting(store, item)) return EXIT_FAILURE;
        const semantic::SemanticReadView after(store, semantic::SemanticGeneration(2));
        const auto changes = semantic::ChangeSet::fromChanges(before.generation(), after.generation(),
            {{item.id, semantic::SemanticChangeFlags::kTransform, {}}});
        const SceneCommitInput input(before.generation(), after.generation(), after, &changes);
        if (!runtime.prepareIntent(Compiler{}, input) || !runtime.intentBasisMatches()) return EXIT_FAILURE;
        struct Observation { Scene* scene; IncrementalRuntimeCoordinator* runtime; SceneRevision revision; bool gated = false; };
        Observation observation{&scene, &runtime, oldRevision};
        IncrementalRuntimeTestAccess::observe(runtime, [](void* context) noexcept {
            auto& o = *static_cast<Observation*>(context);
            const auto hit = o.scene->hitTest({{0, 0}, 0, {}, 1});
            if (!hit && hit.error().code == foundation::ErrorCode::kParticipantRejected) {
                o.gated = o.scene->revision() == o.revision &&
                    o.runtime->runtimeScene().generation() == semantic::SemanticGeneration(1);
            }
        }, &observation);
        runtime.commitIntent();
        IncrementalRuntimeTestAccess::observe(runtime, nullptr, nullptr);
        if (!observation.gated || !runtime.publicationObservationCoherent() ||
            runtime.runtimeScene().generation() != after.generation() ||
            scene.semanticGeneration() != after.generation()) {
            std::cerr << "intent publication exposed inconsistent generations\n"; return EXIT_FAILURE;
        }
    }
    // Invalid Frame data must not partially replace the real coordinator's
    // previously published Group, render cache or spatial index. The store
    // mutations are test injections, not admitted semantic operations.
    {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        auto group = semanticRecord(semantic::ObjectKind::kGroup, 1, 0);
        auto child = semanticRecord(semantic::ObjectKind::kShape, 2, 0);
        child.placement.parent_id = group.id;
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, group) ||
            !semantic::internal::ObjectStoreMutator::insertFresh(store, child)) return EXIT_FAILURE;
        auto render = std::make_unique<testing::FakeRenderScene>(); auto* renderPort = render.get();
        auto spatial = std::make_unique<testing::FakeSpatialIndex>(); auto* spatialPort = spatial.get();
        Scene scene(std::move(render), std::move(spatial));
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        const semantic::SemanticReadView first(store, semantic::SemanticGeneration(1));
        if (!runtime.recover(Compiler{}, SceneCommitInput(first.generation(), first))) return EXIT_FAILURE;
        const auto renderDigest = renderPort->stateDigest(); const auto spatialDigest = spatialPort->stateDigest();
        const auto revision = scene.revision();
        const auto* initialChild = runtime.runtimeScene().find(child.id);
        if (!initialChild) return EXIT_FAILURE;
        const auto cachedBody = initialChild->content.shared();
        const auto cachedIndex = initialChild->geometryIndex;
        const auto initialQuery = scene.query(SceneQuery{{-100, -100, 100, 100}});
        if (!initialQuery) return EXIT_FAILURE;
        semantic::FrameContentV1 data; data.axis = semantic::DesignAxis::kVertical;
        data.width = {semantic::DesignSizing::kFixed, 20}; data.height = {semantic::DesignSizing::kHug, {}};
        data.main_align = data.cross_align = semantic::DesignAlign::kStart;
        auto mismatched = group; mismatched.content = data;
        if (!semantic::internal::ObjectStoreMutator::replaceExisting(store, mismatched)) return EXIT_FAILURE;
        const semantic::SemanticReadView bad(store, semantic::SemanticGeneration(2));
        const auto change = semantic::ChangeSet::fromChanges(first.generation(), bad.generation(),
            {{group.id, semantic::SemanticChangeFlags::kContent, {}}});
        if (runtime.apply(Compiler{}, SceneCommitInput(first.generation(), bad.generation(), bad, &change)) ||
            runtime.recover(Compiler{}, SceneCommitInput(bad.generation(), bad)) || scene.revision() != revision ||
            renderPort->stateDigest() != renderDigest || spatialPort->stateDigest() != spatialDigest ||
            !runtime.runtimeScene().find(child.id) || runtime.runtimeScene().find(child.id)->content.shared() != cachedBody ||
            runtime.runtimeScene().find(child.id)->geometryIndex != cachedIndex ||
            !scene.query(SceneQuery{{-100, -100, 100, 100}}) ||
            scene.query(SceneQuery{{-100, -100, 100, 100}}).value().backToFront != initialQuery.value().backToFront) {
            std::cerr << "Frame mismatch altered published scene or index\n"; return EXIT_FAILURE;
        }
        // A changed child can enter the dependent path while its parent is
        // the malformed FrameContent/Group pair. The parent context must not
        // reach the world projector or publish a partial patch.
        const auto childChange = semantic::ChangeSet::fromChanges(first.generation(), bad.generation(),
            {{child.id, semantic::SemanticChangeFlags::kContent, {}}});
        if (runtime.apply(Compiler{}, SceneCommitInput(first.generation(), bad.generation(), bad, &childChange)) ||
            scene.revision() != revision || renderPort->stateDigest() != renderDigest ||
            spatialPort->stateDigest() != spatialDigest || !runtime.runtimeScene().find(child.id)) return EXIT_FAILURE;
        if (!semantic::internal::ObjectStoreMutator::replaceExisting(store, group)) return EXIT_FAILURE;
        const semantic::SemanticReadView restored(store, semantic::SemanticGeneration(3));
        if (!runtime.recover(Compiler{}, SceneCommitInput(restored.generation(), restored)) ||
            !runtime.runtimeScene().find(child.id) || !scene.read().find(child.id)) return EXIT_FAILURE;
        semantic::ObjectRecord frame; frame.id = semantic::ObjectId::fromUint64(3);
        frame.kind = semantic::ObjectKind::kFrame; frame.kind_version = 1;
        frame.placement = {group.id, semantic::OrderKey({3})}; frame.content = data;
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, frame)) return EXIT_FAILURE;
        const semantic::SemanticReadView inserted(store, semantic::SemanticGeneration(4));
        const auto creation = semantic::ChangeSet::fromChanges(restored.generation(), inserted.generation(),
            {{frame.id, semantic::SemanticChangeFlags::kCreated, {}}});
        const auto priorRevision = scene.revision(); const auto priorSpatial = spatialPort->stateDigest();
        const auto omitted = semantic::ChangeSet::fromChanges(restored.generation(), inserted.generation(), {});
        if (runtime.apply(Compiler{}, SceneCommitInput(restored.generation(), inserted.generation(), inserted, &omitted)) ||
            scene.revision() != priorRevision || spatialPort->stateDigest() != priorSpatial) return EXIT_FAILURE;
        if (runtime.apply(Compiler{}, SceneCommitInput(restored.generation(), inserted.generation(), inserted, &creation)) ||
            runtime.recover(Compiler{}, SceneCommitInput(inserted.generation(), inserted)) ||
            scene.revision() != priorRevision || spatialPort->stateDigest() != priorSpatial ||
            !runtime.runtimeScene().find(child.id)) return EXIT_FAILURE;
        if (!semantic::internal::ObjectStoreMutator::eraseExisting(store, frame.id)) return EXIT_FAILURE;
        const semantic::SemanticReadView final(store, semantic::SemanticGeneration(5));
        if (!runtime.recover(Compiler{}, SceneCommitInput(final.generation(), final))) return EXIT_FAILURE;
    }
    // A design-only semantic change has no object IDs. Until same-owner design
    // resolution exists, neither an incremental no-op nor full recovery may
    // publish the old projection under the new generation.
    {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        const auto item = semanticRecord(semantic::ObjectKind::kShape, 1, 0);
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, item)) return EXIT_FAILURE;
        const semantic::SemanticReadView before(store, semantic::SemanticGeneration(1));
        const semantic::SemanticReadView after(store, semantic::SemanticGeneration(2));
        Scene scene(std::make_unique<testing::FakeRenderScene>(), std::make_unique<testing::FakeSpatialIndex>());
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        if (!runtime.recover(Compiler{}, SceneCommitInput(semantic::SemanticGeneration(1), before))) return EXIT_FAILURE;
        const auto revision = scene.revision();
        const auto changes = semantic::ChangeSet::fromChanges(
            semantic::SemanticGeneration(1), semantic::SemanticGeneration(2), {}, {}, false, true);
        const SceneCommitInput input(semantic::SemanticGeneration(1), semantic::SemanticGeneration(2), after, &changes);
        const auto plan = runtime.plan(after, changes);
        const auto result = runtime.apply(Compiler{}, input);
        if (plan || result || result.error().code != foundation::ErrorCode::kParticipantRejected ||
            runtime.prepareIntent(Compiler{}, input) || runtime.runtimeScene().generation() != semantic::SemanticGeneration(1) ||
            scene.semanticGeneration() != semantic::SemanticGeneration(1) || scene.revision() != revision ||
            !scene.read().find(item.id)) {
            std::cerr << "design-only change escaped projection guard\n"; return EXIT_FAILURE;
        }
        const semantic::SemanticReadView gapView(store, semantic::SemanticGeneration(10));
        const auto gap = semantic::ChangeSet::fromChanges(
            semantic::SemanticGeneration(9), semantic::SemanticGeneration(10), {}, {}, false, true);
        const SceneCommitInput gapInput(semantic::SemanticGeneration(9), semantic::SemanticGeneration(10), gapView, &gap);
        const auto gapResult = runtime.apply(Compiler{}, gapInput);
        if (gapResult || gapResult.error().code != foundation::ErrorCode::kParticipantRejected ||
            runtime.runtimeScene().generation() != semantic::SemanticGeneration(1) || scene.revision() != revision) {
            std::cerr << "design change escaped via gap recovery\n"; return EXIT_FAILURE;
        }
        const auto unrelated = semantic::ChangeSet::fromChanges(
            semantic::SemanticGeneration(1), semantic::SemanticGeneration(2), {});
        const SceneCommitInput clean(semantic::SemanticGeneration(1), semantic::SemanticGeneration(2), after, &unrelated);
        if (!runtime.apply(Compiler{}, clean) || runtime.runtimeScene().generation() != semantic::SemanticGeneration(2)) {
            std::cerr << "ordinary empty change stopped advancing\n"; return EXIT_FAILURE;
        }
    }
    // The design state can be set or cleared at either point in a batch; the
    // merged event must reach the actual intent consumer in both orders.
    for (const bool designFirst : {false, true}) {
        using namespace canvas;
        semantic::ReferenceObjectStore store;
        const auto item = semanticRecord(semantic::ObjectKind::kShape, 1, 0);
        if (!semantic::internal::ObjectStoreMutator::insertFresh(store, item)) return EXIT_FAILURE;
        const semantic::SemanticReadView before(store, semantic::SemanticGeneration(1));
        const semantic::SemanticReadView final(store, semantic::SemanticGeneration(3));
        Scene scene(std::make_unique<testing::FakeRenderScene>(), std::make_unique<testing::FakeSpatialIndex>());
        SceneBinding binding(scene); IncrementalRuntimeCoordinator runtime(binding);
        if (!runtime.recover(Compiler{}, SceneCommitInput(semantic::SemanticGeneration(1), before))) return EXIT_FAILURE;
        const auto first = semantic::ChangeSet::fromChanges(semantic::SemanticGeneration(1),
            semantic::SemanticGeneration(2), {}, {}, false, designFirst);
        const auto second = semantic::ChangeSet::fromChanges(semantic::SemanticGeneration(2),
            semantic::SemanticGeneration(3), {{item.id, semantic::SemanticChangeFlags::kProperties, {}}}, {}, false, !designFirst);
        interaction::internal::IntentSceneChanges accumulator;
        accumulator.append(first); accumulator.append(second);
        const auto merged = std::move(accumulator).finish(semantic::SemanticGeneration(1), semantic::SemanticGeneration(3));
        const SceneCommitInput input(semantic::SemanticGeneration(1), semantic::SemanticGeneration(3), final, &merged);
        if (!merged.designStateChanged() || runtime.prepareIntent(Compiler{}, input) ||
            runtime.runtimeScene().generation() != semantic::SemanticGeneration(1)) {
            std::cerr << "intent lost design invalidation\n"; return EXIT_FAILURE;
        }
    }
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
