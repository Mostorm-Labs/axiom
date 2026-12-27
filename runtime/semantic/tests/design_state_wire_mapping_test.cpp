#include "../src/protobuf_object_mapping.hpp"
#include "../src/snapshot_digest_internal.hpp"
#include "../src/design_reference_preflight.hpp"
#include "../src/design_identity_digest.hpp"
#include "../src/design_identity_preflight.hpp"
#include "../src/design_identity_copy_preflight.hpp"
#include "../src/object_store_mutator.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/operation_engine.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include "auditoryworks/axiom/v1/design_state.pb.h"
#include "auditoryworks/axiom/v1/design_value.pb.h"
#include "auditoryworks/axiom/v1/snapshot.pb.h"
#include "auditoryworks/axiom/v1/operation.pb.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace p = auditoryworks::axiom::v1;
using namespace canvas::semantic;

bool scopedCopyChecksActualOccurrence() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    TextStyle style; style.font_resource_id = ResourceId{id(20)}; style.font_size = 12;
    style.weight = 400; style.color = {0, 0, 0, 1};
    RichTextContent text;
    text.document.paragraphs = {{id(5), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"a", style}}}};
    ObjectRecord source;
    source.id = id(7); source.kind = ObjectKind::kRichText; source.kind_version = 1;
    source.placement.order_key = OrderKey({1}); source.content = text;
    DesignStateV1 state;
    state.definitions = {{id(6), 1, source.id, {source}}};
    IdentityRecord original;
    original.key = {IdentityScope::kParagraph, id(5), id(7),
        TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt}};
    original.origin.creation_operation = OperationId{id(11)};
    original.origin.initial_role = IdentityRole::kParagraph; original.role = IdentityRole::kParagraph;
    state.scoped_identities = {original};
    ObjectRecord instance;
    instance.id = id(8); instance.kind = ObjectKind::kComponentInstance; instance.kind_version = 1;
    instance.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 content;
    content.definition_id = id(6); content.mappings = {{{{id(6), id(7)}}, id(9)}};
    instance.content = content;
    auto sibling = instance; sibling.id = id(12); sibling.placement.order_key = OrderKey({2});
    std::get<ComponentInstanceContentV1>(sibling.content).mappings[0].materialized_id = id(13);
    const std::vector<ObjectRecord> live{instance, sibling};
    ObjectRecord copied = source; copied.id = id(9);
    IdentityRecord destination = original;
    destination.key.owner = copied.id; destination.origin.creation_operation = OperationId{id(10)};
    destination.origin.copy_source = IdentityCopySource{original.key, instance.id, SourcePath{{id(6), id(7)}}, std::nullopt};
    const auto digest = designIdentityCopyDigest(DocumentId{id(1)}, *destination.origin.copy_source,
                                                 IdentityRole::kParagraph, &source, nullptr);
    if (!digest) return false;
    destination.origin.copy_source->source_preimage_digest = digest;
    using I = IdentityCopyIssue;
    const auto check = [&](const IdentityRecord& value, const DesignStateV1& graph,
                           std::span<const ObjectRecord> objects, DocumentId document) {
        return preflightScopedIdentityCopy(document, OperationId{id(10)}, value, graph, objects, copied);
    };
    if (check(destination, state, live, DocumentId{id(1)}) != I::kNeedsFinalValidation) return false;
    auto fake = destination; (*fake.origin.copy_source->source_preimage_digest)[0] ^= 1;
    if (check(fake, state, live, DocumentId{id(1)}) != I::kDigest) return false;
    if (check(destination, state, live, DocumentId{id(2)}) != I::kDigest) return false;
    fake = destination; fake.origin.copy_source->outer_instance = sibling.id;
    if (check(fake, state, live, DocumentId{id(1)}) != I::kMapping) return false;
    fake = destination; fake.origin.copy_source->source_path[0].source_object_id = id(21);
    if (check(fake, state, live, DocumentId{id(1)}) != I::kMapping) return false;
    auto missing = state; missing.scoped_identities.clear();
    if (check(destination, missing, live, DocumentId{id(1)}) != I::kSource) return false;
    missing = state; missing.scoped_identities[0].retired_by = OperationId{id(14)};
    if (check(destination, missing, live, DocumentId{id(1)}) != I::kSource) return false;
    fake = destination; fake.key.id = id(21);
    if (check(fake, state, live, DocumentId{id(1)}) != I::kSource) return false;
    return state.scoped_identities == std::vector<IdentityRecord>{original} &&
        live == std::vector<ObjectRecord>{instance, sibling} && copied.id == id(9);
}

bool identityCopyDigestVector() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    IdentityCopySource source{{IdentityScope::kDocument, id(2), std::nullopt, std::nullopt}, id(8),
                              SourcePath{{id(6), id(7)}}, std::nullopt};
    DesignStateV1 state;
    state.ranges = {{id(2), {id(3), id(5), 0, EndpointAffinity::kBefore},
                             {id(4), id(5), 1, EndpointAffinity::kBefore}}};
    const auto digest = designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kRange, nullptr, &state);
    if (!digest) return false;
    const char* digits = "0123456789abcdef";
    std::string hex;
    for (const auto byte : *digest) { hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]); }
    // Independently framed using locked protoc --encode and Python hashlib.
    if (hex != "2ab7cbb7446bd204b8582cbe4b80bc4fbbd1198e337f7dc2c7eeedbcf076dfb2") return false;
    if (designIdentityCopyDigest(DocumentId{id(9)}, source, IdentityRole::kRange, nullptr, &state) == digest)
        return false;
    auto other = source; other.outer_instance = id(9);
    if (designIdentityCopyDigest(DocumentId{id(1)}, other, IdentityRole::kRange, nullptr, &state) == digest)
        return false;
    other = source; other.source_path[0].source_object_id = id(10);
    if (designIdentityCopyDigest(DocumentId{id(1)}, other, IdentityRole::kRange, nullptr, &state) == digest)
        return false;
    if (designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kBinding, nullptr, &state)) return false;
    auto changed = state; changed.ranges[0].end.scalar_offset = 2;
    if (designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kRange, nullptr, &changed) == digest)
        return false;
    changed.ranges.push_back(changed.ranges.front());
    if (designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kRange, nullptr, &changed)) return false;
    TextStyle style; style.font_resource_id = ResourceId{id(9)}; style.font_size = 12;
    style.weight = 400; style.color = {0, 0, 0, 1};
    RichTextContent text;
    text.document.paragraphs = {{id(5), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"a", style}}}};
    ObjectRecord object;
    object.id = id(7); object.kind = ObjectKind::kRichText; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = text;
    source.source = {IdentityScope::kParagraph, id(5), object.id,
                     TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt}};
    const auto scoped = designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kParagraph, &object, nullptr);
    if (!scoped) return false;
    auto changedObject = object; changedObject.transform.tx = 1;
    if (designIdentityCopyDigest(DocumentId{id(1)}, source, IdentityRole::kParagraph, &changedObject, nullptr) == scoped)
        return false;
    other = source; other.source.id = id(11);
    if (designIdentityCopyDigest(DocumentId{id(1)}, other, IdentityRole::kParagraph, &object, nullptr)) return false;
    other = source; other.source_path[0].source_object_id = id(10);
    if (designIdentityCopyDigest(DocumentId{id(1)}, other, IdentityRole::kParagraph, &object, nullptr)) return false;
    return true;
}

