#pragma once

#include "canvas/scene/scene_types.hpp"

#include <new>
#include <span>
#include <unordered_map>

namespace canvas::scene::detail {

// Local to one batch over a fixed row order. Store positions so detaching a
// copy-on-write snapshot cannot invalidate the index. Small edits keep their
// existing lookup and never allocate a document-sized table.
class BatchRowLookup final {
public:
    BatchRowLookup(std::span<const SceneRecord> rows, std::size_t queries) {
        if (queries < 32 || queries < rows.size() / 8) return;
        try {
            positions_.reserve(rows.size());
            for (std::size_t i = 0; i < rows.size(); ++i) positions_.emplace(rows[i].objectId, i);
        } catch (const std::bad_alloc&) {
            // Never consult a partial index. Both callers can still scan.
            decltype(positions_){}.swap(positions_);
        }
    }

    [[nodiscard]] bool empty() const { return positions_.empty(); }
    [[nodiscard]] std::size_t position(ObjectId id) const {
        if (positions_.empty()) return std::dynamic_extent;
        const auto it = positions_.find(id);
        return it == positions_.end() ? std::dynamic_extent : it->second;
    }

private:
    std::unordered_map<ObjectId, std::size_t, foundation::ObjectIdHash> positions_;
};

} // namespace canvas::scene::detail
