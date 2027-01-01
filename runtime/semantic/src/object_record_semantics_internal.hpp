#pragma once

#include "canvas/semantic/object_record.hpp"

namespace canvas::semantic::internal {

[[nodiscard]] inline bool hasRetainedPaint(const PropertyValue& value) noexcept {
    if (const auto* fill = std::get_if<FillStyleValue>(&value)) {
        const auto* none = std::get_if<NoFill>(fill);
        return none && none->retained_color;
    }
    if (const auto* stroke = std::get_if<StrokeStyleValue>(&value)) {
        const auto* none = std::get_if<NoStroke>(stroke);
        return none && none->retained;
    }
    return false;
}

[[nodiscard]] inline bool requiresRetainedShapePaint(const ObjectRecord& object) noexcept {
    for (const auto& entry : object.properties.entries)
        if (hasRetainedPaint(entry.value)) return true;
    return false;
}

// The radius stays canonical while a shape kind cannot render rounded corners.
[[nodiscard]] inline bool requiresDormantShapeCorner(const ObjectRecord& object) noexcept {
    if (object.kind != ObjectKind::kShape) return false;
    const auto* shape = std::get_if<ShapeContent>(&object.content);
    if (!shape || shape->shape_kind == 1U || shape->shape_kind == 3U) return false;
    for (const auto& property : object.properties.entries) if (property.field_id == 0x103U) return true;
    return false;
}

// Private semantic seam shared by Operation normalization/validation and the
// verification-only Snapshot pipeline.  This deliberately does not enlarge
// the public semantic ABI.
[[nodiscard]] bool normalizeObjectRecord(ObjectRecord& object);
[[nodiscard]] bool validateObjectRecord(const ObjectRecord& object) noexcept;
[[nodiscard]] bool normalizeTableContent(TableContent&);
[[nodiscard]] bool validateTableContent(const TableContent&) noexcept;
[[nodiscard]] bool normalizeSectionContent(SectionContent& content);
[[nodiscard]] bool validateSectionContent(const SectionContent& content) noexcept;

} // namespace canvas::semantic::internal
