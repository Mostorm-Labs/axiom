#pragma once
#include "canvas/interaction/internal/template_command.hpp"

#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/operation.hpp"
#include "canvas/semantic/canonical_commit_stamp.hpp"
#include "canvas/semantic/semantic_generation.hpp"

#include <optional>

namespace canvas::semantic { class SemanticReadView; }
namespace canvas::interaction {
class CanvasEditingRuntime;
namespace internal {
// Private synchronous bridge. Builder inputs are claims; only the owner can
// reserve IDs, validate, commit and issue a receipt. For the initial empty
// document subset, source and instance have no parent and OrderKey {1}; the
// source is Shape/1 with kind 1 or 2, positive finite size and no label. The
// W18 component candidate accepts at most two distinct Shape properties:
// finite opacity in [0,1] and a whole NoFill or finite [0,1] RGBA SolidFill.
// Normalization removes authored defaults; an explicit equal instance SET
// remains an override and is not a clear. This candidate and its inverse
// budget do not authorize Runtime submission. The separate first-Frame
// request remains restricted to empty properties.
struct FirstComponentRequest final {
    semantic::ShapeContent shape;
    semantic::PropertyBag properties;
    semantic::Transform2D sourceTransform;
    semantic::Transform2D instanceTransform;
};
struct FirstComponentIds final {
    semantic::OperationId operation;
    semantic::ObjectId definition, source, instance, materialized;
};
struct FirstComponentReceipt final {
    FirstComponentIds ids;
    semantic::SemanticGeneration generation;
    semantic::CanonicalCommitStamp stamp;
};
using FirstComponentBuilder = std::optional<semantic::Operation> (*)(
    semantic::DocumentId, const FirstComponentRequest&, const FirstComponentIds&);

[[nodiscard]] std::optional<semantic::Operation> buildFirstComponentOperation(
    semantic::DocumentId, const FirstComponentRequest&, const FirstComponentIds&);

enum class ComponentEdit { sourceOpacity, setOpacity, clearOpacity, detach };
class FirstComponentSubmitter final {
 public:
    [[nodiscard]] static TemplateResult runTemplate(CanvasEditingRuntime&, const TemplateRequest&);
    [[nodiscard]] static std::optional<semantic::CanonicalCommitStamp> edit(
        CanvasEditingRuntime&, const semantic::SemanticReadView&, const FirstComponentReceipt&,
        ComponentEdit, float opacity = 0);
    [[nodiscard]] static std::optional<FirstComponentReceipt> submit(
        CanvasEditingRuntime&, const FirstComponentRequest&, FirstComponentBuilder);
};
} // namespace internal
} // namespace canvas::interaction
