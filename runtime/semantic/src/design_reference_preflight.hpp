#pragma once

#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/resource_manifest.hpp"
#include <span>

namespace canvas::semantic::internal {
// A passing preflight is deliberately not admission: complete leaf/hierarchy
// validation and operation history still need final checks on the same staged document.
enum class DesignReferenceIssue {
    kNeedsFinalValidation, kSyntax, kGraph, kFrame, kLeaf, kHierarchy, kConnector, kConflict, kResource,
    kReference, kType, kRange, kLimit
};
struct DesignReferenceResult final {
    DesignReferenceIssue issue = DesignReferenceIssue::kNeedsFinalValidation;
    ObjectId object{};
};
[[nodiscard]] DesignReferenceResult preflightDesignReferences(
    const DesignStateV1&, std::span<const ObjectRecord> live, const ResourceManifest&);
} // namespace canvas::semantic::internal
