#pragma once

#include "design_reference_preflight.hpp"
#include "canvas/semantic/semantic_read_view.hpp"

#include <optional>
#include <span>
#include <vector>

namespace canvas::semantic::internal {

enum class IndexedDesignReferenceKind { kBinding, kLocalOverride, kInstanceSet, kInstanceMask };
struct IndexedDesignReference final {
    IndexedDesignReferenceKind kind = IndexedDesignReferenceKind::kBinding;
    ObjectId id{};
    std::optional<ObjectId> owning_definition_id; // only for an instance authored in a definition
    std::optional<ObjectId> owning_instance_id;   // only for an instance override or mask
    std::optional<ObjectId> variable_id;          // only for a binding
    std::optional<DesignTarget> target;           // absent for a mask
    std::optional<SourcePath> masked_child;       // only for a mask
    bool operator==(const IndexedDesignReference&) const = default;
};
struct IndexedDesignOccurrence final {
    std::optional<ObjectId> owning_definition_id;
    ObjectId instance_id{};
    SourcePath source;
    ObjectId materialized_id{};
    bool operator==(const IndexedDesignOccurrence&) const = default;
};
struct DesignReferenceIndex final {
    std::vector<IndexedDesignReference> references; // sorted by document-scoped reference ID
    std::vector<IndexedDesignOccurrence> occurrences; // sorted by definition, instance and full path
    std::vector<TextRange> ranges; // all document ranges in canonical ID order
};
enum class DesignReferenceIndexIssue { kNeedsFinalValidation, kUnavailable, kInvalid, kLimit, kStale, kResource };
struct DesignReferenceIndexResult final {
    DesignReferenceIndexIssue issue = DesignReferenceIndexIssue::kInvalid;
    std::optional<DesignReferenceIndex> index = std::nullopt;
};
struct CapturedDesignReferenceIndex final {
    DocumentId document_id{};
    SemanticGeneration generation{};
    std::uint64_t resource_epoch = 0;
    std::uint64_t manifest_revision = 0;
    DesignStateReadStatus state_status = DesignStateReadStatus::kUnavailable;
    DesignReferenceIndex index;
};
struct CapturedDesignReferenceIndexResult final {
    DesignReferenceIndexIssue issue = DesignReferenceIndexIssue::kInvalid;
    std::optional<CapturedDesignReferenceIndex> index = std::nullopt;
};

// Enumerates direct reference records and mappings, including definition-owned
// instances, under a 32 MiB logical index budget and two million work units.
// It does not validate the complete graph or resolve effective inherited values.
// Pure inputs must already have passed their operation/snapshot byte cap.
[[nodiscard]] DesignReferenceIndexResult buildDesignReferenceIndex(
    const DesignStateV1&, std::span<const ObjectRecord> live, const ResourceManifest&);
// Only accepts a current owner-created synchronous view. Caller still checks
// ownsSemanticReadView on the intended Runtime before/after use, and must not
// treat this owned derivative as proof of resources, authorization or commit.
[[nodiscard]] CapturedDesignReferenceIndexResult captureDesignReferenceIndex(const SemanticReadView&);

} // namespace canvas::semantic::internal
