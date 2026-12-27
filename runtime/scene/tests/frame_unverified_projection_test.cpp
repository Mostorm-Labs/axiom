#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/scene/scene_types.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "object_store_mutator.hpp"

#include <cassert>
#include <vector>

int main() {
    using namespace canvas;
    using namespace semantic;
    semantic::ReferenceObjectStore store;
    ObjectRecord group;
    group.id = ObjectId::fromUint64(1); group.kind = ObjectKind::kGroup; group.kind_version = 1;
    group.placement.order_key = OrderKey({1}); group.transform.tx = 10; group.content = GroupContent{};
    ObjectRecord shape;
    shape.id = ObjectId::fromUint64(2); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
    shape.placement = {group.id, OrderKey({1})}; shape.transform.tx = 3; shape.content = ShapeContent{1, 15, 10};
    assert(internal::ObjectStoreMutator::insertFresh(store, group));
    assert(internal::ObjectStoreMutator::insertFresh(store, shape));
    const SemanticReadView view(store, SemanticGeneration(1));
    const auto before = store.allObjects();
    const auto normal = scene::FullSceneCompiler::compile(view);
    assert(normal && normal.value().records.size() == 2);
    const auto* projected = normal.value().find(shape.id);
    assert(projected && projected->transform.tx == 13 && store.allObjects() == before);

    ObjectRecord frame;
    frame.id = ObjectId::fromUint64(3); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
    frame.placement = {group.id, OrderKey({2})};
    FrameContentV1 content; content.axis = DesignAxis::kVertical;
    content.width = {DesignSizing::kFixed, 80}; content.height = {DesignSizing::kHug, {}};
    content.main_align = content.cross_align = DesignAlign::kStart; frame.content = content;
    assert(internal::ObjectStoreMutator::insertFresh(store, frame));
    const auto original = store.allObjects();
    assert(scene::projectWorldObjects(store.allObjects()).empty());
    assert(projectRuntimeScene(store.allObjects(), SemanticGeneration(2)).records.empty());
    RuntimeScene isolated;
    assert(internal::ObjectStoreMutator::eraseExisting(store, frame.id));
    assert(isolated.replace(view));
    const auto prior = *isolated.find(shape.id);
    const auto priorWork = isolated.publicationWork();
    assert(internal::ObjectStoreMutator::insertFresh(store, frame));
    const SemanticReadView after(store, SemanticGeneration(2));
    const auto runtimeRejected = isolated.apply(after);
    assert(!runtimeRejected && isolated.generation() == SemanticGeneration(1) &&
           isolated.find(shape.id) && *isolated.find(shape.id) == prior &&
           isolated.publicationWork().publications == priorWork.publications);
    // This is a private store fixture, not a valid admitted design operation.
    // The real full compiler must fail before producing a partial projection.
    const auto refused = scene::FullSceneCompiler::compile(view);
    assert(!refused && refused.error().code == foundation::ErrorCode::kParticipantRejected &&
           store.allObjects() == original);
    assert(internal::ObjectStoreMutator::eraseExisting(store, frame.id));
    auto mismatch = group; mismatch.content = content;
    assert(internal::ObjectStoreMutator::replaceExisting(store, mismatch));
    assert(!scene::FullSceneCompiler::compile(view));
    assert(scene::projectWorldObjects(store.allObjects()).empty());
    assert(projectRuntimeScene(store.allObjects(), SemanticGeneration(2)).records.empty());
    const auto mismatchRejected = isolated.apply(after);
    assert(!mismatchRejected && isolated.generation() == SemanticGeneration(1) &&
           isolated.find(shape.id) && *isolated.find(shape.id) == prior);
    assert(internal::ObjectStoreMutator::replaceExisting(store, group));
    auto mismatchedShape = shape; mismatchedShape.content = content;
    assert(internal::ObjectStoreMutator::replaceExisting(store, mismatchedShape));
    assert(!scene::FullSceneCompiler::compile(view) && !isolated.apply(after) &&
           isolated.generation() == SemanticGeneration(1) && isolated.find(shape.id));
    assert(internal::ObjectStoreMutator::replaceExisting(store, shape));
    frame.content = GroupContent{};
    assert(internal::ObjectStoreMutator::insertFresh(store, frame));
    assert(!scene::FullSceneCompiler::compile(view) && !isolated.apply(after) &&
           isolated.generation() == SemanticGeneration(1) && isolated.find(shape.id));
    assert(internal::ObjectStoreMutator::eraseExisting(store, frame.id));
    const auto recovered = scene::FullSceneCompiler::compile(view);
    assert(recovered && recovered.value().records.size() == 2 &&
           recovered.value().find(shape.id)->transform.tx == 13);
    assert(isolated.apply(after) && isolated.generation() == SemanticGeneration(2) && isolated.find(shape.id));
}
