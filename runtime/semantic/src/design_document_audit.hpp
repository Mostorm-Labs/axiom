#pragma once

#include "design_identity_inventory.hpp"
#include "design_reference_index.hpp"

namespace canvas::semantic::internal {
enum class DesignDocumentAuditIssue { kNeedsFinalValidation, kIndex, kReferences, kIdentity, kResource };
struct DesignDocumentAuditResult final {
    DesignDocumentAuditIssue issue = DesignDocumentAuditIssue::kNeedsFinalValidation;
    DesignReferenceIndexIssue index_issue = DesignReferenceIndexIssue::kNeedsFinalValidation;
    DesignReferenceIssue reference_issue = DesignReferenceIssue::kNeedsFinalValidation;
    IdentityInventoryIssue identity_issue = IdentityInventoryIssue::kNeedsFinalValidation;
    ObjectId identity{};
};

// All passes receive exactly the same state, object sequence and manifest.
// Caller must establish input byte budgets and owner/document/generation.
// A pass does not prove identity provenance, trusted history or authorization.
[[nodiscard]] DesignDocumentAuditResult auditDesignDocument(
    const DesignStateV1&, std::span<const ObjectRecord> live, const ResourceManifest&);
} // namespace canvas::semantic::internal
