#include "design_detach_color_transfer.hpp"
#include "design_document_audit.hpp"
#include "design_identity_digest.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include <algorithm>
#include <map>
#include <new>
#include <set>

namespace canvas::semantic::internal {
namespace {
template<class T, class F> const T* findUnique(const std::vector<T>& v, F f) {
    const T* result=nullptr;
    for (const auto& item:v) if (f(item)) { if (result) return nullptr; result=&item; }
    return result;
}
}
ColorTransferIssue compareDetachColorTransfers(DocumentId document, OperationId operation,
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive,
    const ResourceManifest& manifest, ObjectId outer, std::span<const BindingTransferClaim> claims) try {
    using I=ColorTransferIssue;
    if (document.isZero() || operation.isZero() || outer.isZero() || claims.empty()) return I::kInvalidClaim;
    // The canonical digest scans the complete guarded state. Until the caller
    // can account repeated digest bytes across an operation, support one claim.
    if (claims.size()!=1) return I::kUnsupported;
    if (before.bindings.size()>65535 || after.bindings.size()>65535) return I::kLimit;
    const std::size_t width=before.bindings.size()+after.bindings.size()+before.document_identities.size()+
        after.document_identities.size()+beforeLive.size()+afterLive.size()+before.definitions.size()+1;
    std::size_t sourceWork=width;
    if (sourceWork>2000000) return I::kLimit;
    for (const auto& definition:before.definitions) {
        if (definition.source_objects.size()>2000000-sourceWork) return I::kLimit;
        sourceWork+=definition.source_objects.size();
    }
    if (sourceWork>2000000/65) return I::kLimit;
    std::size_t work=sourceWork*65;
    const auto charge=[&](std::size_t a,std::size_t b) {
        if (a && b>(2000000-work)/a) return false;
        work+=a*b; return true;
    };
    if (!charge(before.document_identities.size(),after.document_identities.size()) ||
        !charge(after.document_identities.size(),before.document_identities.size()) ||
        !charge(before.bindings.size(),after.bindings.size()) ||
        !charge(after.bindings.size(),before.bindings.size())) return I::kLimit;
    if (auditDesignDocument(before,beforeLive,manifest).issue!=DesignDocumentAuditIssue::kNeedsFinalValidation ||
        auditDesignDocument(after,afterLive,manifest).issue!=DesignDocumentAuditIssue::kNeedsFinalValidation ||
        validateComponentDetachTransition(before,beforeLive,after,afterLive,outer,ComponentDetachDirection::kDetach,{}).issue!=
            ComponentDocumentIssue::kCrossDomainNeedsValidation) return I::kInvalidGraph;
    if (before.variables!=after.variables || before.modes!=after.modes || before.active_mode_id!=after.active_mode_id ||
        !before.ranges.empty() || !after.ranges.empty() || before.scoped_identities!=after.scoped_identities ||
        !before.local_overrides.empty() || !after.local_overrides.empty()) return I::kUnsupported;
    const auto indexBefore=buildDesignReferenceIndex(before,beforeLive,manifest);
    const auto indexAfter=buildDesignReferenceIndex(after,afterLive,manifest);
    if (!indexBefore.index || !indexAfter.index) return I::kInvalidGraph;
    for (const auto* index:{&*indexBefore.index,&*indexAfter.index})
        for (const auto& ref:index->references) if (ref.kind!=IndexedDesignReferenceKind::kBinding) return I::kUnsupported;
    const auto outerIt=std::find_if(beforeLive.begin(),beforeLive.end(),[&](const auto& x){return x.id==outer;});
    if (outerIt==beforeLive.end()) return I::kInvalidClaim;
    const auto* instance=std::get_if<ComponentInstanceContentV1>(&outerIt->content);
    if (!instance) return I::kInvalidClaim;
    if (!charge(instance->mappings.size(),20)) return I::kLimit;
    std::set<ObjectId> sources,destinations;
    for (const auto& claim:claims) {
        if (claim.outer_instance_id!=outer || claim.source_path.empty() || claim.source_path.size()>33 ||
            !sources.insert(claim.source_binding_id).second || !destinations.insert(claim.destination_binding_id).second)
            return I::kInvalidClaim;
        const auto* mapping=findUnique(instance->mappings,[&](const auto& x){return x.source==claim.source_path;});
        if (!mapping) return I::kInvalidClaim;
        ObjectId defId=instance->definition_id; const ObjectRecord* sourceObject=nullptr;
        for (std::size_t i=0;i<claim.source_path.size();++i) {
            const auto& element=claim.source_path[i];
            if (element.definition_id!=defId) return I::kInvalidClaim;
            const auto* def=findUnique(before.definitions,[&](const auto& d){return d.definition_id==defId;});
            if (!def) return I::kInvalidClaim;
            sourceObject=findUnique(def->source_objects,[&](const auto& x){return x.id==element.source_object_id;});
            if (!sourceObject) return I::kInvalidClaim;
            if (i+1<claim.source_path.size()) {
                const auto* nested=std::get_if<ComponentInstanceContentV1>(&sourceObject->content);
                if (!nested) return I::kInvalidClaim;
                defId=nested->definition_id;
            }
        }
        if (!sourceObject || std::none_of(afterLive.begin(),afterLive.end(),[&](const auto& x){return x.id==mapping->materialized_id;}))
            return I::kInvalidClaim;
        const auto* source=findUnique(before.bindings,[&](const auto& x){return x.binding_id==claim.source_binding_id;});
        const auto* dest=findUnique(after.bindings,[&](const auto& x){return x.binding_id==claim.destination_binding_id;});
        if (!source || !dest || (source->target.kind!=DesignTargetKind::kFillColor && source->target.kind!=DesignTargetKind::kStrokeColor) ||
            source->target.kind!=dest->target.kind || source->variable_id!=dest->variable_id ||
            dest->target.object_id!=mapping->materialized_id || dest->target.instance_source ||
            dest->target.property_field_id || dest->target.text_range_id || dest->target.text_container) return I::kInvalidClaim;
        IdentityCopySource proof; proof.source.id=claim.source_binding_id; proof.outer_instance=outer;
        proof.source_path=claim.source_path; proof.source_preimage_digest=claim.source_preimage_digest;
        const auto digest=designIdentityCopyDigest(document,proof,IdentityRole::kBinding,nullptr,&before);
        if (!digest || *digest!=claim.source_preimage_digest) return I::kDigest;
        const auto* oldIdentity=findUnique(before.document_identities,[&](const auto& x){return x.key.id==claim.source_binding_id;});
        const auto* newIdentity=findUnique(after.document_identities,[&](const auto& x){return x.key.id==claim.destination_binding_id;});
        if (!oldIdentity || !newIdentity || oldIdentity->role!=IdentityRole::kBinding || newIdentity->role!=IdentityRole::kBinding)
            return I::kInvalidClaim;
        if (claim.kind==BindingTransferKind::kCopy) {
            if (claim.source_binding_id==claim.destination_binding_id || source->target.object_id!=sourceObject->id ||
                source->target.instance_source || findUnique(before.document_identities,[&](const auto& x){return x.key.id==claim.destination_binding_id;}) ||
                newIdentity->origin.kind!=IdentityOriginKind::kCreated || newIdentity->origin.creation_operation!=operation ||
                !newIdentity->origin.copy_source || *newIdentity->origin.copy_source!=proof ||
                !findUnique(after.bindings,[&](const auto& x){return x==*source;}) ||
                !findUnique(after.document_identities,[&](const auto& x){return x==*oldIdentity;})) return I::kInvalidClaim;
        } else if (claim.kind==BindingTransferKind::kMove) {
            if (claim.source_binding_id!=claim.destination_binding_id || source->target.object_id!=outer ||
                !source->target.instance_source || *source->target.instance_source!=claim.source_path || *oldIdentity!=*newIdentity)
                return I::kInvalidClaim;
            for (const auto& other:before.bindings)
                if (other.binding_id!=source->binding_id && other.target==source->target) return I::kInvalidClaim;
        } else return I::kInvalidClaim;
    }
    for (const auto& source:before.bindings) {
        const auto* afterBinding=findUnique(after.bindings,[&](const auto& x){return x.binding_id==source.binding_id;});
        if (!afterBinding || (*afterBinding!=source && !sources.contains(source.binding_id))) return I::kUnreportedChange;
    }
    for (const auto& dest:after.bindings) {
        const auto* prior=findUnique(before.bindings,[&](const auto& x){return x.binding_id==dest.binding_id;});
        if (!prior && !destinations.contains(dest.binding_id)) return I::kUnreportedChange;
    }
    std::set<ObjectId> migrating{outer};
    for (const auto& mapping:instance->mappings) migrating.insert(mapping.materialized_id);
    for (const auto& identity:before.document_identities) {
        if (migrating.contains(identity.key.id)) continue;
        const auto* retained=findUnique(after.document_identities,[&](const auto& x){return x.key==identity.key;});
        if (!retained || *retained!=identity) return I::kUnreportedChange;
    }
    for (const auto& identity:after.document_identities) {
        const auto* prior=findUnique(before.document_identities,[&](const auto& x){return x.key==identity.key;});
        if (!prior && !destinations.contains(identity.key.id)) return I::kUnreportedChange;
    }
    return I::kNeedsFinalValidation;
} catch (const std::bad_alloc&) { return ColorTransferIssue::kResource; }
}
