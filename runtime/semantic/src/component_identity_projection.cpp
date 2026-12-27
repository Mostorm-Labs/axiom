#include "component_identity_projection.hpp"
#include "canvas/semantic/component_document_graph.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace canvas::semantic::internal {
namespace {
struct Projected {
    IdentityRole role;
    std::optional<ObjectId> owner;
    std::optional<SourcePath> path;
    std::optional<ObjectId> sourceDefinition{};
    std::optional<ObjectId> referenceDefinition{};
};
using Projection = std::map<ObjectId, Projected>;
using Records = std::map<ObjectId, std::vector<const IdentityRecord*>>;
bool same(const Projected& a, const Projected& b) {
    return a.role == b.role && a.owner == b.owner && a.path == b.path;
}
bool componentRole(IdentityRole role) {
    return role == IdentityRole::kDefinition || role == IdentityRole::kSourceObject ||
        role == IdentityRole::kInstance || role == IdentityRole::kMaterialized;
}
ComponentIdentityResult project(const DesignStateV1& state, std::span<const ObjectRecord> live, Projection& out) {
    if (validateComponentDocumentGraph(state,live).issue != ComponentDocumentIssue::kCrossDomainNeedsValidation)
        return {ComponentIdentityIssue::kGraph};
    const auto add = [&](ObjectId id, Projected p) { return !id.isZero() && out.emplace(id,std::move(p)).second; };
    for (const auto& d:state.definitions) {
        if (!add(d.definition_id,{IdentityRole::kDefinition,{},{}})) return {ComponentIdentityIssue::kDuplicate,d.definition_id};
        for (const auto& source:d.source_objects) {
            const auto* nested=std::get_if<ComponentInstanceContentV1>(&source.content);
            const std::optional<ObjectId> reference=nested ? std::optional<ObjectId>{nested->definition_id} : std::nullopt;
            if (!add(source.id,{IdentityRole::kSourceObject,{},{},d.definition_id,reference}))
                return {ComponentIdentityIssue::kDuplicate,source.id};
        }
    }
    const auto mappings = [&](const ObjectRecord& object) -> ComponentIdentityResult {
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
        if (!instance) return {};
        for (const auto& mapping:instance->mappings)
            if (!add(mapping.materialized_id,{IdentityRole::kMaterialized,object.id,mapping.source}))
                return {ComponentIdentityIssue::kDuplicate,mapping.materialized_id};
        return {};
    };
    for (const auto& d:state.definitions) for (const auto& source:d.source_objects) {
        auto result=mappings(source); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    }
    for (const auto& object:live) {
        if (object.kind==ObjectKind::kComponentInstance) {
            const auto* instance=std::get_if<ComponentInstanceContentV1>(&object.content);
            if (!instance || !add(object.id,{IdentityRole::kInstance,{},{},{},instance->definition_id}))
                return {ComponentIdentityIssue::kDuplicate,object.id};
        }
        auto result=mappings(object); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    }
    if (out.size()>65535) return {ComponentIdentityIssue::kLimit};
    return {};
}
Records index(std::span<const IdentityRecord> records) {
    Records out;
    for (const auto& r:records) if (r.key.scope==IdentityScope::kDocument) out[r.key.id].push_back(&r);
    return out;
}
ComponentIdentityResult compare(const Projection& projection, const Records& records) {
    for (const auto& [id, expected]:projection) {
        const auto it=records.find(id);
        if (it==records.end()) return {ComponentIdentityIssue::kMissing,id};
        if (it->second.size()!=1) return {ComponentIdentityIssue::kDuplicate,id};
        const auto& r=*it->second.front();
        if (r.retired_by) return {ComponentIdentityIssue::kMissing,id};
        if (r.key.owner || r.key.text_container || r.role!=expected.role) return {ComponentIdentityIssue::kRole,id};
        if (r.current_owner!=expected.owner || r.current_path!=expected.path) return {ComponentIdentityIssue::kLocation,id};
    }
    for (const auto& [id, values]:records) for (const auto* r:values)
        if (!r->retired_by && componentRole(r->role) && !projection.contains(id))
            return {ComponentIdentityIssue::kMissing,id};
    return {};
}
const ObjectRecord* findLive(std::span<const ObjectRecord> records, ObjectId id) {
    for (const auto& record:records) if (record.id==id) return &record;
    return nullptr;
}
const ObjectRecord* sourceAt(const DesignStateV1& state,const SourcePath& path) {
    if (path.empty()) return nullptr;
    for (const auto& d:state.definitions) if (d.definition_id==path.back().definition_id)
        for (const auto& r:d.source_objects) if (r.id==path.back().source_object_id) return &r;
    return nullptr;
}
bool validRehome(const Projected& oldValue,const Projected& nextValue,
                 const Projection& oldProjection,const Projection& newProjection,
                 std::span<const ObjectRecord> oldLive) {
    if (!oldValue.owner || !oldValue.path || oldValue.path->size()<2 || !nextValue.owner || !nextValue.path) return false;
    const auto* outer=findLive(oldLive,*oldValue.owner);
    if (!outer) return false;
    const auto* instance=std::get_if<ComponentInstanceContentV1>(&outer->content);
    if (!instance) return false;
    const SourcePath prefix{oldValue.path->front()};
    const SourcePath suffix(oldValue.path->begin()+1,oldValue.path->end());
    if (*nextValue.path!=suffix) return false;
    const auto found=std::find_if(instance->mappings.begin(),instance->mappings.end(),
        [&](const auto& m){return m.source==prefix && m.materialized_id==*nextValue.owner;});
    if (found==instance->mappings.end()) return false;
    const auto oldRoot=oldProjection.find(*oldValue.owner),newRoot=newProjection.find(*oldValue.owner);
    const auto oldBoundary=oldProjection.find(*nextValue.owner),newBoundary=newProjection.find(*nextValue.owner);
    return oldRoot!=oldProjection.end() && oldRoot->second.role==IdentityRole::kInstance &&
        newRoot!=newProjection.end() && newRoot->second.role==IdentityRole::kObject &&
        oldBoundary!=oldProjection.end() && oldBoundary->second.role==IdentityRole::kMaterialized &&
        newBoundary!=newProjection.end() && newBoundary->second.role==IdentityRole::kInstance;
}
} // namespace

