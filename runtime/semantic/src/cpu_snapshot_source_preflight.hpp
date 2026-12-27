#pragma once
#include "canvas/semantic/snapshot.hpp"
#include "protobuf_codec_internal.hpp"
#include <type_traits>
#if defined(CANVAS_SEMANTIC_PROTOBUF)
namespace canvas::semantic::internal {
// Allocation-free lower-bound admission on domain values. The exact measured
// canonical size is checked on each mapped object and on the complete message.
// This pass prevents an unbounded source from being deep-copied into Protobuf.
struct SnapshotSourceScan {
 std::size_t bytes=0,limit=kSnapshotEnvelopeBytes,mappings=0,overrides=0;
 bool add(std::size_t n){if(n>limit-bytes)return false;bytes+=n;return true;}
 bool count(std::size_t n){return n<=65535;}
 bool text(const RichTextContent& t){
  if(!count(t.document.paragraphs.size()))return false;
  for(const auto& p:t.document.paragraphs){if(!add(16)||!count(p.runs.size()))return false;for(const auto& r:p.runs)if(!add(r.text.size()))return false;}
  return true;
 }
 bool path(const VectorPathGeometry& p){return count(p.commands.size())&&add(p.commands.size());}
 bool resource(const ResourceManifestEntry& e){return add(e.content_hash.size())&&add(e.metadata.size());}
 bool sourcePath(const SourcePath& path){return path.size()<=33&&add(path.size()*32);}
 bool target(const DesignTarget& value){return !value.instance_source||sourcePath(*value.instance_source);}
 bool property(const PropertyValue& value){
  if(const auto* style=std::get_if<StrokeStyleValue>(&value))if(const auto* solid=std::get_if<SolidStroke>(style))
   if(const auto* dash=std::get_if<DashPattern>(&solid->dash))return count(dash->segments.size())&&add(dash->segments.size()*8);
  return true;
 }
 bool instance(const ComponentInstanceContentV1& c){
  if(c.mappings.size()>65535-mappings||c.overrides.size()>65535-overrides)return false;
  mappings+=c.mappings.size();overrides+=c.overrides.size();
  for(const auto& m:c.mappings)if(!add(16)||!sourcePath(m.source))return false;
  for(const auto& v:c.overrides){
   if(!add(16)||(v.target&&!target(*v.target))||(v.masked_child&&!sourcePath(*v.masked_child)))return false;
   if(const auto* p=std::get_if<PropertyValue>(&v.value))if(!property(*p))return false;
  }
  return true;
 }
 bool identity(const IdentityRecord& value){
  if(!add(16)||(value.origin.initial_path&&!sourcePath(*value.origin.initial_path))||
     (value.current_path&&!sourcePath(*value.current_path)))return false;
  if(value.origin.copy_source&&!sourcePath(value.origin.copy_source->source_path))return false;
  return true;
 }
 bool design(const DesignStateV1& d){
  if(!count(d.definitions.size())||d.variables.size()>4096||d.modes.size()>256||
     !count(d.bindings.size())||!count(d.local_overrides.size())||
     d.bindings.size()>65536-d.local_overrides.size()||!count(d.ranges.size())||
     !count(d.document_identities.size())||!count(d.scoped_identities.size()))return false;
  std::size_t sourceObjects=0;
  for(const auto& def:d.definitions){
   if(def.source_objects.size()>4096||def.source_objects.size()>65535-sourceObjects||!add(16))return false;
   sourceObjects+=def.source_objects.size();
   for(const auto& source:def.source_objects)if(!add(16)||!boundedObject(source))return false;
  }
  if(!add(d.variables.size()*16))return false;
  for(const auto& mode:d.modes)if(mode.values.size()>4096||!add(16)||!add(mode.values.size()*16))return false;
  for(const auto& binding:d.bindings)if(!add(16)||!target(binding.target))return false;
  for(const auto& value:d.local_overrides)if(!add(16)||!target(value.target))return false;
  if(!add(d.ranges.size()*48))return false;
  for(const auto& value:d.document_identities)if(!identity(value))return false;
  for(const auto& value:d.scoped_identities)if(!identity(value))return false;
  return true;
 }
 bool boundedObject(const ObjectRecord& value){
  SnapshotSourceScan objectScan;objectScan.limit=16U*1024U*1024U;
  if(!objectScan.object(value)||objectScan.mappings>65535-mappings||objectScan.overrides>65535-overrides||
     !add(objectScan.bytes))return false;
  mappings+=objectScan.mappings;overrides+=objectScan.overrides;
  return true;
 }
 bool object(const ObjectRecord& o){
  if(!count(o.erase_masks.size())||!count(o.properties.entries.size())||!add(o.placement.order_key.bytes().size()))return false;
  for(const auto& e:o.properties.entries)if(!property(e.value))return false;
  for(const auto& m:o.erase_masks){if(!add(16))return false;if(const auto* s=std::get_if<SweptCircleMask>(&m.geometry)){if(!count(s->segments.size())||!add(s->segments.size()*80))return false;}else if(!path(std::get<FilledPathMask>(m.geometry).path))return false;}
  return std::visit([&](const auto& c){using T=std::decay_t<decltype(c)>;
   if constexpr(std::is_same_v<T,RichTextContent>)return text(c);
   else if constexpr(std::is_same_v<T,ShapeContent>)return !c.label||text(*c.label);
   else if constexpr(std::is_same_v<T,TableContent>){if(!count(c.rows.size())||!count(c.columns.size())||!count(c.cells.size()))return false;for(const auto& cell:c.cells)if(!text(cell.text))return false;return true;}
   else if constexpr(std::is_same_v<T,FrameContentV1>)return c.children.size()<=4096&&add(c.children.size()*16);
   else if constexpr(std::is_same_v<T,ComponentInstanceContentV1>)return instance(c);
   else if constexpr(std::is_same_v<T,SectionContent>)return add(c.title.size());
   else if constexpr(std::is_same_v<T,VectorPathContent>)return path(c.geometry);
   else if constexpr(std::is_same_v<T,CompactStrokeContent>)return c.stroke.knots.size()<=262144&&add(c.stroke.knots.size()*18);
   else if constexpr(std::is_same_v<T,VectorStrokeContent>||std::is_same_v<T,DabStrokeContent>)return std::visit([&](const auto& d){if constexpr(requires{d.samples;})return count(d.samples.size())&&add(d.samples.size());else return count(d.dabs.size())&&add(d.dabs.size());},c.stroke.data);
   else if constexpr(std::is_same_v<T,BrushStrokeContent>||std::is_same_v<T,DabBrushStrokeContent>){if(!count(c.stroke.confirmed_samples.size())||!add(c.stroke.confirmed_samples.size())||!count(c.stroke.snapshot.stages.size())||!count(c.stroke.snapshot.resources.size()))return false;for(const auto& r:c.stroke.snapshot.resources)if(!add(r.content_sha256.size()))return false;if constexpr(requires{c.stroke.vector_output;})return count(c.stroke.vector_output.outline.size())&&add(c.stroke.vector_output.outline.size());else return count(c.stroke.dab_output.dabs.size())&&add(c.stroke.dab_output.dabs.size());}
   else return true;
  },o.content);
 }
};
inline SemanticError preflightSnapshotSource(const SemanticSnapshot& s){
 SnapshotSourceScan scan;
 if(!scan.count(s.objects.size())||!scan.count(s.manifest.entries.size())||!scan.count(s.manifest.retired_entries.size())||!scan.add(s.recovery_frontier.size())||!scan.add(s.capability_requirements.size())||!scan.add(s.document_digest.size())||!scan.add(s.checkpoint_digest.size()))return SemanticError::kLimitExceeded;
 for(const auto& e:s.manifest.entries)if(!scan.resource(e))return SemanticError::kLimitExceeded;
 for(const auto& e:s.manifest.retired_entries)if(!scan.resource(e.preimage)||!scan.add(e.last_content_hash.size())||!scan.add(e.lineage_token.size()))return SemanticError::kLimitExceeded;
 for(const auto& o:s.objects)if(!scan.boundedObject(o))return SemanticError::kLimitExceeded;
 if(s.design_state&&!scan.design(*s.design_state))return SemanticError::kLimitExceeded;
 return SemanticError::kNone;
}
}
#endif