bool identityLedgerCodecRoundTrip(Operation envelope) {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    auto& state = *std::get<EditDesignStateOpV1>(envelope.payload).after;
    IdentityRecord variable;
    variable.key = {IdentityScope::kDocument, id(21), std::nullopt, std::nullopt};
    variable.origin.creation_operation = OperationId{id(401)};
    variable.origin.initial_role = IdentityRole::kVariable; variable.role = IdentityRole::kVariable;
    auto retired = variable;
    retired.key.id = id(22); retired.origin.initial_role = IdentityRole::kBinding; retired.role = IdentityRole::kBinding;
    retired.retired_by = OperationId{id(402)};
    auto adopted = variable;
    adopted.key.id = id(23); adopted.origin.initial_role = IdentityRole::kMode; adopted.role = IdentityRole::kMode;
    adopted.origin.kind = IdentityOriginKind::kAdopted; adopted.origin.creation_operation.reset();
    adopted.origin.adoption_basis = std::array<std::uint8_t, 32>{2};
    IdentityRecord row;
    row.key = {IdentityScope::kTableRow, id(30), id(31), std::nullopt};
    row.origin.creation_operation = OperationId{id(401)};
    row.origin.initial_role = IdentityRole::kTableRow; row.role = IdentityRole::kTableRow;
    auto copied = row;
    copied.key.owner = id(32);
    copied.origin.copy_source = IdentityCopySource{row.key, id(33), SourcePath{{id(34), id(35)}},
                                                    std::array<std::uint8_t, 32>{1}};
    state.document_identities = {adopted, retired, variable};
    state.scoped_identities = {copied, row};
    const auto encoded = SemanticCodec::encodeProtobufOperation(envelope);
    if (!encoded.ok()) return false;
    const auto decoded = SemanticCodec::decodeProtobufOperation(encoded.bytes);
    if (!decoded.ok()) return false;
    const auto& read = *std::get<EditDesignStateOpV1>(decoded.operation.payload).after;
    if (read.document_identities != std::vector<IdentityRecord>{variable, retired, adopted} ||
        read.scoped_identities != std::vector<IdentityRecord>{row, copied} ||
        SemanticCodec::encodeProtobufOperation(decoded.operation).bytes != encoded.bytes) return false;
    // The codec preserves the ledger but does not authenticate a snapshot or
    // restore accepted History. Exercise transition guards on decoded values
    // without treating the decoded operation as an accepted document.
    AppliedOperationLedger emptyHistory;
    const OperationId next{id(403)};
    auto nextLedger = read.document_identities;
    auto fresh = variable;
    fresh.key.id = id(24); fresh.origin.creation_operation = next;
    nextLedger.push_back(fresh);
    if (preflightIdentityTransition(envelope.document_id, next, read.document_identities, nextLedger, emptyHistory).issue !=
        IdentityPreflightIssue::kNeedsFinalValidation) return false;
    auto reused = read.document_identities;
    reused[1].retired_by.reset(); reused[1].origin.creation_operation = next;
    if (preflightIdentityTransition(envelope.document_id, next, read.document_identities, reused, emptyHistory).issue !=
        IdentityPreflightIssue::kOriginChanged) return false;
    reused = read.document_identities;
    reused[1].retired_by.reset();
    if (preflightIdentityTransition(envelope.document_id, next, read.document_identities, reused, emptyHistory).issue !=
        IdentityPreflightIssue::kMissingWitness) return false;
    auto lost = read.document_identities;
    lost.erase(lost.begin() + 1);
    if (preflightIdentityTransition(envelope.document_id, next, read.document_identities, lost, emptyHistory).issue !=
        IdentityPreflightIssue::kLedgerLoss) return false;
    auto duplicate = envelope;
    std::get<EditDesignStateOpV1>(duplicate.payload).after->scoped_identities.push_back(row);
    if (SemanticCodec::encodeProtobufOperation(duplicate).ok()) return false;
    p::Operation wire;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* wireState = wire.mutable_payload()->mutable_edit_design_state()->mutable_after();
    wireState->mutable_scoped_identities()->SwapElements(0, 1);
    std::string bytes;
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* copy = wire.mutable_payload()->mutable_edit_design_state()->mutable_after()
        ->mutable_scoped_identities(1)->mutable_origin()->mutable_copy_source();
    copy->set_source_preimage_digest(std::string(33, 'x'));
    if (!wire.SerializeToString(&bytes) ||
        SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).error != SemanticError::kLimitExceeded) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    wire.mutable_payload()->mutable_edit_design_state()->mutable_after()->mutable_document_identities(0)
        ->set_role(static_cast<p::DesignIdentityRole>(257));
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    ReferenceObjectStore store;
    AppliedOperationLedger ledger;
    return OperationEngine{}.prepare(decoded.operation, {store, ledger}).disposition == PrepareDisposition::kRejected;
}

