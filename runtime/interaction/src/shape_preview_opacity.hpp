#pragma once

#include "canvas/semantic/object_record.hpp"
#include <array>

namespace canvas::interaction {
// Applied only to a presentation copy; never write preview alpha into the model.
inline void applyShapePreviewOpacity(semantic::ObjectRecord& record, const std::array<float,2>& value) {
    if (record.kind != semantic::ObjectKind::kShape) return;
    for (auto& property : record.properties.entries) {
        if (auto* fill = std::get_if<semantic::FillStyleValue>(&property.value)) {
            if (auto* solid = std::get_if<semantic::SolidFill>(fill)) solid->color.a *= value[1];
            if (auto* pattern = std::get_if<semantic::PatternFillV1>(fill)) pattern->color.a *= value[1];
        }
        if (auto* stroke = std::get_if<semantic::StrokeStyleValue>(&property.value))
            if (auto* solid = std::get_if<semantic::SolidStroke>(stroke)) solid->color.a *= value[0];
    }
}
}
