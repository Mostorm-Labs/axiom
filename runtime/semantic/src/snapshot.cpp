#include "component_profile.hpp"
#include "nested_frame_profile.hpp"
#include "theme_profile.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"

#include "object_record_semantics_internal.hpp"
#include "design_document_audit.hpp"
#include "protobuf_codec_internal.hpp"
#include "protobuf_object_mapping.hpp"
#include "document_background_mapping.hpp"
#include "sha256_internal.hpp"
#include "cpu_snapshot_source_preflight.hpp"
#include "snapshot_digest_internal.hpp"
#include "snapshot_encoding_test_hook.hpp"

#include <algorithm>
#include <utility>
#if defined(CANVAS_SEMANTIC_PROTOBUF)
#include "auditoryworks/axiom/v1/snapshot.pb.h"
#endif

namespace canvas::semantic {

#if defined(AXIOM_SNAPSHOT_CAPTURE_TEST_HOOKS)
namespace internal {
namespace { thread_local std::function<void()> snapshotEncodingTestHook; }
void setSnapshotEncodingTestHook(std::function<void()> hook) { snapshotEncodingTestHook = std::move(hook); }
void runSnapshotEncodingTestHook() {
    auto hook = std::move(snapshotEncodingTestHook);
    snapshotEncodingTestHook = {};
    if (hook) hook();
}
}
#endif

namespace {
#if defined(CANVAS_SEMANTIC_PROTOBUF)
std::optional<std::vector<std::uint8_t>> canonicalSnapshotBytes(const auditoryworks::axiom::v1::DocumentSnapshot& value) {
    const auto encoded = internal::canonicalEncodeDocumentSnapshot(value);
    if (!encoded.ok()) return std::nullopt;
    return encoded.bytes;
}

std::optional<std::array<std::uint8_t, 32>> snapshotDigestImpl(const auditoryworks::axiom::v1::DocumentSnapshot& source, bool checkpoint) {
    if (source.schema_version() == 4U && !source.has_design_state()) return std::nullopt;
    std::vector<std::uint8_t> framed;
    const auto number=[&](std::uint64_t n,unsigned width){for(unsigned i=0;i<width;++i)framed.push_back(static_cast<std::uint8_t>(n>>(8*i)));};
    bool valid=true;const auto blob=[&](const google::protobuf::Message& message){const auto e=internal::canonicalEncodeProto(message);if(!e.ok()){valid=false;return;}number(e.bytes.size(),4);framed.insert(framed.end(),e.bytes.begin(),e.bytes.end());};
    if(checkpoint) {
        auto value=source;value.clear_checkpoint_digest();
        const auto bytes=canonicalSnapshotBytes(value);
        if (!bytes) return std::nullopt;
        const std::string domain="axiom.checkpoint.v1";
        number(domain.size(),4);framed.insert(framed.end(),domain.begin(),domain.end());
        number(bytes->size(),8);framed.insert(framed.end(),bytes->begin(),bytes->end());
    } else {
        const std::string domain="axiom.semantic.projection.v1";
        number(domain.size(),4);framed.insert(framed.end(),domain.begin(),domain.end());
        const auto& document=source.document_id().value();framed.insert(framed.end(),document.begin(),document.end());
        number(source.schema_version(),4);number(source.capability_requirements().size(),4);
        framed.insert(framed.end(),source.capability_requirements().begin(),source.capability_requirements().end());
        number(source.has_manifest()?1U:0U,1);number(source.objects_size(),8);
        for(const auto& object:source.objects())blob(object);
        number(source.manifest().schema_version(),4);number(source.manifest().manifest_revision(),8);
        number(source.manifest().entries_size(),8);for(const auto& entry:source.manifest().entries())blob(entry);
        number(source.manifest().retired_entries_size(),8);for(const auto& entry:source.manifest().retired_entries())blob(entry);
        // Absent background retains the released legacy projection byte-for-byte.
        if (source.has_background()) {
            const std::string extension = "axiom.document-background.v1";
            number(extension.size(),4); framed.insert(framed.end(),extension.begin(),extension.end());
            blob(source.background());
        }
        if (source.schema_version() == 4U) {
            const std::string extension = "axiom.design-state.v1";
            number(extension.size(),4); framed.insert(framed.end(),extension.begin(),extension.end());
            blob(source.design_state());
        }
    }
    if(!valid)return std::nullopt;
    return internal::sha256(framed);
}

struct SnapshotFeatures final { bool triangle=false,text=false,formatting=false,section=false,label=false,connector=false,background=false,table=false,sketch=false,pattern=false,extendedSketch=false,corners=false,fontFallback=false,compact=false,paperBackground=false,flowchart=false,design=false; };
SnapshotFeatures snapshotFeatures(const SemanticSnapshot& snapshot) {
    SnapshotFeatures result;
    result.design = snapshot.design_state.has_value();
    for(const auto& entry:snapshot.manifest.entries)result.fontFallback=result.fontFallback||(entry.resource_kind==ResourceKind::kFont&&entry.layout_version==2);
    result.background = snapshot.background != foundation::DocumentBackground{};
    result.paperBackground = foundation::isPaperBackground(snapshot.background.mode);
    for(const auto& object:snapshot.objects) {
        internal::visitFontReferences(object, [&](const auto& id) {
            if (!result.fontFallback && id) {
                const auto* font = internal::resolveFontResource(snapshot.manifest, *id);
                result.fontFallback = font && font->layout_version == 2;
            }
        });
        result.flowchart = result.flowchart || requiresFlowchart(object);
        result.compact=result.compact||std::holds_alternative<CompactStrokeContent>(object.content);
        if(object.kind==ObjectKind::kShape && (object.kind_version>=2 && object.kind_version<=4)) {
            const auto* shape=std::get_if<ShapeContent>(&object.content);
            result.triangle=result.triangle || (shape && shape->shape_kind==3);
            result.text = result.text || (shape && shape->label.has_value());
            result.label = result.label || (shape && shape->label.has_value());
        }
        result.text=result.text || (object.kind==ObjectKind::kRichText && object.kind_version>=2);
        result.formatting=result.formatting || (object.kind==ObjectKind::kRichText && object.kind_version==3);
        result.section=result.section || object.kind==ObjectKind::kSection;
        result.table=result.table || object.kind==ObjectKind::kTable;
        for(const auto& e:object.properties.entries){result.corners=result.corners||std::holds_alternative<CornerStyleV1>(e.value);result.sketch=result.sketch||std::holds_alternative<SketchStyleV1>(e.value);if(const auto* f=std::get_if<FillStyleValue>(&e.value))result.pattern=result.pattern||std::holds_alternative<PatternFillV1>(*f);}
        if(object.kind==ObjectKind::kVectorPath||object.kind==ObjectKind::kTable||object.kind==ObjectKind::kSection)
            for(const auto& e:object.properties.entries)if(std::holds_alternative<SketchStyleV1>(e.value)||(std::holds_alternative<FillStyleValue>(e.value)&&std::holds_alternative<PatternFillV1>(std::get<FillStyleValue>(e.value)))||(object.kind==ObjectKind::kSection&&e.field_id==0x101U))result.extendedSketch=true;
    }
    for (const auto& object : snapshot.objects) {
        if (object.kind != ObjectKind::kConnector) continue;
        const auto* connector = std::get_if<ConnectorContent>(&object.content);
        if (connector == nullptr) continue;
        for (const auto* endpoint : {&connector->start, &connector->end}) {
            if (const auto* attached = std::get_if<AttachedEndpoint>(&endpoint->value)) {
                const auto target = std::find_if(snapshot.objects.begin(), snapshot.objects.end(),
                    [&](const auto& candidate) { return candidate.id == attached->target_object_id; });
                if (target != snapshot.objects.end() && target->kind == ObjectKind::kShape &&
                    target->kind_version >= 2U) result.connector = true;
            }
        }
    }
    return result;
}
std::vector<std::string> requiredCapabilities(const SnapshotFeatures& features) {
    std::vector<std::string> result{"resource-manifest-v1"};
    if(features.compact)result.push_back("compact-stroke-v1");
    if(features.text)result.push_back("richtext-fixed-width-v2");
    if(features.formatting)result.push_back("richtext-formatting-v3");
    if(features.triangle)result.push_back("shape2-triangle-v1");
    if(features.label)result.push_back("shape-richtext-label-v1");
    if(features.connector)result.push_back("connector-shape-attachment-v1");
    if(features.section)result.push_back("section-v1");
    if(features.background)result.push_back("document-background-v1");
    if(features.table)result.push_back("table-v1");
    if(features.sketch)result.push_back("sketch-style-v1");
    if(features.pattern)result.push_back("pattern-fill-v1");
    if(features.corners)result.push_back("rounded-corners-v1");
    if(features.fontFallback)result.push_back("font-fallback-v2");
    if(features.extendedSketch)result.push_back("extended-sketch-v1");
    if (features.paperBackground) result.push_back("paper-background-v1");
    if (features.flowchart) result.push_back("flowchart-v1");
    if (features.design) result.push_back("design-state-v1");
    return result;
}
// A checkpoint contains no accepted-operation ledger. Match the complete
// supported graph, including every optional identity field. Never infer an
// inverse or a right to reactivate a retired identity from these bytes.
bool flatDesignCheckpoint(const SemanticSnapshot& snapshot) {
    if (snapshot.design_state && snapshot.objects.empty() && snapshot.design_state->document_identities.size() == 4)
        return internal::retiredComponent(*snapshot.design_state, snapshot.manifest);
    if (snapshot.design_state && snapshot.objects.size() == 2)
        return internal::detachedComponent(*snapshot.design_state, snapshot.objects, snapshot.manifest);
    if (snapshot.design_state && snapshot.objects.size() == 1 &&
        snapshot.objects.front().kind == ObjectKind::kComponentInstance)
        return internal::componentOccurrence(*snapshot.design_state, snapshot.objects.front(), snapshot.manifest).has_value();
    if (!snapshot.design_state || snapshot.design_state->document_identities.size() != 1 ||
        !snapshot.manifest.entries.empty() || !snapshot.manifest.retired_entries.empty() ||
        snapshot.objects.size() > 1) return false;
    const auto& identity = snapshot.design_state->document_identities.front();
    const auto& creation = identity.origin.creation_operation;
    if (identity.key.id.isZero() || !creation || creation->isZero()) return false;
    internal::IdentityRecord expected;
    expected.key = {internal::IdentityScope::kDocument, identity.key.id, {}, {}};
    expected.origin.creation_operation = creation;
    if (snapshot.objects.empty()) {
        if (!identity.retired_by || identity.retired_by->isZero() || identity.retired_by == creation) return false;
        expected.retired_by = identity.retired_by;
    } else {
        const auto& object = snapshot.objects.front();
        const auto* frame = std::get_if<FrameContentV1>(&object.content);
        if (object.id != identity.key.id || object.kind != ObjectKind::kFrame || object.kind_version != 1 ||
            !frame || !frame->children.empty() || object.placement.parent_id ||
            object.placement.order_key != OrderKey({1}) || !object.properties.entries.empty() ||
            !object.erase_masks.empty() || !internal::validateDesignObjectRecord(object)) return false;
    }
    DesignStateV1 root;
    root.document_identities.push_back(expected);
    return root == *snapshot.design_state &&
        internal::auditDesignDocument(root, snapshot.objects, snapshot.manifest).issue ==
            internal::DesignDocumentAuditIssue::kNeedsFinalValidation;
}

bool supportedDesignCheckpoint(const SemanticSnapshot& snapshot) {
    return flatDesignCheckpoint(snapshot) || (snapshot.design_state &&
        (internal::validNestedFrames(*snapshot.design_state, snapshot.objects, snapshot.manifest) ||
         internal::validThemeGraph(*snapshot.design_state, snapshot.objects, snapshot.manifest)));
}

bool capabilityProfile(const SemanticSnapshot& snapshot,SnapshotCapability reader) {
    const auto bits=static_cast<unsigned>(reader);
    if (bits > static_cast<unsigned>(SnapshotCapability::kCurrent) ||
        !foundation::validDocumentBackground(snapshot.background)) return false;
    if (snapshot.schema_version == 4U &&
        (!(bits & static_cast<unsigned>(SnapshotCapability::kDesignStateV1)) || !supportedDesignCheckpoint(snapshot))) return false;
    const auto features=snapshotFeatures(snapshot);
    if (features.flowchart && (snapshot.schema_version != 3U || (bits & 8192U) == 0)) return false;
    if(features.compact&&((bits&2048U)==0||snapshot.schema_version!=3U))return false;
    if(features.corners&&((bits&512U)==0||snapshot.schema_version<3U))return false;
    if(features.fontFallback&&((bits&1024U)==0||snapshot.schema_version<3U))return false;
    if(features.extendedSketch && ((bits&256U)==0 || snapshot.schema_version<3U))return false;
    if((features.sketch||features.pattern) && ((bits&128U)==0 || snapshot.schema_version<3U))return false;
    if(features.table && ((bits&64U)==0 || snapshot.schema_version<3U))return false;
    if (features.background && ((bits & 32U) == 0 || snapshot.schema_version < 3U)) return false;
    if (features.paperBackground && (bits & static_cast<unsigned>(SnapshotCapability::kPaperBackgroundV1)) == 0)
        return false;
    if((features.triangle && (bits&1U)==0) || (features.text && ((bits&2U)==0 || snapshot.schema_version<3))) return false;
    if(features.formatting && (bits&4U)==0)return false;
    if(features.section && ((bits&16U)==0 || snapshot.schema_version<3))return false;
    if(snapshot.schema_version<3) return true;
    if(snapshot.capability_requirements.size()>1024 || snapshot.recovery_frontier.size()>32)return false;
    auditoryworks::axiom::v1::CapabilityRequirementsV1 caps;
    if(!caps.ParseFromArray(snapshot.capability_requirements.data(),static_cast<int>(snapshot.capability_requirements.size())))return false;
    const auto expected=requiredCapabilities(features);
    if (features.connector && (bits & 8U) == 0U) return false;
    if(caps.required_ids_size()!=static_cast<int>(expected.size()))return false;
    for(int i=0;i<caps.required_ids_size();++i)if(caps.required_ids(i)!=expected[static_cast<std::size_t>(i)])return false;
    const auto canonical=internal::canonicalEncodeProto(caps);
    if(!canonical.ok() || canonical.bytes!=snapshot.capability_requirements)return false;
    auditoryworks::axiom::v1::RecoveryFrontierV1 frontier;
    if(!frontier.ParseFromArray(snapshot.recovery_frontier.data(),static_cast<int>(snapshot.recovery_frontier.size())) ||
        !frontier.has_version() || frontier.version()!=1 || !frontier.has_kind() || frontier.kind()!=1 || !frontier.has_sequence())return false;
    const auto encoded=internal::canonicalEncodeProto(frontier);
    if(!encoded.ok() || encoded.bytes!=snapshot.recovery_frontier)return false;
    for(const auto& object:snapshot.objects) {
        bool valid = true;
        internal::visitFontReferences(object, [&](const auto& id) {
            valid = valid && id && internal::resolveFontResource(snapshot.manifest, *id);
        });
        if (!valid) return false;
    }
    return true;
}

bool supportedSnapshotVersion(std::uint32_t version) noexcept {
    return version == 1U || version == 2U || version == 3U || version == 4U;
}

bool snapshotObjectSupported(std::uint32_t schema_version, SnapshotCapability capability, const ObjectRecord& object) noexcept {
    if (requiresFlowchart(object) && (schema_version != 3U || (static_cast<unsigned>(capability) & 8192U) == 0))
        return false;
    if(std::holds_alternative<CompactStrokeContent>(object.content))return schema_version==3U&&(static_cast<unsigned>(capability)&2048U)!=0;
    for(const auto& p:object.properties.entries)if(p.field_id==0x103U&&(schema_version!=3U||(static_cast<unsigned>(capability)&512U)==0))return false;
    for(const auto& e:object.properties.entries) if(std::holds_alternative<SketchStyleV1>(e.value) || (std::holds_alternative<FillStyleValue>(e.value)&&std::holds_alternative<PatternFillV1>(std::get<FillStyleValue>(e.value))))
        if(schema_version!=3U || (static_cast<unsigned>(capability)&128U)==0)return false;
    if(object.kind==ObjectKind::kVectorPath || object.kind==ObjectKind::kTable || object.kind==ObjectKind::kSection)
        for(const auto& e:object.properties.entries)
            if(e.field_id==0x102U || (object.kind==ObjectKind::kSection && e.field_id==0x101U) || (std::holds_alternative<FillStyleValue>(e.value)&&std::holds_alternative<PatternFillV1>(std::get<FillStyleValue>(e.value))))
                if(schema_version!=3U || (static_cast<unsigned>(capability)&256U)==0)return false;
    if (object.kind == ObjectKind::kTable) return schema_version==3U && (static_cast<unsigned>(capability)&64U)!=0;
    if (object.kind == ObjectKind::kSection)
        return schema_version == 3U && (static_cast<unsigned>(capability) & 16U) != 0U;
    if (object.kind == ObjectKind::kRichText && object.kind_version == 3U)
        return schema_version==3U && (static_cast<unsigned>(capability)&6U)==6U;
    if (object.kind == ObjectKind::kRichText && object.kind_version == 2U)
        return schema_version>=3U && (static_cast<unsigned>(capability)&2U)!=0U;
    if (object.kind != ObjectKind::kShape || object.kind_version != 2U) return true;
    const auto* shape = std::get_if<ShapeContent>(&object.content);
    return shape == nullptr || shape->shape_kind != 3U ||
           ((schema_version == 2U || schema_version == 3U) && (static_cast<unsigned>(capability)&1U)!=0U);
}
#endif
}

#if defined(CANVAS_SEMANTIC_PROTOBUF)
std::optional<std::array<std::uint8_t, 32>> internal::snapshotDigest(
    const auditoryworks::axiom::v1::DocumentSnapshot& source, bool checkpoint) {
    return snapshotDigestImpl(source, checkpoint);
}
#endif

static CodecResult encodeSnapshot(const SemanticSnapshot& snapshot, SnapshotCapability capability, SemanticSnapshot* binding) {
#if !defined(CANVAS_SEMANTIC_PROTOBUF)
    (void)snapshot;
    (void)capability;(void)binding;
    return {SemanticError::kRuntimeUnavailable, {}};
#else
    if ((snapshot.schema_version == 4U) != snapshot.design_state.has_value())
        return {SemanticError::kUnsupportedVersion, {}};
    const auto sourceError = internal::preflightSnapshotSource(snapshot);
    if (sourceError != SemanticError::kNone) return {sourceError, {}};
    if (!supportedSnapshotVersion(snapshot.schema_version)) return {SemanticError::kUnsupportedVersion, {}};
    if (snapshot.objects.size() > 65535U) return {SemanticError::kLimitExceeded, {}};
    if (snapshot.document_id.isZero() || !capabilityProfile(snapshot,capability)) return {SemanticError::kInvalidSemanticValue, {}};
    if (snapshot.schema_version < 3U) {
        if (snapshot.manifest_present || snapshot.document_revision != 0U || !snapshot.recovery_frontier.empty() ||
            snapshot.digest_algorithm != 0U || !snapshot.document_digest.empty() ||
            !snapshot.capability_requirements.empty() || !snapshot.checkpoint_digest.empty()) {
            return {SemanticError::kInvalidSemanticValue, {}};
        }
    } else {
        if (!snapshot.manifest_present || !validateResourceManifest(snapshot.manifest) ||
            snapshot.manifest.schema_version != 1U || snapshot.recovery_frontier.empty() ||
            snapshot.digest_algorithm != 1U || (!binding && snapshot.document_digest.size() != 32U) ||
            snapshot.capability_requirements.empty() || (!binding && snapshot.checkpoint_digest.size() != 32U)) {
            return {SemanticError::kInvalidSemanticValue, {}};
        }
    }
    std::vector<const ObjectRecord*> objects;
    objects.reserve(snapshot.objects.size());
    for (const auto& object : snapshot.objects) objects.push_back(&object);
    std::sort(objects.begin(), objects.end(), [](const auto* lhs, const auto* rhs) {
        return lhs->id.bytes < rhs->id.bytes;
    });
    for (std::size_t i = 1; i < objects.size(); ++i)
        if (objects[i - 1U]->id == objects[i]->id) return {SemanticError::kDuplicateCanonicalKey, {}};
    auditoryworks::axiom::v1::DocumentSnapshot wire;
    wire.mutable_document_id()->set_value(std::string(
        reinterpret_cast<const char*>(snapshot.document_id.value().bytes.data()), snapshot.document_id.value().bytes.size()));
    wire.set_schema_version(snapshot.schema_version);
    if (snapshot.design_state && !internal::toProtobufDesignState(*snapshot.design_state, *wire.mutable_design_state()))
        return {SemanticError::kInvalidSemanticValue, {}};
    if (snapshot.background != foundation::DocumentBackground{})
        internal::toProtobufBackground(snapshot.background, *wire.mutable_background());
    std::size_t objectsBytes = 0;
    for (const auto* original : objects) {
        auto object = *original;
        if (!snapshotObjectSupported(snapshot.schema_version, capability, object)) {
            return {SemanticError::kUnsupportedVersion, {}};
        }
        if (!internal::normalizeObjectRecord(object) || !(snapshot.design_state ? internal::validateDesignObjectRecord(object) : internal::validateObjectRecord(object))) {
            return {SemanticError::kInvalidSemanticValue, {}};
        }
        auto* destination = wire.add_objects();
        if (!internal::toProtobufObjectRecord(object, *destination)) return {SemanticError::kInvalidSemanticValue, {}};
        std::size_t size = 0;
        const auto error = internal::measureSnapshotMessage(*destination, internal::kSnapshotEnvelopeBytes - objectsBytes, size);
        if (error != SemanticError::kNone) return {error, {}};
        if (size > internal::kSnapshotEnvelopeBytes - objectsBytes) return {SemanticError::kLimitExceeded, {}};
        objectsBytes += size;
    }
#if defined(AXIOM_SNAPSHOT_CAPTURE_TEST_HOOKS)
    internal::runSnapshotEncodingTestHook();
#endif
    if (snapshot.schema_version >= 3U) {
        if (!internal::toProtobufResourceManifest(snapshot.manifest, *wire.mutable_manifest())) {
            return {SemanticError::kInvalidSemanticValue, {}};
        }
        wire.set_document_revision(snapshot.document_revision);
        wire.set_recovery_frontier(std::string(snapshot.recovery_frontier.begin(), snapshot.recovery_frontier.end()));
        wire.set_digest_algorithm(snapshot.digest_algorithm);
        wire.set_document_digest(binding ? std::string(32, '\0') : std::string(snapshot.document_digest.begin(), snapshot.document_digest.end()));
        wire.set_capability_requirements(std::string(snapshot.capability_requirements.begin(), snapshot.capability_requirements.end()));
        wire.set_checkpoint_digest(binding ? std::string(32, '\0') : std::string(snapshot.checkpoint_digest.begin(), snapshot.checkpoint_digest.end()));
        std::size_t size = 0;
        const auto error = internal::measureSnapshotMessage(wire, internal::kSnapshotEnvelopeBytes, size);
        if (error != SemanticError::kNone) return {error, {}};
        const auto semantic = internal::snapshotDigest(wire, false);
        const auto checkpoint = internal::snapshotDigest(wire, true);
        if (!semantic || !checkpoint) return {SemanticError::kLimitExceeded, {}};
        const std::vector<std::uint8_t> semantic_bytes(semantic->begin(), semantic->end());
        const std::vector<std::uint8_t> checkpoint_bytes(checkpoint->begin(), checkpoint->end());
        if(binding) {
            wire.set_document_digest(std::string(semantic->begin(),semantic->end()));
            const auto bound_checkpoint=internal::snapshotDigest(wire,true);
            if (!bound_checkpoint) return {SemanticError::kLimitExceeded, {}};
            binding->document_digest=semantic_bytes;
            binding->checkpoint_digest.assign(bound_checkpoint->begin(),bound_checkpoint->end());
            wire.set_checkpoint_digest(std::string(bound_checkpoint->begin(),bound_checkpoint->end()));
        } else if (snapshot.document_digest != semantic_bytes || snapshot.checkpoint_digest != checkpoint_bytes) {
            return {SemanticError::kInvalidSemanticValue, {}};
        }
    }
    return internal::canonicalEncodeDocumentSnapshot(wire);
#endif
}

CodecResult SnapshotCodec::encode(const SemanticSnapshot& snapshot,SnapshotCapability capability) { return encodeSnapshot(snapshot,capability,nullptr); }
bool SnapshotCodec::populateRequirements(SemanticSnapshot& snapshot) {
#if defined(CANVAS_SEMANTIC_PROTOBUF)
    if (snapshot.schema_version == 4U) {
        if (internal::preflightSnapshotSource(snapshot) != SemanticError::kNone || !supportedDesignCheckpoint(snapshot)) return false;
    } else if (snapshot.schema_version != 3 || snapshot.design_state) return false;
    auditoryworks::axiom::v1::CapabilityRequirementsV1 requirements;
    for (const auto& name : requiredCapabilities(snapshotFeatures(snapshot))) requirements.add_required_ids(name);
    const auto encoded = internal::canonicalEncodeProto(requirements);
    if (!encoded.ok()) return false;
    snapshot.capability_requirements = encoded.bytes;
    return true;
#else
    (void)snapshot; return false;
#endif
}
bool SnapshotCodec::bindDigests(SemanticSnapshot& snapshot,SnapshotCapability capability) {
    if (snapshot.schema_version != 3 && snapshot.schema_version != 4) return false;
    SemanticSnapshot binding;
    if(!encodeSnapshot(snapshot,capability,&binding).ok())return false;
    snapshot.document_digest=std::move(binding.document_digest);
    snapshot.checkpoint_digest=std::move(binding.checkpoint_digest);return true;
}

SnapshotDecodeResult SnapshotCodec::decode(const std::vector<std::uint8_t>& bytes, SnapshotCapability capability) {
#if !defined(CANVAS_SEMANTIC_PROTOBUF)
    (void)bytes;
    (void)capability;
    return {SemanticError::kRuntimeUnavailable, std::nullopt};
#else
    const auto preflight = internal::preflightDocumentSnapshotV1(bytes);
    if (preflight != SemanticError::kNone) return {preflight, std::nullopt};
    auditoryworks::axiom::v1::DocumentSnapshot wire;
    const bool parsed = wire.ParseFromArray(bytes.data(), static_cast<int>(bytes.size()));
    if (!parsed) return {SemanticError::kMalformedWire, std::nullopt};
    if ((wire.schema_version() == 4U) != wire.has_design_state())
        return {SemanticError::kUnsupportedVersion, std::nullopt};
    if (wire.has_design_state()) {
        const auto ids = wire.design_state().document_identities_size();
        const auto count = wire.objects_size();
        const bool supportedSize = (count <= 2 && (ids == 1 || (ids >= 4 && ids <= 65535))) ||
            (count == 3 && (ids == 3 || ids == 14)) || (count == 4 && ids == 19);
        if (!supportedSize || !(static_cast<unsigned>(capability) & static_cast<unsigned>(SnapshotCapability::kDesignStateV1)))
            return {SemanticError::kUnsupportedVersion, std::nullopt};
    }
    if (!wire.has_document_id() || !wire.document_id().has_value() || wire.document_id().value().size() != 16U) {
        return {SemanticError::kInvalidSemanticValue, std::nullopt};
    }
    canvas::foundation::ObjectId raw_document_id;
    std::copy_n(wire.document_id().value().begin(), raw_document_id.bytes.size(), raw_document_id.bytes.begin());
    DocumentId document_id(raw_document_id);
    if (document_id.isZero()) return {SemanticError::kInvalidSemanticValue, std::nullopt};
    if (!supportedSnapshotVersion(wire.schema_version())) return {SemanticError::kUnsupportedVersion, std::nullopt};
    const bool has_extension = wire.has_manifest() || wire.has_document_revision() || wire.has_recovery_frontier() ||
        wire.has_digest_algorithm() || wire.has_document_digest() || wire.has_capability_requirements() || wire.has_checkpoint_digest() || wire.has_background();
    if (wire.schema_version() < 3U && has_extension) return {SemanticError::kInvalidSemanticValue, std::nullopt};
    if (wire.schema_version() >= 3U && (!wire.has_manifest() || !wire.has_document_revision() ||
        !wire.has_recovery_frontier() || !wire.has_digest_algorithm() || !wire.has_document_digest() ||
        !wire.has_capability_requirements() || !wire.has_checkpoint_digest() ||
        wire.document_digest().size() != 32U || wire.checkpoint_digest().size() != 32U ||
        wire.digest_algorithm() != 1U || wire.capability_requirements().empty() || wire.recovery_frontier().empty())) {
        return {SemanticError::kInvalidSemanticValue, std::nullopt};
    }
    SemanticSnapshot result;
    result.document_id = document_id;
    result.schema_version = wire.schema_version();
    if (wire.has_design_state() && !internal::fromProtobufDesignState(wire.design_state(), result.design_state.emplace()))
        return {SemanticError::kInvalidSemanticValue, std::nullopt};
    if (wire.has_background() &&
        (!internal::fromProtobufBackground(wire.background(), result.background) ||
         result.background == foundation::DocumentBackground{}))
        return {SemanticError::kInvalidSemanticValue, std::nullopt};
    result.manifest_present = wire.has_manifest();
    if (result.manifest_present && !internal::fromProtobufResourceManifest(wire.manifest(), result.manifest)) {
        return {SemanticError::kInvalidSemanticValue, std::nullopt};
    }
    if (wire.schema_version() >= 3U) {
        result.document_revision = wire.document_revision();
        result.recovery_frontier.assign(wire.recovery_frontier().begin(), wire.recovery_frontier().end());
        result.digest_algorithm = wire.digest_algorithm();
        result.document_digest.assign(wire.document_digest().begin(), wire.document_digest().end());
        result.capability_requirements.assign(wire.capability_requirements().begin(), wire.capability_requirements().end());
        result.checkpoint_digest.assign(wire.checkpoint_digest().begin(), wire.checkpoint_digest().end());
        const auto semantic = internal::snapshotDigest(wire, false);
        const auto checkpoint = internal::snapshotDigest(wire, true);
        if (!semantic || !checkpoint || !std::equal(semantic->begin(), semantic->end(), result.document_digest.begin()) ||
            !std::equal(checkpoint->begin(), checkpoint->end(), result.checkpoint_digest.begin())) {
            return {SemanticError::kInvalidSemanticValue, std::nullopt};
        }
    }
    result.objects.reserve(static_cast<std::size_t>(wire.objects_size()));
    for (const auto& object : wire.objects()) {
        ObjectRecord mapped;
        if (!internal::fromProtobufObjectRecord(object, mapped)) return {SemanticError::kInvalidSemanticValue, std::nullopt};
        if (!snapshotObjectSupported(result.schema_version, capability, mapped)) {
            return {SemanticError::kUnsupportedVersion, std::nullopt};
        }
        if (!internal::normalizeObjectRecord(mapped) || !(result.design_state ? internal::validateDesignObjectRecord(mapped) : internal::validateObjectRecord(mapped))) {
            return {SemanticError::kInvalidSemanticValue, std::nullopt};
        }
        result.objects.push_back(std::move(mapped));
    }
    std::sort(result.objects.begin(), result.objects.end(), [](const ObjectRecord& lhs, const ObjectRecord& rhs) {
        return lhs.id.bytes < rhs.id.bytes;
    });
    for (std::size_t i = 1; i < result.objects.size(); ++i) {
        if (result.objects[i - 1U].id == result.objects[i].id) return {SemanticError::kDuplicateCanonicalKey, std::nullopt};
    }
    if(!capabilityProfile(result,capability))return {SemanticError::kUnsupportedVersion,std::nullopt};
    if (result.design_state) {
        const auto canonical = encode(result, capability);
        if (!canonical.ok() || canonical.bytes != bytes) return {SemanticError::kInvalidSemanticValue, std::nullopt};
    }
    return {SemanticError::kNone, std::move(result)};
#endif
}

} // namespace canvas::semantic