ComponentIdentityResult preflightComponentIdentityProjection(
    const DesignStateV1& before, std::span<const ObjectRecord> beforeLive,
    std::span<const IdentityRecord> beforeIdentities,
    const DesignStateV1& after, std::span<const ObjectRecord> afterLive,
    std::span<const IdentityRecord> afterIdentities, std::span<const IdentityMigration> witnesses,
    std::span<const ObjectId> clearedMaskIds) {
    if (beforeIdentities.size()>131070 || afterIdentities.size()>131070 || witnesses.size()>65535)
        return {ComponentIdentityIssue::kLimit};
    std::set<ObjectId> cleared;
    for (const auto id:clearedMaskIds) if (id.isZero() || !cleared.insert(id).second)
        return {ComponentIdentityIssue::kWitness,id};
    std::set<ObjectId> usedMasks;
    Projection left,right;
    auto result=project(before,beforeLive,left); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    result=project(after,afterLive,right); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    // Only promote ordinary live objects related to a mapped identity on the
    // opposite side; ordinary unrelated objects remain the shared owner's job.
    for (const auto& [id,p]:left) if ((p.role==IdentityRole::kMaterialized || p.role==IdentityRole::kInstance) && !right.contains(id)) {
        if (const auto* object=findLive(afterLive,id); object && object->kind!=ObjectKind::kComponentInstance)
            right.emplace(id,Projected{IdentityRole::kObject,{},{}});
    }
    for (const auto& [id,p]:right) if ((p.role==IdentityRole::kMaterialized || p.role==IdentityRole::kInstance) && !left.contains(id)) {
        if (const auto* object=findLive(beforeLive,id); object && object->kind!=ObjectKind::kComponentInstance)
            left.emplace(id,Projected{IdentityRole::kObject,{},{}});
    }
    const auto beforeIndex=index(beforeIdentities), afterIndex=index(afterIdentities);
    result=compare(left,beforeIndex); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    result=compare(right,afterIndex); if (result.issue!=ComponentIdentityIssue::kNeedsFinalValidation) return result;
    for (const auto& [id,p]:left) if (!right.contains(id)) {
        (void)p;
        const auto found=afterIndex.find(id);
        if (found!=afterIndex.end()) for (const auto* r:found->second)
            if (!r->retired_by) return {ComponentIdentityIssue::kMissing,id};
    }
    for (const auto& [id,p]:right) if (!left.contains(id)) {
        (void)p;
        const auto found=beforeIndex.find(id);
        if (found!=beforeIndex.end()) for (const auto* r:found->second)
            if (!r->retired_by) return {ComponentIdentityIssue::kMissing,id};
    }
    std::map<ObjectId,const IdentityMigration*> byId;
    for (const auto& witness:witnesses) {
        if (witness.key.scope!=IdentityScope::kDocument || (!left.contains(witness.key.id) && !right.contains(witness.key.id))) continue;
        if (witness.key.owner || witness.key.text_container || !byId.emplace(witness.key.id,&witness).second)
            return {ComponentIdentityIssue::kDuplicate,witness.key.id};
    }
    std::set<ObjectId> used;
    for (const auto& [id,a]:left) {
        const auto it=right.find(id); if (it==right.end()) continue;
        const auto& b=it->second;
        if (a.role==b.role && (a.sourceDefinition!=b.sourceDefinition || a.referenceDefinition!=b.referenceDefinition))
            return {ComponentIdentityIssue::kLocation,id};
        if (same(a,b)) continue;
        const bool allowed=(a.role==IdentityRole::kMaterialized && (b.role==IdentityRole::kMaterialized || b.role==IdentityRole::kObject || b.role==IdentityRole::kInstance)) ||
            (b.role==IdentityRole::kMaterialized && (a.role==IdentityRole::kObject || a.role==IdentityRole::kInstance)) ||
            (a.role==IdentityRole::kInstance && b.role==IdentityRole::kObject) ||
            (a.role==IdentityRole::kObject && b.role==IdentityRole::kInstance);
        if (!allowed) return {ComponentIdentityIssue::kRole,id};
        if ((a.role==IdentityRole::kInstance && b.role==IdentityRole::kObject) ||
            (a.role==IdentityRole::kObject && b.role==IdentityRole::kInstance)) {
            const bool detach=a.role==IdentityRole::kInstance;
            const auto* linked=findLive(detach ? beforeLive : afterLive,id);
            const auto* instance=linked ? std::get_if<ComponentInstanceContentV1>(&linked->content) : nullptr;
            if (!instance) return {ComponentIdentityIssue::kRole,id};
            for (const auto& over:instance->overrides) if (over.action==InstanceOverrideAction::kMaskChild) {
                if (!cleared.contains(over.override_id)) return {ComponentIdentityIssue::kWitness,over.override_id};
                usedMasks.insert(over.override_id);
            }
            // Nested source masks cannot be treated as cleared merely because
            // their owner remains in the definition; defer until independently
            // proven as an atomic graph change.
            const auto& linkedState=detach ? before : after;
            for (const auto& mapping:instance->mappings) {
                const auto* source=sourceAt(linkedState,mapping.source);
                const auto* nested=source ? std::get_if<ComponentInstanceContentV1>(&source->content) : nullptr;
                if (nested) for (const auto& over:nested->overrides)
                    if (over.action==InstanceOverrideAction::kMaskChild)
                        return {ComponentIdentityIssue::kWitness,over.override_id};
            }
        }
        if (a.role==IdentityRole::kMaterialized && b.role==IdentityRole::kMaterialized &&
            !validRehome(a,b,left,right,beforeLive) && !validRehome(b,a,right,left,afterLive))
            return {ComponentIdentityIssue::kLocation,id};
        if (a.role==IdentityRole::kMaterialized && b.role!=IdentityRole::kMaterialized) {
            const auto* source=a.path ? sourceAt(before,*a.path) : nullptr;
            if (!source || (b.role==IdentityRole::kInstance) != (source->kind==ObjectKind::kComponentInstance))
                return {ComponentIdentityIssue::kRole,id};
        }
        if (b.role==IdentityRole::kMaterialized && a.role!=IdentityRole::kMaterialized) {
            const auto* source=b.path ? sourceAt(after,*b.path) : nullptr;
            if (!source || (a.role==IdentityRole::kInstance) != (source->kind==ObjectKind::kComponentInstance))
                return {ComponentIdentityIssue::kRole,id};
        }
        const auto w=byId.find(id);
        if (w==byId.end() || w->second->before_role!=a.role || w->second->after_role!=b.role ||
            w->second->before_owner!=a.owner || w->second->after_owner!=b.owner ||
            w->second->before_path!=a.path || w->second->after_path!=b.path)
            return {ComponentIdentityIssue::kWitness,id};
        used.insert(id);
    }
    for (const auto& [id,w]:byId) { (void)w; if (!used.contains(id)) return {ComponentIdentityIssue::kWitness,id}; }
    if (cleared!=usedMasks) return {ComponentIdentityIssue::kWitness};
    return {};
}
} // namespace canvas::semantic::internal
