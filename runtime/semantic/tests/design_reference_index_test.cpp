#include "../src/object_scan.hpp"
#include "../src/design_reference_index.hpp"
#include "../src/object_store_mutator.hpp"
#include "canvas/semantic/indexed_object_store.hpp"
#include "canvas/semantic/reference_object_store.hpp"

#include <functional>
#include <thread>
#include <vector>

namespace canvas::interaction {
// Isolated fixture for the owner-only constructor; real Runtime remains a
// separate integration boundary and is not claimed by this test.
class CanvasEditingRuntime {
  public:
    explicit CanvasEditingRuntime(semantic::ObjectStore& objects) : objects_(objects) {}
    semantic::SemanticReadView capture() const {
        return semantic::SemanticReadView(objects_, document_, generation_, manifest_port_, closed_, callback_, available_,
            std::this_thread::get_id() == owner_, surface_generation_, resource_epoch_);
    }
    semantic::ObjectStore& objects_;
    semantic::DocumentId document_{foundation::ObjectId::fromUint64(100)};
    semantic::SemanticGenerationState generation_;
    semantic::ResourceManifest manifest_;
    semantic::ResourceManifest* manifest_port_ = &manifest_;
    bool closed_ = false, available_ = true;
    mutable bool callback_ = false;
    std::thread::id owner_ = std::this_thread::get_id();
    std::uint64_t surface_generation_ = 1, resource_epoch_ = 1;
};
}

using namespace canvas::semantic;
using namespace canvas::semantic::internal;
namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
struct Fixture {
    DesignStateV1 state;
    std::vector<ObjectRecord> live;
    Fixture() {
        TextRange range{id(10), {id(11), id(13), 0, EndpointAffinity::kBefore},
                                 {id(12), id(13), 1, EndpointAffinity::kBefore}};
        state.ranges = {range};
        DesignTarget target;
        target.object_id = id(6); target.kind = DesignTargetKind::kTextStyle;
        target.text_range_id = range.range_id;
        target.text_container = TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt};
        state.bindings = {{id(20), target, id(21)}};
        TextStyle style; style.font_resource_id = ResourceId{id(30)}; style.font_size = 12;
        style.weight = 400; style.color = {0, 0, 0, 1};
        state.local_overrides = {{id(22), target, style}};
        ComponentInstanceContentV1 nested;
        nested.definition_id = id(5); nested.mappings = {{{{id(5), id(6)}}, id(7)}};
        InstanceOverride set;
        set.override_id = id(23); set.action = InstanceOverrideAction::kSetValue;
        auto nestedTarget = target; nestedTarget.object_id = id(4);
        nestedTarget.instance_source = SourcePath{{id(5), id(6)}};
        set.target = nestedTarget; set.value = DesignValue{style};
        InstanceOverride mask;
        mask.override_id = id(24); mask.action = InstanceOverrideAction::kMaskChild;
        mask.masked_child = SourcePath{{id(5), id(6)}};
        nested.overrides = {set, mask};
        ObjectRecord nestedObject;
        nestedObject.id = id(4); nestedObject.kind = ObjectKind::kComponentInstance;
        nestedObject.kind_version = 1; nestedObject.content = nested;
        state.definitions = {{id(2), 1, nestedObject.id, {nestedObject}}};
        ComponentInstanceContentV1 instance;
        instance.definition_id = id(2); instance.mappings = {{{{id(2), id(4)}, {id(5), id(6)}}, id(9)}};
        auto outerSet = set; outerSet.override_id = id(25);
        outerSet.target->object_id = id(8);
        outerSet.target->instance_source = SourcePath{{id(2), id(4)}, {id(5), id(6)}};
        instance.overrides = {outerSet};
        ObjectRecord outer;
        outer.id = id(8); outer.kind = ObjectKind::kComponentInstance; outer.kind_version = 1; outer.content = instance;
        live = {outer};
    }
};

template<class Store> bool ownerCapture(const Fixture& fixture) {
    Store store;
    if (!ObjectStoreMutator::insertFresh(store, fixture.live[0])) return false;
    std::optional<DesignStateV1> state{fixture.state};
    ObjectStoreMutator::swapDesignState(store, state);
    canvas::interaction::CanvasEditingRuntime owner(store);
    const auto view = owner.capture();
    auto captured = captureDesignReferenceIndex(view);
    if (captured.issue != DesignReferenceIndexIssue::kNeedsFinalValidation || !captured.index ||
        captured.index->document_id != owner.document_ || captured.index->state_status != DesignStateReadStatus::kPresent ||
        captured.index->resource_epoch != 1 || captured.index->index.references.size() != 5 ||
        captured.index->index.occurrences.size() != 2 || captured.index->index.ranges != fixture.state.ranges) return false;
    unsigned visited = 0;
    if (!ObjectScan::visit(view, [&](const ObjectRecord&) { ++visited; return true; }) || visited != 1) return false;
    try {
        ObjectScan::visit(view, [&](const ObjectRecord&) -> bool {
            if (view.isCurrent() || ObjectScan::visit(view, [](const ObjectRecord&) { return true; })) return false;
            throw 1;
        });
        return false;
    } catch (int) { if (!view.isCurrent()) return false; }
    if (ObjectScan::visit(view, [](const ObjectRecord&) { return false; })) return false;
    if (!view.isCurrent() || ObjectScan::visit(view, [&](const ObjectRecord&) {
            ++owner.resource_epoch_;
            return true;
        }) || view.isCurrent()) return false;
    if (captureDesignReferenceIndex(view).issue != DesignReferenceIndexIssue::kUnavailable) return false;
    const SemanticReadView unbound(store, SemanticGeneration{});
    return captureDesignReferenceIndex(unbound).issue == DesignReferenceIndexIssue::kUnavailable;
}

