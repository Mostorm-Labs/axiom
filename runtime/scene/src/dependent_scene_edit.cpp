#include "canvas/scene/scene_types.hpp"

#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/semantic/change_set.hpp"
#include "world_record_projection.hpp"
#include "design_projection_fence.hpp"

#include <unordered_set>

namespace canvas {
namespace {
using Kind = semantic::ObjectKind;
using Flags = semantic::SemanticChangeFlags;
using IdSet = std::unordered_set<semantic::ObjectId, foundation::ObjectIdHash>;

RuntimeSceneRecord takeRecord(scene::InspectionRecord r) {
    return {r.objectId, r.kind, r.kindVersion, std::move(r.placement), r.transform,
            std::move(r.properties), std::move(r.content), std::move(r.eraseMasks),
            std::move(r.derivedGeometry), r.geometryBounds, r.visualBounds, r.worldBounds,
            std::move(r.referenceGeometryDigest), std::move(r.directDependencies),
            std::move(r.geometryChunks), std::move(r.textLayout), r.hierarchyOrder};
}
} // namespace

foundation::Result<RuntimeScene::PreparedPublication> RuntimeScene::prepareDependentEdit(
    const semantic::SemanticReadView& post, const semantic::ChangeSet& changes) const {
    using Result = foundation::Result<PreparedPublication>;
    const auto rebuild = [] {
        return Result::failure({foundation::ErrorCode::kRequiresFullRebuild,
                                "Edit exceeds the supported scene dependencies"});
    };
    if (!_fullProjectionAuthority || changes.objects().empty()) return rebuild();

    IdSet direct;
    bool structural = false, grouped = false, textLayout = false, route = false;
    bool siblings = true, changesGroups = false;
    std::optional<semantic::ObjectId> parentId;
    auto expected = _projection.records.size();
    for (const auto& change : changes.objects()) {
        if (!direct.insert(change.object_id).second) return rebuild();
        const auto* before = find(change.object_id);
        const auto* after = post.find(change.object_id);
        if ((before && scene::internal::unverifiedFrame(before->kind, before->content.get())) ||
            (after && scene::internal::unverifiedFrame(after->kind, after->content))) return rebuild();
        if (change.flags == Flags::kCreated) {
            if (before || !after || !change.changed_fields.empty()) return rebuild();
            ++expected;
            structural = true;
        } else if (change.flags == Flags::kDeleted) {
            if (!before || after || !change.changed_fields.empty()) return rebuild();
            --expected;
            structural = true;
        } else if (!before || !after || before->kind != after->kind || before->placement != after->placement) {
            return rebuild();
        }
        const auto kind = after ? after->kind : before->kind;
        if (kind == Kind::kGroup) {
            // Only whole, newly introduced or removed groups. Reparenting an
            // existing subtree also changes all its descendants' transforms.
            if (before && after) return rebuild();
            siblings = false;
            changesGroups = true;
        } else if (kind == Kind::kRichText) {
            // Root text leaves own their wrap width, including on creation.
            // Children can depend on a Sticky viewport and need full context.
            const bool createdRoot = !before && after && change.flags == Flags::kCreated;
            const bool updatedRoot = before && after &&
                (change.flags == Flags::kContent || change.flags == Flags::kTransform);
            if (!_textLayoutService || !after || after->placement.parent_id ||
                (!createdRoot && !updatedRoot) ||
                !std::holds_alternative<semantic::RichTextContent>(after->content))
                return rebuild();
            textLayout = true;
        } else if (kind == Kind::kVectorStroke || kind == Kind::kDabStroke) {
            if ((before && after) || (after && !std::holds_alternative<semantic::CompactStrokeContent>(after->content)) ||
                (before && !std::holds_alternative<semantic::CompactStrokeContent>(before->content.get())))
                return rebuild();
        } else if (kind == Kind::kVectorPath) {
            // A fresh root path has no inherited transform. Existing
            // dependencies and routing admission are checked below.
            if (before || !after || change.flags != Flags::kCreated || after->placement.parent_id ||
                !after->erase_masks.empty() || !std::holds_alternative<semantic::VectorPathContent>(after->content))
                return rebuild();
        } else if (kind != Kind::kShape && kind != Kind::kConnector) {
            return rebuild();
        }
        const auto& parent = (after ? after->placement : before->placement).parent_id;
        if (direct.size() == 1) parentId = parent;
        siblings &= parent == parentId && change.flags == changes.objects().front().flags;
        if (parent) {
            if (after) {
                const auto* group = post.find(*parent);
                if (!group || group->kind != Kind::kGroup) return rebuild();
            } else {
                const auto* group = find(*parent);
                if (!group || group->kind != Kind::kGroup) return rebuild();
            }
            grouped = true;
        }
        if (kind == Kind::kConnector) route = true;
        if (kind == Kind::kShape) {
            const auto* oldShape = before ? std::get_if<semantic::ShapeContent>(&before->content.get()) : nullptr;
            const auto* newShape = after ? std::get_if<semantic::ShapeContent>(&after->content) : nullptr;
            if ((before && !oldShape) || (after && !newShape)) return rebuild();
            textLayout |= (oldShape && oldShape->label) || (newShape && newShape->label);
        }
    }
    if (expected != post.size()) return rebuild();

    // A routed line can observe obstacles or another branch even if neither
    // endpoint moved. Straight and curved links depend only on their targets.
    IdSet evaluate = direct;
    bool hasAttachedLinks = false, retainedContainer = false;
    for (const auto& r : _projection.records) {
        if (scene::internal::unverifiedFrame(r.kind, r.content.get())) return rebuild();
        if (changesGroups && (r.kind == Kind::kGroup || r.kind == Kind::kSection) &&
            !direct.contains(r.objectId)) retainedContainer = true;
        if (r.kind != Kind::kConnector || direct.contains(r.objectId)) continue;
        const auto* link = std::get_if<semantic::ConnectorContent>(&r.content.get());
        if (!link) return rebuild();
        const bool attached = std::any_of(r.directDependencies.begin(), r.directDependencies.end(),
                                          [&](auto id) { return direct.contains(id); });
        const bool hasTarget = std::holds_alternative<semantic::AttachedEndpoint>(link->start.value) ||
                               std::holds_alternative<semantic::AttachedEndpoint>(link->end.value);
        hasAttachedLinks |= hasTarget;
        if (attached || (structural && hasTarget) || link->routing == semantic::ConnectorRouting::kOrthogonal) {
            evaluate.insert(r.objectId);
            route = true;
        }
    }
    if (changesGroups && !retainedContainer) return rebuild();
    if (!grouped && !textLayout && !route && !hasAttachedLinks) return rebuild();

    // Keep the original forest order and the full obstacle context, but run
    // the full evaluator's geometry, layout and payload work only on the patch.
    // A sibling edit only needs its parent chain for world transforms and
    // inherited flags. A route job must see the entire ordered input, including
    // obstacles, peer wires and targets outside the edited subtree.
    const bool isolated = siblings && !route;
    IdSet ancestors;
    std::vector<semantic::ObjectRecord> context;
    if (isolated) {
        for (auto id = parentId; id;) {
            const auto* parent = post.find(*id);
            if (!parent || parent->kind != Kind::kGroup || !ancestors.insert(*id).second)
                return rebuild();
            context.push_back(*parent);
            id = parent->placement.parent_id;
        }
        for (auto id : direct) {
            if (const auto* item = post.find(id)) context.push_back(*item);
        }
    } else {
        context = post.allObjects();
    }
    const auto world = scene::projectWorldObjects(context);
    if (world.size() != context.size()) return rebuild();
    scene::ConnectorRouteBatch routes(world, deferConnectorRoutes_);
    RuntimeSceneProjection patch{post.generation(), {}};
    for (const auto& object : world) {
        if (evaluate.contains(object.id)) {
            patch.records.push_back(takeRecord(scene::projectWorldRecord(
                object, world, _textLayoutService, routes)));
        }
    }
    ++_work.materializationCalls;
    _work.materializationRecords += patch.records.size();
    reusePayloads(patch);
    RuntimeSceneProjection next{post.generation(), {}};
    next.records.reserve(post.size());
    std::vector<std::size_t> derivedUpdates;
    std::vector<std::size_t> edited;
    std::size_t cursor = 0;
    const auto append = [&](const RuntimeSceneRecord& record, bool changed) {
        const auto index = next.records.size();
        next.records.push_back(record);
        if (record.kind == Kind::kGroup) {
            // projectGroupBounds only assigns non-empty subtrees. Reset the
            // previous union in case the last descendant was just removed.
            auto& group = next.records.back();
            group.geometryBounds = group.visualBounds = group.worldBounds = {};
        }
        if (changed) {
            edited.push_back(index);
        } else if (evaluate.contains(record.objectId) || record.kind == Kind::kGroup ||
                   (structural && record.hierarchyOrder && record.hierarchyOrder != index + 1)) {
            derivedUpdates.push_back(index);
        }
    };
    if (isolated) {
        // Merge inserted leaves into the existing depth-first traversal. A
        // descendant's sibling key is never compared with its parent's key.
        bool inserting = changes.objects().front().flags == Flags::kCreated;
        bool inside = !parentId;
        for (const auto& old : _projection.records) {
            if (inserting && inside) {
                const auto& parent = old.placement.parent_id;
                if (parent == parentId) {
                    while (cursor < patch.records.size()) {
                        const auto& leaf = patch.records[cursor];
                        if (std::tie(old.placement.order_key, old.objectId) <
                            std::tie(leaf.placement.order_key, leaf.objectId)) break;
                        append(leaf, true);
                        ++cursor;
                    }
                } else if (!parent || ancestors.contains(*parent)) {
                    while (cursor < patch.records.size()) append(patch.records[cursor++], true);
                    inserting = false;
                }
            }
            if (!direct.contains(old.objectId)) append(old, false);
            else if (post.contains(old.objectId)) {
                if (cursor >= patch.records.size() || patch.records[cursor].objectId != old.objectId)
                    return rebuild();
                append(patch.records[cursor++], true);
            }
            if (old.objectId == parentId) inside = true;
        }
        if (!inside) return rebuild();
        while (cursor < patch.records.size()) append(patch.records[cursor++], true);
    } else {
        for (const auto& object : world) {
            if (evaluate.contains(object.id)) {
                append(patch.records[cursor++], direct.contains(object.id));
            } else {
                const auto* prior = find(object.id);
                if (!prior) return rebuild();
                append(*prior, false);
            }
        }
    }
    if (next.records.size() != post.size()) return rebuild();
    // Complete groups include unchanged siblings. This pass uses their
    // existing world bounds and also assigns the final depth-first ordinals.
    scene::projectGroupBounds(next.records);
    PreparedPublication result{std::move(next)};
    result.localized = true;
    result.fullProjectionAuthority = true;
    result.derivedUpdates = std::move(derivedUpdates);
    for (const auto index : edited) result.changedRecords.push_back(result.projection.records[index]);
    return Result::success(std::move(result));
}
} // namespace canvas
