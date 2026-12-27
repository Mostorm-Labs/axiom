// Isolated friend fixture, not the production Runtime or an SDK test.
#include "canvas/semantic/component_expansion_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include <cassert>
#include <thread>

namespace {
using namespace canvas::semantic;
class Store final : public ObjectStore {
 public:
  std::vector<ObjectRecord> objects;
  mutable std::uint64_t* changeEpoch=nullptr;
  std::size_t size() const noexcept override {return objects.size();}
  bool contains(const ObjectId& id) const noexcept override {return find(id)!=nullptr;}
  const ObjectRecord* find(const ObjectId& id) const noexcept override {
    for(const auto& o:objects) if(o.id==id)return &o; return nullptr;
  }
  std::vector<ObjectRecord> allObjects() const override {
    if(changeEpoch) ++*changeEpoch; return objects;
  }
  std::vector<ObjectRecord> children(const std::optional<ObjectId>&) const override {return {};}
};
}
int main() {
  const auto id=[](unsigned x){return ObjectId::fromUint64(x);};
  Store store; canvas::interaction::CanvasEditingRuntime owner(store);
  SemanticReadView freeView(store,SemanticGeneration{});
  auto result=expandComponentOwnerCandidate(owner,freeView,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kUnavailable && !result.value);
  auto absent=owner.capture(); result=expandComponentOwnerCandidate(owner,absent,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kAbsent && !result.value);
  ObjectRecord source; source.id=id(2); source.kind=ObjectKind::kGroup; source.content=GroupContent{};
  DesignStateV1 state; state.definitions={{id(1),1,id(2),{source}}};
  std::optional<DesignStateV1> staged{state}; internal::ObjectStoreMutator::swapDesignState(store,staged);
  ComponentInstanceContentV1 content; content.definition_id=id(1); content.mappings={{{{id(1),id(2)}},id(11)}};
  ObjectRecord root; root.id=id(10); root.kind=ObjectKind::kComponentInstance; root.content=content;
  store.objects.push_back(root);
  auto view=owner.capture(); result=expandComponentOwnerCandidate(owner,view,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kNeedsResolution && result.value);
  assert(result.value->document==owner.document_ && result.value->generation==SemanticGeneration{});
  assert(result.value->resourceEpoch==1 && result.value->candidate.nodes.size()==1);
  Store otherStore; canvas::interaction::CanvasEditingRuntime other(otherStore);
  auto foreign=other.capture();
  assert(foreign.documentId()==view.documentId() && foreign.generation()==view.generation());
  result=expandComponentOwnerCandidate(owner,foreign,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kForeignOwner && !result.value);
  canvas::interaction::CanvasEditingRuntime sameStoreOther(store);
  auto sameStoreView=sameStoreOther.capture();
  assert(sameStoreView.isCurrent() && sameStoreView.documentId()==view.documentId());
  result=expandComponentOwnerCandidate(owner,sameStoreView,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kForeignOwner && !result.value);
  ++owner.resourceEpoch_; result=expandComponentOwnerCandidate(owner,view,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kStale && !result.value);
  auto interrupted=owner.capture(); store.changeEpoch=&owner.resourceEpoch_;
  result=expandComponentOwnerCandidate(owner,interrupted,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kStale && !result.value);
  store.changeEpoch=nullptr;
  auto changedManifest=owner.capture(); ResourceManifest replacement;
  owner.manifestSlot_=&replacement;
  result=expandComponentOwnerCandidate(owner,changedManifest,id(10));
  assert(result.issue==ComponentOwnerExpansionIssue::kStale && !result.value);
  auto current=owner.capture(); result=expandComponentOwnerCandidate(owner,current,id(99));
  assert(result.issue==ComponentOwnerExpansionIssue::kInvalid && !result.value);
}
