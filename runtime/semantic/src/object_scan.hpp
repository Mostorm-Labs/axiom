#pragma once
#include "canvas/semantic/semantic_read_view.hpp"
#include <map>
#include <span>

namespace canvas::semantic::internal {
// Private stack cursor. Stores bind existing storage and never receive a
// callable. Only the synchronous consumer may advance the cursor.
class ObjectScan final {
    struct Borrow {
        bool& active;
        explicit Borrow(bool& flag) noexcept : active(flag) { active = true; }
        ~Borrow() { active = false; }
    };
    using Records = std::map<ObjectId, ObjectRecord>;
    ObjectScan() = default;
    ObjectScan(const ObjectScan&) = delete;
    ObjectScan& operator=(const ObjectScan&) = delete;
    Records::const_iterator position_{}, end_{};
    std::span<const ObjectRecord> remaining_;
    bool indexed_ = false;
    const ObjectRecord* next() {
        if (indexed_) return position_ == end_ ? nullptr : &(position_++)->second;
        if (remaining_.empty()) return nullptr;
        const auto* record = remaining_.data();
        remaining_ = remaining_.subspan(1);
        return record;
    }
  public:
    void bind(const Records& records) {
        position_ = records.begin();
        end_ = records.end();
        indexed_ = true;
    }
    void bind(std::span<const ObjectRecord> records) { remaining_ = records; }

    // Engine-only budget scan on stores already held by the transaction.
    template<class Visitor>
    static bool visit(const ObjectStore& store, Visitor&& visitor) {
        ObjectScan scan;
        if (!store.bindScan(scan)) return false;
        while (const auto* record = scan.next())
            if (!visitor(*record)) return false;
        return true;
    }

    template<class Visitor>
    static bool visit(const SemanticReadView& view, Visitor&& visitor) {
        if (!view.isCurrent()) return false;
        ObjectScan scan;
        // Exclude owner mutation and nested borrows both while binding
        // storage and while consuming records. Release on every exit.
        {
            Borrow borrow(*view.owner_publication_callback_);
            if (!view.objects_.bindScan(scan)) return false;
        }
        if (!view.isCurrent()) return false;
        while (const auto* record = scan.next()) {
            {
                Borrow borrow(*view.owner_publication_callback_);
                if (!visitor(*record)) return false;
            }
            if (!view.isCurrent()) return false;
        }
        return view.isCurrent();
    }
};
}