bool textWitnessCodecRoundTrip(Operation envelope) {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    auto& design = std::get<EditDesignStateOpV1>(envelope.payload);
    DesignTextTransitionV1 first;
    first.owner = {id(301), std::nullopt, TextContainer{TextContainerKind::kTextObject, std::nullopt, std::nullopt}};
    first.delta.delta_version = 2;
    first.delta.expected_state_digest.assign(32, 7);
    first.delta.steps = {DeleteTextStep{id(302), 2, 1}, DeleteTextStep{id(302), 0, 1}};
    TextRange range{id(303), {id(304), id(302), 2, EndpointAffinity::kBefore},
                             {id(305), id(302), 3, EndpointAffinity::kAfter}};
    auto repaired = range;
    repaired.start.scalar_offset = 1; repaired.end.scalar_offset = 2;
    first.repairs = {{0, range.range_id, DesignTextRepairAction::kRepairAffected, range, repaired}};
    auto second = first;
    second.owner = {id(311), id(310), TextContainer{TextContainerKind::kTableCell, id(312), id(313)}};
    second.delta.steps = {MergeParagraphStep{id(302), id(306)}};
    auto boundaryRange = range;
    boundaryRange.end.paragraph_id = id(306); boundaryRange.end.scalar_offset = 0;
    second.repairs = {{0, range.range_id, DesignTextRepairAction::kClearAffected, boundaryRange, std::nullopt}};
    design.text_transitions = {second, first}; // writer sorts containers, not steps
    design.inverse_of_operation_id = OperationId{id(320)};
    const auto encoded = SemanticCodec::encodeProtobufOperation(envelope);
    if (!encoded.ok()) return false;
    const auto decoded = SemanticCodec::decodeProtobufOperation(encoded.bytes);
    if (!decoded.ok()) return false;
    const auto& restored = std::get<EditDesignStateOpV1>(decoded.operation.payload);
    if (restored.text_transitions != std::vector<DesignTextTransitionV1>{first, second} ||
        restored.inverse_of_operation_id != design.inverse_of_operation_id ||
        SemanticCodec::encodeProtobufOperation(decoded.operation).bytes != encoded.bytes) return false;
    auto duplicate = envelope;
    std::get<EditDesignStateOpV1>(duplicate.payload).text_transitions.push_back(first);
    if (SemanticCodec::encodeProtobufOperation(duplicate).ok()) return false;
    auto duplicateRepair = envelope;
    std::get<EditDesignStateOpV1>(duplicateRepair.payload).text_transitions[1].repairs.push_back(first.repairs[0]);
    if (SemanticCodec::encodeProtobufOperation(duplicateRepair).ok()) return false;
    auto invalidRepair = envelope;
    std::get<EditDesignStateOpV1>(invalidRepair.payload).text_transitions[1].repairs[0].action =
        DesignTextRepairAction::kClearAffected; // clear may not carry an after-image
    if (SemanticCodec::encodeProtobufOperation(invalidRepair).ok()) return false;
    ObjectRecord textObject;
    textObject.id = first.owner.object_id; textObject.kind = ObjectKind::kRichText; textObject.kind_version = 1;
    textObject.placement.order_key = OrderKey({3});
    TextStyle textStyle;
    textStyle.font_resource_id = ResourceId{id(350)}; textStyle.font_size = 12;
    textStyle.weight = 400; textStyle.color = {0, 0, 0, 1};
    RichTextContent text;
    text.document.paragraphs = {{id(302), {ParagraphAlignment::kLeft, 1, 0, 0}, {{"aaa", textStyle}}}};
    textObject.content = text;
    auto guarded = envelope;
    std::get<EditDesignStateOpV1>(guarded.payload).objects.push_back({textObject.id, textObject, textObject});
    const auto guardedBytes = SemanticCodec::encodeProtobufOperation(guarded);
    if (!guardedBytes.ok() || !SemanticCodec::decodeProtobufOperation(guardedBytes.bytes).ok()) return false;
    auto noWitness = guarded;
    std::get<EditDesignStateOpV1>(noWitness.payload).text_transitions[1].owner.object_id = id(399);
    std::get<EditDesignStateOpV1>(noWitness.payload).inverse_of_operation_id.reset();
    if (SemanticCodec::encodeProtobufOperation(noWitness).ok()) return false;
    auto noChange = guarded;
    auto& noChangeDesign = std::get<EditDesignStateOpV1>(noChange.payload);
    noChangeDesign.before = noChangeDesign.after;
    noChangeDesign.objects = {{textObject.id, textObject, textObject}};
    if (SemanticCodec::encodeProtobufOperation(noChange).ok()) return false;
    ReferenceObjectStore store;
    AppliedOperationLedger ledger;
    if (OperationEngine{}.prepare(decoded.operation, {store, ledger}).disposition != PrepareDisposition::kRejected)
        return false;
    p::Operation wire;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* transition = wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions();
    transition->SwapElements(0, 1);
    std::string bytes;
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* repair = wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions(0)->mutable_repairs(0);
    repair->clear_before();
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions(0)->mutable_repairs(0)
        ->set_action(static_cast<p::DesignTextRepairAction>(257));
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* delta = wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions(0)->mutable_delta();
    const auto firstStep = delta->steps(0);
    while (delta->steps_size() <= 4096) *delta->add_steps() = firstStep;
    if (!wire.SerializeToString(&bytes) ||
        SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).error != SemanticError::kLimitExceeded) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    for (int i = 0; i < 2; ++i) {
        delta = wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions(i)->mutable_delta();
        const auto step = delta->steps(0);
        while (delta->steps_size() < 2049) *delta->add_steps() = step;
    }
    if (!wire.SerializeToString(&bytes) ||
        SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).error != SemanticError::kLimitExceeded) return false;
    if (!wire.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return false;
    auto* owner = wire.mutable_payload()->mutable_edit_design_state()->mutable_text_transitions(0)->mutable_owner();
    owner->GetReflection()->MutableUnknownFields(owner)->AddVarint(99, 1);
    if (!wire.SerializeToString(&bytes) || SemanticCodec::decodeProtobufOperation({bytes.begin(), bytes.end()}).ok()) return false;
    return true;
}