class UnsupportedStore final : public ObjectStore {
  public:
    std::size_t size() const noexcept override { return 0; }
    bool contains(const ObjectId&) const noexcept override { return false; }
    const ObjectRecord* find(const ObjectId&) const noexcept override { return nullptr; }
    std::vector<ObjectRecord> allObjects() const override { return {}; }
    std::vector<ObjectRecord> children(const std::optional<ObjectId>&) const override { return {}; }
};

class InvalidatingStore final : public ObjectStore {
  public:
    ObjectRecord record;
    std::uint64_t* epoch = nullptr;
    std::size_t size() const noexcept override { return 1; }
    bool contains(const ObjectId& value) const noexcept override { return value == record.id; }
    const ObjectRecord* find(const ObjectId& value) const noexcept override { return contains(value) ? &record : nullptr; }
    std::vector<ObjectRecord> allObjects() const override { return {record}; }
    std::vector<ObjectRecord> children(const std::optional<ObjectId>&) const override { return {}; }
    bool bindScan(ObjectScan& scan) const override {
        scan.bind(std::span{&record, 1});
        ++*epoch; return true;
    }
};
}

int main() {
    const Fixture fixture;
    const auto pure = buildDesignReferenceIndex(fixture.state, fixture.live, ResourceManifest{});
    if (pure.issue != DesignReferenceIndexIssue::kNeedsFinalValidation || !pure.index ||
        pure.index->references.size() != 5 || pure.index->occurrences.size() != 2 || pure.index->ranges.size() != 1)
        return 1;
    const auto& refs = pure.index->references;
    if (refs[0].kind != IndexedDesignReferenceKind::kBinding || refs[0].id != id(20) ||
        refs[0].variable_id != id(21) || !refs[0].target || refs[0].target->text_range_id != id(10) ||
        refs[1].kind != IndexedDesignReferenceKind::kLocalOverride || refs[2].owning_definition_id != id(2) ||
        refs[2].owning_instance_id != id(4) || refs[3].kind != IndexedDesignReferenceKind::kInstanceMask ||
        !refs[3].masked_child || refs[4].owning_instance_id != id(8)) return 2;
    auto added = fixture.state;
    auto extra = added.bindings.front(); extra.binding_id = id(26);
    extra.target.object_id = id(8); extra.target.instance_source = SourcePath{{id(2), id(4)}, {id(5), id(6)}};
    added.bindings.push_back(extra);
    const auto withExtra = buildDesignReferenceIndex(added, fixture.live, ResourceManifest{});
    if (!withExtra.index || withExtra.index->references.size() != 6 ||
        withExtra.index->references.back().id != id(26)) return 3;
    auto orphan = fixture.state; orphan.bindings.clear(); orphan.local_overrides.clear(); orphan.definitions.clear();
    if (buildDesignReferenceIndex(orphan, {}, ResourceManifest{}).issue != DesignReferenceIndexIssue::kInvalid) return 4;
    auto collision = fixture.state; auto duplicate = collision.ranges.front(); duplicate.range_id = id(31);
    collision.ranges.push_back(duplicate);
    if (buildDesignReferenceIndex(collision, fixture.live, ResourceManifest{}).issue != DesignReferenceIndexIssue::kInvalid) return 5;
    auto excessive = fixture.state; excessive.bindings.resize(65536);
    if (buildDesignReferenceIndex(excessive, fixture.live, ResourceManifest{}).issue != DesignReferenceIndexIssue::kLimit) return 6;
    auto invalid = fixture.state; invalid.bindings[0].target.text_range_id = id(99);
    if (buildDesignReferenceIndex(invalid, fixture.live, ResourceManifest{}).issue != DesignReferenceIndexIssue::kInvalid) return 7;
    if (!ownerCapture<ReferenceObjectStore>(fixture) || !ownerCapture<IndexedObjectStore>(fixture)) return 8;
    UnsupportedStore unsupported;
    canvas::interaction::CanvasEditingRuntime unsupportedOwner(unsupported);
    if (captureDesignReferenceIndex(unsupportedOwner.capture()).issue != DesignReferenceIndexIssue::kUnavailable) return 9;
    InvalidatingStore changing; changing.record = fixture.live[0];
    canvas::interaction::CanvasEditingRuntime changingOwner(changing); changing.epoch = &changingOwner.resource_epoch_;
    std::optional<DesignStateV1> state{fixture.state}; ObjectStoreMutator::swapDesignState(changing, state);
    if (captureDesignReferenceIndex(changingOwner.capture()).issue != DesignReferenceIndexIssue::kStale) return 10;
}
