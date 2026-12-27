#include "design_detach_reference_consumer.hpp"
#include "design_document_audit.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include <new>
namespace canvas::semantic::internal {

DetachReferenceIssue compareOrdinaryDetachReferences(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive, ObjectId instance,
    const ResourceManifest& manifest) try {
    const auto beforeAudit=auditDesignDocument(before,beforeLive,manifest);
    const auto afterAudit=auditDesignDocument(after,afterLive,manifest);
    if (beforeAudit.issue!=DesignDocumentAuditIssue::kNeedsFinalValidation ||
        afterAudit.issue!=DesignDocumentAuditIssue::kNeedsFinalValidation) return DetachReferenceIssue::kInvalidGraph;
    const auto transition=validateComponentDetachTransition(before,beforeLive,after,afterLive,instance,
        ComponentDetachDirection::kDetach,{});
    if (transition.issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation) return DetachReferenceIssue::kInvalidGraph;
    const auto a=buildDesignReferenceIndex(before,beforeLive,manifest);
    const auto b=buildDesignReferenceIndex(after,afterLive,manifest);
    if (!a.index || !b.index || a.issue!=DesignReferenceIndexIssue::kNeedsFinalValidation ||
        b.issue!=DesignReferenceIndexIssue::kNeedsFinalValidation) return DetachReferenceIssue::kInvalidIndex;
    if (a.index->references!=b.index->references || a.index->ranges!=b.index->ranges ||
        before.variables!=after.variables || before.modes!=after.modes || before.active_mode_id!=after.active_mode_id ||
        before.bindings!=after.bindings || before.local_overrides!=after.local_overrides) return DetachReferenceIssue::kUnprovenChange;
    for (const auto& ref:a.index->references)
        if (ref.kind==IndexedDesignReferenceKind::kInstanceSet || ref.kind==IndexedDesignReferenceKind::kInstanceMask)
            return DetachReferenceIssue::kUnprovenChange;
    return DetachReferenceIssue::kNeedsFinalValidation;
} catch (const std::bad_alloc&) { return DetachReferenceIssue::kResource; }
}