bool componentCodecRoundTrip() {
    const auto id = [](unsigned value) { return ObjectId::fromUint64(value); };
    ObjectRecord root;
    root.id = id(11); root.kind = ObjectKind::kGroup; root.kind_version = 1;
    root.placement.order_key = OrderKey({1}); root.content = GroupContent{};
    ObjectRecord nested;
    nested.id = id(12); nested.kind = ObjectKind::kComponentInstance; nested.kind_version = 1;
    nested.placement.parent_id = root.id; nested.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 inner;
    inner.definition_id = id(2);
    inner.mappings = {{{{id(2), id(21)}}, id(31)}};
    nested.content = inner;
    auto nestedAgain = nested;
    nestedAgain.id = id(13); nestedAgain.placement.order_key = OrderKey({2});
    std::get<ComponentInstanceContentV1>(nestedAgain.content).mappings[0].materialized_id = id(32);
    ObjectRecord shape;
    shape.id = id(21); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
    shape.placement.order_key = OrderKey({1}); shape.content = ShapeContent{1, 10, 10};
    const PropertyValue inherited = FillStyleValue{SolidFill{{1, 0, 0, 1}}};
    shape.properties.entries = {{0x100U, inherited}};
    DesignStateV1 state;
    state.definitions = {{id(1), 1, root.id, {root, nested, nestedAgain}}, {id(2), 1, shape.id, {shape}}};
    ObjectRecord outer;
    outer.id = id(100); outer.kind = ObjectKind::kComponentInstance; outer.kind_version = 1;
    outer.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 instance;
    instance.definition_id = id(1);
    instance.mappings = {{{{id(1), id(11)}}, id(101)}, {{{id(1), id(12)}}, id(102)},
        {{{id(1), id(12)}, {id(2), id(21)}}, id(103)}, {{{id(1), id(13)}}, id(104)},
        {{{id(1), id(13)}, {id(2), id(21)}}, id(105)}};
    DesignTarget target;
    target.object_id = outer.id; target.instance_source = SourcePath{{id(1), id(12)}, {id(2), id(21)}};
    target.kind = DesignTargetKind::kProperty; target.property_field_id = 0x100U;
    InstanceOverride equal;
    equal.override_id = id(150); equal.target = target; equal.action = InstanceOverrideAction::kSetValue;
    equal.value = inherited;
    InstanceOverride mask;
    mask.override_id = id(151); mask.action = InstanceOverrideAction::kMaskChild;
    mask.masked_child = SourcePath{{id(1), id(13)}};
    instance.overrides = {equal, mask};
    outer.content = instance;
    const std::vector<ObjectRecord> live{outer};
    if (internal::preflightDesignReferences(state, live, ResourceManifest{}).issue !=
        internal::DesignReferenceIssue::kNeedsFinalValidation) return false;
    EditDesignStateOpV1 design;
    design.after = state;
    design.objects = {{outer.id, std::nullopt, outer}};
    Operation op{OperationId{id(200)}, DocumentId{id(201)}, 1, 1, design};
    const auto bytes = SemanticCodec::encodeProtobufOperation(op);
    if (!bytes.ok()) return false;
    const auto decoded = SemanticCodec::decodeProtobufOperation(bytes.bytes);
    if (!decoded.ok()) return false;
    const auto& read = std::get<EditDesignStateOpV1>(decoded.operation.payload);
    if (!read.after || read.objects.size() != 1 || !read.objects[0].after) return false;
    const auto& restored = std::get<ComponentInstanceContentV1>(read.objects[0].after->content);
    if (restored.mappings != instance.mappings || restored.overrides != instance.overrides) return false;
    auto clear = op;
    auto& clearInstance = std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(clear.payload).objects[0].after->content);
    clearInstance.overrides.erase(clearInstance.overrides.begin());
    const auto noOverride = SemanticCodec::encodeProtobufOperation(clear);
    if (!noOverride.ok() || noOverride.bytes == bytes.bytes) return false;
    const auto clearedRead = SemanticCodec::decodeProtobufOperation(noOverride.bytes);
    if (!clearedRead.ok() || std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(clearedRead.operation.payload).objects[0].after->content).overrides !=
        std::vector<InstanceOverride>{mask}) return false;
    auto permuted = op;
    auto& permutedInstance = std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(permuted.payload).objects[0].after->content);
    std::reverse(permutedInstance.mappings.begin(), permutedInstance.mappings.end());
    std::reverse(permutedInstance.overrides.begin(), permutedInstance.overrides.end());
    if (SemanticCodec::encodeProtobufOperation(permuted).bytes != bytes.bytes) return false;
    permutedInstance.mappings.push_back(permutedInstance.mappings.front());
    if (SemanticCodec::encodeProtobufOperation(permuted).ok()) return false;
    p::Operation raw;
    if (!raw.ParseFromArray(bytes.bytes.data(), static_cast<int>(bytes.bytes.size()))) return false;
    auto* rawInstance = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()
        ->mutable_content()->mutable_component_instance();
    rawInstance->mutable_mappings()->SwapElements(0, 1);
    std::string rawBytes;
    if (!raw.SerializeToString(&rawBytes) ||
        SemanticCodec::decodeProtobufOperation({rawBytes.begin(), rawBytes.end()}).ok()) return false;
    if (!raw.ParseFromArray(bytes.bytes.data(), static_cast<int>(bytes.bytes.size()))) return false;
    rawInstance = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()
        ->mutable_content()->mutable_component_instance();
    *rawInstance->add_mappings() = rawInstance->mappings(0);
    if (!raw.SerializeToString(&rawBytes) ||
        SemanticCodec::decodeProtobufOperation({rawBytes.begin(), rawBytes.end()}).ok()) return false;
    auto missing = op;
    auto& missingInstance = std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(missing.payload).objects[0].after->content);
    missingInstance.mappings.pop_back();
    const auto missingBytes = SemanticCodec::encodeProtobufOperation(missing);
    if (!missingBytes.ok()) return false;
    const auto missingRead = SemanticCodec::decodeProtobufOperation(missingBytes.bytes);
    if (!missingRead.ok()) return false;
    const auto& missingDesign = std::get<EditDesignStateOpV1>(missingRead.operation.payload);
    if (!missingDesign.after || !missingDesign.objects[0].after) return false;
    const std::vector<ObjectRecord> missingLive{*missingDesign.objects[0].after};
    return internal::preflightDesignReferences(*missingDesign.after, missingLive, ResourceManifest{}).issue ==
        internal::DesignReferenceIssue::kGraph;
}

