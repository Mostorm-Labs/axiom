#pragma once
// Structural test inputs only: not historical evidence or an admission grant.
#include "canvas/semantic/design_state.hpp"
#include <vector>

namespace canvas::semantic::test {
inline ObjectId detachId(unsigned n) { return ObjectId::fromUint64(n); }
inline internal::IdentityRecord detachIdentity(ObjectId id, internal::IdentityRole role,
    std::optional<ObjectId> owner={}, std::optional<SourcePath> path={}) {
  internal::IdentityRecord value; value.key.id=id; value.role=role;
  value.current_owner=owner; value.current_path=path; value.origin.initial_role=role;
  value.origin.initial_owner=owner; value.origin.initial_path=path;
  value.origin.creation_operation=OperationId{detachId(240)}; return value;
}
inline ObjectRecord detachGroup(unsigned n, unsigned key, std::optional<ObjectId> parent={}) {
  ObjectRecord r; r.id=detachId(n); r.kind=ObjectKind::kGroup; r.kind_version=1;
  r.placement.parent_id=parent; r.placement.order_key=OrderKey({static_cast<std::uint8_t>(key)});
  r.content=GroupContent{}; return r;
}
struct DetachFixture final {
  DesignStateV1 before, after;
  std::vector<ObjectRecord> beforeLive, afterLive;
  std::vector<internal::IdentityMigration> migrations;
  ObjectId definition=detachId(1), sourceRoot=detachId(11), sourceChild=detachId(12);
  ObjectId instance=detachId(100), sibling=detachId(110);
  ObjectId materialRoot=detachId(101), materialChild=detachId(102);
};
inline DetachFixture ordinaryDetachFixture() {
  using internal::IdentityRole;
  DetachFixture f;
  auto root=detachGroup(11,1);
  auto child=detachGroup(12,1,root.id); child.kind=ObjectKind::kShape; child.content=ShapeContent{1,10,10,{}};
  f.before.definitions={{f.definition,1,root.id,{root,child}}};
  ComponentInstanceContentV1 c; c.definition_id=f.definition;
  const SourcePath rootPath{{f.definition,root.id}}, childPath{{f.definition,child.id}};
  c.mappings={{rootPath,f.materialRoot},{childPath,f.materialChild}};
  auto instance=detachGroup(100,1); instance.kind=ObjectKind::kComponentInstance; instance.content=c;
  auto sibling=detachGroup(110,2); sibling.kind=ObjectKind::kComponentInstance;
  auto siblingContent=c; siblingContent.mappings[0].materialized_id=detachId(111);
  siblingContent.mappings[1].materialized_id=detachId(112); sibling.content=siblingContent;
  f.beforeLive={instance,sibling};
  auto& ledger=f.before.document_identities;
  ledger={detachIdentity(f.definition,IdentityRole::kDefinition),detachIdentity(root.id,IdentityRole::kSourceObject),
    detachIdentity(child.id,IdentityRole::kSourceObject),detachIdentity(instance.id,IdentityRole::kInstance),
    detachIdentity(f.materialRoot,IdentityRole::kMaterialized,instance.id,rootPath),
    detachIdentity(f.materialChild,IdentityRole::kMaterialized,instance.id,childPath),
    detachIdentity(sibling.id,IdentityRole::kInstance),
    detachIdentity(detachId(111),IdentityRole::kMaterialized,sibling.id,rootPath),
    detachIdentity(detachId(112),IdentityRole::kMaterialized,sibling.id,childPath)};
  f.after=f.before;
  for (auto& identity:f.after.document_identities) {
    if (identity.key.id==instance.id || identity.key.id==f.materialRoot || identity.key.id==f.materialChild) {
      identity.role=IdentityRole::kObject; identity.current_owner.reset(); identity.current_path.reset();
    }
  }
  auto independentRoot=detachGroup(100,1);
  auto independentGroup=detachGroup(101,1,independentRoot.id);
  auto independentChild=child; independentChild.id=f.materialChild; independentChild.placement.parent_id=independentGroup.id;
  f.afterLive={independentRoot,sibling,independentGroup,independentChild};
  auto move=[](ObjectId id, IdentityRole from, IdentityRole to, std::optional<ObjectId> owner={},
               std::optional<SourcePath> path={}) {
    internal::IdentityMigration m; m.key.id=id; m.before_role=from; m.after_role=to;
    m.before_owner=owner; m.before_path=std::move(path); return m;
  };
  f.migrations={move(instance.id,IdentityRole::kInstance,IdentityRole::kObject),
    move(f.materialRoot,IdentityRole::kMaterialized,IdentityRole::kObject,instance.id,rootPath),
    move(f.materialChild,IdentityRole::kMaterialized,IdentityRole::kObject,instance.id,childPath)};
  return f;
}
inline DetachFixture nestedDetachFixture() {
  using internal::IdentityRole;
  DetachFixture f;
  auto root=detachGroup(11,1);
  auto nested=detachGroup(12,1,root.id); nested.kind=ObjectKind::kComponentInstance;
  auto leaf=detachGroup(21,1); leaf.kind=ObjectKind::kShape; leaf.content=ShapeContent{1,10,10,{}};
  const SourcePath innerPath{{detachId(2),leaf.id}};
  ComponentInstanceContentV1 inner; inner.definition_id=detachId(2);
  inner.mappings={{innerPath,detachId(31)}}; nested.content=inner;
  f.before.definitions={{f.definition,1,root.id,{root,nested}},{detachId(2),1,leaf.id,{leaf}}};
  const SourcePath rootPath{{f.definition,root.id}}, nestedPath{{f.definition,nested.id}};
  const SourcePath leafPath{{f.definition,nested.id},{detachId(2),leaf.id}};
  ComponentInstanceContentV1 c; c.definition_id=f.definition;
  c.mappings={{rootPath,detachId(101)},{nestedPath,detachId(102)},{leafPath,detachId(103)}};
  auto outer=detachGroup(100,1); outer.kind=ObjectKind::kComponentInstance; outer.content=c;
  auto sibling=detachGroup(110,2); sibling.kind=ObjectKind::kComponentInstance;
  auto siblingContent=c; siblingContent.mappings[0].materialized_id=detachId(111);
  siblingContent.mappings[1].materialized_id=detachId(112); siblingContent.mappings[2].materialized_id=detachId(113);
  sibling.content=siblingContent; f.beforeLive={outer,sibling};
  f.before.document_identities={detachIdentity(f.definition,IdentityRole::kDefinition),
    detachIdentity(detachId(2),IdentityRole::kDefinition),detachIdentity(root.id,IdentityRole::kSourceObject),
    detachIdentity(nested.id,IdentityRole::kSourceObject),detachIdentity(leaf.id,IdentityRole::kSourceObject),
    detachIdentity(detachId(31),IdentityRole::kMaterialized,nested.id,innerPath),
    detachIdentity(outer.id,IdentityRole::kInstance),detachIdentity(detachId(101),IdentityRole::kMaterialized,outer.id,rootPath),
    detachIdentity(detachId(102),IdentityRole::kMaterialized,outer.id,nestedPath),
    detachIdentity(detachId(103),IdentityRole::kMaterialized,outer.id,leafPath),
    detachIdentity(sibling.id,IdentityRole::kInstance),detachIdentity(detachId(111),IdentityRole::kMaterialized,sibling.id,rootPath),
    detachIdentity(detachId(112),IdentityRole::kMaterialized,sibling.id,nestedPath),
    detachIdentity(detachId(113),IdentityRole::kMaterialized,sibling.id,leafPath)};
  f.after=f.before;
  for (auto& value:f.after.document_identities) {
    if (value.key.id==detachId(100) || value.key.id==detachId(101) || value.key.id==detachId(102)) {
      value.role=value.key.id==detachId(102) ? IdentityRole::kInstance : IdentityRole::kObject;
      value.current_owner.reset(); value.current_path.reset();
    }
    if (value.key.id==detachId(103)) {value.current_owner=detachId(102);value.current_path=innerPath;}
  }
  auto detached=detachGroup(100,1), mappedRoot=detachGroup(101,1,detached.id);
  auto mappedNested=detachGroup(102,1,mappedRoot.id); mappedNested.kind=ObjectKind::kComponentInstance;
  auto moved=inner; moved.mappings[0].materialized_id=detachId(103); mappedNested.content=moved;
  f.afterLive={detached,sibling,mappedRoot,mappedNested};
  auto move=[](ObjectId id,IdentityRole before,IdentityRole after,std::optional<ObjectId> oldOwner={},
      std::optional<ObjectId> newOwner={},std::optional<SourcePath> oldPath={},std::optional<SourcePath> newPath={}) {
    internal::IdentityMigration m; m.key.id=id; m.before_role=before; m.after_role=after;
    m.before_owner=oldOwner;m.after_owner=newOwner;m.before_path=oldPath;m.after_path=newPath;return m;
  };
  f.migrations={move(outer.id,IdentityRole::kInstance,IdentityRole::kObject),
    move(detachId(101),IdentityRole::kMaterialized,IdentityRole::kObject,outer.id,{},rootPath),
    move(detachId(102),IdentityRole::kMaterialized,IdentityRole::kInstance,outer.id,{},nestedPath),
    move(detachId(103),IdentityRole::kMaterialized,IdentityRole::kMaterialized,outer.id,detachId(102),leafPath,innerPath)};
  return f;
}
} // namespace canvas::semantic::test
