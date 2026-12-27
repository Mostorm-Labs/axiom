#include "../src/design_document_audit.hpp"

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
IdentityRecord identity(ObjectId value, IdentityRole role) {
    IdentityRecord record;
    record.key = {IdentityScope::kDocument, value, {}, {}};
    record.origin.creation_operation = OperationId{id(10)};
    record.origin.initial_role = role;
    record.role = role;
    return record;
}
}
int main() {
    ObjectRecord frame;
    frame.id = id(1); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
    frame.placement.order_key = OrderKey({1});
    FrameContentV1 content;
    content.axis = DesignAxis::kHorizontal;
    content.width = {DesignSizing::kFixed, 20}; content.height = {DesignSizing::kHug, {}};
    content.main_align = DesignAlign::kStart; content.cross_align = DesignAlign::kStart;
    frame.content = content;
    DesignTarget target; target.object_id = frame.id; target.kind = DesignTargetKind::kFrameGap;
    DesignStateV1 state;
    state.variables = {{id(2), VariableType::kSpacing, 4.0}};
    state.bindings = {{id(3), target, id(2)}};
    state.document_identities = {identity(id(1), IdentityRole::kObject), identity(id(2), IdentityRole::kVariable),
                                 identity(id(3), IdentityRole::kBinding)};
    const std::vector<ObjectRecord> live{frame};
    const ResourceManifest manifest;
    const auto before = state;
    if (auditDesignDocument(state, live, manifest).issue != DesignDocumentAuditIssue::kNeedsFinalValidation || state != before)
        return 1;
    auto missing = state; missing.document_identities.pop_back();
    const auto missingResult = auditDesignDocument(missing, live, manifest);
    if (missingResult.issue != DesignDocumentAuditIssue::kIdentity || missingResult.identity_issue != IdentityInventoryIssue::kMissing)
        return 2;
    auto targetMissing = state; targetMissing.bindings[0].target.object_id = id(9);
    const auto targetResult = auditDesignDocument(targetMissing, live, manifest);
    if (targetResult.issue != DesignDocumentAuditIssue::kReferences || targetResult.reference_issue != DesignReferenceIssue::kReference)
        return 3;
    auto duplicated = state; duplicated.bindings.push_back(duplicated.bindings.front());
    if (auditDesignDocument(duplicated, live, manifest).issue != DesignDocumentAuditIssue::kIndex) return 4;
    auto wrongRole = state; wrongRole.document_identities[1].role = IdentityRole::kMode;
    const auto wrongResult = auditDesignDocument(wrongRole, live, manifest);
    if (wrongResult.issue != DesignDocumentAuditIssue::kIdentity || wrongResult.identity_issue != IdentityInventoryIssue::kRole)
        return 5;
}
