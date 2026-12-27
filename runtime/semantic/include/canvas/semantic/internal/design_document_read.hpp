#pragma once

#include "canvas/semantic/semantic_read_view.hpp"

namespace canvas::semantic::internal {

enum class DesignDocumentReadIssue { kReady, kUnavailable, kLimit, kUnsupported, kAudit, kStale, kResource };
struct BoundedDesignDocumentRead final {
    DesignDocumentReadIssue issue = DesignDocumentReadIssue::kUnavailable;
    std::vector<ObjectRecord> live{};
};

// Internal helper, not an authorization or an independently owner-validated
// API. The Runtime must validate its own view before and after this call and
// after consuming the result. No borrowed input may escape that synchronous
// scope. kReady means only that the existing same-graph audit passed.
// The pre-copy upper bound charges 1024 bytes per supported structural node,
// plus actual variable bytes, against 128 MiB total and 16 MiB per object;
// it also caps scan work at two million nodes. It may reject legal inputs well
// below their exact encoded size limit. Vector paths, strokes and erase masks
// are rejected until their full upper bounds are implemented. Absent design
// state is unavailable here. This is not a snapshot-size measurement.
[[nodiscard]] BoundedDesignDocumentRead readBoundedDesignDocument(const SemanticReadView&);

} // namespace canvas::semantic::internal
