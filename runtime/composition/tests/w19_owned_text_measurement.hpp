#pragma once
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/semantic/semantic_generation.hpp"
#include "canvas/semantic/document_id.hpp"

namespace canvas::runtime::internal {
// Test-only legacy diagnostic; not a production measurement or admission path.
// Until complete cross-domain admission exists, a successful measurement still
// returns kGraphUnverified and never exposes projected document values.
enum class W19OwnedTextStatus { kUnavailable, kInvalidDocument, kInvalidGraph, kInvalidText,
                                kFontNotReady, kGraphUnverified };
[[nodiscard]] W19OwnedTextStatus measureW19OwnedText(RuntimeCompositionCore&,
    const semantic::SemanticReadView&, semantic::DocumentId, semantic::SemanticGeneration,
    semantic::ObjectId, float width) noexcept;
} // namespace canvas::runtime::internal
