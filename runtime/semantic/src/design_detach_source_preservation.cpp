#include "design_detach_source_preservation.hpp"
#include <algorithm>
#include <new>
#include <set>

namespace canvas::semantic::internal {
DetachSourceAudit auditDetachSourcePreservation(const DesignStateV1& before,
    const DesignStateV1& after, std::span<const ObjectId> ids) try {
    constexpr std::size_t maxEntries = 65535, maxWork = 2000000;
    if (ids.empty()) return DetachSourceAudit::kInvalid;
    if (ids.size() > maxEntries || before.bindings.size() > maxEntries ||
        after.bindings.size() > maxEntries || before.ranges.size() > maxEntries ||
        after.ranges.size() > maxEntries) return DetachSourceAudit::kLimit;
    const auto n = before.bindings.size() + after.bindings.size() + before.ranges.size() + after.ranges.size();
    // Each collection is scanned for count and again to retrieve its element.
    if (n > maxWork / 2 / ids.size()) return DetachSourceAudit::kLimit;
    std::set<ObjectId> seen;
    for (auto id : ids) {
        if (id.isZero() || !seen.insert(id).second) return DetachSourceAudit::kInvalid;
        const auto matches = [id](const auto& binding) { return binding.binding_id == id; };
        if (std::count_if(before.bindings.begin(), before.bindings.end(), matches) != 1 ||
            std::count_if(after.bindings.begin(), after.bindings.end(), matches) != 1) return DetachSourceAudit::kChanged;
        const auto& a = *std::find_if(before.bindings.begin(), before.bindings.end(), matches);
        const auto& b = *std::find_if(after.bindings.begin(), after.bindings.end(), matches);
        if (a != b) return DetachSourceAudit::kChanged;
        if (!a.target.text_range_id) continue;
        const auto rid = *a.target.text_range_id;
        const auto rangeMatches = [rid](const auto& range) { return range.range_id == rid; };
        if (std::count_if(before.ranges.begin(), before.ranges.end(), rangeMatches) != 1 ||
            std::count_if(after.ranges.begin(), after.ranges.end(), rangeMatches) != 1) return DetachSourceAudit::kChanged;
        if (*std::find_if(before.ranges.begin(), before.ranges.end(), rangeMatches) !=
            *std::find_if(after.ranges.begin(), after.ranges.end(), rangeMatches)) return DetachSourceAudit::kChanged;
    }
    return DetachSourceAudit::kPreserved;
} catch (const std::bad_alloc&) { return DetachSourceAudit::kResource; }
}
