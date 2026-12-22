#include "canvas/scene/paint_order.hpp"
#include "canvas/scene/direct_render_scene.hpp"
#include "canvas/scene/scene.hpp"
#include "canvas/scene/scene_record_store.hpp"
#include "canvas/scene/shadow_render_scene.hpp"
#include "canvas/scene/testing/fake_render_scene.hpp"
#include "canvas/scene/uniform_grid_spatial_index.hpp"
#include "canvas/scene/testing/fake_spatial_index.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using canvas::CompiledSceneDelta;
using canvas::CompiledSceneSnapshot;
using canvas::ContentRevision;
using canvas::DirectRenderScene;
using canvas::HitGeometryRef;
using canvas::HitTestKindMask;
using canvas::HitTestRequest;
using canvas::ObjectId;
using canvas::PreciseHitRequest;
using canvas::RenderPayloadRef;
using canvas::Scene;
using canvas::SceneMutation;
using canvas::SceneMutationKind;
using canvas::SceneOrderKey;
using canvas::SceneQuery;
using canvas::SceneRecord;
using canvas::SceneRecordFlags;
using canvas::SceneRecordStore;
using canvas::SceneRevision;
using canvas::ShadowRenderScene;
using canvas::SpatialMutation;
using canvas::UniformGridSpatialIndex;
using canvas::WorldPoint;
using canvas::WorldRect;
using canvas::foundation::ErrorCode;

struct TestContext final {
    int failures = 0;

    void expect(bool condition, std::string_view expression, int line) {
        if (!condition) {
            std::cerr << "line " << line << ": expectation failed: " << expression << '\n';
            ++failures;
        }
    }
};

#define EXPECT(context, expression) (context).expect((expression), #expression, __LINE__)

SceneRecord makeRecord(std::uint64_t id, std::uint64_t order, WorldRect bounds) {
    return SceneRecord{
        .objectId = ObjectId::fromUint64(id),
        .orderKey = SceneOrderKey(order),
        .flags = SceneRecordFlags::kVisible,
        .worldBounds = bounds,
        .contentRevision = ContentRevision(1),
        .renderPayload = RenderPayloadRef{static_cast<std::uint32_t>(id - 1U), 1U},
        .hitGeometry = HitGeometryRef{static_cast<std::uint32_t>(id - 1U), 1U},
    };
}

void testRecordStoreReplaceAndValidation(TestContext& context) {
    SceneRecordStore store;
    const SceneRecord first = makeRecord(1U, 20U, WorldRect{-20.0F, -10.0F, -5.0F, 5.0F});
    const SceneRecord second = makeRecord(2U, 10U, WorldRect{8.0F, 7.0F, 16.0F, 18.0F});
    auto prepared = store.prepareReplace(std::vector<SceneRecord>{first, second});
    EXPECT(context, prepared.hasValue());
    if (!prepared) {
        return;
    }
    EXPECT(context, prepared.value().records()[0].objectId == second.objectId);
    EXPECT(context, prepared.value().find(first.objectId) != nullptr);
    const WorldRect expectedBounds{-20.0F, -10.0F, 16.0F, 18.0F};
    EXPECT(context, prepared.value().contentBounds() == expectedBounds);
    store.commit(std::move(prepared.value()));
    EXPECT(context, store.records().size() == 2U);
    const auto secondHandle = store.handleFor(second.objectId);
    EXPECT(context, secondHandle != 0 && secondHandle != store.handleFor(first.objectId));
    const auto* found = store.find(second.objectId);
    EXPECT(context, found && *found == second);
    EXPECT(context, store.records()[0] == second && store.records()[1] == first);
    EXPECT(context, store.estimatedBytes() >= sizeof(SceneRecordStore));

    const auto duplicate = store.prepareReplace(std::vector<SceneRecord>{first, first});
    EXPECT(context, !duplicate.hasValue());
    EXPECT(context, duplicate.error().code == ErrorCode::kDuplicateObject);
    SceneRecord invalid = first;
    invalid.renderPayload.generation = 0U;
    const auto invalidResult = store.prepareReplace(std::vector<SceneRecord>{invalid});
    EXPECT(context, !invalidResult.hasValue());
    EXPECT(context, invalidResult.error().code == ErrorCode::kInvalidReference);
    EXPECT(context, store.records().size() == 2U);
    EXPECT(context, store.handleFor(second.objectId) == secondHandle);
    auto replacement = store.prepareReplace(std::vector<SceneRecord>{first});
    EXPECT(context, replacement.hasValue());
    if (!replacement) return;
    store.commit(std::move(replacement.value()));
    EXPECT(context, store.find(second.objectId) == nullptr && store.handleFor(second.objectId) == 0);
    auto restored = store.prepareReplace(std::vector<SceneRecord>{second, first});
    EXPECT(context, restored.hasValue());
    if (!restored) return;
    store.commit(std::move(restored.value()));
    EXPECT(context, store.handleFor(second.objectId) != 0 && store.handleFor(second.objectId) != secondHandle);
    EXPECT(context, store.records()[0] == second && store.records()[1] == first);
}

