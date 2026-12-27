#include "object_scan.hpp"
#include "design_reference_index.hpp"
#include "design_value_validation.hpp"

#include <algorithm>
#include <new>
#include <set>
#include <tuple>

namespace canvas::semantic::internal {
namespace {
constexpr std::size_t kMaxWork = 2000000, kMaxIndexBytes = 32U * 1024U * 1024U;

bool pathLess(const SourcePath& a, const SourcePath& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
        return std::tie(x.definition_id, x.source_object_id) < std::tie(y.definition_id, y.source_object_id);
    });
}
bool occurrenceLess(const IndexedDesignOccurrence& a, const IndexedDesignOccurrence& b) {
    const auto left = std::tie(a.owning_definition_id, a.instance_id);
    const auto right = std::tie(b.owning_definition_id, b.instance_id);
    return left != right ? left < right : pathLess(a.source, b.source);
}

class IndexBuilder final {
  public:
    explicit IndexBuilder(const DesignStateV1& state) : state_(state) {}
    DesignReferenceIndexIssue issue() const { return issue_; }
    bool begin() {
        if (state_.version != 1) return fail(DesignReferenceIndexIssue::kInvalid);
        if (state_.bindings.size() > 65535 || state_.local_overrides.size() > 65535 ||
            state_.bindings.size() > 65536 - state_.local_overrides.size() || state_.ranges.size() > 65535 ||
            state_.definitions.size() > 65535) return fail(DesignReferenceIndexIssue::kLimit);
        for (const auto& range : state_.ranges) {
            if (!charge(512, 3) || !chargeIdInserts(3)) return false;
            if (range.range_id.isZero() || range.start.endpoint_id.isZero() || range.end.endpoint_id.isZero() ||
                range.start.paragraph_id.isZero() || range.end.paragraph_id.isZero() ||
                (range.start.affinity != EndpointAffinity::kBefore && range.start.affinity != EndpointAffinity::kAfter) ||
                (range.end.affinity != EndpointAffinity::kBefore && range.end.affinity != EndpointAffinity::kAfter) ||
                !ids_.insert(range.range_id).second || !ids_.insert(range.start.endpoint_id).second ||
                !ids_.insert(range.end.endpoint_id).second) return fail(DesignReferenceIndexIssue::kInvalid);
            output_.ranges.push_back(range);
        }
        for (const auto& binding : state_.bindings) {
            if (binding.variable_id.isZero() || !addReference(IndexedDesignReferenceKind::kBinding,
                    binding.binding_id, std::nullopt, std::nullopt, binding.variable_id, &binding.target, nullptr))
                return false;
        }
        for (const auto& value : state_.local_overrides)
            if (!addReference(IndexedDesignReferenceKind::kLocalOverride, value.override_id, std::nullopt,
                              std::nullopt, std::nullopt, &value.target, nullptr)) return false;
        for (const auto& definition : state_.definitions) {
            if (!charge(0, 1)) return false;
            if (definition.definition_id.isZero()) return fail(DesignReferenceIndexIssue::kInvalid);
            if (definition.source_objects.size() > 4096) return fail(DesignReferenceIndexIssue::kLimit);
            for (const auto& object : definition.source_objects)
                if (!addObject(definition.definition_id, object)) return false;
        }
        return true;
    }
    bool addObject(std::optional<ObjectId> definition, const ObjectRecord& object) {
        if (!charge(0, 1)) return false;
        if (object.id.isZero()) return fail(DesignReferenceIndexIssue::kInvalid);
        const auto* instance = std::get_if<ComponentInstanceContentV1>(&object.content);
        if ((object.kind == ObjectKind::kComponentInstance) != (instance != nullptr))
            return fail(DesignReferenceIndexIssue::kInvalid);
        if (!instance) return true;
        if (instance->version != 1 || instance->definition_id.isZero()) return fail(DesignReferenceIndexIssue::kInvalid);
        if (instance->mappings.size() > 65535 - mappings_ || instance->overrides.size() > 65535 - overrides_)
            return fail(DesignReferenceIndexIssue::kLimit);
        mappings_ += instance->mappings.size(); overrides_ += instance->overrides.size();
        for (const auto& mapping : instance->mappings) {
            if (mapping.materialized_id.isZero() || !validSourcePath(mapping.source))
                return fail(DesignReferenceIndexIssue::kInvalid);
            if (!chargePath(256, mapping.source)) return false;
            maxPathDepth_ = std::max(maxPathDepth_, mapping.source.size());
            output_.occurrences.push_back({definition, object.id, mapping.source, mapping.materialized_id});
        }
        for (const auto& overrideValue : instance->overrides) {
            if (overrideValue.action == InstanceOverrideAction::kSetValue) {
                if (!overrideValue.target || overrideValue.masked_child ||
                    std::holds_alternative<std::monostate>(overrideValue.value)) return fail(DesignReferenceIndexIssue::kInvalid);
                if (!addReference(IndexedDesignReferenceKind::kInstanceSet, overrideValue.override_id,
                        definition, object.id, std::nullopt, &*overrideValue.target, nullptr)) return false;
            } else if (overrideValue.action == InstanceOverrideAction::kMaskChild) {
                if (overrideValue.target || !overrideValue.masked_child ||
                    !std::holds_alternative<std::monostate>(overrideValue.value)) return fail(DesignReferenceIndexIssue::kInvalid);
                if (!addReference(IndexedDesignReferenceKind::kInstanceMask, overrideValue.override_id,
                        definition, object.id, std::nullopt, nullptr, &*overrideValue.masked_child)) return false;
            } else return fail(DesignReferenceIndexIssue::kInvalid);
        }
        return true;
    }
    std::optional<DesignReferenceIndex> finish() {
        if (!chargeSort(output_.references.size()) || !chargeSort(output_.occurrences.size(), maxPathDepth_) ||
            !chargeSort(output_.ranges.size())) return std::nullopt;
        std::sort(output_.references.begin(), output_.references.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
        std::sort(output_.occurrences.begin(), output_.occurrences.end(), occurrenceLess);
        std::sort(output_.ranges.begin(), output_.ranges.end(), [](const auto& a, const auto& b) { return a.range_id < b.range_id; });
        std::size_t levels = 1;
        for (std::size_t n = output_.ranges.size(); n > 1; n = (n + 1) / 2) ++levels;
        if (output_.references.size() > (kMaxWork - work_) / levels) {
            fail(DesignReferenceIndexIssue::kLimit); return std::nullopt;
        }
        if (!charge(0, output_.references.size() * levels)) return std::nullopt;
        std::vector<bool> referenced(output_.ranges.size(), false);
        for (const auto& reference : output_.references) {
            if (!reference.target || !reference.target->text_range_id) continue;
            const auto found = std::lower_bound(output_.ranges.begin(), output_.ranges.end(), *reference.target->text_range_id,
                [](const TextRange& range, ObjectId id) { return range.range_id < id; });
            if (found == output_.ranges.end() || found->range_id != *reference.target->text_range_id) {
                fail(DesignReferenceIndexIssue::kInvalid); return std::nullopt;
            }
            referenced[static_cast<std::size_t>(found - output_.ranges.begin())] = true;
        }
        if (std::find(referenced.begin(), referenced.end(), false) != referenced.end()) {
            fail(DesignReferenceIndexIssue::kInvalid); return std::nullopt;
        }
        for (std::size_t i = 1; i < output_.occurrences.size(); ++i)
            if (!occurrenceLess(output_.occurrences[i - 1], output_.occurrences[i])) {
                fail(DesignReferenceIndexIssue::kInvalid); return std::nullopt;
            }
        issue_ = DesignReferenceIndexIssue::kNeedsFinalValidation;
        return std::move(output_);
    }
  private:
    bool fail(DesignReferenceIndexIssue issue) { issue_ = issue; return false; }
    bool charge(std::size_t bytes, std::size_t work) {
        if (bytes > kMaxIndexBytes - bytes_ || work > kMaxWork - work_) return fail(DesignReferenceIndexIssue::kLimit);
        bytes_ += bytes; work_ += work; return true;
    }
    bool chargePath(std::size_t fixed, const SourcePath& path) {
        if (path.size() > (kMaxIndexBytes - fixed) / 64U) return fail(DesignReferenceIndexIssue::kLimit);
        return charge(fixed + path.size() * 64U, path.size() + 1U);
    }
    bool chargeIdInserts(std::size_t count) {
        std::size_t levels = 1;
        for (std::size_t n = ids_.size() + count; n > 1; n = (n + 1) / 2) ++levels;
        if (count > (kMaxWork - work_) / (2 * levels)) return fail(DesignReferenceIndexIssue::kLimit);
        return charge(0, count * 2 * levels);
    }
    bool chargeSort(std::size_t count, std::size_t comparisonCost = 1) {
        std::size_t levels = 0;
        for (std::size_t n = count; n > 1; n = (n + 1) / 2) ++levels;
        if (levels && comparisonCost > (kMaxWork - work_) / levels) return fail(DesignReferenceIndexIssue::kLimit);
        const auto cost = levels * comparisonCost;
        if (cost && count > (kMaxWork - work_) / cost) return fail(DesignReferenceIndexIssue::kLimit);
        return charge(0, count * cost);
    }
    bool addReference(IndexedDesignReferenceKind kind, ObjectId id, std::optional<ObjectId> definition,
                      std::optional<ObjectId> instance, std::optional<ObjectId> variable,
                      const DesignTarget* target, const SourcePath* maskedChild) {
        if (id.isZero()) return fail(DesignReferenceIndexIssue::kInvalid);
        std::size_t pathElements = 0;
        if (target) {
            if (target->object_id.isZero() || (target->instance_source && !validSourcePath(*target->instance_source)))
                return fail(DesignReferenceIndexIssue::kInvalid);
            if (target->kind < DesignTargetKind::kProperty || target->kind > DesignTargetKind::kStrokeColor ||
                ((target->kind == DesignTargetKind::kProperty) != target->property_field_id.has_value()) ||
                (target->kind == DesignTargetKind::kTextStyle && (!target->text_range_id || !target->text_container)) ||
                (target->kind != DesignTargetKind::kTextStyle && (target->text_range_id || target->text_container)))
                return fail(DesignReferenceIndexIssue::kInvalid);
            if (target->text_range_id && target->text_range_id->isZero())
                return fail(DesignReferenceIndexIssue::kInvalid);
            if (target->text_container) {
                const auto& container = *target->text_container;
                if (container.kind == TextContainerKind::kTableCell) {
                    if (!container.row_id || !container.column_id || container.row_id->isZero() || container.column_id->isZero())
                        return fail(DesignReferenceIndexIssue::kInvalid);
                } else if ((container.kind != TextContainerKind::kTextObject && container.kind != TextContainerKind::kShapeLabel) ||
                           container.row_id || container.column_id) return fail(DesignReferenceIndexIssue::kInvalid);
            }
            if (target->instance_source) pathElements += target->instance_source->size();
        }
        if (maskedChild) {
            if (!validSourcePath(*maskedChild)) return fail(DesignReferenceIndexIssue::kInvalid);
            pathElements += maskedChild->size();
        }
        if (pathElements > (kMaxIndexBytes - 512U) / 64U || !charge(512U + pathElements * 64U, pathElements + 1U))
            return false;
        if (!chargeIdInserts(1)) return false;
        if (!ids_.insert(id).second) return fail(DesignReferenceIndexIssue::kInvalid);
        IndexedDesignReference entry;
        entry.kind = kind; entry.id = id; entry.owning_definition_id = definition;
        entry.owning_instance_id = instance; entry.variable_id = variable;
        if (target) entry.target = *target;
        if (maskedChild) entry.masked_child = *maskedChild;
        output_.references.push_back(std::move(entry)); return true;
    }
    const DesignStateV1& state_;
    DesignReferenceIndex output_;
    DesignReferenceIndexIssue issue_ = DesignReferenceIndexIssue::kInvalid;
    std::set<ObjectId> ids_;
    std::size_t bytes_ = 0, work_ = 0, mappings_ = 0, overrides_ = 0, maxPathDepth_ = 1;
};
} // namespace

