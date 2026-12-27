#include "design_identity_digest.hpp"
#include "design_identity_preflight.hpp"
#include "design_state_normalization.hpp"
#include "design_value_validation.hpp"
#include "object_record_semantics_internal.hpp"
#include "protobuf_codec_internal.hpp"
#include "protobuf_object_mapping.hpp"
#include "canvas/semantic/internal/sha256.hpp"
#include "canvas/semantic/table_content.hpp"

#include <algorithm>
#include <new>
#include <string_view>
#include <vector>

#if defined(CANVAS_SEMANTIC_PROTOBUF)
#include "auditoryworks/axiom/v1/design_state.pb.h"
#include "auditoryworks/axiom/v1/object.pb.h"
#endif

namespace canvas::semantic::internal {

bool scopedIdentityExistsInObject(const IdentityKey& key, IdentityRole role, const ObjectRecord& object) {
    if (!validIdentityKey(key) || !key.owner || *key.owner != object.id) return false;
    const auto* table = std::get_if<TableContent>(&object.content);
    if (key.scope == IdentityScope::kTableRow)
        return role == IdentityRole::kTableRow && object.kind == ObjectKind::kTable && table &&
            std::any_of(table->rows.begin(), table->rows.end(), [&](const auto& row) { return row.id == key.id; });
    if (key.scope == IdentityScope::kTableColumn)
        return role == IdentityRole::kTableColumn && object.kind == ObjectKind::kTable && table &&
            std::any_of(table->columns.begin(), table->columns.end(), [&](const auto& column) { return column.id == key.id; });
    if (key.scope != IdentityScope::kParagraph || role != IdentityRole::kParagraph || !key.text_container) return false;
    const RichTextContent* text = nullptr;
    const auto& container = *key.text_container;
    if (container.kind == TextContainerKind::kTextObject && object.kind == ObjectKind::kRichText)
        text = std::get_if<RichTextContent>(&object.content);
    else if (container.kind == TextContainerKind::kShapeLabel && object.kind == ObjectKind::kShape) {
        const auto* shape = std::get_if<ShapeContent>(&object.content);
        if (shape && shape->label) text = &*shape->label;
    } else if (container.kind == TextContainerKind::kTableCell && object.kind == ObjectKind::kTable && table &&
               container.row_id && container.column_id) {
        const auto index = tableCellIndex(*table, *container.row_id, *container.column_id);
        if (index && *index < table->cells.size()) text = &table->cells[*index].text;
    }
    return text && std::any_of(text->document.paragraphs.begin(), text->document.paragraphs.end(),
        [&](const auto& paragraph) { return paragraph.id == key.id; });
}

std::optional<std::array<std::uint8_t, 32>> designIdentityCopyDigest(
    DocumentId document, const IdentityCopySource& source, IdentityRole sourceRole,
    const ObjectRecord* object, const DesignStateV1* state) try {
#if !defined(CANVAS_SEMANTIC_PROTOBUF)
    (void)document; (void)source; (void)sourceRole; (void)object; (void)state;
    return std::nullopt;
#else
    if (document.isZero() || !validIdentityKey(source.source) || source.outer_instance.isZero() ||
        !validSourcePath(source.source_path) || (object == nullptr) == (state == nullptr)) return std::nullopt;
    constexpr std::size_t maxBytes = 32U * 1024U * 1024U;
    namespace p = auditoryworks::axiom::v1;
    p::DesignIdentityKeyV1 key;
    p::SourcePath path;
    if (!toProtobufDesignIdentityKey(source.source, key) || !toProtobufDesignSourcePath(source.source_path, path))
        return std::nullopt;
    const auto keyBytes = canonicalEncodeProto(key), pathBytes = canonicalEncodeProto(path);
    if (!keyBytes.ok() || !pathBytes.ok()) return std::nullopt;
    CodecResult image;
    std::uint8_t imageKind = 0;
    if (object) {
        if (source.source.scope == IdentityScope::kDocument ||
            source.source_path.back().source_object_id != object->id ||
            !scopedIdentityExistsInObject(source.source, sourceRole, *object))
            return std::nullopt;
        auto normalized = *object;
        if (!normalizeObjectRecord(normalized) || normalized != *object || !validateDesignObjectRecord(normalized))
            return std::nullopt;
        p::ObjectRecord wire;
        if (!toProtobufObjectRecord(normalized, wire)) return std::nullopt;
        if (wire.ByteSizeLong() > maxBytes) return std::nullopt;
        image = canonicalEncodeProto(wire); imageKind = 1;
    } else {
        if (source.source.scope != IdentityScope::kDocument || !state) return std::nullopt;
        bool found = false;
        if (sourceRole == IdentityRole::kBinding)
            found = std::any_of(state->bindings.begin(), state->bindings.end(), [&](const auto& v) { return v.binding_id == source.source.id; });
        else if (sourceRole == IdentityRole::kRange)
            found = std::any_of(state->ranges.begin(), state->ranges.end(), [&](const auto& v) { return v.range_id == source.source.id; });
        else if (sourceRole == IdentityRole::kEndpoint)
            found = std::any_of(state->ranges.begin(), state->ranges.end(), [&](const auto& v) {
                return v.start.endpoint_id == source.source.id || v.end.endpoint_id == source.source.id;
            });
        if (!found) return std::nullopt;
        auto normalized = *state;
        if (!normalizeDesignState(normalized) || normalized != *state) return std::nullopt;
        p::DesignStateV1 wire;
        if (!toProtobufDesignState(normalized, wire)) return std::nullopt;
        if (wire.ByteSizeLong() > maxBytes) return std::nullopt;
        image = canonicalEncodeProto(wire); imageKind = 2;
    }
    if (!image.ok()) return std::nullopt;
    constexpr std::string_view domain = "axiom.design.identity.copy.v1";
    const auto fixed = 4U + domain.size() + 16U + 8U + 16U + 8U + 1U + 8U;
    if (fixed > maxBytes || keyBytes.bytes.size() > maxBytes - fixed ||
        pathBytes.bytes.size() > maxBytes - fixed - keyBytes.bytes.size() ||
        image.bytes.size() > maxBytes - fixed - keyBytes.bytes.size() - pathBytes.bytes.size()) return std::nullopt;
    std::vector<std::uint8_t> bytes;
    const auto number = [&](std::uint64_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8U * i)));
    };
    const auto append = [&](const auto& value) { bytes.insert(bytes.end(), value.begin(), value.end()); };
    number(domain.size(), 4); append(domain); append(document.value().bytes);
    number(keyBytes.bytes.size(), 8); append(keyBytes.bytes); append(source.outer_instance.bytes);
    number(pathBytes.bytes.size(), 8); append(pathBytes.bytes); bytes.push_back(imageKind);
    number(image.bytes.size(), 8); append(image.bytes);
    return sha256(bytes);
#endif
} catch (const std::bad_alloc&) { return std::nullopt; }

} // namespace canvas::semantic::internal
