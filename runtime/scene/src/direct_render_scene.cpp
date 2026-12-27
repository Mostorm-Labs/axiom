#include "canvas/scene/direct_render_scene.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

namespace canvas {
class DirectRenderScene::PreparedUpdate final : public IPreparedRenderSceneUpdate {
  public:
    SceneRevision revision;
    std::vector<RenderRecord> records;
    std::unordered_map<ObjectId, std::size_t, foundation::ObjectIdHash> index;
    std::vector<SceneMutation> mutations;
    bool localized = false;
};

namespace {

foundation::Error makeError(foundation::ErrorCode code, const char* message) {
    return foundation::Error{code, message};
}

float distanceToRect(const WorldPoint& point, const WorldRect& rect) {
    const float dx = std::max({rect.left - point.x, 0.0F, point.x - rect.right});
    const float dy = std::max({rect.top - point.y, 0.0F, point.y - rect.bottom});
    return std::hypot(dx, dy);
}

bool hasVisibleFill(const semantic::PropertyBag& properties) noexcept {
    for (const auto& entry : properties.entries) {
        if (entry.field_id != 0x100U) continue;
        if (const auto* fill = std::get_if<semantic::FillStyleValue>(&entry.value)) {
            if (const auto* solid = std::get_if<semantic::SolidFill>(fill)) return solid->color.a > 0.0F;
            if (const auto* pattern = std::get_if<semantic::PatternFillV1>(fill)) return pattern->color.a > 0.0F;
            return false;
        }
    }
    return true;
}

float strokeHalfWidth(const semantic::PropertyBag& properties) noexcept {
    for (const auto& entry : properties.entries) {
        if (entry.field_id != 0x101U) continue;
        if (const auto* stroke = std::get_if<semantic::StrokeStyleValue>(&entry.value)) {
            if (const auto* solid = std::get_if<semantic::SolidStroke>(stroke))
                return static_cast<float>(std::max(0.0, solid->width) * 0.5);
            return 0.0F;
        }
    }
    return 0.0F;
}

} // namespace

foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>
DirectRenderScene::prepareRecords(std::vector<RenderRecord> records, SceneRevision revision) const {
    try {
        std::sort(records.begin(),
                  records.end(),
                  [](const RenderRecord& left, const RenderRecord& right) {
                      return left.orderKey < right.orderKey ||
                             (left.orderKey == right.orderKey && left.objectId < right.objectId);
                  });
        auto update = std::make_unique<PreparedUpdate>();
        update->revision = revision;
        update->records = std::move(records);
        update->index.reserve(update->records.size());
        for (std::size_t index = 0; index < update->records.size(); ++index) {
            if (!update->index.emplace(update->records[index].objectId, index).second) {
                return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
                    makeError(foundation::ErrorCode::kDuplicateObject,
                              "DirectRenderScene contains a duplicate ObjectId"));
            }
        }
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::success(
            std::move(update));
    } catch (const std::bad_alloc&) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(makeError(
            foundation::ErrorCode::kOutOfMemory, "DirectRenderScene could not prepare update"));
    }
}

foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>
DirectRenderScene::prepareReplace(std::span<const SceneRecord> records,
                                  SceneRevision revision) const {
    ++_prepareCount;
    try {
        std::vector<RenderRecord> nextRecords;
        nextRecords.reserve(records.size());
        for (const SceneRecord& record : records) {
            nextRecords.push_back(RenderRecord{
                record.objectId,
                record.orderKey,
                record.worldBounds,
                record.renderPayload,
                record.derivedGeometry,
                record.localTransform,
                record.properties,
            });
        }
        return prepareRecords(std::move(nextRecords), revision);
    } catch (const std::bad_alloc&) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory,
                      "DirectRenderScene could not prepare replacement"));
    }
}

foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>
DirectRenderScene::prepareApply(std::span<const SceneMutation> mutations,
                                SceneRevision beforeRevision,
                                SceneRevision afterRevision) const {
    ++_prepareCount;
    if (beforeRevision != _revision || afterRevision <= beforeRevision) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
            makeError(foundation::ErrorCode::kInvalidRevision,
                      "DirectRenderScene delta revision is invalid"));
    }
    try {
        std::vector<RenderRecord> nextRecords = _records;
        for (const SceneMutation& mutation : mutations) {
            const auto found = std::find_if(
                nextRecords.begin(), nextRecords.end(), [&mutation](const RenderRecord& record) {
                    return record.objectId == mutation.objectId;
                });
            switch (mutation.kind) {
            case SceneMutationKind::kInsert:
                if (found != nextRecords.end() || !mutation.after) {
                    return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
                        makeError(foundation::ErrorCode::kInvalidRecord,
                                  "DirectRenderScene insert is inconsistent"));
                }
                nextRecords.push_back(RenderRecord{
                    mutation.after->objectId,
                    mutation.after->orderKey,
                    mutation.after->worldBounds,
                    mutation.after->renderPayload,
                    mutation.after->derivedGeometry,
                    mutation.after->localTransform,
                    mutation.after->properties,
                });
                break;
            case SceneMutationKind::kUpdate:
                if (found == nextRecords.end() || !mutation.before || !mutation.after) {
                    return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
                        makeError(foundation::ErrorCode::kInvalidRecord,
                                  "DirectRenderScene update is inconsistent"));
                }
                *found = RenderRecord{
                    mutation.after->objectId,
                    mutation.after->orderKey,
                    mutation.after->worldBounds,
                    mutation.after->renderPayload,
                    mutation.after->derivedGeometry,
                    mutation.after->localTransform,
                    mutation.after->properties,
                };
                break;
            case SceneMutationKind::kRemove:
                if (found == nextRecords.end() || !mutation.before || mutation.after) {
                    return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
                        makeError(foundation::ErrorCode::kInvalidRecord,
                                  "DirectRenderScene remove is inconsistent"));
                }
                nextRecords.erase(found);
                break;
            default:
                return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
                    makeError(foundation::ErrorCode::kInvalidRecord,
                              "DirectRenderScene mutation kind is unknown"));
            }
        }
        return prepareRecords(std::move(nextRecords), afterRevision);
    } catch (const std::bad_alloc&) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(makeError(
            foundation::ErrorCode::kOutOfMemory, "DirectRenderScene could not prepare delta"));
    }
}

foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>
DirectRenderScene::prepareDelta(const SceneDelta& delta,
                                SceneRevision beforeRevision,
                                SceneRevision afterRevision) const {
    ++_prepareCount;
    if (beforeRevision != _revision || afterRevision <= beforeRevision) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
            makeError(foundation::ErrorCode::kInvalidRevision,
                      "DirectRenderScene delta revision is invalid"));
    }
    try {
        std::vector<RenderRecord> changed;
        changed.reserve(delta.mutations.size());
        for (const SceneMutation& mutation : delta.mutations) {
            if (mutation.kind != SceneMutationKind::kRemove && mutation.after) {
                changed.push_back(RenderRecord{mutation.after->objectId,
                                               mutation.after->orderKey,
                                               mutation.after->worldBounds,
                                               mutation.after->renderPayload, mutation.after->derivedGeometry, mutation.after->localTransform, mutation.after->properties});
            }
        }
        auto update = std::make_unique<PreparedUpdate>();
        update->revision = afterRevision;
        update->records = std::move(changed);
        update->mutations = delta.mutations;
        update->localized = true;
        _localizedMutationCount += delta.mutations.size();
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::success(
            std::move(update));
    } catch (const std::bad_alloc&) {
        return foundation::Result<std::unique_ptr<IPreparedRenderSceneUpdate>>::failure(
            makeError(foundation::ErrorCode::kOutOfMemory,
                      "DirectRenderScene could not prepare delta"));
    }
}

void DirectRenderScene::commit(std::unique_ptr<IPreparedRenderSceneUpdate> prepared) noexcept {
    auto* update = static_cast<PreparedUpdate*>(prepared.get());
    if (update->localized) {
        for (const SceneMutation& mutation : update->mutations) {
            const auto found = _index.find(mutation.objectId);
            if (mutation.kind == SceneMutationKind::kInsert && mutation.after) {
                RenderRecord record{mutation.after->objectId, mutation.after->orderKey,
                                    mutation.after->worldBounds, mutation.after->renderPayload, mutation.after->derivedGeometry, mutation.after->localTransform, mutation.after->properties};
                _index[record.objectId] = _records.size();
                _records.push_back(record);
            } else if (mutation.kind == SceneMutationKind::kUpdate && found != _index.end() &&
                       mutation.after) {
                _records[found->second] = RenderRecord{mutation.after->objectId,
                                                       mutation.after->orderKey,
                                                       mutation.after->worldBounds,
                                                       mutation.after->renderPayload, mutation.after->derivedGeometry, mutation.after->localTransform, mutation.after->properties};
            } else if (mutation.kind == SceneMutationKind::kRemove && found != _index.end()) {
                const std::size_t removed = found->second;
                const std::size_t last = _records.size() - 1;
                if (removed != last) {
                    _records[removed] = _records[last];
                    _index[_records[removed].objectId] = removed;
                }
                _records.pop_back();
                _index.erase(found->first);
            }
        }
        _revision = update->revision;
        ++_commitCount;
        return;
    }
    _records.swap(update->records);
    _index.swap(update->index);
    _revision = update->revision;
    ++_commitCount;
}