bool styledComponentInverseBudget() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct History final : AppliedOperationView {
        Operation value;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            if (key == value.id) return AppliedOperationEntry{value, std::nullopt};
            return std::nullopt;
        }
    } history;
    const OperationId created{id(810)}, undo{id(811)}, clearId{id(812)};
    const auto record = [&](unsigned n, IdentityRole role) {
        IdentityRecord r; r.key.id = id(n); r.role = role; r.origin.initial_role = role;
        r.origin.creation_operation = created; return r;
    };
    ObjectRecord source;
    source.id = id(11); source.kind = ObjectKind::kShape; source.kind_version = 1;
    source.placement.order_key = OrderKey({1}); source.content = ShapeContent{1, 10, 10};
    source.properties.entries = {{3, PropertyValue{0.5F}},
        {0x100U, PropertyValue{FillStyleValue{SolidFill{{0.2F, 0.3F, 0.4F, 1.0F}}}}}};
    const SourcePath path{{id(1), source.id}};
    ComponentInstanceContentV1 instance;
    instance.definition_id = id(1); instance.mappings = {{path, id(101)}};
    DesignTarget target; target.object_id = id(100); target.instance_source = path;
    target.kind = DesignTargetKind::kProperty; target.property_field_id = 3;
    InstanceOverride opacity;
    opacity.override_id = id(102); opacity.target = target; opacity.action = InstanceOverrideAction::kSetValue;
    opacity.value = PropertyValue{0.0F};
    auto fill = opacity; fill.override_id = id(103); fill.target->property_field_id = 0x100U;
    fill.value = PropertyValue{FillStyleValue{NoFill{}}};
    instance.overrides = {opacity, fill};
    ObjectRecord root;
    root.id = id(100); root.kind = ObjectKind::kComponentInstance; root.kind_version = 1;
    root.placement.order_key = OrderKey({1}); root.content = instance;
    auto mapping = record(101, IdentityRole::kMaterialized);
    mapping.origin.initial_owner = root.id; mapping.current_owner = root.id;
    mapping.origin.initial_path = path; mapping.current_path = path;
    DesignStateV1 state;
    state.definitions = {{id(1), 1, source.id, {source}}};
    state.document_identities = {record(1, IdentityRole::kDefinition), record(11, IdentityRole::kSourceObject),
        record(100, IdentityRole::kInstance), mapping, record(102, IdentityRole::kInstanceOverride),
        record(103, IdentityRole::kInstanceOverride)};
    EditDesignStateOpV1 edit; edit.after = state; edit.objects = {{root.id, std::nullopt, root}};
    Operation forward{created, DocumentId{id(800)}, 1, 1, edit};
    ReferenceObjectStore empty;
    StagedObjectView after(empty); after.stageDesignState(state);
    if (!after.stageCreate(root)) return false;
    const auto budget = prepareDesignHistoryInverseBudget(forward, empty, after);
    history.value = forward; // Fixture, not an accepted Runtime commit.
    const auto candidate = constructAcceptedIdentityInverse(forward, after, undo, history);
    if (budget.issue != DesignHistoryInverseBudgetIssue::kReady || !candidate) return false;
    const auto actual = SemanticCodec::measureProtobufOperation(*candidate);
    if (!actual.ok() || actual.bytes != budget.inverse_wire_bytes) return false;
    auto clearedRoot = root;
    std::get<ComponentInstanceContentV1>(clearedRoot.content).overrides.clear();
    auto clearedState = state;
    clearedState.document_identities[4].retired_by = clearId;
    clearedState.document_identities[5].retired_by = clearId;
    EditDesignStateOpV1 clear;
    clear.before = state; clear.after = clearedState; clear.objects = {{root.id, root, clearedRoot}};
    Operation clearOperation{clearId, forward.document_id, 1, 1, clear};
    ReferenceObjectStore beforeClear;
    if (!ObjectStoreMutator::insertFresh(beforeClear, root)) return false;
    std::optional<DesignStateV1> installed{state}; ObjectStoreMutator::swapDesignState(beforeClear, installed);
    StagedObjectView afterClear(beforeClear); afterClear.stageDesignState(clearedState);
    if (!afterClear.stageReplace(clearedRoot)) return false;
    const auto clearBudget = prepareDesignHistoryInverseBudget(clearOperation, beforeClear, afterClear);
    history.value = clearOperation;
    const auto clearInverse = constructAcceptedIdentityInverse(clearOperation, afterClear, undo, history);
    if (clearBudget.issue != DesignHistoryInverseBudgetIssue::kReady || !clearInverse) return false;
    const auto clearActual = SemanticCodec::measureProtobufOperation(*clearInverse);
    if (!clearActual.ok() || clearActual.bytes != clearBudget.inverse_wire_bytes) return false;
    auto bad = forward;
    auto& badSource = std::get<EditDesignStateOpV1>(bad.payload).after->definitions[0].source_objects[0];
    badSource.properties.entries[1].value = FillStyleValue{PatternFillV1{}};
    StagedObjectView badAfter(empty); badAfter.stageDesignState(std::get<EditDesignStateOpV1>(bad.payload).after);
    if (!badAfter.stageCreate(root) || prepareDesignHistoryInverseBudget(bad, empty, badAfter).issue !=
        DesignHistoryInverseBudgetIssue::kUnsupported) return false;
    bad = forward;
    auto& badOverride = std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(bad.payload).objects[0].after->content).overrides[0];
    badOverride.target->instance_source->resize(34);
    StagedObjectView longPath(empty); longPath.stageDesignState(state);
    if (!longPath.stageCreate(*std::get<EditDesignStateOpV1>(bad.payload).objects[0].after) ||
        prepareDesignHistoryInverseBudget(bad, empty, longPath).issue != DesignHistoryInverseBudgetIssue::kSourceLimit)
        return false;
    bad = forward;
    auto& wrongValue = std::get<ComponentInstanceContentV1>(
        std::get<EditDesignStateOpV1>(bad.payload).objects[0].after->content).overrides[0];
    wrongValue.value = PropertyValue{true};
    if (prepareDesignHistoryInverseBudget(bad, empty, after).issue != DesignHistoryInverseBudgetIssue::kUnsupported)
        return false;
    bad = forward;
    auto& invalidOpacity = std::get<EditDesignStateOpV1>(bad.payload).after->definitions[0].source_objects[0];
    invalidOpacity.properties.entries[0].value = PropertyValue{1.5F};
    if (prepareDesignHistoryInverseBudget(bad, empty, after).issue != DesignHistoryInverseBudgetIssue::kUnsupported)
        return false;
    return empty.size() == 0 && !empty.designState() && after.size() == 1 && beforeClear.size() == 1;
}

