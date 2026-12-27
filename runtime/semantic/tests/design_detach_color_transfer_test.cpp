#include "../src/design_detach_color_transfer.hpp"
#include "design_identity_digest.hpp"
#include "design_document_audit.hpp"
#include "verification/w18-components/detach_fixture.hpp"
#include <array>
#include <cassert>
#ifdef NDEBUG
#error "Color transfer test assertions must be enabled"
#endif
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
using namespace canvas::semantic::test;
int main() {
    const auto id=[](unsigned n) { return ObjectId::fromUint64(n); };
    const DocumentId document{id(242)}; const OperationId operation{id(241)};
    const ResourceManifest manifest{};
    for (const auto kind:{BindingTransferKind::kCopy,BindingTransferKind::kMove}) {
      for (const auto color:{DesignTargetKind::kFillColor,DesignTargetKind::kStrokeColor}) {
        auto f=ordinaryDetachFixture();
        SolidStroke stroke; stroke.width=1; stroke.color={1,0,0,1};
        const PropertyValue paint=color==DesignTargetKind::kFillColor
            ? PropertyValue{FillStyleValue{SolidFill{{1,0,0,1}}}} : PropertyValue{StrokeStyleValue{stroke}};
        const unsigned field=color==DesignTargetKind::kFillColor ? 0x100U : 0x101U;
        f.before.definitions[0].source_objects[1].properties.entries={{field,paint}};
        f.after.definitions[0].source_objects[1].properties.entries={{field,paint}};
        f.afterLive[3].properties.entries={{field,paint}};
        VariableV1 variable; variable.variable_id=id(200); variable.type=VariableType::kColor;
        variable.default_value=ColorValue{0,0,0,1};
        f.before.variables.push_back(variable); f.after.variables.push_back(variable);
        BindingV1 source; source.binding_id=id(201); source.variable_id=variable.variable_id;
        source.target.kind=color;
        const SourcePath path{{f.definition,f.sourceChild}};
        source.target.object_id=kind==BindingTransferKind::kCopy ? f.sourceChild : f.instance;
        if (kind==BindingTransferKind::kMove) source.target.instance_source=path;
        f.before.bindings.push_back(source);
        for (auto* state:{&f.before,&f.after}) {
            state->document_identities.push_back(detachIdentity(id(200),IdentityRole::kVariable));
            state->document_identities.push_back(detachIdentity(id(201),IdentityRole::kBinding));
        }
        IdentityCopySource proof; proof.source.id=id(201); proof.outer_instance=f.instance; proof.source_path=path;
        const auto digest=designIdentityCopyDigest(document,proof,IdentityRole::kBinding,nullptr,&f.before);
        assert(digest); proof.source_preimage_digest=*digest;
        auto dest=source; dest.binding_id=kind==BindingTransferKind::kCopy ? id(202) : id(201);
        dest.target.object_id=f.materialChild; dest.target.instance_source.reset();
        if (kind==BindingTransferKind::kCopy) {
            f.after.bindings.push_back(source); auto identity=detachIdentity(id(202),IdentityRole::kBinding);
            identity.origin.creation_operation=operation; identity.origin.copy_source=proof;
            f.after.document_identities.push_back(identity);
        }
        f.after.bindings.push_back(dest);
        assert(auditDesignDocument(f.before,f.beforeLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
        assert(auditDesignDocument(f.after,f.afterLive,manifest).issue==DesignDocumentAuditIssue::kNeedsFinalValidation);
        BindingTransferClaim claim{kind,id(201),dest.binding_id,f.instance,path,*digest};
        const std::array claims{claim};
        const auto beforeSaved=f.before, afterSaved=f.after;
        const auto beforeLiveSaved=f.beforeLive, afterLiveSaved=f.afterLive;
        const auto run=[&](const auto& values) { return compareDetachColorTransfers(document,operation,f.before,f.beforeLive,
            f.after,f.afterLive,manifest,f.instance,values); };
        assert(run(claims)==ColorTransferIssue::kNeedsFinalValidation);
        auto bad=claims; bad[0].source_preimage_digest[0]^=1; assert(run(bad)==ColorTransferIssue::kDigest);
        bad=claims; bad[0].source_path[0].source_object_id=id(999); assert(run(bad)==ColorTransferIssue::kInvalidClaim);
        bad=claims; bad[0].outer_instance_id=f.sibling; assert(run(bad)==ColorTransferIssue::kInvalidClaim);
        bad=claims; bad[0].destination_binding_id=id(999); assert(run(bad)==ColorTransferIssue::kInvalidClaim);
        assert(run(std::span<const BindingTransferClaim>{})==ColorTransferIssue::kInvalidClaim);
        const std::array duplicate{claim,claim}; assert(run(duplicate)==ColorTransferIssue::kUnsupported);
        assert(f.before==beforeSaved && f.after==afterSaved && f.beforeLive==beforeLiveSaved && f.afterLive==afterLiveSaved);
      }
    }
}
