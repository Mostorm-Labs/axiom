#include "component_property_resolution.hpp"
#include "component_expansion_after_audit.hpp"
#include "design_document_audit.hpp"
#include <algorithm>
#include <map>
#include <new>
#include <set>

namespace canvas::semantic::internal {
namespace {
constexpr std::size_t maxWork=2000000;
const ObjectRecord* sourceAt(const DesignStateV1& state,const SourcePathElement& e,std::size_t& work) {
  for(const auto& def:state.definitions) {
    if(work==maxWork) return nullptr;
    ++work;
    if(def.definition_id!=e.definition_id) continue;
    for(const auto& object:def.source_objects) {
      if(work==maxWork) return nullptr;
      ++work;
      if(object.id==e.source_object_id) return &object;
    }
  }
  return nullptr;
}
bool supported(const ObjectRecord& object) {
  if (object.kind==ObjectKind::kGroup) return std::holds_alternative<GroupContent>(object.content);
  if (object.kind==ObjectKind::kComponentInstance) return std::holds_alternative<ComponentInstanceContentV1>(object.content);
  if (object.kind!=ObjectKind::kShape || !std::holds_alternative<ShapeContent>(object.content)) return false;
  return !std::get<ShapeContent>(object.content).label && object.erase_masks.empty();
}
ComponentPropertyIssue supportedOverrides(const ObjectRecord& object, std::size_t& work) {
  const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
  if (!instance) return ComponentPropertyIssue::kNeedsFinalValidation;
  for (const auto& item : instance->overrides) {
    if (work == maxWork) return ComponentPropertyIssue::kLimit;
    ++work;
    if (item.action == InstanceOverrideAction::kMaskChild) continue;
    if (item.action != InstanceOverrideAction::kSetValue || !item.target ||
        item.target->kind != DesignTargetKind::kProperty || !item.target->property_field_id ||
        (*item.target->property_field_id != 3U && *item.target->property_field_id != 0x100U) ||
        !std::holds_alternative<PropertyValue>(item.value)) return ComponentPropertyIssue::kUnsupported;
  }
  return ComponentPropertyIssue::kNeedsFinalValidation;
}
struct Selection {std::size_t depth; PropertyValue value;};
}
ComponentPropertyResult resolveComponentProperties(
    const DesignStateV1& state,std::span<const ObjectRecord> live,const ResourceManifest& manifest,ObjectId root) try {
  if (!state.variables.empty() || !state.modes.empty() || state.active_mode_id || !state.bindings.empty() ||
      !state.local_overrides.empty() || !state.ranges.empty()) return {ComponentPropertyIssue::kUnsupported,{},{}};
  const auto graph=validateComponentDocumentGraph(state,live);
  if(graph.issue!=ComponentDocumentIssue::kCrossDomainNeedsValidation) {
    const auto issue=graph.issue==ComponentDocumentIssue::kCycle ? ComponentPropertyIssue::kCycle :
      graph.issue==ComponentDocumentIssue::kReference ? ComponentPropertyIssue::kReference :
      graph.issue==ComponentDocumentIssue::kMapping ? ComponentPropertyIssue::kMapping :
      graph.issue==ComponentDocumentIssue::kDepth ? ComponentPropertyIssue::kDepth :
      graph.issue==ComponentDocumentIssue::kLimit ? ComponentPropertyIssue::kLimit : ComponentPropertyIssue::kGraph;
    return {issue,{},{}};
  }
  const auto audit=auditDesignDocument(state,live,manifest);
  if(audit.issue!=DesignDocumentAuditIssue::kNeedsFinalValidation) {
    const auto issue = audit.issue==DesignDocumentAuditIssue::kResource ||
        audit.index_issue==DesignReferenceIndexIssue::kResource || audit.reference_issue==DesignReferenceIssue::kResource
        ? ComponentPropertyIssue::kResource :
      audit.index_issue==DesignReferenceIndexIssue::kLimit || audit.reference_issue==DesignReferenceIssue::kLimit
        ? ComponentPropertyIssue::kLimit :
      audit.reference_issue==DesignReferenceIssue::kReference ? ComponentPropertyIssue::kReference :
      audit.reference_issue==DesignReferenceIssue::kConflict ? ComponentPropertyIssue::kConflict : ComponentPropertyIssue::kGraph;
    return {issue,{},{}};
  }
  return resolveComponentPropertiesAfterAudit(state,live,root);
} catch(const std::bad_alloc&) {return {ComponentPropertyIssue::kResource,{},{}};}

ComponentPropertyResult resolveComponentPropertiesAfterAudit(
    const DesignStateV1& state,std::span<const ObjectRecord> live,ObjectId root) try {
  if (!state.variables.empty() || !state.modes.empty() || state.active_mode_id || !state.bindings.empty() ||
      !state.local_overrides.empty() || !state.ranges.empty()) return {ComponentPropertyIssue::kUnsupported,{},{}};
  std::size_t work=0;
  for(const auto& d:state.definitions) for(const auto& r:d.source_objects)
    {if(work==maxWork) return {ComponentPropertyIssue::kLimit,{},{}}; ++work;
     if(!supported(r)) return {ComponentPropertyIssue::kUnsupported,{},{}};}
  for(const auto& r:live) {if(work==maxWork) return {ComponentPropertyIssue::kLimit,{},{}}; ++work;
    if(!supported(r)) return {ComponentPropertyIssue::kUnsupported,{},{}};}
  for (const auto& d : state.definitions) for (const auto& object : d.source_objects) {
    const auto issue = supportedOverrides(object,work);
    if (issue != ComponentPropertyIssue::kNeedsFinalValidation) return {issue,{},{}};
  }
  for (const auto& object : live) {
    const auto issue = supportedOverrides(object,work);
    if (issue != ComponentPropertyIssue::kNeedsFinalValidation) return {issue,{},{}};
  }
  const auto it=std::find_if(live.begin(),live.end(),[&](const auto& r){return r.id==root;});
  if(it==live.end()) return {ComponentPropertyIssue::kReference,{},{}};
  const auto* outer=std::get_if<ComponentInstanceContentV1>(&it->content);
  if(!outer) return {ComponentPropertyIssue::kReference,{},{}};
  auto expanded=expandComponentAfterAudit(state,live,root);
  if(expanded.issue!=ComponentExpansionIssue::kNeedsResolution)
    return {expanded.issue==ComponentExpansionIssue::kLimit ? ComponentPropertyIssue::kLimit : ComponentPropertyIssue::kGraph,{},{}};
  for(auto& node:expanded.nodes) {
    std::map<std::uint32_t,Selection> selected;
    const auto consider=[&](const ComponentInstanceContentV1& owner,const SourcePath& target,std::size_t depth) {
      std::set<std::uint32_t> sameLevel;
      for(const auto& item:owner.overrides) {
        if(work==maxWork) return ComponentPropertyIssue::kLimit;
        ++work;
        if(item.action!=InstanceOverrideAction::kSetValue || !item.target ||
           !item.target->instance_source || *item.target->instance_source!=target) continue;
        if(item.target->kind!=DesignTargetKind::kProperty || !item.target->property_field_id ||
           node.source.kind!=ObjectKind::kShape) return ComponentPropertyIssue::kUnsupported;
        const auto field=*item.target->property_field_id;
        if(field!=3U && field!=0x100U) return ComponentPropertyIssue::kUnsupported;
        const auto* value=std::get_if<PropertyValue>(&item.value);
        if(!value) return ComponentPropertyIssue::kUnsupported;
        if(!sameLevel.insert(field).second) return ComponentPropertyIssue::kConflict;
        auto found=selected.find(field);
        if(found==selected.end() || depth>found->second.depth) selected.insert_or_assign(field,Selection{depth,*value});
        else if(depth==found->second.depth) return ComponentPropertyIssue::kConflict;
      }
      return ComponentPropertyIssue::kNeedsFinalValidation;
    };
    auto issue=consider(*outer,node.source_path,0);
    if(issue!=ComponentPropertyIssue::kNeedsFinalValidation) return {issue,{},{}};
    for(std::size_t i=0;i+1<node.source_path.size();++i) {
      const auto* source=sourceAt(state,node.source_path[i],work);
      if(!source && work==maxWork) return {ComponentPropertyIssue::kLimit,{},{}};
      const auto* nested=source ? std::get_if<ComponentInstanceContentV1>(&source->content) : nullptr;
      if(!nested) return {ComponentPropertyIssue::kReference,{},{}};
      const SourcePath relative(node.source_path.begin()+static_cast<std::ptrdiff_t>(i+1),node.source_path.end());
      issue=consider(*nested,relative,i+1);
      if(issue!=ComponentPropertyIssue::kNeedsFinalValidation) return {issue,{},{}};
    }
    auto& entries=node.source.properties.entries;
    for(auto& [field,value]:selected) {
      auto entry=std::lower_bound(entries.begin(),entries.end(),field,[](const auto& e,std::uint32_t f){return e.field_id<f;});
      if(entry!=entries.end() && entry->field_id==field) entry->value=value.value;
      else entries.insert(entry,{field,value.value});
    }
  }
  return {ComponentPropertyIssue::kNeedsFinalValidation,std::move(expanded.nodes),std::move(expanded.maskedChildren)};
} catch(const std::bad_alloc&) {return {ComponentPropertyIssue::kResource,{},{}};}
} // namespace canvas::semantic::internal
