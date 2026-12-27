#include "../src/design_identity_inventory.hpp"
#include "canvas/semantic/internal/design_identity.hpp"
#include <vector>

using namespace canvas::semantic;
using namespace canvas::semantic::internal;

namespace {
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }
IdentityRecord record(IdentityKey key, IdentityRole role) {
    IdentityRecord result;
    result.key = key;
    result.role = role;
    result.origin.initial_role = role;
    result.origin.creation_operation = OperationId{id(90)};
    return result;
}
ObjectRecord table(ObjectId object) {
    TableContent content;
    content.rows = {{id(9), 40}};
    content.columns = {{id(9), 40}};
    content.cells.resize(1);
    content.cells[0].text.document.paragraphs.push_back({id(10), {}, {}});
    ObjectRecord value;
    value.id = object; value.kind = ObjectKind::kTable; value.kind_version = 1; value.content = content;
    return value;
}
struct Fixture {
    DesignStateV1 state;
    std::vector<ObjectRecord> live{table(id(1)), table(id(2))};
    Fixture() {
        for (const auto& object : live) {
            state.document_identities.push_back(record({IdentityScope::kDocument, object.id, {}, {}}, IdentityRole::kObject));
            state.scoped_identities.push_back(record({IdentityScope::kTableRow, id(9), object.id, {}}, IdentityRole::kTableRow));
            state.scoped_identities.push_back(record({IdentityScope::kTableColumn, id(9), object.id, {}}, IdentityRole::kTableColumn));
            state.scoped_identities.push_back(record({IdentityScope::kParagraph, id(10), object.id,
                TextContainer{TextContainerKind::kTableCell, id(9), id(9)}}, IdentityRole::kParagraph));
        }
        VariableV1 variable; variable.variable_id = id(20); state.variables.push_back(variable);
        state.document_identities.push_back(record({IdentityScope::kDocument, id(20), {}, {}}, IdentityRole::kVariable));
        TextRange range{id(21), {id(22), id(10), 0, EndpointAffinity::kBefore},
                                 {id(23), id(10), 1, EndpointAffinity::kAfter}};
        state.ranges.push_back(range);
        state.document_identities.push_back(record({IdentityScope::kDocument, id(21), {}, {}}, IdentityRole::kRange));
        state.document_identities.push_back(record({IdentityScope::kDocument, id(22), {}, {}}, IdentityRole::kEndpoint));
        state.document_identities.push_back(record({IdentityScope::kDocument, id(23), {}, {}}, IdentityRole::kEndpoint));
    }
};
}

