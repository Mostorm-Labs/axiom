#include "design_detach_reference_consumer.hpp"
#include "design_reference_index.hpp"
#include "design_reference_preflight.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include <algorithm>
#include <new>
namespace canvas::semantic::internal {
DetachReferenceIssue compareDetachReferenceInputs(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive, const ResourceManifest& beforeManifest,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive, const ResourceManifest& afterManifest) try {
    const auto first=buildDesignReferenceIndex(before,beforeLive,beforeManifest);
    const auto second=buildDesignReferenceIndex(after,afterLive,afterManifest);
    if (!first.index || !second.index || first.issue!=DesignReferenceIndexIssue::kNeedsFinalValidation ||
        second.issue!=DesignReferenceIndexIssue::kNeedsFinalValidation) return DetachReferenceIssue::kInvalidIndex;
    const auto graphBefore=validateComponentDocumentGraph(before,beforeLive);
    const auto graphAfter=validateComponentDocumentGraph(after,afterLive);
    const auto refsBefore=preflightDesignReferences(before,beforeLive,beforeManifest);
    const auto refsAfter=preflightDesignReferences(after,afterLive,afterManifest);
    if (graphBefore.issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation ||
        graphAfter.issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation ||
        refsBefore.issue!=DesignReferenceIssue::kNeedsFinalValidation ||
        refsAfter.issue!=DesignReferenceIssue::kNeedsFinalValidation) return DetachReferenceIssue::kInvalidGraph;
    if (first.index->references!=second.index->references || first.index->occurrences!=second.index->occurrences ||
        first.index->ranges!=second.index->ranges || before!=after ||
        !std::equal(beforeLive.begin(),beforeLive.end(),afterLive.begin(),afterLive.end()))
        return DetachReferenceIssue::kUnprovenChange;
    return DetachReferenceIssue::kNeedsFinalValidation;
} catch (const std::bad_alloc&) { return DetachReferenceIssue::kResource; }
}
