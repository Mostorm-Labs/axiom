#include "canvas/scene/paint_order.hpp"
#include "canvas/scene/scene.hpp"
#include "incremental_runtime_full_materialization_bridge.hpp"
#include "design_projection_fence.hpp"
#include "canvas/scene/scene_delta.hpp"
#include "canvas/scene/spatial_delta.hpp"
#include "canvas/scene/scene_impact.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/scene/geometry_chunk.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cassert>
#include <cmath>
#include <limits>
#include <new>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace canvas {
#if defined(AXIOM_OBSERVE_SCENE_QUERY)
thread_local void (*observeSceneQuery)(const SceneQuery&, const SceneQueryResult&) noexcept = nullptr;
#endif
namespace {
struct ScenePreparationTimer {
    std::uint64_t& total;std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
    ~ScenePreparationTimer(){total+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();}
};
}
RuntimeSceneProjection projectRuntimeScene(
    std::span<const semantic::ObjectRecord> source,
    semantic::SemanticGeneration generation, text::RichTextLayoutService* textService, bool deferRoutes) {
    RuntimeSceneProjection projection;
    projection.generation = generation;
    const auto worldSource=scene::projectWorldObjects(source);
    if (worldSource.size() != source.size()) return projection;
    projection.records.reserve(source.size());
    for (const semantic::ObjectRecord& record : worldSource) {
        auto projectedRecord = record;
        auto derivedGeometry = scene::deriveGeometry(projectedRecord);
        if (record.kind == semantic::ObjectKind::kConnector) {
            if (const auto route = scene::connectorGeometry(record,
                    worldSource, deferRoutes); route) {
                derivedGeometry = scene::connectorDisplayRoute(record,*route);
            }
        }
        const auto* route = std::get_if<scene::ConnectorGeometry>(&derivedGeometry);
        const auto bounds = scene::computeBounds(projectedRecord, nullptr, route);
        projection.records.push_back(RuntimeSceneRecord{
            .objectId = record.id,
            .kind = record.kind,
            .kindVersion = record.kind_version,
            .placement = record.placement,
            .transform = projectedRecord.transform,
            .properties = record.properties,
            .content = record.content,
            .eraseMasks = record.erase_masks,
            .derivedGeometry = std::move(derivedGeometry),
            .textLayout = nullptr,
        });
        projection.records.back().geometryBounds = bounds.geometry;
        projection.records.back().visualBounds = bounds.visual;
        projection.records.back().worldBounds = bounds.world;
        projection.records.back().geometryChunks = scene::buildGeometryChunks(record.content);
        const semantic::RichTextContent* textContent = nullptr;
        if (record.kind == semantic::ObjectKind::kRichText)
            textContent = std::get_if<semantic::RichTextContent>(&record.content);
        else if (const auto* shape = std::get_if<semantic::ShapeContent>(&record.content);
                 shape != nullptr && shape->label.has_value())
            textContent = &*shape->label;
        if(record.kind==semantic::ObjectKind::kTable&&textService)projection.records.back().textLayout=textService->resolveTable(record.id,std::get<semantic::TableContent>(record.content));
        if (textService != nullptr && record.kind == semantic::ObjectKind::kShape) {
            auto& derived = projection.records.back();
            derived.textLayout = textService->resolveShape(record.id,
                std::get<semantic::ShapeContent>(record.content), record.transform);
            const auto textBounds = computeBounds(record, nullptr,
                std::get_if<scene::ConnectorGeometry>(&derived.derivedGeometry));
            derived.geometryBounds=textBounds.geometry; derived.visualBounds=textBounds.visual; derived.worldBounds=textBounds.world;
            derived.referenceGeometryDigest=derived.textLayout->digest;
            for(const auto& font:derived.textLayout->fonts) derived.directDependencies.push_back(font.resourceId.value);
            std::sort(derived.directDependencies.begin(),derived.directDependencies.end());
            derived.directDependencies.erase(std::unique(derived.directDependencies.begin(),derived.directDependencies.end()),derived.directDependencies.end());
        } else if (textService != nullptr && textContent != nullptr) {
            auto& derived = projection.records.back();
            if (record.kind == semantic::ObjectKind::kRichText && record.placement.parent_id) {
                const auto parent = std::find_if(source.begin(), source.end(), [&](const auto& candidate) {
                    return candidate.id == *record.placement.parent_id;
                });
                if (parent != source.end()) {
                    if (const auto* sticky = std::get_if<semantic::StickyContent>(&parent->content))
                        derived.textLayout = textService->resolveStickyLabel(record.id, *textContent, *sticky,
                                                                              false, projectedRecord.transform);
                }
            }
            if (!derived.textLayout) derived.textLayout = textService->resolve(record.id,*textContent);
            const auto textBounds = record.kind == semantic::ObjectKind::kRichText
                ? computeBounds(projectedRecord,derived.textLayout.get()) : computeBounds(projectedRecord, nullptr,
                    std::get_if<scene::ConnectorGeometry>(&derived.derivedGeometry));
            derived.geometryBounds=textBounds.geometry; derived.visualBounds=textBounds.visual; derived.worldBounds=textBounds.world;
            derived.referenceGeometryDigest=derived.textLayout->digest;
            for(const auto& font:derived.textLayout->fonts) derived.directDependencies.push_back(font.resourceId.value);
            std::sort(derived.directDependencies.begin(),derived.directDependencies.end());
            derived.directDependencies.erase(std::unique(derived.directDependencies.begin(),derived.directDependencies.end()),derived.directDependencies.end());
        } else if (textService != nullptr && record.kind == semantic::ObjectKind::kSticky) {
            // Sticky text is an optional RichText child; projection resolves it
            // through the child record when present. The parent remains a
            // drawable background command.
        } else if (textService != nullptr && record.kind == semantic::ObjectKind::kSection) {
            auto& derived=projection.records.back();
            derived.textLayout=textService->resolveSectionTitle(record.id,
                std::get<semantic::SectionContent>(record.content));
            derived.referenceGeometryDigest=derived.textLayout->digest;
            for(const auto& font:derived.textLayout->fonts)derived.directDependencies.push_back(font.resourceId.value);
        } else if (record.kind == semantic::ObjectKind::kImage) {
            auto& derived = projection.records.back();
            const auto imageBounds = computeBounds(record, nullptr);
            derived.geometryBounds = imageBounds.geometry;
            derived.visualBounds = imageBounds.visual;
            derived.worldBounds = imageBounds.world;
            const auto& image = std::get<semantic::ImageContent>(record.content);
            derived.referenceGeometryDigest = "image:" +
                std::to_string(static_cast<unsigned>(image.content_mode));
            if (image.source_rect) {
                derived.referenceGeometryDigest += ":source:" +
                    std::to_string(image.source_rect->x) + "," +
                    std::to_string(image.source_rect->y) + "," +
                    std::to_string(image.source_rect->width) + "," +
                    std::to_string(image.source_rect->height);
            } else {
                derived.referenceGeometryDigest += ":source:full";
            }
            if (!image.resource_id.value.isZero()) derived.directDependencies.push_back(image.resource_id.value);
        }
    }
    scene::projectGroupBounds(projection.records);
    return projection;
}