void testDirectRenderSceneFullReplace(TestContext& context) {
    DirectRenderScene render;
    const SceneRecord back = makeRecord(1U, 10U, WorldRect{-4.0F, -3.0F, 4.0F, 5.0F});
    const SceneRecord front = makeRecord(2U, 20U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    auto prepared = render.prepareReplace(std::vector<SceneRecord>{back, front}, SceneRevision(7U));
    EXPECT(context, prepared.hasValue());
    if (!prepared) {
        return;
    }
    render.commit(std::move(prepared.value()));
    EXPECT(context, render.diagnostics().revision == SceneRevision(7U));
    EXPECT(context, render.diagnostics().nodeCount == 2U);

    const std::vector<ObjectId> order{back.objectId, front.objectId};
    const auto drawList = render.buildDrawList(order);
    EXPECT(context, drawList.hasValue());
    if (drawList) {
        EXPECT(context, drawList.value().revision == SceneRevision(7U));
        EXPECT(context, drawList.value().items.size() == 2U);
        EXPECT(context, drawList.value().items[0].renderPayload == back.renderPayload);
        EXPECT(context, drawList.value().items[1].renderPayload == front.renderPayload);
    }
    const auto inside =
        render.preciseHitTest(PreciseHitRequest{back.objectId, WorldPoint{0.0F, 0.0F}, 0.0F});
    const auto near =
        render.preciseHitTest(PreciseHitRequest{back.objectId, WorldPoint{5.0F, 5.0F}, 1.0F});
    const auto outside =
        render.preciseHitTest(PreciseHitRequest{back.objectId, WorldPoint{6.1F, 5.0F}, 1.0F});
    EXPECT(context, inside.hasValue() && inside.value().hit);
    EXPECT(context, near.hasValue() && near.value().hit);
    EXPECT(context, outside.hasValue() && !outside.value().hit);

    auto delta =
        render.prepareApply(std::vector<SceneMutation>{}, SceneRevision(7U), SceneRevision(8U));
    EXPECT(context, delta.hasValue());
    if (delta) {
        render.commit(std::move(delta.value()));
        EXPECT(context, render.diagnostics().revision == SceneRevision(8U));
        EXPECT(context, render.diagnostics().nodeCount == 2U);
    }
    const auto stale =
        render.prepareApply(std::vector<SceneMutation>{}, SceneRevision(7U), SceneRevision(9U));
    EXPECT(context, !stale.hasValue());
    EXPECT(context, stale.error().code == ErrorCode::kInvalidRevision);
}

std::vector<ObjectId> bruteForce(std::span<const canvas::SpatialRecord> records,
                                 const WorldRect& query) {
    std::vector<ObjectId> result;
    for (const canvas::SpatialRecord& record : records) {
        if (record.worldBounds.intersects(query)) {
            result.push_back(record.objectId);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

void testUniformGridMatchesBruteForce(TestContext& context) {
    bool invalidSizeRejected = false;
    try {
        static_cast<void>(UniformGridSpatialIndex(0.0F));
    } catch (const std::invalid_argument&) {
        invalidSizeRejected = true;
    }
    EXPECT(context, invalidSizeRejected);

    const std::vector<canvas::SpatialRecord> records{
        {ObjectId::fromUint64(1U), WorldRect{-300.0F, -300.0F, -10.0F, -10.0F}},
        {ObjectId::fromUint64(2U), WorldRect{-20.0F, -20.0F, 20.0F, 20.0F}},
        {ObjectId::fromUint64(3U), WorldRect{10.0F, 10.0F, 700.0F, 700.0F}},
        {ObjectId::fromUint64(4U), WorldRect{512.0F, -512.0F, 512.0F, -512.0F}},
    };
    UniformGridSpatialIndex index(256.0F);
    auto prepared = index.prepareReplace(records, SceneRevision(3U));
    EXPECT(context, prepared.hasValue());
    if (!prepared) {
        return;
    }
    index.commit(std::move(prepared.value()));

    for (const WorldRect query : {
             WorldRect{-512.0F, -512.0F, 0.0F, 0.0F},
             WorldRect{-1.0F, -1.0F, 513.0F, 513.0F},
             WorldRect{255.0F, 255.0F, 513.0F, 513.0F},
         }) {
        const auto actual = index.query(query);
        EXPECT(context, actual.hasValue());
        if (!actual) {
            continue;
        }
        std::vector<ObjectId> actualIds = actual.value().candidates;
        std::sort(actualIds.begin(), actualIds.end());
        EXPECT(context, actualIds == bruteForce(records, query));
        EXPECT(context, std::adjacent_find(actualIds.begin(), actualIds.end()) == actualIds.end());
    }

    const auto pointQuery = index.query(WorldRect{512.0F, -512.0F, 512.0F, -512.0F});
    EXPECT(context, pointQuery.hasValue());
    auto delta =
        index.prepareApply(std::vector<SpatialMutation>{}, SceneRevision(3U), SceneRevision(4U));
    EXPECT(context, delta.hasValue());
    if (delta) {
        index.commit(std::move(delta.value()));
        EXPECT(context, index.diagnostics().revision == SceneRevision(4U));
        EXPECT(context, index.diagnostics().recordCount == records.size());
    }
    const auto stale =
        index.prepareApply(std::vector<SpatialMutation>{}, SceneRevision(3U), SceneRevision(5U));
    EXPECT(context, !stale.hasValue());
    EXPECT(context, stale.error().code == ErrorCode::kInvalidRevision);
}

void testSceneFullReplaceAndStaleDrawList(TestContext& context) {
    auto render = std::make_unique<DirectRenderScene>();
    auto spatial = std::make_unique<UniformGridSpatialIndex>();
    Scene scene(std::move(render), std::move(spatial));
    const SceneRecord first = makeRecord(1U, 20U, WorldRect{-10.0F, -10.0F, 10.0F, 10.0F});
    const SceneRecord second = makeRecord(2U, 10U, WorldRect{20.0F, 20.0F, 30.0F, 30.0F});
    auto replace = scene.replace(CompiledSceneSnapshot{
        .sourceRevision = SceneRevision(1U),
        .records = {first, second},
    });
    EXPECT(context, replace.hasValue());
    const auto oldQuery = scene.query(SceneQuery{WorldRect{-50.0F, -50.0F, 50.0F, 50.0F}});
    EXPECT(context, oldQuery.hasValue());
    if (!oldQuery) {
        return;
    }
    EXPECT(context, oldQuery.value().backToFront.size() == 2U);
    EXPECT(context, oldQuery.value().backToFront[0] == second.objectId);
    EXPECT(context, oldQuery.value().backToFront[1] == first.objectId);

    replace = scene.replace(CompiledSceneSnapshot{
        .sourceRevision = SceneRevision(2U),
        .records = {first},
    });
    EXPECT(context, replace.hasValue());
    const auto staleDrawList = scene.buildDrawList(oldQuery.value());
    EXPECT(context, !staleDrawList.hasValue());
    EXPECT(context, staleDrawList.error().code == ErrorCode::kInvalidRevision);

    CompiledSceneDelta delta{
        .beforeRevision = SceneRevision(2U),
        .afterRevision = SceneRevision(3U),
        .mutations = {SceneMutation{
            .kind = SceneMutationKind::kInsert,
            .objectId = second.objectId,
            .before = std::nullopt,
            .after = second,
        }},
        .hints = std::nullopt,
    };
    const auto deltaResult = scene.apply(std::move(delta));
    EXPECT(context, deltaResult.hasValue());
    EXPECT(context, scene.revision() == SceneRevision(3U));
    EXPECT(context, scene.read().records().size() == 2U);
    const auto updatedQuery = scene.query(SceneQuery{WorldRect{-50.0F, -50.0F, 50.0F, 50.0F}});
    EXPECT(context, updatedQuery.hasValue());
    if (updatedQuery) {
        EXPECT(context, updatedQuery.value().backToFront[0] == second.objectId);
        EXPECT(context, updatedQuery.value().backToFront[1] == first.objectId);
    }
}

void testSpatialPrepareFailurePreservesScene(TestContext& context) {
    auto render = std::make_unique<DirectRenderScene>();
    DirectRenderScene* renderRaw = render.get();
    auto spatial = std::make_unique<UniformGridSpatialIndex>();
    UniformGridSpatialIndex* spatialRaw = spatial.get();
    Scene scene(std::move(render), std::move(spatial));
    const SceneRecord initial = makeRecord(1U, 10U, WorldRect{-10.0F, -10.0F, 10.0F, 10.0F});
    EXPECT(context,
           scene
               .replace(CompiledSceneSnapshot{
                   .sourceRevision = SceneRevision(1U),
                   .records = {initial},
               })
               .hasValue());
    const std::uint64_t renderCommits = renderRaw->diagnostics().commitCount;
    const std::uint64_t spatialCommits = spatialRaw->diagnostics().commitCount;

    SceneRecord oversized =
        makeRecord(2U, 20U, WorldRect{0.0F, 0.0F, 1'000'000'000.0F, 1'000'000'000.0F});
    const auto rejected = scene.replace(CompiledSceneSnapshot{
        .sourceRevision = SceneRevision(2U),
        .records = {oversized},
    });
    EXPECT(context, !rejected.hasValue());
    EXPECT(context, rejected.error().code == ErrorCode::kInvalidArgument);
    EXPECT(context, scene.revision() == SceneRevision(1U));
    EXPECT(context, scene.read().records().size() == 1U);
    EXPECT(context, scene.read().records()[0] == initial);
    EXPECT(context, renderRaw->diagnostics().commitCount == renderCommits);
    EXPECT(context, spatialRaw->diagnostics().commitCount == spatialCommits);
}

void testDeltaSpatialPrepareFailurePreservesScene(TestContext& context) {
    auto render = std::make_unique<DirectRenderScene>();
    DirectRenderScene* renderRaw = render.get();
    auto spatial = std::make_unique<UniformGridSpatialIndex>();
    UniformGridSpatialIndex* spatialRaw = spatial.get();
    Scene scene(std::move(render), std::move(spatial));
    const SceneRecord initial = makeRecord(1U, 10U, WorldRect{-10.0F, -10.0F, 10.0F, 10.0F});
    EXPECT(context,
           scene
               .replace(CompiledSceneSnapshot{
                   .sourceRevision = SceneRevision(1U),
                   .records = {initial},
               })
               .hasValue());
    const std::uint64_t renderCommits = renderRaw->diagnostics().commitCount;
    const std::uint64_t spatialCommits = spatialRaw->diagnostics().commitCount;
    SceneRecord oversized = initial;
    oversized.worldBounds = WorldRect{0.0F, 0.0F, 1'000'000'000.0F, 1'000'000'000.0F};
    oversized.contentRevision = ContentRevision(2U);
    const auto rejected = scene.apply(CompiledSceneDelta{
        .beforeRevision = SceneRevision(1U),
        .afterRevision = SceneRevision(2U),
        .mutations = {SceneMutation{
            .kind = SceneMutationKind::kUpdate,
            .objectId = initial.objectId,
            .before = initial,
            .after = oversized,
        }},
        .hints = std::nullopt,
    });
    EXPECT(context, !rejected.hasValue());
    EXPECT(context, rejected.error().code == ErrorCode::kInvalidArgument);
    EXPECT(context, scene.revision() == SceneRevision(1U));
    EXPECT(context, scene.read().records().size() == 1U);
    EXPECT(context, scene.read().records()[0] == initial);
    EXPECT(context, renderRaw->diagnostics().commitCount == renderCommits);
    EXPECT(context, spatialRaw->diagnostics().commitCount == spatialCommits);
}

void testTwoStageHitTestIsOrderIndependentAndFiltered(TestContext& context) {
    auto render = std::make_unique<DirectRenderScene>();
    auto spatial = std::make_unique<canvas::testing::FakeSpatialIndex>();
    canvas::testing::FakeSpatialIndex* spatialRaw = spatial.get();
    Scene scene(std::move(render), std::move(spatial));

    SceneRecord back = makeRecord(1U, 10U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    SceneRecord front = makeRecord(2U, 20U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    SceneRecord locked = makeRecord(3U, 30U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    locked.flags = static_cast<canvas::SceneRecordFlags>(
        static_cast<std::uint32_t>(locked.flags) |
        static_cast<std::uint32_t>(canvas::SceneRecordFlags::kLocked) |
        static_cast<std::uint32_t>(canvas::SceneRecordFlags::kHitTestable));
    SceneRecord hidden = makeRecord(4U, 40U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    hidden.flags = canvas::SceneRecordFlags::kHitTestable;
    SceneRecord notHitTestable = makeRecord(5U, 50U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    notHitTestable.flags = canvas::SceneRecordFlags::kVisible;
    back.flags = static_cast<canvas::SceneRecordFlags>(
        static_cast<std::uint32_t>(back.flags) |
        static_cast<std::uint32_t>(canvas::SceneRecordFlags::kHitTestable));
    front.flags = back.flags;
    EXPECT(context,
           scene
               .replace(CompiledSceneSnapshot{
                   .sourceRevision = SceneRevision(1U),
                   .records = {back, front, locked, hidden, notHitTestable},
               })
               .hasValue());

    const HitTestRequest request{
        .worldPoint = canvas::WorldPoint{5.0F, 5.0F},
        .tolerance = 0.0F,
        .filter = canvas::HitTestFilter{},
        .maximumResults = 3U,
    };
    auto forward = scene.hitTest(request);
    EXPECT(context, forward.hasValue());
    if (forward) {
        EXPECT(context, forward.value().frontToBack.size() == 2U);
        EXPECT(context, forward.value().frontToBack[0] == front.objectId);
        EXPECT(context, forward.value().frontToBack[1] == back.objectId);
        EXPECT(context, forward.value().diagnostics.preciseHits == 2U);
    }
    spatialRaw->setReverseQuery(true);
    auto reverse = scene.hitTest(request);
    EXPECT(context, reverse.hasValue());
    if (forward && reverse) {
        EXPECT(context, reverse.value().frontToBack == forward.value().frontToBack);
    }
    for (std::uint32_t iteration = 0U; iteration < 1000U; ++iteration) {
        spatialRaw->setReverseQuery((iteration & 1U) != 0U);
        const auto shuffled = scene.hitTest(request);
        EXPECT(context, shuffled.hasValue());
        if (shuffled && forward) {
            EXPECT(context, shuffled.value().frontToBack == forward.value().frontToBack);
        }
    }

    HitTestRequest includeLocked = request;
    includeLocked.filter.includeLocked = true;
    includeLocked.maximumResults = 3U;
    const auto lockedResult = scene.hitTest(includeLocked);
    EXPECT(context, lockedResult.hasValue());
    if (lockedResult) {
        EXPECT(context, lockedResult.value().frontToBack.size() == 3U);
        EXPECT(context,
               std::find(lockedResult.value().frontToBack.begin(),
                         lockedResult.value().frontToBack.end(),
                         locked.objectId) != lockedResult.value().frontToBack.end());
    }

    HitTestRequest strokeOnly = request;
    strokeOnly.filter.kinds = HitTestKindMask::kVectorStroke;
    const auto strokeResult = scene.hitTest(strokeOnly);
    EXPECT(context, strokeResult.hasValue());
    if (strokeResult) {
        EXPECT(context, strokeResult.value().frontToBack.empty());
    }
}

void testInkStaysAboveShapesWithoutChangingCanonicalKeys(TestContext& context) {
    Scene scene(std::make_unique<DirectRenderScene>(),
                std::make_unique<UniformGridSpatialIndex>());
    auto shape = makeRecord(10U, 0xFFFFFFFFFFFFFFFFULL,
                            WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    shape.kind = canvas::SceneObjectKind::kShape;
    shape.flags = static_cast<SceneRecordFlags>(
        static_cast<std::uint32_t>(shape.flags) |
        static_cast<std::uint32_t>(SceneRecordFlags::kHitTestable));
    auto ink = makeRecord(11U, 1U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    ink.kind = canvas::SceneObjectKind::kVectorStroke;
    ink.flags = static_cast<SceneRecordFlags>(
        static_cast<std::uint32_t>(ink.flags) |
        static_cast<std::uint32_t>(SceneRecordFlags::kHitTestable));
    EXPECT(context, scene.replace(CompiledSceneSnapshot{
        .sourceRevision = SceneRevision(1U), .records = {shape, ink}}).hasValue());
    const auto query = scene.query(SceneQuery{WorldRect{-1.0F, -1.0F, 11.0F, 11.0F}});
    EXPECT(context, query.hasValue());
    if (query) {
        const std::vector<ObjectId> expected{shape.objectId, ink.objectId};
        EXPECT(context, query.value().backToFront == expected);
    }
    const auto hit = scene.hitTest(HitTestRequest{
        .worldPoint = WorldPoint{5.0F, 5.0F}, .tolerance = 0.0F,
        .filter = {}, .maximumResults = 2U});
    EXPECT(context, hit.hasValue());
    if (hit) {
        const std::vector<ObjectId> expected{ink.objectId, shape.objectId};
        EXPECT(context, hit.value().frontToBack == expected);
    }
}

void testHitTestToleranceAndInvalidRequests(TestContext& context) {
    Scene scene(std::make_unique<DirectRenderScene>(),
                std::make_unique<UniformGridSpatialIndex>());
    SceneRecord record = makeRecord(1U, 1U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F});
    record.flags = static_cast<canvas::SceneRecordFlags>(
        static_cast<std::uint32_t>(record.flags) |
        static_cast<std::uint32_t>(canvas::SceneRecordFlags::kHitTestable));
    EXPECT(context,
           scene
               .replace(CompiledSceneSnapshot{
                   .sourceRevision = SceneRevision(1U),
                   .records = {record},
               })
               .hasValue());
    const auto outside = scene.hitTest(HitTestRequest{
        .worldPoint = canvas::WorldPoint{11.0F, 5.0F},
        .tolerance = 0.0F,
        .filter = {},
        .maximumResults = 1U,
    });
    EXPECT(context, outside.hasValue());
    if (outside) {
        EXPECT(context, outside.value().frontToBack.empty());
    }
    const auto withinTolerance = scene.hitTest(HitTestRequest{
        .worldPoint = canvas::WorldPoint{11.0F, 5.0F},
        .tolerance = 1.0F,
        .filter = {},
        .maximumResults = 1U,
    });
    EXPECT(context, withinTolerance.hasValue());
    if (withinTolerance) {
        EXPECT(context,
               withinTolerance.value().frontToBack == std::vector<ObjectId>{record.objectId});
    }
    const auto invalidTolerance = scene.hitTest(HitTestRequest{
        .worldPoint = canvas::WorldPoint{0.0F, 0.0F},
        .tolerance = -1.0F,
        .filter = {},
        .maximumResults = 1U,
    });
    EXPECT(context, !invalidTolerance.hasValue());
    EXPECT(context, invalidTolerance.error().code == ErrorCode::kInvalidArgument);
    const auto invalidMaximum = scene.hitTest(HitTestRequest{
        .worldPoint = canvas::WorldPoint{0.0F, 0.0F},
        .tolerance = 0.0F,
        .filter = {},
        .maximumResults = 0U,
    });
    EXPECT(context, !invalidMaximum.hasValue());
    EXPECT(context, invalidMaximum.error().code == ErrorCode::kInvalidArgument);
}

void testShadowRenderSceneKeepsParticipantsAtomic(TestContext& context) {
    auto primary = std::make_unique<DirectRenderScene>();
    auto shadow = std::make_unique<canvas::testing::FakeRenderScene>();
    ShadowRenderScene render(std::move(primary), std::move(shadow));
    const SceneRecord first = makeRecord(1U, 1U, WorldRect{0.0F, 0.0F, 5.0F, 5.0F});
    auto prepared = render.prepareReplace(std::vector<SceneRecord>{first}, SceneRevision(1U));
    EXPECT(context, prepared.hasValue());
    if (prepared) {
        render.commit(std::move(prepared.value()));
    }
    const auto draw = render.buildDrawList(std::vector<ObjectId>{first.objectId});
    EXPECT(context, draw.hasValue());
    if (draw) {
        EXPECT(context, draw.value().items.size() == 1U);
    }
    const auto hit = render.preciseHitTest(
        canvas::PreciseHitRequest{first.objectId, canvas::WorldPoint{2.0F, 2.0F}, 0.0F});
    EXPECT(context, hit.hasValue());
    EXPECT(context, render.shadowDiagnostics().mismatchCount == 0U);

    const auto mismatch = render.preciseHitTest(
        canvas::PreciseHitRequest{first.objectId, canvas::WorldPoint{20.0F, 20.0F}, 0.0F});
    EXPECT(context, !mismatch.hasValue());
    EXPECT(context, mismatch.error().code == ErrorCode::kParticipantRejected);
    EXPECT(context, render.shadowDiagnostics().mismatchCount == 1U);
}

void testShadowPrepareFailureDoesNotCommitEitherParticipant(TestContext& context) {
    auto primary = std::make_unique<DirectRenderScene>();
    auto shadow = std::make_unique<canvas::testing::FakeRenderScene>();
    canvas::testing::FakeRenderScene* shadowRaw = shadow.get();
    shadowRaw->setRejectPrepare(true);
    ShadowRenderScene render(std::move(primary), std::move(shadow));
    const SceneRecord first = makeRecord(1U, 1U, WorldRect{0.0F, 0.0F, 5.0F, 5.0F});
    const auto rejected =
        render.prepareReplace(std::vector<SceneRecord>{first}, SceneRevision(1U));
    EXPECT(context, !rejected.hasValue());
    EXPECT(context, rejected.error().code == ErrorCode::kParticipantRejected);
    const auto diagnostics = render.shadowDiagnostics();
    EXPECT(context, diagnostics.primary.commitCount == 0U);
    EXPECT(context, diagnostics.shadow.commitCount == 0U);
    EXPECT(context, diagnostics.primary.revision == SceneRevision(0U));
    EXPECT(context, diagnostics.shadow.revision == SceneRevision(0U));
}

void testFlatMixedObjectsRespectSemanticOrder(TestContext& context) {
    // A text, shape and sticky with increasing semantic keys must form a
    // total order regardless of ID/spatial-index candidate ordering.
    std::array<int, 3> ids{1, 2, 3};
    do {
        auto text = makeRecord(ids[0], 1, WorldRect{0, 0, 10, 10});
        auto shape = makeRecord(ids[1], 2, WorldRect{0, 0, 10, 10});
        auto sticky = makeRecord(ids[2], 3, WorldRect{0, 0, 10, 10});
        text.kind = canvas::SceneObjectKind::kRichText;
        shape.kind = canvas::SceneObjectKind::kShape;
        sticky.kind = canvas::SceneObjectKind::kSticky;
        Scene scene(std::make_unique<DirectRenderScene>(),
                    std::make_unique<UniformGridSpatialIndex>());
        std::vector<SceneRecord> records{text, shape, sticky};
        std::sort(records.begin(), records.end(), [](const auto& a, const auto& b) {
            return a.objectId < b.objectId;
        });
        // Exercise the exact comparator with every possible candidate order.
        auto actual = records;
        const auto less = [](const auto& a, const auto& b) {
            return canvas::scene::detail::paintOrderLess(false, a.hierarchyOrder, a.orderKey,
                a.objectId, false, b.hierarchyOrder, b.orderKey, b.objectId);
        };
        std::sort(actual.begin(), actual.end(), less);
        EXPECT(context, actual[0].objectId == text.objectId);
        EXPECT(context, actual[1].objectId == shape.objectId);
        EXPECT(context, actual[2].objectId == sticky.objectId);
        for (const auto& a : actual) for (const auto& b : actual) {
            EXPECT(context, !(less(a,b) && less(b,a)));
            for (const auto& c : actual)
                EXPECT(context, !(less(a,b) && less(b,c)) || less(a,c));
        }
        EXPECT(context, scene.replace(CompiledSceneSnapshot{
            .sourceRevision = SceneRevision(1), .records = std::move(records)}).hasValue());
        const auto visible = scene.query(SceneQuery{WorldRect{-1, -1, 11, 11}});
        EXPECT(context, visible.hasValue());
        if (visible) {
            const auto& order = visible.value().backToFront;
            EXPECT(context, order.size() == 3);
            if (order.size() == 3) {
                EXPECT(context, order[0] == text.objectId);
                EXPECT(context, order[1] == shape.objectId);
                EXPECT(context, order[2] == sticky.objectId);
            }
        }
    } while (std::next_permutation(ids.begin(), ids.end()));

    // Cross-mode comparisons must also remain transitive while an old and a
    // new projection coexist during a publication transition.
    struct OrderingProbe { bool ink; std::uint64_t hierarchy; std::uint64_t key; int id; };
    std::array<OrderingProbe, 5> probes{{
        {false, 0, 2, 1}, {false, 0, 1, 2}, {false, 1, 1, 3},
        {false, 2, 0, 4}, {true, 0, 1, 5}}};
    const auto less = [](const auto& a, const auto& b) {
        return canvas::scene::detail::paintOrderLess(a.ink, a.hierarchy, a.key, a.id,
                                                     b.ink, b.hierarchy, b.key, b.id);
    };
    for (const auto& a : probes) for (const auto& b : probes) for (const auto& c : probes) {
        EXPECT(context, !less(a, a));
        EXPECT(context, !(less(a,b) && less(b,a)));
        EXPECT(context, !(less(a,b) && less(b,c)) || less(a,c));
    }
}

void testFrameInputUsesOneSceneRevision(TestContext& context) {
    Scene scene(std::make_unique<DirectRenderScene>(),
                std::make_unique<UniformGridSpatialIndex>());
    EXPECT(context,
           scene
               .replace(CompiledSceneSnapshot{
                   .sourceRevision = SceneRevision(1U),
                   .records = {
                       makeRecord(1U, 1U, WorldRect{0.0F, 0.0F, 10.0F, 10.0F}),
                   },
               })
               .hasValue());
    const auto frame = scene.buildFrame(SceneQuery{WorldRect{-1.0F, -1.0F, 11.0F, 11.0F}},
                                        SceneRevision(0U));
    EXPECT(context, frame.hasValue());
    if (frame) {
        EXPECT(context, frame.value().revision == SceneRevision(1U));
        EXPECT(context, frame.value().query.revision == frame.value().revision);
        EXPECT(context, frame.value().drawList.revision == frame.value().revision);
        EXPECT(context, frame.value().damage.throughInclusive == frame.value().revision);
        EXPECT(context, frame.value().drawList.items.size() == 1U);
    }
    const auto future = scene.buildFrame(
        SceneQuery{WorldRect{-1.0F, -1.0F, 11.0F, 11.0F}}, SceneRevision(2U));
    EXPECT(context, !future.hasValue());
    EXPECT(context, future.error().code == ErrorCode::kInvalidRevision);
}

} // namespace

int main() {
    TestContext context;
    testRecordStoreReplaceAndValidation(context);
    testDirectRenderSceneFullReplace(context);
    testUniformGridMatchesBruteForce(context);
    testSceneFullReplaceAndStaleDrawList(context);
    testSpatialPrepareFailurePreservesScene(context);
    testDeltaSpatialPrepareFailurePreservesScene(context);
    testFrameInputUsesOneSceneRevision(context);
    testFlatMixedObjectsRespectSemanticOrder(context);
    testTwoStageHitTestIsOrderIndependentAndFiltered(context);
    testInkStaysAboveShapesWithoutChangingCanonicalKeys(context);
    testHitTestToleranceAndInvalidRequests(context);
    testShadowRenderSceneKeepsParticipantsAtomic(context);
    testShadowPrepareFailureDoesNotCommitEitherParticipant(context);
    if (context.failures != 0) {
        std::cerr << context.failures << " RF01-1 full rebuild expectations failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "RF01-1 full rebuild tests passed\n";
    return EXIT_SUCCESS;
}
