#pragma once

#include "cpu_snapshot_source_preflight.hpp"
#include "canvas/semantic/design_state.hpp"

#if defined(CANVAS_SEMANTIC_PROTOBUF)
namespace canvas::semantic::internal {
// Allocation-free lower bound, applied before copying/normalizing domain input.
// It is not semantic validation and exact wire measurement is still required.
inline bool preflightDesignOperationSource(const EditDesignStateOpV1& value) {
 constexpr std::size_t maxBytes=32U*1024U*1024U,maxInserted=8U*1024U*1024U;
 SnapshotSourceScan total; total.limit=maxBytes;
 const auto state=[&](const std::optional<DesignStateV1>& image){
  if(!image)return true;
  SnapshotSourceScan one;one.limit=maxBytes;
  return one.design(*image)&&total.add(one.bytes);
 };
 if(!state(value.before)||!state(value.after)||value.objects.size()>65535||value.text_transitions.size()>65535)return false;
 for(const auto& transition:value.objects){
  if(!total.add(16))return false;
  for(const auto* image:{&transition.before,&transition.after})if(*image){
   SnapshotSourceScan one;one.limit=16U*1024U*1024U;
   if(!one.object(**image)||!total.add(one.bytes))return false;
  }
 }
 std::size_t steps=0,repairs=0,inserted=0;
 for(const auto& transition:value.text_transitions){
  if(transition.delta.steps.size()>4096-steps||transition.repairs.size()>65535-repairs||
     !total.add(16)||!total.add(transition.delta.expected_state_digest.size()))return false;
  steps+=transition.delta.steps.size();repairs+=transition.repairs.size();
  for(const auto& step:transition.delta.steps){
   if(const auto* insert=std::get_if<InsertTextStep>(&step)){
    if(insert->text.size()>maxInserted-inserted||!total.add(insert->text.size()))return false;
    inserted+=insert->text.size();
   } else if(const auto* restore=std::get_if<RestoreRichTextStateStep>(&step)){
    if(!total.text(restore->state.content))return false;
   }
  }
  for(const auto& repair:transition.repairs)
   if(!total.add(64)||(repair.after&&!total.add(48)))return false;
 }
 return true;
}
} // namespace canvas::semantic::internal
#endif
