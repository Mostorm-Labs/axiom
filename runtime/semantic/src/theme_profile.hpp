#pragma once
#include <algorithm>
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "design_document_audit.hpp"
#include "component_theme_profile.hpp"
#include "design_value_validation.hpp"
#include "object_record_semantics_internal.hpp"

namespace canvas::semantic::internal {
// Recover only the pre-existing four identities. componentOccurrence checks
// their exact fields against the live mapping before any use of this base.
inline std::optional<DesignStateV1> layoutComponentBase(const DesignStateV1& state) {
    if (state.definitions.size() != 1 || state.definitions.front().revision != 1 ||
        state.definitions.front().source_objects.size() != 1 || state.document_identities.size() != 19) return {};
    const auto& source = state.definitions.front().source_objects.front();
    if (!componentShape(source) || source.properties.entries.size() != 1 ||
        source.properties.entries.front().field_id != 0x100U ||
        !std::holds_alternative<SolidFill>(std::get<FillStyleValue>(source.properties.entries.front().value))) return {};
    DesignStateV1 base;
    base.definitions = state.definitions;
    for (const auto& id : state.document_identities) {
        if (id.role == IdentityRole::kInstance || id.role == IdentityRole::kDefinition ||
            id.role == IdentityRole::kSourceObject || id.role == IdentityRole::kMaterialized)
            base.document_identities.push_back(id);
    }
    if (base.document_identities.size() != 4) return {};
    return base;
}

inline const ResourceManifestEntry* layoutFont(const DesignStateV1& state, const ResourceManifest& manifest) {
    if (!manifest.retired_entries.empty()) return nullptr;
    if (state.definitions.empty())
        return manifest.entries.size() == 1 ? &manifest.entries.front() : nullptr;
    if (!manifest.entries.empty()) return nullptr;
    for (const auto& face : managedFonts())
        if (face.defaultFace && face.asset.empty()) return resolveFontResource(manifest, face.entry.resource_id);
    return nullptr;
}

inline bool boundedThemePalette(const DesignStateV1& state) {
    const bool combined = !state.definitions.empty() && !state.ranges.empty();
    if (!state.definitions.empty() && !combined) return boundedComponentTheme(state);
    const bool layout = combined || state.document_identities.size() == 14;
    const auto base = combined ? layoutComponentBase(state) : std::optional<DesignStateV1>{};
    if (combined && !base) return false;
    if (state.version != 1 || state.ranges.size() != (layout ? 1 : 0) ||
        !state.local_overrides.empty() || state.scoped_identities.size() != (layout ? 1 : 0) ||
        state.variables.size() != 3 || state.modes.size() != 2 || !state.active_mode_id ||
        state.bindings.size() != (combined ? 4 : layout ? 3 : 1) || (!layout && state.document_identities.size() != 7)) return false;
    const auto& target = state.bindings.front().target;
    if (!layout && (target.kind != DesignTargetKind::kFillColor || target.instance_source ||
        target.text_container || target.text_range_id || target.property_field_id)) return false;
    for (const auto& mode : state.modes) if (mode.values.size() != state.variables.size()) return false;
    const auto creation = layout ? state.scoped_identities.front().origin.creation_operation :
                                   state.document_identities.front().origin.creation_operation;
    if (base && base->document_identities.front().origin.creation_operation == creation) return false;
    if (!creation || creation->isZero()) return false;
    for (const auto& record : state.document_identities) {
        if (base && std::ranges::find(base->document_identities, record) != base->document_identities.end()) continue;
        if (record.key.scope != IdentityScope::kDocument || record.key.owner || record.key.text_container ||
            record.origin.creation_operation != creation || record.origin.kind != IdentityOriginKind::kCreated ||
            record.origin.initial_role != record.role || record.origin.initial_owner || record.origin.initial_path ||
            record.origin.adoption_basis || record.origin.copy_source || record.current_owner || record.current_path ||
            record.retired_by) return false;
    }
    if (layout) {
        const auto& p = state.scoped_identities.front();
        if (p.key.scope != IdentityScope::kParagraph || p.role != IdentityRole::kParagraph ||
            p.origin.initial_role != p.role || p.origin.creation_operation != creation ||
            p.origin.kind != IdentityOriginKind::kCreated || p.retired_by || p.origin.copy_source ||
            p.origin.adoption_basis || p.current_owner || p.current_path || p.origin.initial_path || p.origin.initial_owner) return false;
    }
    for (const auto type : {VariableType::kColor, VariableType::kSpacing, VariableType::kTextStyle}) {
        bool found = false;
        for (const auto& variable : state.variables) if (variable.type == type) found = true;
        if (!found) return false;
    }
    return validDesignStateSyntax(state);
}

inline bool validThemeGraph(const DesignStateV1& state, std::span<const ObjectRecord> live,
                            const ResourceManifest& manifest) {
    const bool combined = !state.definitions.empty() && !state.ranges.empty();
    if (!state.definitions.empty() && !combined)
        return live.size() == 1 && componentThemeChild(state, live.front(), manifest).has_value();
    if (live.size() == (combined ? 4 : 3)) {
        const auto* entry = layoutFont(state, manifest);
        if (!boundedThemePalette(state) || state.ranges.size() != 1 || !entry ||
            entry->resource_kind != ResourceKind::kFont || entry->layout_version != 1) return false;
        const ObjectRecord* instance = nullptr;
        const ObjectRecord *frame = nullptr, *label = nullptr, *box = nullptr;
        for (const auto& o : live) {
            if (combined && o.kind == ObjectKind::kComponentInstance) {
                const auto base = layoutComponentBase(state);
                if (!base || !componentOccurrence(*base, o, manifest)) return false;
                instance = &o;
                continue;
            }
            if (!validateDesignObjectRecord(o) || o.transform != Transform2D{} || !o.erase_masks.empty()) return false;
            if (o.kind == ObjectKind::kFrame && o.kind_version == 1) frame = &o;
            if (o.kind == ObjectKind::kRichText && o.kind_version == 2) label = &o;
            if (o.kind == ObjectKind::kShape && o.kind_version == 1) box = &o;
        }
        if ((combined && !instance) || !frame || !label || !box || frame->placement.parent_id || box->placement.parent_id != frame->id ||
            label->placement.parent_id != frame->id || frame->placement.order_key != (combined ? OrderKey({2}) : OrderKey({1})) ||
            box->placement.order_key != OrderKey({1}) || label->placement.order_key != OrderKey({2}) ||
            !label->properties.entries.empty() || !frame->properties.entries.empty() ||
            std::get<ShapeContent>(box->content).label || box->properties.entries.size() != 1 ||
            box->properties.entries.front().field_id != 0x100U) return false;
        const auto* fill = std::get_if<FillStyleValue>(&box->properties.entries.front().value);
        const auto& f = std::get<FrameContentV1>(frame->content);
        const auto& content = std::get<RichTextContent>(label->content);
        if (!content.layout || content.layout->wrap_width != 240 || f.width.fixed_value != 240 ||
            f.padding_left || f.padding_right || f.padding_top || f.padding_bottom ||
            f.main_align != DesignAlign::kStart || f.cross_align != DesignAlign::kStart) return false;
        const auto& paragraphs = content.document.paragraphs;
        if (!fill || !std::holds_alternative<SolidFill>(*fill) || !f.children.empty() ||
            f.axis != DesignAxis::kVertical || f.width.sizing != DesignSizing::kFixed ||
            f.height.sizing != DesignSizing::kHug || paragraphs.size() != 1 || paragraphs.front().runs.size() != 1) return false;
        const auto& run = paragraphs.front().runs.front();
        const auto& range = state.ranges.front();
        const auto font = entry->resource_id;
        if (range.start.affinity != EndpointAffinity::kBefore || range.end.affinity != EndpointAffinity::kAfter ||
            range.start.paragraph_id != paragraphs.front().id || range.end.paragraph_id != paragraphs.front().id ||
            run.style.font_resource_id != font || run.text.empty() || run.text.size() > 1024 ||
            range.start.scalar_offset || range.end.scalar_offset != static_cast<std::uint32_t>(std::count_if(run.text.begin(), run.text.end(),
                [](unsigned char c) { return (c & 0xc0) != 0x80; }))) return false;
        for (const auto& mode : state.modes)
            for (const auto& v : mode.values)
                if (auto* style = std::get_if<TextStyle>(&v.value); style && style->font_resource_id != font) return false;
        for (const auto& v : state.variables)
            if (auto* style = std::get_if<TextStyle>(&v.default_value); style && style->font_resource_id != font) return false;
        bool color = false, gap = false, text = false;
        ObjectId shapeColor{}, instanceColor{};
        for (const auto& b : state.bindings) {
            const auto& t = b.target;
            if (t.instance_source) {
                if (!instance || t.kind != DesignTargetKind::kFillColor || t.object_id != instance->id ||
                    t.property_field_id || t.text_container || t.text_range_id ||
                    *t.instance_source != std::get<ComponentInstanceContentV1>(instance->content).mappings.front().source) return false;
                instanceColor = b.variable_id;
                continue;
            }
            if (t.property_field_id) return false;
            if (t.kind == DesignTargetKind::kFillColor && t.object_id == box->id) {
                color = true;
                shapeColor = b.variable_id;
            }
            gap |= t.kind == DesignTargetKind::kFrameGap && t.object_id == frame->id;
            text |= t.kind == DesignTargetKind::kTextStyle && t.object_id == label->id;
        }
        return color && gap && text && (!combined || instanceColor == shapeColor) &&
            auditDesignDocument(state, live, manifest).issue == DesignDocumentAuditIssue::kNeedsFinalValidation;
    }
    if (live.size() != 1 || !state.ranges.empty() || !boundedThemePalette(state) ||
        !manifest.entries.empty() || !manifest.retired_entries.empty()) return false;
    const auto& object = live.front();
    const auto* shape = std::get_if<ShapeContent>(&object.content);
    if (object.id != state.bindings.front().target.object_id || object.kind != ObjectKind::kShape ||
        object.kind_version != 1 || !shape || shape->label || object.placement.parent_id ||
        object.placement.order_key != OrderKey({1}) || !object.erase_masks.empty() ||
        object.properties.entries.size() != 1 || object.properties.entries.front().field_id != 0x100U) return false;
    const auto* fill = std::get_if<FillStyleValue>(&object.properties.entries.front().value);
    return fill && std::holds_alternative<SolidFill>(*fill) && validateObjectRecord(object) &&
        auditDesignDocument(state, live, manifest).issue == DesignDocumentAuditIssue::kNeedsFinalValidation;
}
} // namespace canvas::semantic::internal
