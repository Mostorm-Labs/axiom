#include "frame_document_preflight.hpp"
#include "design_value_validation.hpp"

#include <map>

namespace canvas::semantic::internal {
namespace {
FramePreflightResult checkScope(std::span<const ObjectRecord> objects) {
    std::map<ObjectId, const ObjectRecord*> records;
    for (const auto& object : objects) {
        if (object.id.isZero() || !records.emplace(object.id, &object).second)
            return {FramePreflightIssue::kChild, object.id};
    }
    for (const auto& object : objects) {
        const auto* frame = std::get_if<FrameContentV1>(&object.content);
        if ((object.kind == ObjectKind::kFrame) != (frame != nullptr))
            return {FramePreflightIssue::kInvalidFrame, object.id};
        if (!frame) continue;
        if (object.kind_version != 1 || !validFrameContentV1(*frame))
            return {FramePreflightIssue::kInvalidFrame, object.id};
        for (const auto& constraint : frame->children) {
            const auto child = records.find(constraint.object_id);
            if (child == records.end() || child->second->placement.parent_id != object.id)
                return {FramePreflightIssue::kChild, constraint.object_id};
        }
    }
    for (const auto& object : objects) {
        if (!object.placement.parent_id) continue;
        const auto parent = records.find(*object.placement.parent_id);
        if (parent == records.end() || parent->second->kind != ObjectKind::kFrame) continue;
        const auto& t = object.transform;
        if (t.a != 1 || t.b != 0 || t.c != 0 || t.d != 1)
            return {FramePreflightIssue::kTransform, object.id};
    }
    return {};
}
} // namespace

FramePreflightResult preflightFrameDocument(const DesignStateV1& state, std::span<const ObjectRecord> live) {
    auto result = checkScope(live);
    if (result.issue != FramePreflightIssue::kNeedsCrossDomainValidation) return result;
    for (const auto& definition : state.definitions) {
        result = checkScope(definition.source_objects);
        if (result.issue != FramePreflightIssue::kNeedsCrossDomainValidation) return result;
    }
    return {};
}
} // namespace canvas::semantic::internal