namespace {

// Ink is a presentation-layer overlay.  Its canonical semantic order remains
// untouched, but scene traversal must keep ink above filled objects for both
// drawing and hit testing.  The kind is already part of SceneRecord, so this
// rule does not alter the public record layout or truncate the 32-byte key.
bool isInkRecord(const SceneRecord& record) noexcept {
    return record.kind == SceneObjectKind::kVectorStroke ||
           record.kind == SceneObjectKind::kDabStroke;
}

bool backToFrontLess(const SceneRecord& left, const SceneRecord& right) noexcept {
    return scene::detail::paintOrderLess(isInkRecord(left), left.hierarchyOrder, left.orderKey,
                                         left.objectId, isInkRecord(right), right.hierarchyOrder,
                                         right.orderKey, right.objectId);
}

bool frontToBackLess(const SceneRecord& left, const SceneRecord& right) noexcept {
    return backToFrontLess(right, left);
}

foundation::Error makeError(foundation::ErrorCode code, const char* message) {
    return foundation::Error{code, message};
}

bool isSupportedRuntimeKind(semantic::ObjectKind kind) noexcept {
    switch (kind) {
    case semantic::ObjectKind::kShape:
    case semantic::ObjectKind::kImage:
    case semantic::ObjectKind::kVectorPath:
    case semantic::ObjectKind::kRichText:
    case semantic::ObjectKind::kVectorStroke:
    case semantic::ObjectKind::kDabStroke:
    case semantic::ObjectKind::kConnector:
    case semantic::ObjectKind::kSticky:
    case semantic::ObjectKind::kGroup:
    case semantic::ObjectKind::kTable:
    case semantic::ObjectKind::kSection:
        return true;
    case semantic::ObjectKind::kFrame:
    case semantic::ObjectKind::kComponentInstance:
        return false;
    }
    return false;
}

bool requiresFullProjectionForLocalUpdate(const semantic::ObjectRecord& object) {
    // The first locality domain is deliberately limited to leaves whose
    // derived geometry is a pure function of the record itself. Text/layout,
    // decoded resources and material resources remain on the authoritative
    // full path until RuntimeScene owns their reverse-dependency closure.
    switch (object.kind) {
    case semantic::ObjectKind::kRichText:
    case semantic::ObjectKind::kTable:
    case semantic::ObjectKind::kSection:
        return true;
    default:
        break;
    }
    if (const auto* shape = std::get_if<semantic::ShapeContent>(&object.content)) {
        if (shape->label.has_value()) return true;
    }
    return std::visit([](const auto& content) {
        using T = std::decay_t<decltype(content)>;
        if constexpr (std::is_same_v<T, semantic::ImageContent>) {
            return !content.resource_id.value.isZero();
        } else if constexpr (std::is_same_v<T, semantic::VectorStrokeContent>) {
            return content.stroke.brush.texture_resource_id.has_value();
        } else if constexpr (std::is_same_v<T, semantic::DabStrokeContent>) {
            return content.stroke.brush.texture_resource_id.has_value();
        } else if constexpr (std::is_same_v<T, semantic::BrushStrokeContent>) {
            return std::any_of(content.stroke.snapshot.resources.begin(),
                               content.stroke.snapshot.resources.end(),
                               [](const auto& resource) { return !resource.resource_id.isZero(); });
        } else if constexpr (std::is_same_v<T, semantic::DabBrushStrokeContent>) {
            return std::any_of(content.stroke.snapshot.resources.begin(),
                               content.stroke.snapshot.resources.end(),
                               [](const auto& resource) { return !resource.resource_id.isZero(); });
        } else {
            return false;
        }
    }, object.content);
}

bool routeDependsOnOtherObjects(const RuntimeSceneRecord& record) {
    if (record.kind != semantic::ObjectKind::kConnector) return false;
    const auto* link = std::get_if<semantic::ConnectorContent>(&record.content.get());
    return !link || link->routing == semantic::ConnectorRouting::kOrthogonal ||
           !std::holds_alternative<semantic::FreePointEndpoint>(link->start.value) ||
           !std::holds_alternative<semantic::FreePointEndpoint>(link->end.value);
}

// A complete forest of shapes can be compiled in isolation. An unchanged
// suffix of independent root strokes may follow it: the brush and creation
// tools use distinct ordering lanes. Only those strokes need new ordinals.
std::optional<std::size_t> shapeEditPosition(
    const RuntimeScene& previous, const semantic::SemanticReadView& post,
    std::span<const semantic::ObjectSemanticChange> changes) {
    using Flags = semantic::SemanticChangeFlags;
    using Kind = semantic::ObjectKind;
    const auto records = previous.records();
    if (changes.empty() || records.empty()) return std::nullopt;
    const bool insert = changes.front().flags == Flags::kCreated;
    if (!insert && changes.front().flags != Flags::kDeleted) return std::nullopt;
    if (insert ? post.size() != records.size() + changes.size()
               : records.size() != post.size() + changes.size()) return std::nullopt;

    std::unordered_set<semantic::ObjectId, foundation::ObjectIdHash> ids;
    ids.reserve(changes.size());
    for (const auto& change : changes) {
        if (change.flags != changes.front().flags || !change.changed_fields.empty() ||
            !ids.insert(change.object_id).second) return std::nullopt;
    }

    const bool hierarchical = records.front().hierarchyOrder != 0;
    const semantic::ObjectRecord* firstRoot = nullptr;
    const semantic::ObjectRecord* lastRoot = nullptr;
    for (const auto& change : changes) {
        const auto* before = previous.find(change.object_id);
        const auto* after = post.find(change.object_id);
        if (insert ? (before || !after || !after->erase_masks.empty())
                   : (!before || after || !before->eraseMasks.empty())) return std::nullopt;
        const auto kind = insert ? after->kind : before->kind;
        const auto& content = insert ? after->content : before->content.get();
        if (kind == Kind::kShape) {
            const auto* shape = std::get_if<semantic::ShapeContent>(&content);
            if (!shape || shape->label) return std::nullopt;
        } else if (kind != Kind::kGroup || !hierarchical ||
                   !std::holds_alternative<semantic::GroupContent>(content)) {
            return std::nullopt;
        }
        const auto& parent = (insert ? after->placement : before->placement).parent_id;
        if (parent) {
            if (!ids.contains(*parent) || *parent == change.object_id) return std::nullopt;
            if (insert) {
                const auto* group = post.find(*parent);
                if (!group || group->kind != Kind::kGroup) return std::nullopt;
            } else {
                const auto* group = previous.find(*parent);
                if (!group || group->kind != Kind::kGroup) return std::nullopt;
            }
        } else if (insert) {
            const auto order = std::tie(after->placement.order_key, after->id);
            if (!firstRoot || order < std::tie(firstRoot->placement.order_key, firstRoot->id)) firstRoot = after;
            if (!lastRoot || order > std::tie(lastRoot->placement.order_key, lastRoot->id)) lastRoot = after;
        }
    }
    if (insert && !firstRoot) return std::nullopt;
    auto end = records.size();
    while (hierarchical && end != 0) {
        const auto& stroke = records[end - 1];
        if (stroke.placement.parent_id ||
            (stroke.kind != Kind::kVectorStroke && stroke.kind != Kind::kDabStroke)) break;
        if (lastRoot && std::tie(stroke.placement.order_key, stroke.objectId) <=
                        std::tie(lastRoot->placement.order_key, lastRoot->id)) break;
        --end;
    }
    if (!insert && end < changes.size()) return std::nullopt;
    const auto position = insert ? end : end - changes.size();
    // A removal must cover complete subtrees in one contiguous interval.
    for (auto i = position; i < end; ++i) {
        if (!ids.contains(records[i].objectId)) return std::nullopt;
    }
    bool hasContainer = false, hasSticky = false, hasRichText = false;
    for (std::size_t i = 0; i < position; ++i) {
        const auto& record = records[i];
        if (record.placement.parent_id) {
            if (!hierarchical || ids.contains(*record.placement.parent_id)) return std::nullopt;
        } else if (firstRoot && std::tie(record.placement.order_key, record.objectId) >=
                                std::tie(firstRoot->placement.order_key, firstRoot->id)) {
            return std::nullopt;
        }
        if (routeDependsOnOtherObjects(record)) return std::nullopt;
        hasContainer |= record.kind == Kind::kGroup || record.kind == Kind::kSection;
        if (!hierarchical) {
            hasSticky |= record.kind == Kind::kSticky;
            hasRichText |= record.kind == Kind::kRichText;
            if (hasSticky && hasRichText) return std::nullopt;
        }
    }
    // Introducing the first or removing the last container changes the
    // ordering mode of the entire scene.
    if (hasContainer != hierarchical) return std::nullopt;
    return position;
}

std::vector<SpatialRecord> makeSpatialRecords(std::span<const SceneRecord> records) {
    std::vector<SpatialRecord> spatialRecords;
    spatialRecords.reserve(records.size());
    for (const SceneRecord& record : records) {
        spatialRecords.push_back(SpatialRecord{record.objectId, record.worldBounds});
    }
    return spatialRecords;
}

DamageSet damageForDelta(const CompiledSceneDelta& delta) {
    DamageSet damage{
        .afterExclusive = delta.beforeRevision,
        .throughInclusive = delta.afterRevision,
        .fullScene = false,
        .rects = {},
    };
    damage.rects.reserve(delta.mutations.size());
    for (const SceneMutation& mutation : delta.mutations) {
        WorldRect dirty =
            mutation.before ? mutation.before->worldBounds : mutation.after->worldBounds;
        if (mutation.before && mutation.after) {
            dirty =
                foundation::unionRects(mutation.before->worldBounds, mutation.after->worldBounds);
        }
        damage.rects.push_back(DamageRect{dirty, DamageReason::kContent});
    }
    return damage;
}

bool isVisible(const SceneRecord& record) {
    return (static_cast<std::uint32_t>(record.flags) &
            static_cast<std::uint32_t>(SceneRecordFlags::kVisible)) != 0;
}

bool hasFlag(SceneRecordFlags value, SceneRecordFlags flag) {
    return (static_cast<std::uint32_t>(value) & static_cast<std::uint32_t>(flag)) != 0U;
}

std::uint32_t kindBit(SceneObjectKind kind) {
    switch (kind) {
    case SceneObjectKind::kShape:
        return static_cast<std::uint32_t>(HitTestKindMask::kShape);
    case SceneObjectKind::kImage:
        return static_cast<std::uint32_t>(HitTestKindMask::kImage);
    case SceneObjectKind::kVectorPath:
        return static_cast<std::uint32_t>(HitTestKindMask::kVectorPath);
    case SceneObjectKind::kRichText:
        return static_cast<std::uint32_t>(HitTestKindMask::kRichText);
    case SceneObjectKind::kVectorStroke:
        return static_cast<std::uint32_t>(HitTestKindMask::kVectorStroke);
    case SceneObjectKind::kDabStroke:
        return static_cast<std::uint32_t>(HitTestKindMask::kDabStroke);
    case SceneObjectKind::kConnector:
        return static_cast<std::uint32_t>(HitTestKindMask::kConnector);
    case SceneObjectKind::kSticky:
        return static_cast<std::uint32_t>(HitTestKindMask::kSticky);
    case SceneObjectKind::kSection:
        return static_cast<std::uint32_t>(HitTestKindMask::kSection);
    case SceneObjectKind::kFrame:
        return static_cast<std::uint32_t>(HitTestKindMask::kFrame);
    }
    return 0U;
}

bool hasKnownHitKinds(HitTestKindMask kinds) {
    return (static_cast<std::uint32_t>(kinds) &
            ~static_cast<std::uint32_t>(HitTestKindMask::kAll)) == 0U;
}

} // namespace