bool historyInverseBudgetMatchesMeasuredCandidate() {
    using namespace canvas::semantic::internal;
    const auto id = [](unsigned n) { return ObjectId::fromUint64(n); };
    struct TestHistory final : AppliedOperationView {
        Operation operation;
        std::optional<AppliedOperationEntry> find(const OperationId& key) const override {
            if (key == operation.id) return AppliedOperationEntry{operation, std::nullopt};
            return std::nullopt;
        }
    } history;
    const OperationId forwardId{id(600)}, inverseId{id(601)};
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 20}; frame.height = {DesignSizing::kFixed, 20};
    frame.main_align = DesignAlign::kStart; frame.cross_align = DesignAlign::kStart;
    ObjectRecord object;
    object.id = id(602); object.kind = ObjectKind::kFrame; object.kind_version = 1;
    object.placement.order_key = OrderKey({1}); object.content = frame;
    IdentityRecord identity;
    identity.key = {IdentityScope::kDocument, object.id, {}, {}};
    identity.role = IdentityRole::kObject; identity.origin.initial_role = identity.role;
    identity.origin.creation_operation = forwardId;
    DesignStateV1 state;
    state.document_identities = {identity};
    EditDesignStateOpV1 edit;
    edit.after = state; edit.objects = {{object.id, std::nullopt, object}};
    Operation forward{forwardId, DocumentId{id(603)}, 1, 1, edit};
    ReferenceObjectStore before;
    StagedObjectView after(before);
    after.stageDesignState(state);
    if (!after.stageCreate(object)) return false;
    const auto budget = prepareDesignHistoryInverseBudget(forward, before, after);
    if (budget.issue != DesignHistoryInverseBudgetIssue::kReady || !budget.bounded_work_units) return false;
    history.operation = forward; // Fixture only; this is not production acceptance.
    const auto inverse = constructAcceptedIdentityInverse(forward, after, inverseId, history);
    if (!inverse) return false;
    const auto measured = SemanticCodec::measureProtobufOperation(*inverse);
    if (!measured.ok() || budget.inverse_wire_bytes < measured.bytes) return false;
    auto presentForward = forward;
    std::get<EditDesignStateOpV1>(presentForward.payload).before = DesignStateV1{};
    StagedObjectView presentBefore(before);
    presentBefore.stageDesignState(DesignStateV1{});
    const auto presentBudget = prepareDesignHistoryInverseBudget(presentForward, presentBefore, after);
    history.operation = presentForward;
    const auto presentInverse = constructAcceptedIdentityInverse(presentForward, after, inverseId, history);
    if (presentBudget.issue != DesignHistoryInverseBudgetIssue::kReady || !presentInverse) return false;
    const auto presentMeasure = SemanticCodec::measureProtobufOperation(*presentInverse);
    if (!presentMeasure.ok() || presentBudget.inverse_wire_bytes < presentMeasure.bytes) return false;
    ReferenceObjectStore legacyBefore;
    ObjectRecord old;
    old.id = id(599); old.kind = ObjectKind::kShape; old.kind_version = 1;
    old.placement.order_key = OrderKey({2}); old.content = ShapeContent{1, 10, 10};
    old.properties.entries = {{3, PropertyValue{0.5F}},
        {0x100U, PropertyValue{FillStyleValue{SolidFill{{0.1F, 0.2F, 0.3F, 1.0F}}}}}};
    if (!ObjectStoreMutator::insertFresh(legacyBefore, old)) return false;
    IdentityRecord adoptedIdentity;
    adoptedIdentity.key = {IdentityScope::kDocument, old.id, {}, {}};
    adoptedIdentity.role = IdentityRole::kObject; adoptedIdentity.origin.initial_role = adoptedIdentity.role;
    adoptedIdentity.origin.kind = IdentityOriginKind::kAdopted;
    adoptedIdentity.origin.adoption_basis = std::array<std::uint8_t, 32>{1};
    auto legacyState = state;
    legacyState.document_identities.insert(legacyState.document_identities.begin(), adoptedIdentity);
    auto legacyForward = forward;
    std::get<EditDesignStateOpV1>(legacyForward.payload).after = legacyState;
    StagedObjectView legacyAfter(legacyBefore);
    legacyAfter.stageDesignState(legacyState);
    if (!legacyAfter.stageCreate(object)) return false;
    const auto legacyBudget = prepareDesignHistoryInverseBudget(legacyForward, legacyBefore, legacyAfter);
    history.operation = legacyForward;
    const std::vector<ObjectRecord> oldGraph{old};
    const auto legacyInverse = constructAcceptedIdentityInverse(legacyForward, legacyAfter, inverseId, history, oldGraph);
    if (legacyBudget.issue != DesignHistoryInverseBudgetIssue::kReady || !legacyInverse) return false;
    const auto legacyMeasure = SemanticCodec::measureProtobufOperation(*legacyInverse);
    if (!legacyMeasure.ok() || legacyBudget.inverse_wire_bytes < legacyMeasure.bytes) return false;
    StagedObjectView stale(before);
    stale.stageDesignState(state);
    if (prepareDesignHistoryInverseBudget(forward, before, stale).issue != DesignHistoryInverseBudgetIssue::kGuard) return false;
    auto adopted = forward;
    auto& claim = std::get<EditDesignStateOpV1>(adopted.payload).after->document_identities[0];
    claim.origin.kind = IdentityOriginKind::kAdopted; claim.origin.creation_operation.reset();
    claim.origin.adoption_basis = std::array<std::uint8_t, 32>{1};
    StagedObjectView adoptedAfter(before);
    adoptedAfter.stageDesignState(std::get<EditDesignStateOpV1>(adopted.payload).after);
    if (!adoptedAfter.stageCreate(object) ||
        prepareDesignHistoryInverseBudget(adopted, before, adoptedAfter).issue != DesignHistoryInverseBudgetIssue::kUnsupported)
        return false;
    auto tooMuch = forward;
    auto& items = std::get<EditDesignStateOpV1>(tooMuch.payload).objects;
    items.resize(25, items.front());
    for (auto& item : items) std::get<FrameContentV1>(item.after->content).children.resize(4096);
    if (prepareDesignHistoryInverseBudget(tooMuch, before, after).issue != DesignHistoryInverseBudgetIssue::kWorkLimit)
        return false;
    auto overCollection = forward;
    std::get<FrameContentV1>(std::get<EditDesignStateOpV1>(overCollection.payload)
        .objects[0].after->content).children.resize(4097);
    if (prepareDesignHistoryInverseBudget(overCollection, before, after).issue != DesignHistoryInverseBudgetIssue::kSourceLimit)
        return false;
    return !before.designState() && before.size() == 0 && after.designState() == std::optional{state} && after.size() == 1;
}

