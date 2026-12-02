#pragma once

#include "canvas/render/reference_draw_list.hpp"

namespace canvas::render::internal {

bool samePaintGeometry(const scene::DerivedGeometry&, const scene::DerivedGeometry&);
bool samePaintGeometry(const ReferenceTraversalEntry&, const ReferenceTraversalEntry&);

// Derived text snapshots can be rebuilt while retaining the same paint
// identity. Compare their layout and resource basis, including table cells
// and the command's presentation affordances.
bool samePaintLayout(const std::shared_ptr<const text::TextLayoutSnapshot>&,
                     const std::shared_ptr<const text::TextLayoutSnapshot>&);
bool samePaintCommand(const ReferenceCommand&, const ReferenceCommand&);

} // namespace canvas::render::internal