foundation::Result<RuntimeSceneProjection> RuntimeScene::replace(
    const semantic::SemanticReadView& post_state) {
    auto prepared = prepare(post_state);
    if (!prepared) return foundation::Result<RuntimeSceneProjection>::failure(prepared.error());
    RuntimeSceneProjection result = prepared.value().projection;
    publish(std::move(prepared.value()));
    return foundation::Result<RuntimeSceneProjection>::success(std::move(result));
}

foundation::Result<RuntimeScene::PreparedPublication> RuntimeScene::prepare(
    const semantic::SemanticReadView& post_state) const {
    ScenePreparationTimer timing{_work.preparationNanoseconds};
    try {
        if (_fullProjectionAuthority) {
            ++_work.materializationCalls;_work.materializationRecords+=post_state.size();
            auto compiled = internal::materializeFullScene(post_state, _textLayoutService, deferConnectorRoutes_);
            if (!compiled) return foundation::Result<PreparedPublication>::failure(compiled.error());
            RuntimeSceneProjection projection{post_state.generation(), {}};
            projection.records.reserve(compiled.value().records.size());
            for (auto& r : compiled.value().records) {
                projection.records.push_back({
                    r.objectId,r.kind,r.kindVersion,std::move(r.placement),r.transform,
                    std::move(r.properties),std::move(r.content),std::move(r.eraseMasks),
                    std::move(r.derivedGeometry),r.geometryBounds,r.visualBounds,r.worldBounds,
                    std::move(r.referenceGeometryDigest),std::move(r.directDependencies),
                    std::move(r.geometryChunks),std::move(r.textLayout),r.hierarchyOrder});
            }
            reusePayloads(projection);
            PreparedPublication result{std::move(projection)};
            result.fullProjectionAuthority = true;
            return foundation::Result<PreparedPublication>::success(std::move(result));
        }
        ++_work.materializationCalls;_work.materializationRecords+=post_state.size();
        const std::vector<semantic::ObjectRecord> source = post_state.allObjects();
        for (const semantic::ObjectRecord& record : source) {
            if (record.id.isZero() || !isSupportedRuntimeKind(record.kind) ||
                scene::internal::unverifiedFrame(record.kind, record.content)) {
                return foundation::Result<RuntimeScene::PreparedPublication>::failure(
                    makeError(foundation::ErrorCode::kInvalidRecord,
                              "RuntimeScene contains an unknown or invalid object kind"));
            }
        }
        return foundation::Result<PreparedPublication>::success(
            [&]{auto projection=projectRuntimeScene(source,post_state.generation(),_textLayoutService,deferConnectorRoutes_);reusePayloads(projection);return PreparedPublication{std::move(projection)};}());
    } catch (const std::bad_alloc&) {
        return foundation::Result<PreparedPublication>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory,
                      "Unable to prepare renderer-neutral RuntimeScene projection"));
    }
}

void RuntimeScene::reusePayloads(RuntimeSceneProjection& projection) const {
    for(auto& record:projection.records){
        const auto* previous=find(record.objectId);
        if(previous){
            if(previous->content==record.content){if(previous->content.shared()!=record.content.shared())++_work.payloadReuses;record.content=previous->content;}
            // Navigation indexes and replays erase history by immutable storage identity.
            if (!record.eraseMasks.empty() && previous->eraseMasks == record.eraseMasks)
                record.eraseMasks = previous->eraseMasks;
            if(previous->geometryChunks==record.geometryChunks)record.geometryChunks=previous->geometryChunks;
            if(previous->geometryIndex&&previous->geometryIndex->matches(record))record.geometryIndex=previous->geometryIndex;
        }
        if(!record.geometryIndex||!record.geometryIndex->matches(record)){record.geometryIndex=scene::buildGeometryChunkIndex(record);_work.indexBuilds+=bool(record.geometryIndex);}
    }
}

foundation::Result<RuntimeScene::PreparedPublication> RuntimeScene::prepare(
    RuntimeSceneProjection projection) const {
    ScenePreparationTimer timing{_work.preparationNanoseconds};
    try {
        std::unordered_set<semantic::ObjectId, foundation::ObjectIdHash> seen;
        seen.reserve(projection.records.size());
        for (const auto& record : std::as_const(projection.records)) {
            if (record.objectId.isZero() || !isSupportedRuntimeKind(record.kind) ||
                scene::internal::unverifiedFrame(record.kind, record.content.get())) {
                return foundation::Result<PreparedPublication>::failure(
                    makeError(foundation::ErrorCode::kInvalidRecord,
                              "RuntimeScene projection contains an invalid record"));
            }
            if (!seen.insert(record.objectId).second) {
                return foundation::Result<PreparedPublication>::failure(
                    makeError(foundation::ErrorCode::kDuplicateObject,
                              "RuntimeScene projection contains a duplicate ObjectId"));
            }
        }
        return foundation::Result<PreparedPublication>::success(
            [&]{reusePayloads(projection);return PreparedPublication{std::move(projection)};}());
    } catch (const std::bad_alloc&) {
        return foundation::Result<PreparedPublication>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory,
                      "Unable to prepare RuntimeScene lookup index"));
    }
}