int main() {
    Fixture f;
    using I = IdentityInventoryIssue;
    if (auditDesignIdentityInventory(f.state, f.live).issue != I::kNeedsFinalValidation) return 1;
    auto missing = f.state; missing.scoped_identities.pop_back();
    if (auditDesignIdentityInventory(missing, f.live).issue != I::kMissing) return 2;
    auto retired = f.state; retired.document_identities[0].retired_by = OperationId{id(91)};
    if (auditDesignIdentityInventory(retired, f.live).issue != I::kMissing) return 3;
    auto extra = f.state;
    extra.document_identities.push_back(record({IdentityScope::kDocument, id(30), {}, {}}, IdentityRole::kBinding));
    if (auditDesignIdentityInventory(extra, f.live).issue != I::kMissing) return 4;
    extra.document_identities.back().retired_by = OperationId{id(91)};
    if (auditDesignIdentityInventory(extra, f.live).issue != I::kNeedsFinalValidation) return 5;
    auto wrongRole = f.state; wrongRole.document_identities[0].role = IdentityRole::kVariable;
    if (auditDesignIdentityInventory(wrongRole, f.live).issue != I::kRole) return 6;
    auto collision = f.state; collision.variables[0].variable_id = id(1);
    if (auditDesignIdentityInventory(collision, f.live).issue != I::kDuplicate) return 7;
    auto duplicated = f.state; duplicated.scoped_identities.push_back(duplicated.scoped_identities[0]);
    if (auditDesignIdentityInventory(duplicated, f.live).issue != I::kDuplicate) return 8;
    auto badTable = f.live;
    auto& content = std::get<TableContent>(badTable[0].content);
    content.rows.push_back(content.rows[0]); content.cells.push_back(content.cells[0]);
    if (auditDesignIdentityInventory(f.state, badTable).issue != I::kDuplicate) return 9;
    ComponentInstanceContentV1 instance;
    instance.definition_id = id(31);
    instance.mappings = {{{{id(31), id(32)}}, id(33)}};
    InstanceOverride mask;
    mask.override_id = id(34); mask.action = InstanceOverrideAction::kMaskChild;
    mask.masked_child = SourcePath{{id(31), id(32)}};
    instance.overrides.push_back(mask);
    ObjectRecord outer;
    outer.id = id(35); outer.kind = ObjectKind::kComponentInstance; outer.kind_version = 1; outer.content = instance;
    auto withInstance = f.state;
    auto instanceLive = f.live; instanceLive.push_back(outer);
    withInstance.document_identities.push_back(record({IdentityScope::kDocument, id(35), {}, {}}, IdentityRole::kInstance));
    withInstance.document_identities.push_back(record({IdentityScope::kDocument, id(34), {}, {}}, IdentityRole::kInstanceOverride));
    auto mapping = record({IdentityScope::kDocument, id(33), {}, {}}, IdentityRole::kMaterialized);
    mapping.current_owner = outer.id; mapping.current_path = instance.mappings[0].source;
    mapping.origin.initial_owner = mapping.current_owner; mapping.origin.initial_path = mapping.current_path;
    withInstance.document_identities.push_back(mapping);
    if (auditDesignIdentityInventory(withInstance, instanceLive).issue != I::kNeedsFinalValidation) return 10;
    withInstance.document_identities.back().current_owner = id(36);
    if (auditDesignIdentityInventory(withInstance, instanceLive).issue != I::kRole) return 11;
    auto tooMany = f.state;
    tooMany.document_identities.resize(65536);
    if (auditDesignIdentityInventory(tooMany, f.live).issue != I::kLimit) return 12;
    auto withSource = f.state;
    const auto sourceTable = table(id(41));
    withSource.definitions.push_back({id(40), 1, sourceTable.id, {sourceTable}});
    withSource.document_identities.push_back(record({IdentityScope::kDocument, id(40), {}, {}}, IdentityRole::kDefinition));
    withSource.document_identities.push_back(record({IdentityScope::kDocument, id(41), {}, {}}, IdentityRole::kSourceObject));
    withSource.scoped_identities.push_back(record({IdentityScope::kTableRow, id(9), id(41), {}}, IdentityRole::kTableRow));
    withSource.scoped_identities.push_back(record({IdentityScope::kTableColumn, id(9), id(41), {}}, IdentityRole::kTableColumn));
    withSource.scoped_identities.push_back(record({IdentityScope::kParagraph, id(10), id(41),
        TextContainer{TextContainerKind::kTableCell, id(9), id(9)}}, IdentityRole::kParagraph));
    if (auditDesignIdentityInventory(withSource, f.live).issue != I::kNeedsFinalValidation) return 13;
    withSource.definitions[0].source_objects[0].id = id(1);
    if (auditDesignIdentityInventory(withSource, f.live).issue != I::kDuplicate) return 14;

    // Exercise the ordinary Frame and each component identity role in the
    // same inventory. These are inventory checks, not provenance acceptance.
    ObjectRecord frame;
    frame.id = id(50); frame.kind = ObjectKind::kFrame; frame.kind_version = 1;
    FrameContentV1 frameContent;
    frameContent.axis = DesignAxis::kHorizontal;
    frameContent.width = {DesignSizing::kFixed, 20};
    frameContent.height = {DesignSizing::kFixed, 20};
    frameContent.main_align = DesignAlign::kStart;
    frameContent.cross_align = DesignAlign::kStart;
    frame.content = frameContent;
    ObjectRecord sourceFrame = frame; sourceFrame.id = id(52);
    ComponentInstanceContentV1 instanceContent;
    instanceContent.definition_id = id(51);
    instanceContent.mappings = {{{{id(51), sourceFrame.id}}, id(54)}};
    ObjectRecord root;
    root.id = id(53); root.kind = ObjectKind::kComponentInstance; root.kind_version = 1;
    root.content = instanceContent;
    DesignStateV1 graph;
    graph.definitions.push_back({id(51), 1, sourceFrame.id, {sourceFrame}});
    auto materialized = record({IdentityScope::kDocument, id(54), {}, {}}, IdentityRole::kMaterialized);
    materialized.current_owner = root.id; materialized.current_path = instanceContent.mappings[0].source;
    materialized.origin.initial_owner = materialized.current_owner;
    materialized.origin.initial_path = materialized.current_path;
    graph.document_identities = {
        record({IdentityScope::kDocument, frame.id, {}, {}}, IdentityRole::kObject),
        record({IdentityScope::kDocument, id(51), {}, {}}, IdentityRole::kDefinition),
        record({IdentityScope::kDocument, sourceFrame.id, {}, {}}, IdentityRole::kSourceObject),
        record({IdentityScope::kDocument, root.id, {}, {}}, IdentityRole::kInstance), materialized};
    const std::vector<ObjectRecord> graphLive{frame, root};
    if (auditDesignIdentityInventory(graph, graphLive).issue != I::kNeedsFinalValidation) return 15;
    auto reused = graph;
    auto retiredIdentity = graph.document_identities[1];
    retiredIdentity.retired_by = OperationId{id(91)};
    reused.document_identities.push_back(retiredIdentity);
    if (auditDesignIdentityInventory(reused, graphLive).issue != I::kDuplicate) return 16;
    auto retiredActive = graph;
    retiredActive.document_identities[4].retired_by = OperationId{id(91)};
    if (auditDesignIdentityInventory(retiredActive, graphLive).issue != I::kMissing) return 17;
    auto wrongPath = graph;
    wrongPath.document_identities[4].current_path = SourcePath{{id(51), id(55)}};
    if (auditDesignIdentityInventory(wrongPath, graphLive).issue != I::kRole) return 18;
}
