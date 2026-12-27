// This test creates an actual CanvasEditingRuntime. The friend below only seeds
// an internal test graph; it does not authorize a component operation or snapshot.
#include "../../runtime/semantic/src/component_property_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include "detach_fixture.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess final {
 public:
  static bool seed(interaction::CanvasEditingRuntime& runtime,
                   const semantic::DesignStateV1& state,
                   const std::vector<semantic::ObjectRecord>& live) {
    for (const auto& object : live)
      if (!semantic::internal::ObjectStoreMutator::insertFresh(runtime.semanticObjects_,object)) return false;
    std::optional<semantic::DesignStateV1> value{state};
    semantic::internal::ObjectStoreMutator::swapDesignState(runtime.semanticObjects_,value);
    return true;
  }
  static bool replace(interaction::CanvasEditingRuntime& runtime,
                      const semantic::DesignStateV1& state,
                      const std::vector<semantic::ObjectRecord>& live) {
    for (const auto& object : live)
      if (!semantic::internal::ObjectStoreMutator::replaceExisting(runtime.semanticObjects_,object)) return false;
    std::optional<semantic::DesignStateV1> value{state};
    semantic::internal::ObjectStoreMutator::swapDesignState(runtime.semanticObjects_,value);
    return true;
  }
};
}
namespace {
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
using Runtime=canvas::interaction::CanvasEditingRuntime;
using Access=canvas::ink_playground::InkPlaygroundHistoryTestAccess;
void require(bool ok, std::string_view message) {if (!ok) {std::cerr << "FAILED: " << message << '\n'; std::exit(1);}}
InstanceOverride makeOverride(unsigned id, const SourcePath& path, std::uint32_t field, PropertyValue value) {
  DesignTarget target; target.object_id=detachId(100); target.instance_source=path;
  target.kind=DesignTargetKind::kProperty; target.property_field_id=field;
  InstanceOverride result; result.override_id=detachId(id); result.target=target;
  result.action=InstanceOverrideAction::kSetValue; result.value=std::move(value); return result;
}
PropertyValue fill(ColorValue color) {return PropertyValue{FillStyleValue{SolidFill{color}}};}
const ObjectRecord& node(const ComponentPropertyOwnerResult& result, unsigned mapped) {
  require(result.issue==ComponentPropertyOwnerIssue::kNeedsFinalValidation && result.value.has_value(),"non-admitted owner candidate");
  const auto& nodes=result.value->candidate.nodes;
  const auto found=std::find_if(nodes.begin(),nodes.end(),[&](const auto& item){return item.materialized_id==detachId(mapped);});
  require(found!=nodes.end(),"mapped shape in owner result"); return found->source;
}
const PropertyValue& property(const ObjectRecord& object,std::uint32_t field) {
  const auto found=std::find_if(object.properties.entries.begin(),object.properties.entries.end(),
      [&](const auto& value){return value.field_id==field;});
  require(found!=object.properties.entries.end(),"resolved property exists"); return found->value;
}
ColorValue color(const ObjectRecord& object) {
  return std::get<SolidFill>(std::get<FillStyleValue>(property(object,0x100U))).color;
}
}
int main() {
  auto f=ordinaryDetachFixture(); const SourcePath child{{f.definition,f.sourceChild}};
  const ColorValue blue{0,0,1,1}, red{1,0,0,1}, green{0,1,0,1};
  auto& source=f.before.definitions[0].source_objects[1];
  source.properties.entries={{3,PropertyValue{0.2F}},{0x100U,fill(blue)}};
  auto& instance=std::get<ComponentInstanceContentV1>(f.beforeLive[0].content);
  instance.overrides={makeOverride(150,child,3,PropertyValue{0.2F}),makeOverride(151,child,0x100U,fill(red))};
  f.before.document_identities.push_back(detachIdentity(detachId(150),IdentityRole::kInstanceOverride));
  f.before.document_identities.push_back(detachIdentity(detachId(151),IdentityRole::kInstanceOverride));
  std::sort(f.before.document_identities.begin(),f.before.document_identities.end(),
      [](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);});

  Runtime runtime, other;
  require(runtime.bindSurface(256,256) && other.bindSurface(256,256),"real owners bound to surfaces");
  require(Access::seed(runtime,f.before,f.beforeLive),"test-only graph seed");
  auto captured=runtime.captureSemanticReadView(), foreign=other.captureSemanticReadView();
  require(captured && foreign && captured->documentId()==foreign->documentId() &&
      captured->generation()==foreign->generation(),"same document and generation in distinct owners");
  auto wrong=resolveComponentOwnerProperties(runtime,*foreign,f.instance);
  require(wrong.issue==ComponentPropertyOwnerIssue::kForeignOwner && !wrong.value,"foreign real owner refused");
  auto result=resolveComponentOwnerProperties(runtime,*captured,f.instance);
  auto sibling=resolveComponentOwnerProperties(runtime,*captured,f.sibling);
  require(result.value && result.value->document==runtime.documentId() &&
      result.value->generation==runtime.semanticGeneration() &&
      result.value->resourceEpoch==*captured->resourceEpoch() &&
      result.value->manifestRevision==*captured->manifestRevision(),"real owner metadata");
  require(std::get<float>(property(node(result,102),3))==0.2F && color(node(result,102))==red,"instance overrides read on real owner");
  require(std::get<float>(property(node(sibling,112),3))==0.2F && color(node(sibling,112))==blue,"sibling inherits real source");
  runtime.invalidateResourceReadViews();
  require(!captured->isCurrent(),"old real view invalidated by resource epoch");
  auto stale=resolveComponentOwnerProperties(runtime,*captured,f.instance);
  require(stale.issue==ComponentPropertyOwnerIssue::kStale && !stale.value,"stale real owner output empty");
  source.properties.entries[0].value=PropertyValue{0.4F}; source.properties.entries[1].value=fill(green);
  ++f.before.definitions[0].revision;
  require(Access::replace(runtime,f.before,f.beforeLive),"test-only source replacement after invalidation");
  auto refreshed=runtime.captureSemanticReadView(); require(refreshed && refreshed->isCurrent(),"real owner view recaptured");
  result=resolveComponentOwnerProperties(runtime,*refreshed,f.instance);
  sibling=resolveComponentOwnerProperties(runtime,*refreshed,f.sibling);
  require(std::get<float>(property(node(result,102),3))==0.2F && color(node(result,102))==red,"instance values retained after injected source update");
  require(std::get<float>(property(node(sibling,112),3))==0.4F && color(node(sibling,112))==green,"sibling reflects injected source update");
  runtime.invalidateResourceReadViews(); require(!refreshed->isCurrent(),"invalidate before test-only clear");
  instance.overrides.clear();
  for (auto& identity : f.before.document_identities)
    if (identity.key.id==detachId(150) || identity.key.id==detachId(151)) identity.retired_by=OperationId{detachId(241)};
  require(Access::replace(runtime,f.before,f.beforeLive),"test-only clear");
  auto cleared=runtime.captureSemanticReadView(); require(cleared && cleared->isCurrent(),"recapture after clear");
  result=resolveComponentOwnerProperties(runtime,*cleared,f.instance);
  require(std::get<float>(property(node(result,102),3))==0.4F && color(node(result,102))==green,"cleared overrides inherit");

  // An audited graph that requires W19 resolution must fail without output.
  runtime.invalidateResourceReadViews();
  auto unsupported=f.before;
  unsupported.variables.push_back({detachId(160),VariableType::kColor,DesignValue{blue}});
  unsupported.document_identities.push_back(detachIdentity(detachId(160),IdentityRole::kVariable));
  std::sort(unsupported.document_identities.begin(),unsupported.document_identities.end(),
      [](const auto& a,const auto& b){return identityKeyOrder(a.key)<identityKeyOrder(b.key);});
  require(Access::replace(runtime,unsupported,f.beforeLive),"inject unsupported variable candidate");
  auto unsupportedView=runtime.captureSemanticReadView(); require(unsupportedView && unsupportedView->isCurrent(),"capture unsupported candidate");
  const auto rejected=resolveComponentOwnerProperties(runtime,*unsupportedView,f.instance);
  require(rejected.issue==ComponentPropertyOwnerIssue::kRejected && rejected.reason==ComponentPropertyIssue::kUnsupported &&
      !rejected.value,"unsupported variable has no derived output");

  // The shared owner rejects an over-budget graph before invoking our reader.
  runtime.invalidateResourceReadViews();
  auto oversized=f.before;
  oversized.definitions[0].source_objects.resize(4097);
  require(Access::replace(runtime,oversized,f.beforeLive),"inject over-budget candidate");
  auto oversizedView=runtime.captureSemanticReadView(); require(oversizedView && oversizedView->isCurrent(),"capture over-budget candidate");
  const auto limited=resolveComponentOwnerProperties(runtime,*oversizedView,f.instance);
  require(limited.issue==ComponentPropertyOwnerIssue::kRejected && !limited.value,"budget failure has no derived output");

  // Separately verify actual generation mutation on an ordinary, non-design
  // document. EditDesignState admission is intentionally not opened here.
  auto old=other.captureSemanticReadView(); require(old && old->isCurrent(),"ordinary pre-operation view");
  auto background=other.documentBackground(); background.color={0.9F,0.8F,0.7F,1.0F};
  require(other.setDocumentBackground(background),"real ordinary background operation");
  require(!old->isCurrent() && other.semanticGeneration().value()==old->generation().value()+1,
      "real ordinary operation invalidates old generation");
  auto latest=other.captureSemanticReadView(); require(latest && latest->isCurrent() &&
      latest->generation()==other.semanticGeneration(),"recapture after real operation");
  std::cout << "W18 real owner property read passed; component graph was test-injected and admission remains closed\n";
}