foundation::Result<PreciseHit>
DirectRenderScene::preciseHitTest(const PreciseHitRequest& request) const {
    if (!std::isfinite(request.worldPoint.x) || !std::isfinite(request.worldPoint.y) ||
        !std::isfinite(request.tolerance) || request.tolerance < 0.0F) {
        return foundation::Result<PreciseHit>::failure(
            makeError(foundation::ErrorCode::kInvalidArgument, "Precise hit request is invalid"));
    }
    const auto found = _index.find(request.objectId);
    if (found == _index.end()) {
        return foundation::Result<PreciseHit>::failure(
            makeError(foundation::ErrorCode::kMissingObject, "Precise hit ObjectId is missing"));
    }
    const RenderRecord& record = _records[found->second];
    float sketchTolerance=0;
    for(const auto& p:record.properties.entries)if(const auto* style=std::get_if<semantic::SketchStyleV1>(&p.value);style&&style->enabled){const auto& t=record.localTransform;const double scale=std::sqrt(t.a*t.a+t.b*t.b+t.c*t.c+t.d*t.d);sketchTolerance=static_cast<float>(4*style->roughness*scale);}
    float distance = distanceToRect(request.worldPoint, record.worldBounds);
    bool hit = distance <= request.tolerance;
    const auto world = [&](WorldPoint point) {
        const auto& transform = record.localTransform;
        return WorldPoint{static_cast<float>(transform.a * point.x + transform.c * point.y + transform.tx),
                          static_cast<float>(transform.b * point.x + transform.d * point.y + transform.ty)};
    };
    if (const auto* frame = std::get_if<scene::FrameBoundaryGeometry>(&record.derivedGeometry)) {
        const auto& t = record.localTransform;
        const double det = t.a * t.d - t.b * t.c;
        if (!std::isfinite(frame->width) || !std::isfinite(frame->height) ||
            frame->width <= 0 || frame->height <= 0 || !std::isfinite(det) || det == 0)
            return foundation::Result<PreciseHit>::success(PreciseHit{false, INFINITY});
        const double dx = request.worldPoint.x - t.tx, dy = request.worldPoint.y - t.ty;
        const double x = (t.d * dx - t.c * dy) / det, y = (-t.b * dx + t.a * dy) / det;
        if (!std::isfinite(x) || !std::isfinite(y))
            return foundation::Result<PreciseHit>::success(PreciseHit{false, INFINITY});
        const bool inside = x >= 0 && y >= 0 && x <= frame->width && y <= frame->height;
        return foundation::Result<PreciseHit>::success(PreciseHit{inside, inside ? 0.0F : INFINITY});
    }
    if(std::any_of(record.properties.entries.begin(),record.properties.entries.end(),[](const auto& p){return p.field_id==0x103U;}))
        return foundation::Result<PreciseHit>::success(PreciseHit{hit,distance});
    if (const auto* section=std::get_if<scene::SectionBoundaryGeometry>(&record.derivedGeometry)) {
        const auto& b=section->boundary;
        const auto a=world({b.left,b.top}),c=world({b.right,b.bottom});
        const auto topRight=world({b.right,b.top}),bottomLeft=world({b.left,b.bottom});
        const scene::TriangleGeometry first{a,topRight,c,{}},second{a,c,bottomLeft,{}};
        distance=std::min({scene::distanceToSegment(request.worldPoint,a,topRight),scene::distanceToSegment(request.worldPoint,topRight,c),
            scene::distanceToSegment(request.worldPoint,c,bottomLeft),scene::distanceToSegment(request.worldPoint,bottomLeft,a)});
        hit=scene::pointInTriangle(request.worldPoint,first)||scene::pointInTriangle(request.worldPoint,second)||distance<=request.tolerance;
        if (section->titleHeight > 0) {
            const auto tl=world({b.left,b.top-section->titleHeight}), tr=world({b.right,b.top-section->titleHeight});
            if (scene::pointInTriangle(request.worldPoint,{tl,tr,topRight,{}}) ||
                scene::pointInTriangle(request.worldPoint,{tl,topRight,a,{}})) { hit=true; distance=0; }
        }
    } else if (const auto* triangle = std::get_if<scene::TriangleGeometry>(&record.derivedGeometry)) {
        const scene::TriangleGeometry transformed{world(triangle->top), world(triangle->right), world(triangle->left), {}};
        distance = std::min({scene::distanceToSegment(request.worldPoint, transformed.top, transformed.right),
                             scene::distanceToSegment(request.worldPoint, transformed.right, transformed.left),
                             scene::distanceToSegment(request.worldPoint, transformed.left, transformed.top)});
        const float stroke = strokeHalfWidth(record.properties);
        hit = (hasVisibleFill(record.properties) && scene::pointInTriangle(request.worldPoint, transformed)) ||
              distance <= request.tolerance + stroke + sketchTolerance;
        if (hit) distance = 0.0F;
    } else if (const auto* connector = std::get_if<scene::ConnectorGeometry>(&record.derivedGeometry)) {
        auto shaft = scene::connectorShaft(*connector);
        if (shaft.empty()) shaft = {connector->start, connector->end};
        for (auto& point : shaft) point = world(point);
        const float tolerance = request.tolerance + strokeHalfWidth(record.properties) + sketchTolerance;
        distance = INFINITY;
        for (std::size_t i = 1; i < shaft.size(); ++i)
            distance = std::min(distance, scene::distanceToSegment(request.worldPoint, shaft[i - 1], shaft[i]));
        hit = distance <= tolerance;
        for (bool start : {false, true}) {
            auto marker = scene::connectorMarkerGeometry(*connector, start);
            if (!marker.count) continue;
            auto vertices = std::span(marker.points).first(marker.count);
            for (auto& point : vertices) point = world(point);
            for (std::size_t i = 1; i < marker.count; ++i)
                distance = std::min(distance, scene::distanceToSegment(request.worldPoint, vertices[i - 1], vertices[i]));
            if (marker.filled) {
                distance = std::min(distance, scene::distanceToSegment(request.worldPoint, vertices.back(), vertices.front()));
                for (std::size_t i = 2; i < marker.count; ++i)
                    hit = hit || scene::pointInTriangle(request.worldPoint, {vertices.front(), vertices[i - 1], vertices[i], {}});
            }
        }
        hit = hit || distance <= tolerance;
    }
    return foundation::Result<PreciseHit>::success(PreciseHit{hit, distance});
}

