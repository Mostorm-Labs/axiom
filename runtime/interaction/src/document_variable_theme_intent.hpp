#pragma once
#include "canvas/semantic/operation.hpp"
#include "canvas/semantic/semantic_read_view.hpp"
#include "canvas/semantic/canonical_commit_stamp.hpp"

namespace canvas::interaction {
class CanvasEditingRuntime;
namespace internal {
// Private value requests. IDs and ledger records are never caller inputs.
// The view is borrowed synchronously on the owner thread.
struct ThemeValues final {
    semantic::ColorValue fill;
    double spacing;
    semantic::TextStyle style;
};
struct ThemeRequest final {
    semantic::ShapeContent shape;
    ThemeValues initial, alternate;
    // Nonempty UTF-8 creates a vertical Frame with a shape and one full-range label.
    std::string label{};
};
struct NestedFrameSeed final {
    double outerWidth, innerWidth, height, leafWidth;
    semantic::ColorValue fill;
};
struct ThemeReceipt final {
    semantic::OperationId operation;
    semantic::CanonicalCommitStamp stamp;
    semantic::SemanticGeneration generation;
    semantic::ObjectId initial, alternate;
};
struct FirstComponentReceipt;
class ThemeSubmitter final {
 public:
    // A pristine view creates the chain. A current chain view changes only
    // the root constraint. The caller never supplies object identities.
    [[nodiscard]] static std::optional<ThemeReceipt> nestedFrames(CanvasEditingRuntime&,
        const semantic::SemanticReadView&, const semantic::DesignDimension&,
        const NestedFrameSeed* create = nullptr);
    [[nodiscard]] static std::optional<ThemeReceipt> bindLayout(CanvasEditingRuntime&,
        const semantic::SemanticReadView&, const FirstComponentReceipt&, const ThemeRequest&);
    [[nodiscard]] static std::optional<ThemeReceipt> bindInstance(CanvasEditingRuntime&,
        const semantic::SemanticReadView&, const FirstComponentReceipt&,
        semantic::ColorValue initial, semantic::ColorValue alternate);
    [[nodiscard]] static std::optional<ThemeReceipt> create(CanvasEditingRuntime&,
        const semantic::SemanticReadView&, const ThemeRequest&);
    [[nodiscard]] static std::optional<ThemeReceipt> select(CanvasEditingRuntime&,
        const semantic::SemanticReadView&, semantic::ObjectId mode);
 private:
    static std::optional<ThemeReceipt> submit(CanvasEditingRuntime&, const semantic::SemanticReadView&,
        const ThemeRequest*, semantic::ObjectId, const FirstComponentReceipt* = nullptr,
        const semantic::DesignDimension* = nullptr, const NestedFrameSeed* = nullptr);
};
} // namespace internal
} // namespace canvas::interaction
