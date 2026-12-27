// Friend fixture models owner invalidation only; it is not a Runtime integration test.
#include "../../runtime/semantic/src/component_property_owner.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "object_store_mutator.hpp"
#include "detach_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
namespace {
void require(bool ok, std::string_view message) { if (!ok) {std::cerr << "FAILED: " << message << '\n'; std::exit(1);} }
class Store final : public ObjectStore {
 public:
  std::vector<ObjectRecord> objects;
  mutable std::uint64_t* invalidate=nullptr;
  mutable unsigned visits=0, allCopies=0;
  std::size_t size() const noexcept override {return objects.size();}
  bool contains(const ObjectId& id) const noexcept override {return find(id)!=nullptr;}
  const ObjectRecord* find(const ObjectId& id) const noexcept override {
    for (const auto& object : objects) if (object.id==id) return &object;
    return nullptr;
  }
  std::vector<ObjectRecord> allObjects() const override {++allCopies; if(invalidate) ++*invalidate; return objects;}
  bool visitObjects(const std::function<bool(const ObjectRecord&)>& visitor) const override {
    ++visits;
    if(invalidate) {++*invalidate; return false;}
    for(const auto& object:objects) if(!visitor(object)) return false;
    return true;
  }
  std::vector<ObjectRecord> children(const std::optional<ObjectId>&) const override {return {};}
};
}
int main() {
  const auto data=ordinaryDetachFixture(); Store store; store.objects=data.beforeLive;
  std::optional<DesignStateV1> state{data.before}; ObjectStoreMutator::swapDesignState(store,state);
  canvas::interaction::CanvasEditingRuntime owner(store);
  const SemanticReadView freeView(store,SemanticGeneration{});
  auto result=resolveComponentOwnerProperties(owner,freeView,data.instance);
  require(result.issue==ComponentPropertyOwnerIssue::kUnavailable && !result.value,"unbound view refused");
  auto view=owner.capture(); result=resolveComponentOwnerProperties(owner,view,data.instance);
  require(result.issue==ComponentPropertyOwnerIssue::kNeedsFinalValidation && result.value &&
      result.value->document==owner.document_ && result.value->generation==SemanticGeneration{} &&
      result.value->resourceEpoch==owner.resourceEpoch_ && result.value->manifestRevision==owner.manifest_.manifest_revision,
      "candidate stamped and still not admitted");
  require(store.visits==2 && store.allCopies==0,"single bounded owner read without an extra store snapshot");
  canvas::interaction::CanvasEditingRuntime other(store); auto foreign=other.capture();
  require(foreign.documentId()==view.documentId() && foreign.generation()==view.generation(),"foreign same document and generation");
  result=resolveComponentOwnerProperties(owner,foreign,data.instance);
  require(result.issue==ComponentPropertyOwnerIssue::kForeignOwner && !result.value,"foreign owner refused");
  ++owner.resourceEpoch_; result=resolveComponentOwnerProperties(owner,view,data.instance);
  require(result.issue==ComponentPropertyOwnerIssue::kStale && !result.value,"stale before read refused");
  auto interrupted=owner.capture(); store.invalidate=&owner.resourceEpoch_;
  result=resolveComponentOwnerProperties(owner,interrupted,data.instance);
  require(result.issue==ComponentPropertyOwnerIssue::kStale && !result.value,"stale during read has no output");
  std::cout << "W18 owner guard fixture passed; production Runtime integration remains unverified\n";
}