foundation::Result<RuntimeScene::PreparedPublication> RuntimeScene::prepareIncremental(
    const semantic::SemanticReadView& post_state,
    const semantic::ChangeSet& changes) const {
    ScenePreparationTimer timing{_work.preparationNanoseconds};
    if (changes.beforeGeneration() != _projection.generation ||
        changes.afterGeneration() != post_state.generation()) {
        return foundation::Result<PreparedPublication>::failure(
            makeError(foundation::ErrorCode::kInvalidRevision,
                      "RuntimeScene incremental generation does not match published state"));
    }
    try {
        // Check only reported changes, before any fast path or text work. The
        // canonical ChangeSet remains responsible for reporting every edit.
        for (const auto& change : changes.objects()) {
            const auto* after = post_state.find(change.object_id);
            const auto* before = find(change.object_id);
            if ((after && scene::internal::unverifiedFrame(after->kind, after->content)) ||
                (before && scene::internal::unverifiedFrame(before->kind, before->content.get()))) {
                return foundation::Result<PreparedPublication>::failure(
                    makeError(foundation::ErrorCode::kParticipantRejected, "Frame layout projection is not verified"));
            }
        }
        // The frame plan reads the document background separately. A change to
        // it alone advances the scene generation without changing any record.
        if (changes.objects().empty() && changes.resourceChanges().empty()) {
            if (post_state.size() != _projection.records.size())
                return foundation::Result<PreparedPublication>::failure(
                    makeError(foundation::ErrorCode::kRequiresFullRebuild, "Scene object count changed without a ChangeSet"));
            RuntimeSceneProjection next = _projection;
            next.generation = post_state.generation();
            PreparedPublication publication{std::move(next)};
            publication.localized = true;
            publication.fullProjectionAuthority = _fullProjectionAuthority;
            return foundation::Result<PreparedPublication>::success(std::move(publication));
        }
        // This narrower proof precedes the flat-document guard: an unrelated
        // table/image does not make an unchanged root ink leaf dependent on it.
        // Flags are an admission hint; compare every canonical body value.
        bool maskOnly = !changes.objects().empty() && changes.resourceChanges().empty() &&
            !changes.documentBackgroundChanged() && post_state.size()==_projection.records.size();
        std::unordered_set<semantic::ObjectId,foundation::ObjectIdHash> maskIds;
        for(const auto& change:changes.objects()) {
            if(change.flags!=semantic::SemanticChangeFlags::kEraseMasks || !change.changed_fields.empty() ||
                !maskIds.insert(change.object_id).second) { maskOnly=false;break; }
            const auto* before=find(change.object_id);const auto* after=post_state.find(change.object_id);
            if(!before||!after||before->placement.parent_id||after->placement.parent_id||
                before->objectId!=after->id||before->kind!=semantic::ObjectKind::kVectorStroke||
                before->kind!=after->kind||before->kindVersion!=after->kind_version||
                before->placement!=after->placement||before->transform!=after->transform||
                before->properties!=after->properties||!before->directDependencies.empty()||
                requiresFullProjectionForLocalUpdate(*after)) {maskOnly=false;break;}
            const auto* a=std::get_if<semantic::CompactStrokeContent>(&before->content.get());
            const auto* b=std::get_if<semantic::CompactStrokeContent>(&after->content);
            if(!a||!b||a->stroke.config.algorithmVersion!=4||a->stroke.config!=b->stroke.config||
                a->stroke.seed!=b->stroke.seed||a->stroke.knots.size()!=b->stroke.knots.size()||
                !std::equal(a->stroke.knots.begin(),a->stroke.knots.end(),b->stroke.knots.begin(),
                    [&](const auto& x,const auto& y){++_work.bodyComparisonKnots;return x==y;})) {maskOnly=false;break;}
            if(!before->geometryBounds.isFiniteAndOrdered()||!before->visualBounds.isFiniteAndOrdered()||
                !before->worldBounds.isFiniteAndOrdered()) {maskOnly=false;break;}
        }
        // The full inspection projection records attached endpoint dependencies.
        // Root compact strokes do not contribute router obstacles. The older
        // projection lacks endpoint dependencies and still requires recovery.
        if (maskOnly) {
            for (const auto& record : std::as_const(_projection.records)) {
                if ((record.kind == semantic::ObjectKind::kConnector && !_fullProjectionAuthority) ||
                    (record.placement.parent_id && maskIds.contains(*record.placement.parent_id)) ||
                    std::any_of(record.directDependencies.begin(), record.directDependencies.end(),
                                [&](auto id) { return maskIds.contains(id); })) {
                    maskOnly = false;
                    break;
                }
            }
        }
        if(maskOnly) {
            RuntimeSceneProjection next=_projection;next.generation=post_state.generation();
            scene::SharedVector<RuntimeSceneRecord> changed;
            for(const auto& change:changes.objects()) {
                const auto* previous=find(change.object_id);const auto* object=post_state.find(change.object_id);
                RuntimeSceneRecord record=*previous;
                record.eraseMasks=object->erase_masks;_work.maskRecordsCopied+=object->erase_masks.size();
                const auto found=std::lower_bound(_lookup.begin(),_lookup.end(),change.object_id,
                    [](const auto& item,auto id){return item.first<id;});
                next.records[found->second]=record;changed.push_back(std::move(record));++_work.maskOnlyHits;
                namespace g5=foundation::internal::g5;
                G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask_scene,false,1,
                    _projection.generation.value(),post_state.generation().value(),g5::word(change.object_id,0),g5::word(change.object_id,1),
                    reinterpret_cast<std::uintptr_t>(previous->content.shared().get()),reinterpret_cast<std::uintptr_t>(&object->content),
                    reinterpret_cast<std::uintptr_t>(changed.back().eraseMasks.storage().get()),object->erase_masks.size(),
                    std::get<semantic::CompactStrokeContent>(object->content).stroke.knots.size(),_work.maskOnlyHits,_work.bodyComparisonKnots);
            }
            // The mask proof above guarantees unchanged IDs, row order and dependencies.
            PreparedPublication publication{*this};
            publication.projection = std::move(next);
            publication.localized = true;
            publication.maskOnlyVerified = true;
            publication.changedRecords = std::move(changed);
            return foundation::Result<PreparedPublication>::success(std::move(publication));
        }
        ++_work.maskOnlyDeclines;
        // A root stroke has no ancestor bounds to update. In a hierarchy only
        // appending or removing the final root preserves every traversal ordinal.
        const auto changedObjects = changes.objects();
        const auto& records = _projection.records;
        const bool hierarchical = !records.empty() && records.front().hierarchyOrder != 0;
        const auto independentRootInk = [&] {
            if (!_fullProjectionAuthority || changedObjects.size() != 1 ||
                !changedObjects.front().changed_fields.empty()) return false;
            const auto& change = changedObjects.front();
            const auto* before = find(change.object_id);
            const auto* after = post_state.find(change.object_id);
            if (change.flags == semantic::SemanticChangeFlags::kCreated) {
                if (before || !after || post_state.size() != records.size()+1 ||
                    after->placement.parent_id || !after->erase_masks.empty() ||
                    !std::holds_alternative<semantic::CompactStrokeContent>(after->content)) return false;
            } else if (change.flags == semantic::SemanticChangeFlags::kDeleted) {
                if (!before || after || post_state.size()+1 != records.size() ||
                    before->placement.parent_id || !before->eraseMasks.empty() ||
                    !std::holds_alternative<semantic::CompactStrokeContent>(before->content.get()) ||
                    (hierarchical && records.back().objectId != change.object_id)) return false;
            } else return false;
            const auto kind = after ? after->kind : before->kind;
            if (kind != semantic::ObjectKind::kVectorStroke && kind != semantic::ObjectKind::kDabStroke)
                return false;
            bool hasSticky = false, hasRichText = false;
            for (const auto& record : records) {
                if (hierarchical) {
                    if (after && !record.placement.parent_id &&
                        std::tie(record.placement.order_key, record.objectId) >=
                        std::tie(after->placement.order_key, after->id)) return false;
                } else {
                    // Conservatively rebuild mixed Sticky/text scenes until the
                    // independent-ink fast path proves label dependencies safe.
                    if (record.hierarchyOrder || record.placement.parent_id) return false;
                    hasSticky |= record.kind == semantic::ObjectKind::kSticky;
                    hasRichText |= record.kind == semantic::ObjectKind::kRichText;
                    if (hasSticky && hasRichText) return false;
                }
                // Endpoint attachment and orthogonal routes can observe other objects.
                if (routeDependsOnOtherObjects(record)) return false;
            }
            return true;
        }();
        const auto shapePosition = !_flatIndependent && !independentRootInk && _fullProjectionAuthority
            ? shapeEditPosition(*this, post_state, changedObjects) : std::nullopt;
        if (!changes.resourceChanges().empty() || changes.documentBackgroundChanged()) {
            return foundation::Result<PreparedPublication>::failure(
                makeError(foundation::ErrorCode::kRequiresFullRebuild,
                          "Scene dependency closure requires full projection"));
        }
        if (!independentRootInk && !shapePosition) {
            const bool needsContext = !_flatIndependent || std::any_of(
                changedObjects.begin(), changedObjects.end(), [&](const auto& change) {
                    const auto* after = post_state.find(change.object_id);
                    if (!after) return false;
                    const auto* shape = std::get_if<semantic::ShapeContent>(&after->content);
                    return after->kind == semantic::ObjectKind::kConnector ||
                           after->kind == semantic::ObjectKind::kRichText || (shape && shape->label);
                });
            if (needsContext) return prepareDependentEdit(post_state, changes);
        }
        std::vector<semantic::ObjectRecord> changed;
        changed.reserve(changes.objects().size());
        std::unordered_set<semantic::ObjectId, foundation::ObjectIdHash> selected;
        selected.reserve(changes.objects().size());
        std::unordered_set<semantic::ObjectId, foundation::ObjectIdHash> removed;
        for (const auto& change : changes.objects()) {
            if (!selected.insert(change.object_id).second) continue;
            if (const auto* object = post_state.find(change.object_id)) {
                if (!shapePosition && (object->placement.parent_id || object->kind == semantic::ObjectKind::kConnector ||
                    object->kind == semantic::ObjectKind::kGroup || object->kind == semantic::ObjectKind::kSection ||
                    object->kind == semantic::ObjectKind::kTable))
                    return foundation::Result<PreparedPublication>::failure(
                        makeError(foundation::ErrorCode::kRequiresFullRebuild,
                                  "Hierarchy or relation dependency requires full projection"));
                if (!isSupportedRuntimeKind(object->kind) || object->id.isZero())
                    return foundation::Result<PreparedPublication>::failure(
                        makeError(foundation::ErrorCode::kInvalidRecord, "Invalid incremental object"));
                // A flat leaf can still depend on external resources or
                // layout state. Until RuntimeScene owns reverse dependency
                // closure, keep those edits on the authoritative full path.
                if (requiresFullProjectionForLocalUpdate(*object)) {
                    return foundation::Result<PreparedPublication>::failure(
                        makeError(foundation::ErrorCode::kRequiresFullRebuild,
                                  "Object dependency closure requires full projection"));
                }
                ++_work.materializationRecords;
                if(const auto* c=std::get_if<semantic::CompactStrokeContent>(&object->content))_work.bodyCloneBytes+=c->stroke.knots.size()*sizeof(foundation::InkKnot);
                changed.push_back(*object);
            } else {
                removed.insert(change.object_id);
            }
        }
        ++_work.materializationCalls;
        RuntimeSceneProjection patch{post_state.generation(), {}};
        // Recovery publishes the FullSceneCompiler inspection payload. Preserve
        // that authority (including digests/resources) on subsequent local edits.
        if (_fullProjectionAuthority) {
            auto compiled = internal::materializeSceneRecords(changed, post_state.generation(),
                _textLayoutService, deferConnectorRoutes_);
            if (!compiled) return foundation::Result<PreparedPublication>::failure(compiled.error());
            patch.records.clear();
            for (auto& r : compiled.value().records) {
                patch.records.push_back({
                    r.objectId,r.kind,r.kindVersion,std::move(r.placement),r.transform,
                    std::move(r.properties),std::move(r.content),std::move(r.eraseMasks),
                    std::move(r.derivedGeometry),r.geometryBounds,r.visualBounds,r.worldBounds,
                    std::move(r.referenceGeometryDigest),std::move(r.directDependencies),
                    std::move(r.geometryChunks),std::move(r.textLayout),r.hierarchyOrder});
            }
        } else {
            patch = projectRuntimeScene(changed, post_state.generation(), _textLayoutService, deferConnectorRoutes_);
        }
        if (hierarchical && (independentRootInk || shapePosition)) {
            // The full evaluator already emitted the patch in depth-first
            // sibling order, including group nodes that have no render slot.
            std::uint64_t ordinal = shapePosition.value_or(records.size());
            for (auto& record : patch.records) record.hierarchyOrder = ++ordinal;
        }
        reusePayloads(patch);
        RuntimeSceneProjection next = _projection;
        next.generation = post_state.generation();
        if (shapePosition) {
            const auto position = *shapePosition;
            const auto at = next.records.begin() + static_cast<std::ptrdiff_t>(position);
            if (removed.empty()) next.records.insert(at, patch.records.begin(), patch.records.end());
            else next.records.erase(at, at + static_cast<std::ptrdiff_t>(removed.size()));
            const auto firstInk = position + patch.records.size();
            for (auto i = firstInk; i < next.records.size(); ++i) next.records[i].hierarchyOrder = i + 1;
            PreparedPublication publication{std::move(next)};
            publication.localized = true;
            publication.fullProjectionAuthority = _fullProjectionAuthority;
            publication.shiftedInkCount = publication.projection.records.size() - firstInk;
            publication.changedRecords = std::move(patch.records);
            return foundation::Result<PreparedPublication>::success(std::move(publication));
        }
        bool reorder = !removed.empty() && !independentRootInk;
        for (const auto& record : patch.records) {
            const auto found = std::lower_bound(_lookup.begin(), _lookup.end(), record.objectId,
                [](const auto& entry, auto id) { return entry.first < id; });
            if (found == _lookup.end() || found->first != record.objectId) {
                // A hierarchy append is already in depth-first order. A flat
                // append in sibling order also needs no global sort.
                if (!hierarchical && !next.records.empty()) {
                    const auto& last = std::as_const(next.records).back();
                    reorder |= std::tie(record.placement.order_key, record.objectId) <
                               std::tie(last.placement.order_key, last.objectId);
                }
                next.records.push_back(record);
            } else {
                auto& previous = next.records[found->second];
                reorder = reorder || previous.placement != record.placement;
                previous = record;
            }
        }
        if (!removed.empty()) next.records.erase(std::remove_if(next.records.begin(),next.records.end(),[&](const auto& r){return removed.contains(r.objectId);}),next.records.end());
        if (reorder) std::sort(next.records.begin(), next.records.end(), [](const auto& a, const auto& b) {
            if (a.placement.order_key != b.placement.order_key)
                return a.placement.order_key < b.placement.order_key;
            return a.objectId < b.objectId;
        });
        PreparedPublication publication{std::move(next)};
        publication.localized = true;
        publication.fullProjectionAuthority = _fullProjectionAuthority;
        if (independentRootInk && !patch.records.empty())
            publication.independentInkInsert = patch.records.front().worldBounds;
        publication.changedRecords = std::move(patch.records);
        return foundation::Result<PreparedPublication>::success(std::move(publication));
    } catch (const std::bad_alloc&) {
        return foundation::Result<PreparedPublication>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory,
                      "Unable to prepare incremental RuntimeScene projection"));
    }
}