int main() {
    if (!styledComponentInverseBudget()) return 56;
    if (!historyInverseBudgetMatchesMeasuredCandidate()) return 55;
    FrameContentV1 frame;
    frame.axis = DesignAxis::kHorizontal;
    frame.width = {DesignSizing::kFixed, 0.0};
    frame.height = {DesignSizing::kHug, std::nullopt};
    frame.main_align = DesignAlign::kStart;
    frame.cross_align = DesignAlign::kEnd;
    frame.children.push_back({ObjectId::fromUint64(2), DesignDimension{DesignSizing::kFill, std::nullopt}, std::nullopt});
    p::FrameContentV1 wire;
    if (!internal::toProtobufFrame(frame, wire)) return 1;
    FrameContentV1 decoded;
    if (!internal::fromProtobufFrame(wire, decoded) || decoded != frame) return 2;
    wire.clear_gap();
    if (internal::fromProtobufFrame(wire, decoded)) return 3;
    wire.set_gap(0);
    wire.set_axis(static_cast<p::DesignAxis>(257));
    if (internal::fromProtobufFrame(wire, decoded)) return 4;

    DesignStateV1 state;
    state.variables.push_back({ObjectId::fromUint64(3), VariableType::kSpacing, 12.0});
    ObjectRecord source;
    source.id = ObjectId::fromUint64(4);
    source.kind = ObjectKind::kComponentInstance;
    source.kind_version = 1;
    source.placement.order_key = OrderKey({1});
    ComponentInstanceContentV1 nested;
    nested.definition_id = ObjectId::fromUint64(5);
    source.content = nested;
    state.definitions.push_back({ObjectId::fromUint64(6), 1, source.id, {source}});
    p::DesignStateV1 wire_state;
    if (!internal::toProtobufDesignState(state, wire_state)) return 5;
    DesignStateV1 decoded_state;
    if (!internal::fromProtobufDesignState(wire_state, decoded_state) || decoded_state != state) return 6;
    wire_state.mutable_variables(0)->set_type(static_cast<p::VariableType>(257));
    if (internal::fromProtobufDesignState(wire_state, decoded_state)) return 7;

    EditDesignStateOpV1 operation;
    operation.after = state;
    operation.objects.push_back({source.id, std::nullopt, source});
    p::EditDesignStateOpV1 wire_operation;
    if (!internal::toProtobufDesignOperation(operation, wire_operation)) return 8;
    EditDesignStateOpV1 decoded_operation;
    if (!internal::fromProtobufDesignOperation(wire_operation, decoded_operation) || decoded_operation != operation) return 9;
    wire_operation.mutable_objects(0)->clear_after();
    if (internal::fromProtobufDesignOperation(wire_operation, decoded_operation)) return 10;

    // Independently framed SHA-256 vector: v4 binds the design state even
    // before v4 snapshot admission is enabled.
    p::DocumentSnapshot checkpoint;
    checkpoint.mutable_document_id()->set_value(std::string(16, '\x01'));
    checkpoint.set_schema_version(4);
    if (internal::snapshotDigest(checkpoint, false)) return 11;
    checkpoint.mutable_design_state()->set_version(1);
    const auto semantic = internal::snapshotDigest(checkpoint, false);
    const auto checkpoint_hash = internal::snapshotDigest(checkpoint, true);
    if (!semantic || !checkpoint_hash) return 12;
    const char* digits = "0123456789abcdef";
    std::string hex;
    for (auto byte : *semantic) { hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]); }
    if (hex != "9ddf8601341f2156b040011bebdaea2c2efc686ee8a08c5f6ace29b691c8061a") return 13;
    checkpoint.mutable_design_state()->set_version(2);
    if (internal::snapshotDigest(checkpoint, false) == semantic ||
        internal::snapshotDigest(checkpoint, true) == checkpoint_hash) return 14;
    checkpoint.set_schema_version(3);
    std::string unsupported;
    if (!checkpoint.SerializeToString(&unsupported)) return 15;
    const std::vector<std::uint8_t> bytes(unsupported.begin(),unsupported.end());
    if (SnapshotCodec::decode(bytes, SnapshotCapability::kCurrent).ok()) return 16;
    SemanticSnapshot snapshot;
    snapshot.schema_version=3;
    snapshot.design_state=DesignStateV1{};
    if (SnapshotCodec::encode(snapshot, SnapshotCapability::kCurrent).ok()) return 17;

    FrameContentV1 frame_content;
    frame_content.axis = DesignAxis::kVertical;
    frame_content.width = {DesignSizing::kFixed, -0.0};
    frame_content.height = {DesignSizing::kHug, std::nullopt};
    frame_content.main_align = DesignAlign::kStart;
    frame_content.cross_align = DesignAlign::kCenter;
    ObjectRecord frame_record;
    frame_record.id = ObjectId::fromUint64(20);
    frame_record.kind = ObjectKind::kFrame;
    frame_record.kind_version = 1;
    frame_record.placement.order_key = OrderKey({1});
    frame_record.content = frame_content;
    DesignStateV1 design;
    design.variables.push_back({ObjectId::fromUint64(21), VariableType::kSpacing, 4.0});
    DesignTarget gapTarget;
    gapTarget.object_id = frame_record.id;
    gapTarget.kind = DesignTargetKind::kFrameGap;
    design.local_overrides.push_back({ObjectId::fromUint64(25), gapTarget, 4.0});
    ObjectRecord instance_record;
    instance_record.id = ObjectId::fromUint64(24);
    instance_record.kind = ObjectKind::kComponentInstance;
    instance_record.kind_version = 1;
    instance_record.placement.order_key = OrderKey({2});
    ComponentInstanceContentV1 instance_content;
    instance_content.definition_id = ObjectId::fromUint64(26);
    DesignTarget propertyTarget;
    propertyTarget.object_id = instance_record.id;
    propertyTarget.instance_source = SourcePath{{ObjectId::fromUint64(26), ObjectId::fromUint64(27)}};
    propertyTarget.kind = DesignTargetKind::kProperty;
    propertyTarget.property_field_id = 0x100U;
    InstanceOverride explicitNoFill;
    explicitNoFill.override_id = ObjectId::fromUint64(28);
    explicitNoFill.target = propertyTarget;
    explicitNoFill.action = InstanceOverrideAction::kSetValue;
    explicitNoFill.value = PropertyValue{FillStyleValue{NoFill{}}};
    instance_content.overrides.push_back(explicitNoFill);
    instance_record.content = instance_content;
    EditDesignStateOpV1 change;
    change.after = design;
    change.objects.push_back({frame_record.id, std::nullopt, frame_record});
    change.objects.push_back({instance_record.id, std::nullopt, instance_record});
    Operation envelope{OperationId{ObjectId::fromUint64(22)}, DocumentId{ObjectId::fromUint64(23)}, 1, 1, change};
    const auto encoded = SemanticCodec::encodeProtobufOperation(envelope);
    if (!encoded.ok() || encoded.bytes.empty() || !SemanticCodec::measureProtobufOperation(envelope).ok()) return 18;
    const auto read = SemanticCodec::decodeProtobufOperation(encoded.bytes);
    if (!read.ok() || read.operation.kind() != OperationKind::kEditDesignState) return 19;
    const auto& readChange = std::get<EditDesignStateOpV1>(read.operation.payload);
    if (!readChange.after || readChange.after->local_overrides.size() != 1 || readChange.objects.size() != 2 ||
        !readChange.objects[0].after || !readChange.objects[1].after ||
        std::signbit(*std::get<FrameContentV1>(readChange.objects[0].after->content).width.fixed_value)) return 20;
    const auto& instanceRead = std::get<ComponentInstanceContentV1>(readChange.objects[1].after->content);
    if (instanceRead.overrides.size() != 1 || instanceRead.overrides[0] != explicitNoFill) return 33;
    if (SemanticCodec::encodeProtobufOperation(read.operation).bytes != encoded.bytes) return 21;
    ReferenceObjectStore existing;
    AppliedOperationLedger ledger;
    if (OperationEngine{}.prepare(read.operation, {existing, ledger}).disposition != PrepareDisposition::kRejected) return 22;
    SemanticGenerationState generation;
    CanonicalCommitClock clock{RuntimeEpoch{1}};
    const auto applied = OperationEngine{}.apply(read.operation, ApplySource::kLocalInteraction, existing, ledger, generation, clock);
    if (applied.disposition != ApplyDisposition::kRejected || existing.size() != 0 || existing.designState() ||
        ledger.find(read.operation.id) || generation.current().value() != 0 || clock.lastCommittedOrdinal().value() != 0) return 45;
    p::Operation raw;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 23;
    auto* payload = raw.mutable_payload()->mutable_edit_design_state();
    payload->mutable_objects(0)->mutable_after()->mutable_content()->mutable_frame()->clear_gap();
    if (!raw.SerializeToString(&unsupported) || SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).ok()) return 24;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 25;
    payload = raw.mutable_payload()->mutable_edit_design_state();
    *payload->add_objects() = payload->objects(0);
    if (!raw.SerializeToString(&unsupported) || SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).ok()) return 26;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 27;
    raw.mutable_payload()->mutable_edit_design_state()->mutable_after()->mutable_variables(0)->set_type(static_cast<p::VariableType>(257));
    if (!raw.SerializeToString(&unsupported) || SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).ok()) return 28;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 29;
    auto* wire_frame = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()->mutable_content()->mutable_frame();
    wire_frame->GetReflection()->MutableUnknownFields(wire_frame)->AddVarint(127, 1);
    if (!raw.SerializeToString(&unsupported) || SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).ok()) return 30;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 31;
    raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()->mutable_content()->mutable_frame()->set_version(2);
    if (!raw.SerializeToString(&unsupported) || SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).ok()) return 32;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 34;
    auto* limitedState = raw.mutable_payload()->mutable_edit_design_state()->mutable_after();
    limitedState->clear_variables();
    for (unsigned i = 0; i < 4097; ++i) limitedState->add_variables();
    if (!raw.SerializeToString(&unsupported) ||
        SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).error != SemanticError::kLimitExceeded) return 35;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 36;
    wire_frame = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()->mutable_content()->mutable_frame();
    for (unsigned i = 0; i < 4097; ++i) wire_frame->add_children();
    if (!raw.SerializeToString(&unsupported) ||
        SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).error != SemanticError::kLimitExceeded) return 37;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 38;
    limitedState = raw.mutable_payload()->mutable_edit_design_state()->mutable_after();
    limitedState->clear_local_overrides();
    for (unsigned i = 0; i < 32769; ++i) limitedState->add_bindings();
    for (unsigned i = 0; i < 32768; ++i) limitedState->add_local_overrides();
    if (!raw.SerializeToString(&unsupported) ||
        SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).error != SemanticError::kLimitExceeded) return 39;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 40;
    auto* path = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(1)->mutable_after()->mutable_content()
        ->mutable_component_instance()->mutable_overrides(0)->mutable_target()->mutable_instance_source();
    while (path->elements_size() <= 33) path->add_elements();
    if (!raw.SerializeToString(&unsupported) ||
        SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).error != SemanticError::kLimitExceeded) return 41;
    if (!raw.ParseFromArray(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()))) return 42;
    auto* run = raw.mutable_payload()->mutable_edit_design_state()->mutable_objects(0)->mutable_after()->mutable_content()
        ->mutable_rich_text()->mutable_document()->add_paragraphs()->add_runs();
    run->set_text(std::string(1024U * 1024U + 1U, 'x'));
    if (!raw.SerializeToString(&unsupported) ||
        SemanticCodec::decodeProtobufOperation({unsupported.begin(), unsupported.end()}).error != SemanticError::kLimitExceeded) return 43;
    if (!componentCodecRoundTrip()) return 44;
    if (!textWitnessCodecRoundTrip(envelope)) return 46;
    if (!identityLedgerCodecRoundTrip(envelope)) return 47;
    if (!identityCopyDigestVector()) return 48;
    if (!scopedCopyChecksActualOccurrence()) return 49;
}