foundation::Result<SceneDrawList>
DirectRenderScene::buildDrawList(std::span<const ObjectId> backToFront) const {
    try {
        SceneDrawList drawList{
            .revision = _revision,
            .items = {},
        };
        drawList.items.reserve(backToFront.size());
        for (ObjectId objectId : backToFront) {
            const auto found = _index.find(objectId);
            if (found == _index.end()) {
                return foundation::Result<SceneDrawList>::failure(makeError(
                    foundation::ErrorCode::kMissingObject, "Draw-list ObjectId is missing"));
            }
            const RenderRecord& record = _records[found->second];
            drawList.items.push_back(SceneDrawItem{
                record.objectId,
                record.orderKey,
                record.renderPayload,
            });
        }
        return foundation::Result<SceneDrawList>::success(std::move(drawList));
    } catch (const std::bad_alloc&) {
        return foundation::Result<SceneDrawList>::failure(makeError(
            foundation::ErrorCode::kOutOfMemory, "DirectRenderScene could not build draw list"));
    }
}

RenderSceneDiagnostics DirectRenderScene::diagnostics() const {
    return RenderSceneDiagnostics{
        .revision = _revision,
        .nodeCount = _records.size(),
        .prepareCount = _prepareCount,
        .commitCount = _commitCount,
        .localizedMutationCount = _localizedMutationCount,
    };
}

} // namespace canvas