void RuntimeScene::publish(PreparedPublication publication) noexcept {
    const auto start=std::chrono::steady_clock::now();
    if (publication.lookup.identity() == _lookup.identity()) ++_work.lookupReuses;
    _work.metadataRowsCopied+=publication.projection.records.copiedElements();
    _stableProjection = std::move(_projection);
    _stableLookup = std::move(_lookup);
    _projection = std::move(publication.projection);
    _lookup = std::move(publication.lookup);
    _flatIndependent = publication.flatIndependent;
    _fullProjectionAuthority = publication.fullProjectionAuthority;
    ++_work.publications;
    _work.publicationNanoseconds+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
#if defined(AXIOM_ENABLE_FRAME_TIMING)
    std::fprintf(stderr,"AXIOM_SCENE_TIMING {\"version\":1,\"generation\":\"%llu\",\"prepare_ns\":%llu,\"publish_ns\":%llu,\"metadata_rows_copied\":%llu,\"payload_reuses\":%llu,\"index_builds\":%llu}\n",
        static_cast<unsigned long long>(_projection.generation.value()),
        static_cast<unsigned long long>(_work.preparationNanoseconds-_reportedWork.preparationNanoseconds),
        static_cast<unsigned long long>(_work.publicationNanoseconds-_reportedWork.publicationNanoseconds),
        static_cast<unsigned long long>(_work.metadataRowsCopied-_reportedWork.metadataRowsCopied),
        static_cast<unsigned long long>(_work.payloadReuses-_reportedWork.payloadReuses),
        static_cast<unsigned long long>(_work.indexBuilds-_reportedWork.indexBuilds));
#endif
    _reportedWork=_work;
}

foundation::Result<RuntimeSceneProjection> RuntimeScene::apply(
    const semantic::SemanticReadView& post_state) {
    if (post_state.generation() <= _projection.generation) {
        return foundation::Result<RuntimeSceneProjection>::failure(
            makeError(foundation::ErrorCode::kInvalidRevision,
                      "RuntimeScene generation must advance on apply"));
    }
    return replace(post_state);
}

const SceneRecord* SceneReadView::find(ObjectId objectId) const {
    const auto found =
        std::find_if(_records.begin(), _records.end(), [objectId](const SceneRecord& record) {
            return record.objectId == objectId;
        });
    return found == _records.end() ? nullptr : &*found;
}

Scene::Scene(std::unique_ptr<IRenderScene> renderScene, std::unique_ptr<ISpatialIndex> spatialIndex)
    : _renderScene(std::move(renderScene)), _spatialIndex(std::move(spatialIndex)) {
    assert(_renderScene != nullptr);
    assert(_spatialIndex != nullptr);
}

