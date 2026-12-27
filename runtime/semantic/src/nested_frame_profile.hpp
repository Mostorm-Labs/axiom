#pragma once
#include "design_document_audit.hpp"
#include "object_record_semantics_internal.hpp"
#include "design_value_validation.hpp"

namespace canvas::semantic::internal {
// A resource-free chain with one painted leaf. Do not infer authority from
// object counts alone. Every record and origin must match this closed profile.
inline bool validNestedFrames(const DesignStateV1& state, std::span<const ObjectRecord> live,
                              const ResourceManifest& manifest) {
    if (live.size() != 3 || state.document_identities.size() != 3 || !manifest.entries.empty() ||
        !manifest.retired_entries.empty() || manifest.schema_version != 1) return false;
    DesignStateV1 expected;
    const auto creation = state.document_identities.front().origin.creation_operation;
    if (!creation || creation->isZero()) return false;
    for (const auto& record : state.document_identities) {
        IdentityRecord id;
        id.key.id = record.key.id;
        id.origin.creation_operation = creation;
        expected.document_identities.push_back(id);
    }
    if (state != expected || !validDesignStateSyntax(state)) return false;
    const ObjectRecord *root = nullptr, *child = nullptr, *leaf = nullptr;
    for (const auto& o : live) {
        if (o.transform != Transform2D{} || o.kind_version != 1 || !o.erase_masks.empty() ||
            o.placement.order_key != OrderKey({1}) || !validateDesignObjectRecord(o)) return false;
        if (o.kind == ObjectKind::kFrame && o.properties.entries.empty()) {
            if (o.placement.parent_id) child = &o;
            else root = &o;
        } else if (o.kind == ObjectKind::kShape) leaf = &o;
    }
    if (!root || !child || !leaf || child->placement.parent_id != root->id || leaf->placement.parent_id != child->id ||
        leaf->properties.entries.size() != 1 || leaf->properties.entries.front().field_id != 0x100U) return false;
    const auto* fill = std::get_if<FillStyleValue>(&leaf->properties.entries.front().value);
    const auto& shape = std::get<ShapeContent>(leaf->content);
    const auto extent = [](double v) { return v > 0 && v <= 1000000; };
    if (!fill || !std::holds_alternative<SolidFill>(*fill) || shape.label || shape.shape_kind != 1 ||
        !extent(shape.width) || !extent(shape.height)) return false;
    const auto& outer = std::get<FrameContentV1>(root->content);
    const auto& inner = std::get<FrameContentV1>(child->content);
    if (outer.children.size() != 1 || outer.children.front().object_id != child->id ||
        !outer.children.front().width || outer.children.front().height || !inner.children.empty()) return false;
    const auto& width = *outer.children.front().width;
    if (width.sizing != DesignSizing::kFill && (width.sizing != DesignSizing::kFixed || !width.fixed_value ||
        !extent(*width.fixed_value))) return false;
    for (const auto* f : {&outer, &inner}) {
        FrameContentV1 wanted;
        wanted.axis = DesignAxis::kHorizontal;
        if (!f->width.fixed_value || !extent(*f->width.fixed_value)) return false;
        wanted.width = {DesignSizing::kFixed, f->width.fixed_value};
        wanted.height = {DesignSizing::kFixed, shape.height};
        wanted.main_align = f == &outer ? DesignAlign::kStart : DesignAlign::kEnd;
        wanted.cross_align = DesignAlign::kStart;
        if (f == &outer) wanted.children = outer.children;
        if (*f != wanted) return false;
    }
    return auditDesignDocument(state, live, manifest).issue == DesignDocumentAuditIssue::kNeedsFinalValidation;
}
} // namespace canvas::semantic::internal
