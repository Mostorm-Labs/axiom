#include "object_scan.hpp"
#include "design_document_audit.hpp"
#include "canvas/semantic/internal/design_document_read.hpp"

#include <new>

namespace canvas::semantic::internal {
DesignDocumentAuditResult auditDesignDocument(
    const DesignStateV1& state, std::span<const ObjectRecord> live, const ResourceManifest& manifest) try {
    auto index = buildDesignReferenceIndex(state, live, manifest);
    if (index.issue != DesignReferenceIndexIssue::kNeedsFinalValidation || !index.index)
        return {DesignDocumentAuditIssue::kIndex, index.issue};
    // The downstream graph uses the original inputs; no duplicate index must
    // remain resident while it allocates its own bounded verification data.
    index.index.reset();
    const auto references = preflightDesignReferences(state, live, manifest);
    if (references.issue != DesignReferenceIssue::kNeedsFinalValidation)
        return {DesignDocumentAuditIssue::kReferences, DesignReferenceIndexIssue::kNeedsFinalValidation,
                references.issue, IdentityInventoryIssue::kNeedsFinalValidation, references.object};
    const auto inventory = auditDesignIdentityInventory(state, live);
    if (inventory.issue != IdentityInventoryIssue::kNeedsFinalValidation)
        return {DesignDocumentAuditIssue::kIdentity, DesignReferenceIndexIssue::kNeedsFinalValidation,
                DesignReferenceIssue::kNeedsFinalValidation, inventory.issue, inventory.identity};
    return {};
} catch (const std::bad_alloc&) { return {DesignDocumentAuditIssue::kResource}; }

namespace {
// For the supported branches, each charged node contributes at most 1024
// canonical protobuf bytes excluding its separately charged children and byte
// strings. This deliberately includes tags, length prefixes and nested scalar
// messages. Unknown/complex branches are rejected, not estimated from below.
// The headroom also bounds the copies required by the existing span audit.
struct ReadBudget {
    static constexpr std::size_t totalLimit = 128U * 1024U * 1024U;
    static constexpr std::size_t objectLimit = 16U * 1024U * 1024U;
    static constexpr std::size_t workLimit = 2000000U;
    std::size_t bytes = 0, work = 0, mappings = 0, overrides = 0;
    std::size_t limit = totalLimit;
    bool supported = true;
    bool add(std::size_t n) { if (n > limit - bytes) return false; bytes += n; return true; }
    bool nodes(std::size_t n) {
        if (n > workLimit - work || n > (limit - bytes) / 1024U) return false;
        work += n; bytes += n * 1024U; return true;
    }
    bool path(const SourcePath& p) { return p.size() <= 33 && nodes(p.size()); }
    bool target(const DesignTarget& t) { return !t.instance_source || path(*t.instance_source); }
    bool property(const PropertyValue& p) {
        if (const auto* style = std::get_if<StrokeStyleValue>(&p))
            if (const auto* stroke = std::get_if<SolidStroke>(style))
                if (const auto* dash = std::get_if<DashPattern>(&stroke->dash)) return nodes(dash->segments.size());
        return true;
    }
    bool text(const RichTextContent& t) {
        if (t.document.paragraphs.size() > 65535 || !nodes(t.document.paragraphs.size())) return false;
        for (const auto& p : t.document.paragraphs) {
            if (p.runs.size() > 65535 || !nodes(p.runs.size())) return false;
            for (const auto& r : p.runs) if (!add(r.text.size())) return false;
        }
        return true;
    }
    bool object(const ObjectRecord& o) {
        if (!o.erase_masks.empty()) { supported = false; return false; }
        if (!nodes(1) || !add(o.placement.order_key.bytes().size()) || !nodes(o.properties.entries.size())) return false;
        for (const auto& p : o.properties.entries) if (!property(p.value)) return false;
        if (const auto* frame = std::get_if<FrameContentV1>(&o.content))
            return frame->children.size() <= 4096 && nodes(frame->children.size());
        if (const auto* instance = std::get_if<ComponentInstanceContentV1>(&o.content)) {
            if (instance->mappings.size() > 65535 - mappings || instance->overrides.size() > 65535 - overrides ||
                !nodes(instance->mappings.size()) || !nodes(instance->overrides.size())) return false;
            mappings += instance->mappings.size(); overrides += instance->overrides.size();
            for (const auto& m : instance->mappings) if (!path(m.source)) return false;
            for (const auto& v : instance->overrides) {
                if ((v.target && !target(*v.target)) || (v.masked_child && !path(*v.masked_child))) return false;
                if (const auto* p = std::get_if<PropertyValue>(&v.value); p && !property(*p)) return false;
            }
            return true;
        }
        if (const auto* shape = std::get_if<ShapeContent>(&o.content)) return !shape->label || text(*shape->label);
        if (const auto* rich = std::get_if<RichTextContent>(&o.content)) return text(*rich);
        if (const auto* table = std::get_if<TableContent>(&o.content)) {
            if (!nodes(table->rows.size()) || !nodes(table->columns.size()) || !nodes(table->cells.size())) return false;
            for (const auto& cell : table->cells) if (!text(cell.text)) return false;
            return true;
        }
        if (const auto* section = std::get_if<SectionContent>(&o.content)) return add(section->title.size());
        if (std::holds_alternative<GroupContent>(o.content) || std::holds_alternative<ImageContent>(o.content) ||
            std::holds_alternative<ConnectorContent>(o.content) || std::holds_alternative<StickyContent>(o.content)) return true;
        supported = false; return false;
    }
    bool boundedObject(const ObjectRecord& o) {
        ReadBudget one; one.limit = objectLimit;
        if (!one.object(o)) { supported = one.supported; return false; }
        if (one.work > workLimit - work || one.mappings > 65535 - mappings ||
            one.overrides > 65535 - overrides || !add(one.bytes)) return false;
        work += one.work; mappings += one.mappings; overrides += one.overrides; return true;
    }
    bool identity(const IdentityRecord& i) {
        return (!i.origin.initial_path || path(*i.origin.initial_path)) &&
            (!i.origin.copy_source || path(i.origin.copy_source->source_path)) &&
            (!i.current_path || path(*i.current_path));
    }
    bool design(const DesignStateV1& d) {
        if (d.definitions.size() > 65535 || d.variables.size() > 4096 || d.modes.size() > 256 ||
            d.bindings.size() > 65535 || d.local_overrides.size() > 65535 ||
            d.bindings.size() + d.local_overrides.size() > 65536 || d.ranges.size() > 65535 ||
            d.document_identities.size() > 65535 || d.scoped_identities.size() > 65535 ||
            !nodes(1) || !nodes(d.definitions.size()) || !nodes(d.variables.size()) || !nodes(d.modes.size()) ||
            !nodes(d.bindings.size()) || !nodes(d.local_overrides.size()) || !nodes(d.ranges.size()) ||
            !nodes(d.document_identities.size()) || !nodes(d.scoped_identities.size())) return false;
        std::size_t sourceObjects = 0;
        for (const auto& def : d.definitions) {
            if (def.source_objects.size() > 4096 || def.source_objects.size() > 65535 - sourceObjects) return false;
            sourceObjects += def.source_objects.size();
            for (const auto& o : def.source_objects) if (!boundedObject(o)) return false;
        }
        for (const auto& mode : d.modes) if (mode.values.size() > 4096 || !nodes(mode.values.size())) return false;
        for (const auto& b : d.bindings) if (!target(b.target)) return false;
        for (const auto& o : d.local_overrides) if (!target(o.target)) return false;
        for (const auto& i : d.document_identities) if (!identity(i)) return false;
        for (const auto& i : d.scoped_identities) if (!identity(i)) return false;
        return true;
    }
    bool resource(const ResourceManifestEntry& e) { return nodes(1) && add(e.content_hash.size()) && add(e.metadata.size()); }
    bool manifest(const ResourceManifest& m) {
        if (m.entries.size() > 65535 || m.retired_entries.size() > 65535 || !nodes(1)) return false;
        for (const auto& e : m.entries) if (!resource(e)) return false;
        for (const auto& e : m.retired_entries)
            if (!nodes(1) || !resource(e.preimage) || !add(e.last_content_hash.size()) || !add(e.lineage_token.size())) return false;
        return true;
    }
};
} // namespace

BoundedDesignDocumentRead readBoundedDesignDocument(const SemanticReadView& view) try {
    if (!view.isOwnerBound() || !view.isCurrent()) return {DesignDocumentReadIssue::kUnavailable};
    const auto* state = view.designState();
    const auto* manifest = view.manifest();
    if (!state || !manifest) return {DesignDocumentReadIssue::kUnavailable};
    if (view.size() > 65535) return {DesignDocumentReadIssue::kLimit};
    ReadBudget budget;
    if (!budget.design(*state) || !budget.manifest(*manifest))
        return {budget.supported ? DesignDocumentReadIssue::kLimit : DesignDocumentReadIssue::kUnsupported};
    bool rejected = false;
    if (!ObjectScan::visit(view, [&](const ObjectRecord& object) {
            rejected = !budget.boundedObject(object); return !rejected;
        })) return {view.isCurrent() ? (rejected ? (budget.supported ? DesignDocumentReadIssue::kLimit : DesignDocumentReadIssue::kUnsupported)
                                                : DesignDocumentReadIssue::kUnavailable)
                                    : DesignDocumentReadIssue::kStale};
    BoundedDesignDocumentRead result;
    result.live.reserve(view.size());
    if (!ObjectScan::visit(view, [&](const ObjectRecord& object) { result.live.push_back(object); return true; }))
        return {view.isCurrent() ? DesignDocumentReadIssue::kUnavailable : DesignDocumentReadIssue::kStale};
    if (!view.isCurrent() || view.designState() != state || view.manifest() != manifest) return {DesignDocumentReadIssue::kStale};
    if (auditDesignDocument(*state, result.live, *manifest).issue != DesignDocumentAuditIssue::kNeedsFinalValidation)
        return {DesignDocumentReadIssue::kAudit};
    if (!view.isCurrent() || view.designState() != state || view.manifest() != manifest) return {DesignDocumentReadIssue::kStale};
    result.issue = DesignDocumentReadIssue::kReady;
    return result;
} catch (const std::bad_alloc&) { return {DesignDocumentReadIssue::kResource}; }
} // namespace canvas::semantic::internal