bool Scene::stagePublicationSnapshot(std::span<const SceneRecord> records) {
    try {
        _stagedPublishedRecords.assign(records.begin(), records.end());
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

void Scene::publishStagedSnapshot() noexcept {
    _stablePublishedRecords = std::move(_publishedRecords);
    _stablePublishedBounds = _publishedBounds;
    _stableInvalidationGeneration = _invalidationGeneration;
    _stablePublishedInvalidation = std::move(_publishedInvalidation);
    _publishedRecords.swap(_stagedPublishedRecords);
    _publishedSnapshotValid = true;
    _publishedBounds = _pendingBounds;
    _invalidationGeneration = _pendingInvalidationGeneration;
    _publishedSemanticGeneration = _pendingSemanticGeneration;
    _semanticGeneration = _pendingSemanticGeneration;
    _publishedInvalidation = std::move(_pendingInvalidation);
    _pendingBoundsStaged = false;
}

foundation::Result<std::unique_ptr<Scene::PreparedIntent>> Scene::prepareIntent(
    CompiledSceneSnapshot snapshot, semantic::SemanticGeneration generation,
    TransactionCheckpointFn checkpoint, void* checkpointContext, bool recovery) {
    using Result = foundation::Result<std::unique_ptr<PreparedIntent>>;
    if (snapshot.sourceRevision.isZero() || snapshot.sourceRevision <= _revision ||
        (recovery ? generation < _semanticGeneration : generation <= _semanticGeneration)) {
        return Result::failure(makeError(foundation::ErrorCode::kInvalidRevision,
                                         "Invalid prepared Scene generation"));
    }
    try {
        if (checkpoint && checkpoint(checkpointContext, 10U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Record prepare checkpoint failure"));
        auto records = _records.prepareReplace(snapshot.records);
        if (!records) return Result::failure(records.error());
        if (checkpoint && checkpoint(checkpointContext, 11U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Record prepare checkpoint failure"));
        if (checkpoint && checkpoint(checkpointContext, 12U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Render prepare checkpoint failure"));
        auto render = _renderScene->prepareReplace(records.value().records(), snapshot.sourceRevision);
        if (!render) return Result::failure(render.error());
        if (!render.value()) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Empty prepared render update"));
        if (checkpoint && checkpoint(checkpointContext, 13U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Render prepare checkpoint failure"));
        auto spatialRecords = makeSpatialRecords(records.value().records());
        if (checkpoint && checkpoint(checkpointContext, 4U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Spatial checkpoint failure"));
        auto spatial = _spatialIndex->prepareReplace(spatialRecords, snapshot.sourceRevision);
        if (!spatial) return Result::failure(spatial.error());
        if (!spatial.value()) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Empty prepared spatial update"));
        if (checkpoint && checkpoint(checkpointContext, 5U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Spatial checkpoint failure"));
        const auto bounds = records.value().contentBounds();
        const auto previousBounds = _records.contentBounds();
        if (checkpoint && checkpoint(checkpointContext, 6U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Invalidation checkpoint failure"));
        if (checkpoint && checkpoint(checkpointContext, 14U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Damage prepare checkpoint failure"));
        auto damage = _changeJournal.prepareReplace(_revision, snapshot.sourceRevision,
                                                     previousBounds, bounds);
        if (!damage) return Result::failure(damage.error());
        if (checkpoint && checkpoint(checkpointContext, 15U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Damage prepare checkpoint failure"));
        if (checkpoint && checkpoint(checkpointContext, 16U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Snapshot prepare checkpoint failure"));
        std::vector<SceneRecord> published(records.value().records().begin(),
                                           records.value().records().end());
        SceneInvalidationOutput invalidation{snapshot.sourceRevision,
            {DamageRect{foundation::unionRects(previousBounds, bounds), DamageReason::kFullRebuild}},
            true};
        if (checkpoint && checkpoint(checkpointContext, 17U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Snapshot prepare checkpoint failure"));
        if (checkpoint && checkpoint(checkpointContext, 7U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Invalidation checkpoint failure"));
        if (checkpoint && checkpoint(checkpointContext, 8U)) return Result::failure(makeError(
            foundation::ErrorCode::kParticipantRejected, "Publication checkpoint failure"));
        return Result::success(std::make_unique<PreparedIntent>(PreparedIntent{
            _revision, _semanticGeneration, std::move(records.value()), std::move(render.value()),
            std::move(spatial.value()), std::move(damage.value()), std::move(published), bounds,
            std::move(invalidation), snapshot.sourceRevision, generation}));
    } catch (const std::bad_alloc&) {
        return Result::failure(makeError(foundation::ErrorCode::kOutOfMemory,
                                          "Unable to prepare Scene intent"));
    }
}

bool Scene::intentBasisMatches(const PreparedIntent& prepared) const noexcept {
    return _revision == prepared.basis && _semanticGeneration == prepared.basisGeneration;
}

void Scene::commitIntent(std::unique_ptr<PreparedIntent> prepared) noexcept {
    _records.commit(std::move(prepared->records));
    _renderScene->commit(std::move(prepared->render));
    _spatialIndex->commit(std::move(prepared->spatial));
    _changeJournal.commit(std::move(prepared->damage));
    _stablePublishedRecords = std::move(_publishedRecords);
    _stablePublishedBounds = _publishedBounds;
    _stableInvalidationGeneration = _invalidationGeneration;
    _stablePublishedInvalidation = std::move(_publishedInvalidation);
    _publishedRecords = std::move(prepared->publishedRecords);
    _publishedSnapshotValid = true;
    _revision = prepared->revision;
    _semanticGeneration = prepared->generation;
    _publishedSemanticGeneration = prepared->generation;
    _publishedBounds = prepared->bounds;
    _invalidationGeneration = _revision;
    _publishedInvalidation = std::move(prepared->invalidation);
    ++_commitDiagnostics.transactionCount;
    _commitDiagnostics.recordStoreStage = 1;
    _commitDiagnostics.renderSceneStage = 2;
    _commitDiagnostics.spatialIndexStage = 3;
    _commitDiagnostics.damageStage = 4;
    _commitDiagnostics.revisionStage = 5;
}

foundation::Result<SceneApplyReceipt> Scene::replace(CompiledSceneSnapshot snapshot) {
    if (snapshot.sourceRevision.isZero() || snapshot.sourceRevision <= _revision) {
        return foundation::Result<SceneApplyReceipt>::failure(makeError(
            foundation::ErrorCode::kInvalidRevision, "Snapshot revision must advance Scene"));
    }

    auto recordsResult = _records.prepareReplace(snapshot.records);
    if (!recordsResult) {
        return foundation::Result<SceneApplyReceipt>::failure(recordsResult.error());
    }
    SceneRecordStore::PreparedUpdate preparedRecords = std::move(recordsResult.value());

    try {
        std::vector<SpatialRecord> spatialRecords = makeSpatialRecords(preparedRecords.records());
        auto renderResult =
            _renderScene->prepareReplace(preparedRecords.records(), snapshot.sourceRevision);
        if (!renderResult) {
            return foundation::Result<SceneApplyReceipt>::failure(renderResult.error());
        }
        if (!renderResult.value()) {
            return foundation::Result<SceneApplyReceipt>::failure(
                makeError(foundation::ErrorCode::kParticipantRejected,
                          "Render participant returned an empty prepared update"));
        }

        auto spatialResult = _spatialIndex->prepareReplace(spatialRecords, snapshot.sourceRevision);
        if (!spatialResult) {
            return foundation::Result<SceneApplyReceipt>::failure(spatialResult.error());
        }
        if (!spatialResult.value()) {
            return foundation::Result<SceneApplyReceipt>::failure(
                makeError(foundation::ErrorCode::kParticipantRejected,
                          "Spatial participant returned an empty prepared update"));
        }

        const WorldRect oldContentBounds = _records.contentBounds();
        const WorldRect newContentBounds = preparedRecords.contentBounds();
        auto damageResult = _changeJournal.prepareReplace(
            _revision, snapshot.sourceRevision, oldContentBounds, newContentBounds);
        if (!damageResult) {
            return foundation::Result<SceneApplyReceipt>::failure(damageResult.error());
        }

        SceneApplyReceipt receipt{
            .beforeRevision = _revision,
            .afterRevision = snapshot.sourceRevision,
            .recordsTouched = preparedRecords.records().size(),
            .renderNodesTouched = preparedRecords.records().size(),
            .spatialRecordsTouched = preparedRecords.records().size(),
            .damage =
                DamageSet{
                    .afterExclusive = _revision,
                    .throughInclusive = snapshot.sourceRevision,
                    .fullScene = true,
                    .rects = {DamageRect{
                        .worldRect = foundation::unionRects(oldContentBounds, newContentBounds),
                        .reasons = DamageReason::kFullRebuild,
                    }},
                },
        };

        if (!stagePublicationSnapshot(preparedRecords.records())) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kOutOfMemory, "Unable to stage published Scene snapshot"));
        }

        _commitDiagnostics.transactionCount += 1;
        std::uint8_t stage = 0;
        _records.commit(std::move(preparedRecords));
        _commitDiagnostics.recordStoreStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _renderScene->commit(std::move(renderResult.value()));
        _commitDiagnostics.renderSceneStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _spatialIndex->commit(std::move(spatialResult.value()));
        _commitDiagnostics.spatialIndexStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _changeJournal.commit(std::move(damageResult.value()));
        _commitDiagnostics.damageStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _revision = snapshot.sourceRevision;
        _pendingBounds = newContentBounds;
        _pendingBoundsStaged = true;
        _pendingInvalidationGeneration = snapshot.sourceRevision;
        _pendingSemanticGeneration = semantic::SemanticGeneration(snapshot.sourceRevision.value());
        _pendingInvalidation = SceneInvalidationOutput{snapshot.sourceRevision, receipt.damage.rects, true};
        if (_publicationGate == nullptr || !_publicationGate->transactionActive) {
            publishStagedSnapshot();
        }
        _commitDiagnostics.revisionStage = ++stage;
        return foundation::Result<SceneApplyReceipt>::success(std::move(receipt));
    } catch (const std::bad_alloc&) {
        return foundation::Result<SceneApplyReceipt>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory, "Unable to prepare Scene replacement"));
    }
}

foundation::Result<SceneApplyReceipt> Scene::replace(const SceneCommitInput& input,
                                                    CompiledSceneSnapshot snapshot) {
    const bool initialGenerationBaseline =
        _revision.isZero() && _semanticGeneration == semantic::SemanticGeneration(0) &&
        input.before_generation == semantic::SemanticGeneration(0) &&
        input.after_generation == semantic::SemanticGeneration(0);
    if (input.post_state.generation() != input.after_generation ||
        input.before_generation != input.after_generation ||
        (!initialGenerationBaseline && input.after_generation <= _semanticGeneration)) {
        return foundation::Result<SceneApplyReceipt>::failure(makeError(
            foundation::ErrorCode::kInvalidRevision,
            "SceneCommitInput generation does not match full replacement"));
    }
    auto result = replace(std::move(snapshot));
    if (result) {
        _semanticGeneration = input.after_generation;
    }
    return result;
}

foundation::Result<SceneApplyReceipt> Scene::apply(CompiledSceneDelta delta) {
    return applyPreparedDelta(std::move(delta), nullptr, nullptr, nullptr, nullptr);
}

foundation::Result<SceneApplyReceipt> Scene::applyPreparedDelta(
    CompiledSceneDelta delta,
    TransactionCheckpointFn checkpoint,
    void* checkpointContext,
    PublicationFn publish,
    void* publishContext) {
    if (delta.beforeRevision != _revision || delta.afterRevision <= delta.beforeRevision) {
        return foundation::Result<SceneApplyReceipt>::failure(makeError(
            foundation::ErrorCode::kInvalidRevision, "Delta does not advance the current Scene"));
    }

    auto recordsResult = _records.prepareApply(delta.mutations);
    if (!recordsResult) {
        return foundation::Result<SceneApplyReceipt>::failure(recordsResult.error());
    }
    SceneRecordStore::PreparedUpdate preparedRecords = std::move(recordsResult.value());

    try {
        scene::SharedVector<SceneRecord> stagedRecords;
        bool reusedPublishedSnapshot = false;
        if (_publishedSnapshotValid) {
            stagedRecords = _publishedRecords;
            reusedPublishedSnapshot = true;
        } else {
            auto currentRecords = _records.materializeSnapshot();
            if (!currentRecords) {
                return foundation::Result<SceneApplyReceipt>::failure(currentRecords.error());
            }
            stagedRecords = std::move(currentRecords.value());
        }
        bool requiresPublicationSort = false;
        bool sameBounds = reusedPublishedSnapshot;
        // Inserts need no lookup: the record store already proved the ID is
        // fresh. Consecutive updates (including shifted ink) normally arrive in
        // publication order. Search once around the list for unordered deltas.
        std::size_t cursor = 0;
        for (const auto& mutation : delta.mutations) {
            if (mutation.kind == SceneMutationKind::kInsert && mutation.after) {
                sameBounds = false;
                stagedRecords.push_back(*mutation.after);
                requiresPublicationSort = true;
                continue;
            }
            const auto matches = [&](const SceneRecord& record) {
                return record.objectId == mutation.objectId;
            };
            const auto first = stagedRecords.begin();
            const auto start = first + static_cast<std::ptrdiff_t>(cursor);
            auto it = std::find_if(start, stagedRecords.end(), matches);
            if (it == stagedRecords.end()) {
                it = std::find_if(first, start, matches);
                if (it == start) continue;
            }
            cursor = static_cast<std::size_t>(it - first);
            if (mutation.kind == SceneMutationKind::kUpdate && mutation.after) {
                requiresPublicationSort = requiresPublicationSort ||
                    mutation.before->orderKey != mutation.after->orderKey;
                // Check the actual published row, not a semantic hint or a
                // reconstructed before image (font/resource bounds may differ).
                sameBounds = sameBounds && it->worldBounds == mutation.after->worldBounds;
                *it = *mutation.after;
                ++cursor;
            } else if (mutation.kind == SceneMutationKind::kRemove) {
                sameBounds = false;
                stagedRecords.erase(it);
                requiresPublicationSort = true;
            }
        }
        if (requiresPublicationSort) {
            std::sort(stagedRecords.begin(), stagedRecords.end(), backToFrontLess);
        }
        if (!stagePublicationSnapshot(stagedRecords)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kOutOfMemory, "Unable to stage published Scene snapshot"));
        }
        WorldRect newContentBounds = _publishedBounds;
        if (!sameBounds) {
            newContentBounds = {};
            bool haveBounds = false;
            for (const auto& record : std::as_const(stagedRecords)) {
                newContentBounds = haveBounds ? foundation::unionRects(newContentBounds, record.worldBounds) : record.worldBounds;
                haveBounds = true;
            }
        }
        const SceneDelta runtimeDelta = makeSceneDelta(delta);
        if (checkpoint != nullptr && checkpoint(checkpointContext, 4U)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kParticipantRejected, "Spatial checkpoint failure"));
        }
        auto renderResult =
            _renderScene->prepareDelta(runtimeDelta, delta.beforeRevision, delta.afterRevision);
        if (!renderResult) {
            return foundation::Result<SceneApplyReceipt>::failure(renderResult.error());
        }
        if (!renderResult.value()) {
            return foundation::Result<SceneApplyReceipt>::failure(
                makeError(foundation::ErrorCode::kParticipantRejected,
                          "Render participant returned an empty prepared update"));
        }

        const SpatialDelta spatialDelta = makeSpatialDelta(runtimeDelta);
        auto spatialResult = _spatialIndex->prepareSpatialDelta(
            spatialDelta, delta.beforeRevision, delta.afterRevision);
        if (!spatialResult) {
            return foundation::Result<SceneApplyReceipt>::failure(spatialResult.error());
        }
        if (!spatialResult.value()) {
            return foundation::Result<SceneApplyReceipt>::failure(
                makeError(foundation::ErrorCode::kParticipantRejected,
                          "Spatial participant returned an empty prepared update"));
        }
        if (checkpoint != nullptr && checkpoint(checkpointContext, 5U)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kParticipantRejected, "Spatial checkpoint failure"));
        }

        const DamageSet stagedDamage = damageForDelta(delta);
        if (checkpoint != nullptr && checkpoint(checkpointContext, 6U)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kParticipantRejected, "Invalidation checkpoint failure"));
        }
        _pendingInvalidation = SceneInvalidationOutput{
            delta.afterRevision, stagedDamage.rects, false};
        if (checkpoint != nullptr && checkpoint(checkpointContext, 7U)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kParticipantRejected, "Invalidation checkpoint failure"));
        }
        auto damageResult = _changeJournal.prepareApply(delta);
        if (!damageResult) {
            return foundation::Result<SceneApplyReceipt>::failure(damageResult.error());
        }
        SceneApplyReceipt receipt{
            .beforeRevision = delta.beforeRevision,
            .afterRevision = delta.afterRevision,
            .recordsTouched = delta.mutations.size(),
            .renderNodesTouched = delta.mutations.size(),
            .spatialRecordsTouched = delta.mutations.size(),
            .damage = damageForDelta(delta),
        };

        if (checkpoint != nullptr && checkpoint(checkpointContext, 8U)) {
            return foundation::Result<SceneApplyReceipt>::failure(makeError(
                foundation::ErrorCode::kParticipantRejected, "Publication checkpoint failure"));
        }

        _commitDiagnostics.transactionCount += 1;
        if (reusedPublishedSnapshot) ++_commitDiagnostics.publishedSnapshotReuseCount;
        if (requiresPublicationSort) ++_commitDiagnostics.publicationSortCount;
        if (sameBounds) ++_commitDiagnostics.boundsReuseCount;
        std::uint8_t stage = 0;
        _records.commit(std::move(preparedRecords));
        _commitDiagnostics.recordStoreStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _renderScene->commit(std::move(renderResult.value()));
        _commitDiagnostics.renderSceneStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _spatialIndex->commit(std::move(spatialResult.value()));
        _commitDiagnostics.spatialIndexStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _changeJournal.commit(std::move(damageResult.value()));
        _commitDiagnostics.damageStage = ++stage;
        if (_publicationGate != nullptr && _publicationGate->observation != nullptr) {
            _publicationGate->observation(_publicationGate->observationContext);
        }
        _revision = delta.afterRevision;
        if (!_pendingBoundsStaged) {
            _pendingBounds = newContentBounds;
        }
        _pendingInvalidationGeneration = delta.afterRevision;
        _pendingSemanticGeneration = semantic::SemanticGeneration(delta.afterRevision.value());
        // The generation-bound invalidation payload was staged inside the
        // canonical invalidation checkpoint pair above.
        _commitDiagnostics.revisionStage = ++stage;
        // All participant commits have completed.  The coordinator closes the
        // shared publication gate only after this point, so observers cannot
        // observe a mixed generation while compatibility participants commit.
        if (publish != nullptr) {
            publish(publishContext);
        } else {
            publishStagedSnapshot();
        }
        return foundation::Result<SceneApplyReceipt>::success(std::move(receipt));
    } catch (const std::bad_alloc&) {
        return foundation::Result<SceneApplyReceipt>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory, "Unable to prepare Scene delta"));
    }
}

foundation::Result<SceneApplyReceipt> Scene::apply(const SceneCommitInput& input,
                                                  CompiledSceneDelta delta) {
    if (input.changes == nullptr || input.post_state.generation() != input.after_generation ||
        input.changes->beforeGeneration() != input.before_generation ||
        input.changes->afterGeneration() != input.after_generation ||
        input.before_generation != _semanticGeneration ||
        input.after_generation <= input.before_generation) {
        return foundation::Result<SceneApplyReceipt>::failure(makeError(
            foundation::ErrorCode::kInvalidRevision,
            "SceneCommitInput generation transition is invalid"));
    }
    auto result = apply(std::move(delta));
    if (result) {
        _semanticGeneration = input.after_generation;
    }
    return result;
}

foundation::Result<SceneQueryResult> Scene::query(const SceneQuery& request) const {
    if (!request.worldRect.isFiniteAndOrdered()) {
        return foundation::Result<SceneQueryResult>::failure(
            makeError(foundation::ErrorCode::kInvalidArgument, "Scene query bounds are invalid"));
    }
    try {
        SceneQueryResult result{.revision = _revision, .backToFront = {}, .diagnostics = {}};
        // Both sources are stable for this read. Sort borrowed records here so
        // a comparator never needs to resolve the same IDs over and over.
        std::vector<const SceneRecord*> visible;
        const auto include = [&](const SceneRecord& record) {
            if (isVisible(record) && record.worldBounds.intersects(request.worldRect)) {
                visible.push_back(&record);
            }
        };
        if (_publicationGate != nullptr && _publicationGate->transactionActive) {
            result.revision = _publicationGate->previousRevision;
            for (const auto& record : _stablePublishedRecords) include(record);
        } else {
            auto spatial = _spatialIndex->query(request.worldRect);
            if (!spatial) return foundation::Result<SceneQueryResult>::failure(spatial.error());
            result.diagnostics.candidatesExamined = spatial.value().examinedRecords;
            visible.reserve(spatial.value().candidates.size());
            for (const auto id : spatial.value().candidates) {
                if (const auto* record = _records.find(id)) include(*record);
            }
            // Reuse the spatial query's ID buffer for the ordered result.
            result.backToFront = std::move(spatial.value().candidates);
            result.backToFront.clear();
        }
        std::sort(visible.begin(), visible.end(), [](const SceneRecord* left, const SceneRecord* right) {
            return backToFrontLess(*left, *right);
        });
        result.backToFront.reserve(visible.size());
        for (const auto* record : visible) result.backToFront.push_back(record->objectId);
        result.backToFront.erase(std::unique(result.backToFront.begin(), result.backToFront.end()),
                                 result.backToFront.end());
        result.diagnostics.visibleRecords = result.backToFront.size();
#if defined(AXIOM_OBSERVE_SCENE_QUERY)
        if (observeSceneQuery) observeSceneQuery(request, result);
#endif
        return foundation::Result<SceneQueryResult>::success(std::move(result));
    } catch (const std::bad_alloc&) {
        return foundation::Result<SceneQueryResult>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory, "Scene query could not allocate"));
    }
}

foundation::Result<HitTestResult> Scene::hitTest(const HitTestRequest& request) const {
    if (_publicationGate != nullptr && _publicationGate->transactionActive) {
        return foundation::Result<HitTestResult>::failure(makeError(
            foundation::ErrorCode::kParticipantRejected,
            "HitTest deferred while Scene publication is active"));
    }
    const float inkTolerance = request.inkTolerance.value_or(request.tolerance);
    if (!std::isfinite(inkTolerance) || inkTolerance < 0.0F ||
        !std::isfinite(request.worldPoint.x) || !std::isfinite(request.worldPoint.y) ||
        !std::isfinite(request.tolerance) || request.tolerance < 0.0F ||
        request.maximumResults == 0U || !hasKnownHitKinds(request.filter.kinds)) {
        return foundation::Result<HitTestResult>::failure(
            makeError(foundation::ErrorCode::kInvalidArgument, "HitTest request is invalid"));
    }
    const float epsilon = std::numeric_limits<float>::epsilon() *
                          std::max({1.0F,
                                    std::fabs(request.worldPoint.x),
                                    std::fabs(request.worldPoint.y),
                                    request.tolerance, inkTolerance});
    const float radius = std::max(request.tolerance, inkTolerance) + epsilon;
    const WorldRect coarseRect{
        request.worldPoint.x - radius,
        request.worldPoint.y - radius,
        request.worldPoint.x + radius,
        request.worldPoint.y + radius,
    };
    if (!coarseRect.isFiniteAndOrdered()) {
        return foundation::Result<HitTestResult>::failure(
            makeError(foundation::ErrorCode::kInvalidArgument, "HitTest query bounds overflow"));
    }
    auto spatialResult = _spatialIndex->query(coarseRect);
    if (!spatialResult) {
        return foundation::Result<HitTestResult>::failure(spatialResult.error());
    }
    try {
        HitTestResult result{
            .revision = _revision,
            .frontToBack = {},
            .diagnostics = {},
        };
        result.diagnostics.candidatesExamined = spatialResult.value().examinedRecords;
        std::vector<ObjectId> candidates;
        candidates.reserve(spatialResult.value().candidates.size());
        std::unordered_set<ObjectId, foundation::ObjectIdHash> seen;
        seen.reserve(spatialResult.value().candidates.size());
        for (ObjectId objectId : spatialResult.value().candidates) {
            if (!seen.insert(objectId).second) {
                continue;
            }
            const SceneRecord* record = _records.find(objectId);
            if (record == nullptr || !hasFlag(record->flags, SceneRecordFlags::kVisible) ||
                !hasFlag(record->flags, SceneRecordFlags::kHitTestable) ||
                !record->worldBounds.intersects(coarseRect) ||
                (!request.filter.includeLocked &&
                 hasFlag(record->flags, SceneRecordFlags::kLocked)) ||
                (kindBit(record->kind) & static_cast<std::uint32_t>(request.filter.kinds)) == 0U) {
                continue;
            }
            candidates.push_back(objectId);
        }
        result.diagnostics.candidatesReturned = spatialResult.value().candidates.size();
        result.diagnostics.candidatesAfterFilter = candidates.size();
        std::sort(candidates.begin(), candidates.end(), [this](ObjectId left, ObjectId right) {
            const SceneRecord* leftRecord = _records.find(left);
            const SceneRecord* rightRecord = _records.find(right);
            return frontToBackLess(*leftRecord, *rightRecord);
        });
        std::vector<ObjectId> sectionBackgrounds;
        for (ObjectId objectId : candidates) {
            ++result.diagnostics.preciseTests;
            const auto* record = _records.find(objectId);
            const float tolerance = isInkRecord(*record) ? inkTolerance : request.tolerance;
            auto precise = _renderScene->preciseHitTest(
                PreciseHitRequest{objectId, request.worldPoint, tolerance});
            if (!precise) {
                return foundation::Result<HitTestResult>::failure(precise.error());
            }
            if (!precise.value().hit) {
                continue;
            }
            ++result.diagnostics.preciseHits;
            // Section interiors are a fallback target, not an occlusion mask.
            // A true border hit keeps normal front-to-back priority.
            if (record->kind==SceneObjectKind::kSection &&
                precise.value().distance>request.tolerance) {
                sectionBackgrounds.push_back(objectId);
                continue;
            }
            result.frontToBack.push_back(objectId);
            if (result.frontToBack.size() >= request.maximumResults) {
                break;
            }
        }
        for (auto id:sectionBackgrounds) {
            if(result.frontToBack.size()>=request.maximumResults)break;
            result.frontToBack.push_back(id);
        }
        return foundation::Result<HitTestResult>::success(std::move(result));
    } catch (const std::bad_alloc&) {
        return foundation::Result<HitTestResult>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory, "HitTest could not allocate"));
    }
}

foundation::Result<SceneDrawList> Scene::buildDrawList(const SceneQueryResult& visible) const {
    if (_publicationGate != nullptr && _publicationGate->transactionActive) {
        return foundation::Result<SceneDrawList>::failure(makeError(
            foundation::ErrorCode::kParticipantRejected,
            "Draw-list construction deferred while Scene publication is active"));
    }
    if (visible.revision != _revision) {
        return foundation::Result<SceneDrawList>::failure(
            makeError(foundation::ErrorCode::kInvalidRevision, "Scene query result is stale"));
    }
    return _renderScene->buildDrawList(visible.backToFront);
}

foundation::Result<SceneFrameInput> Scene::buildFrame(const SceneQuery& request,
                                                       SceneRevision afterExclusive) const {
    if (_publicationGate != nullptr && _publicationGate->transactionActive) {
        return foundation::Result<SceneFrameInput>::failure(makeError(
            foundation::ErrorCode::kParticipantRejected,
            "Frame construction deferred while Scene publication is active"));
    }
    if (afterExclusive > _revision) {
        return foundation::Result<SceneFrameInput>::failure(makeError(
            foundation::ErrorCode::kInvalidRevision,
            "Frame damage revision cannot be newer than the current Scene"));
    }
    auto queryResult = query(request);
    if (!queryResult) {
        return foundation::Result<SceneFrameInput>::failure(queryResult.error());
    }
    auto drawListResult = buildDrawList(queryResult.value());
    if (!drawListResult) {
        return foundation::Result<SceneFrameInput>::failure(drawListResult.error());
    }
    SceneFrameInput frame{
        .revision = _revision,
        .damage = collectDamage(afterExclusive, _revision),
        .query = std::move(queryResult.value()),
        .drawList = std::move(drawListResult.value()),
    };
    return foundation::Result<SceneFrameInput>::success(std::move(frame));
}

DamageSet Scene::collectDamage(SceneRevision afterExclusive, SceneRevision throughInclusive) const {
    return _changeJournal.collect(afterExclusive, throughInclusive);
}

void Scene::compactDamageThrough(SceneRevision revision) {
    _changeJournal.compactThrough(revision);
}

} // namespace canvas