DesignReferenceIndexResult buildDesignReferenceIndex(
    const DesignStateV1& state, std::span<const ObjectRecord> live, const ResourceManifest& manifest) try {
    (void)manifest; // Resource validation and readiness remain separate.
    if (live.size() > 65535) return {DesignReferenceIndexIssue::kLimit};
    IndexBuilder builder(state);
    if (!builder.begin()) return {builder.issue()};
    for (const auto& object : live) if (!builder.addObject(std::nullopt, object)) return {builder.issue()};
    auto index = builder.finish();
    return {builder.issue(), std::move(index)};
} catch (const std::bad_alloc&) { return {DesignReferenceIndexIssue::kResource}; }

CapturedDesignReferenceIndexResult captureDesignReferenceIndex(const SemanticReadView& view) try {
    if (!view.isOwnerBound() || !view.isCurrent()) return {DesignReferenceIndexIssue::kUnavailable};
    const auto document = view.documentId();
    const auto epoch = view.resourceEpoch();
    const auto revision = view.manifestRevision();
    const auto* manifest = view.manifest();
    if (!document || !epoch || !revision || !manifest)
        return {DesignReferenceIndexIssue::kInvalid};
    if (view.size() > 65535) return {DesignReferenceIndexIssue::kLimit};
    const auto status = view.designStateStatus();
    if (status == DesignStateReadStatus::kUnavailable) return {DesignReferenceIndexIssue::kUnavailable};
    CapturedDesignReferenceIndex result{*document, view.generation(), *epoch, *revision, status, {}};
    if (status == DesignStateReadStatus::kAbsent) {
        bool rejected = false;
        const bool completed = ObjectScan::visit(view, [&](const ObjectRecord& object) {
            rejected = object.kind == ObjectKind::kFrame || object.kind == ObjectKind::kComponentInstance;
            return !rejected;
        });
        if (!completed) return {!view.isCurrent() ? DesignReferenceIndexIssue::kStale :
                               rejected ? DesignReferenceIndexIssue::kInvalid : DesignReferenceIndexIssue::kUnavailable};
    } else {
        const auto* state = view.designState();
        if (!state) return {DesignReferenceIndexIssue::kStale};
        IndexBuilder builder(*state);
        if (!builder.begin()) return {builder.issue()};
        bool rejected = false;
        const bool completed = ObjectScan::visit(view, [&](const ObjectRecord& object) {
            rejected = !builder.addObject(std::nullopt, object); return !rejected;
        });
        if (!completed) return {!view.isCurrent() ? DesignReferenceIndexIssue::kStale :
                               rejected ? builder.issue() : DesignReferenceIndexIssue::kUnavailable};
        auto index = builder.finish();
        if (!index) return {builder.issue()};
        result.index = std::move(*index);
    }
    if (!view.isCurrent() || view.documentId() != document || view.resourceEpoch() != epoch ||
        view.manifestRevision() != revision || view.manifest() != manifest) return {DesignReferenceIndexIssue::kStale};
    return {DesignReferenceIndexIssue::kNeedsFinalValidation, std::move(result)};
} catch (const std::bad_alloc&) { return {DesignReferenceIndexIssue::kResource}; }

} // namespace canvas::semantic::internal
