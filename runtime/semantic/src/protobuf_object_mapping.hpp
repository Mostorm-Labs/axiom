#pragma once

#include "canvas/semantic/object_record.hpp"
#include "canvas/semantic/operation.hpp"
#include "canvas/semantic/resource_manifest.hpp"

namespace auditoryworks::axiom::v1 { class ObjectRecord; class Operation; }
namespace auditoryworks::axiom::v1 { class SectionContent; }
namespace auditoryworks::axiom::v1 { class ResourceManifest; class ResourceManifestEntry; class ResourceManifestTombstone; }

namespace auditoryworks::axiom::v1 { class TableContent; }
namespace auditoryworks::axiom::v1 { class FrameContentV1; class ComponentInstanceContentV1; class DesignStateV1; class EditDesignStateOpV1; class PropertyValue; class TextStyle; class RichTextDelta; class DesignIdentityKeyV1; class SourcePath; }
namespace canvas::semantic::internal {
[[nodiscard]] bool toProtobufDesignIdentityKey(const IdentityKey&, auditoryworks::axiom::v1::DesignIdentityKeyV1&);
[[nodiscard]] bool toProtobufDesignSourcePath(const SourcePath&, auditoryworks::axiom::v1::SourcePath&);
void toProtobufRichTextDelta(const RichTextDelta&, auditoryworks::axiom::v1::RichTextDelta&);
[[nodiscard]] bool fromProtobufRichTextDelta(const auditoryworks::axiom::v1::RichTextDelta&, RichTextDelta&);
[[nodiscard]] bool toProtobufPropertyValue(const PropertyValue&, auditoryworks::axiom::v1::PropertyValue&);
[[nodiscard]] bool fromProtobufPropertyValue(const auditoryworks::axiom::v1::PropertyValue&, PropertyValue&);
void toProtobufTextStyle(const TextStyle&, auditoryworks::axiom::v1::TextStyle&);
[[nodiscard]] bool fromProtobufTextStyle(const auditoryworks::axiom::v1::TextStyle&, TextStyle&);
[[nodiscard]] bool toProtobufFrame(const FrameContentV1&, auditoryworks::axiom::v1::FrameContentV1&);
[[nodiscard]] bool fromProtobufFrame(const auditoryworks::axiom::v1::FrameContentV1&, FrameContentV1&);
[[nodiscard]] bool toProtobufInstance(const ComponentInstanceContentV1&, auditoryworks::axiom::v1::ComponentInstanceContentV1&);
[[nodiscard]] bool fromProtobufInstance(const auditoryworks::axiom::v1::ComponentInstanceContentV1&, ComponentInstanceContentV1&);
[[nodiscard]] bool toProtobufDesignState(const DesignStateV1&, auditoryworks::axiom::v1::DesignStateV1&);
[[nodiscard]] bool fromProtobufDesignState(const auditoryworks::axiom::v1::DesignStateV1&, DesignStateV1&);
[[nodiscard]] bool toProtobufDesignOperation(const EditDesignStateOpV1&, auditoryworks::axiom::v1::EditDesignStateOpV1&);
[[nodiscard]] bool fromProtobufDesignOperation(const auditoryworks::axiom::v1::EditDesignStateOpV1&, EditDesignStateOpV1&);
[[nodiscard]] bool toProtobufTableContent(const TableContent&, auditoryworks::axiom::v1::TableContent&);
[[nodiscard]] bool fromProtobufTableContent(const auditoryworks::axiom::v1::TableContent&, TableContent&);
[[nodiscard]] bool toProtobufSectionContent(const SectionContent&, auditoryworks::axiom::v1::SectionContent&);
[[nodiscard]] bool fromProtobufSectionContent(const auditoryworks::axiom::v1::SectionContent&, SectionContent&);
[[nodiscard]] bool toProtobufOperation(const Operation&, auditoryworks::axiom::v1::Operation&);
[[nodiscard]] bool toProtobufResourceManifestEntry(const ResourceManifestEntry&, auditoryworks::axiom::v1::ResourceManifestEntry&);
[[nodiscard]] bool fromProtobufResourceManifestEntry(const auditoryworks::axiom::v1::ResourceManifestEntry&, ResourceManifestEntry&);
[[nodiscard]] bool toProtobufResourceManifest(const ResourceManifest&, auditoryworks::axiom::v1::ResourceManifest&);
[[nodiscard]] bool fromProtobufResourceManifest(const auditoryworks::axiom::v1::ResourceManifest&, ResourceManifest&);
[[nodiscard]] bool toProtobufObjectRecord(const ObjectRecord&, auditoryworks::axiom::v1::ObjectRecord&);
[[nodiscard]] bool fromProtobufObjectRecord(const auditoryworks::axiom::v1::ObjectRecord&, ObjectRecord&);
#if defined(CANVAS_SEMANTIC_PROTOBUF)
// Private mapper seam: performs only the two mechanical domain/DTO mappings.
// Snapshot validation and normalization deliberately remain outside this seam.
[[nodiscard]] bool roundTripProtobufObjectRecord(const ObjectRecord&, ObjectRecord&);
#endif
}
