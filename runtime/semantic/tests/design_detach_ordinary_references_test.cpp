#include "../src/design_detach_reference_consumer.hpp"
#include "design_document_audit.hpp"
#include "design_reference_index.hpp"
#include "verification/w18-components/detach_fixture.hpp"
#include <cassert>
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
int main() {
    auto f=ordinaryDetachFixture(); const ResourceManifest manifest{};
    assert(auditDesignDocument(f.before,f.beforeLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
    assert(auditDesignDocument(f.after,f.afterLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
    assert(compareOrdinaryDetachReferences(f.before,f.beforeLive,f.after,f.afterLive,f.instance,manifest)==
           DetachReferenceIssue::kNeedsFinalValidation);
    // Same valid graphs, with an unreported target added only in the after state.
    auto before=f.before; auto after=f.after;
    const auto id=[](unsigned n) { return ObjectId::fromUint64(n); };
    const PropertyValue fill=FillStyleValue{SolidFill{{1,0,0,1}}};
    before.definitions[0].source_objects[1].properties.entries={{0x100U,fill}};
    after.definitions[0].source_objects[1].properties.entries={{0x100U,fill}};
    auto afterLive=f.afterLive; afterLive[3].properties.entries={{0x100U,fill}};
    VariableV1 variable; variable.variable_id=id(200); variable.type=VariableType::kColor;
    variable.default_value=ColorValue{0,0,0,1};
    before.variables.push_back(variable); after.variables.push_back(variable);
    BindingV1 existing; existing.binding_id=id(201); existing.variable_id=variable.variable_id;
    existing.target.object_id=f.sourceChild; existing.target.kind=DesignTargetKind::kFillColor;
    before.bindings.push_back(existing); after.bindings.push_back(existing);
    for (auto* state:{&before,&after}) {
        state->document_identities.push_back(detachIdentity(id(200),IdentityRole::kVariable));
        state->document_identities.push_back(detachIdentity(id(201),IdentityRole::kBinding));
    }
    assert(auditDesignDocument(before,f.beforeLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
    assert(auditDesignDocument(after,afterLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
    assert(compareOrdinaryDetachReferences(before,f.beforeLive,after,afterLive,f.instance,manifest)==
           DetachReferenceIssue::kNeedsFinalValidation);
    auto extra=existing; extra.binding_id=id(202); extra.target.object_id=f.materialChild;
    after.bindings.push_back(extra); after.document_identities.push_back(detachIdentity(id(202),IdentityRole::kBinding));
    assert(auditDesignDocument(after,afterLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
    assert(compareOrdinaryDetachReferences(before,f.beforeLive,after,afterLive,f.instance,manifest)==
           DetachReferenceIssue::kUnprovenChange);
}
