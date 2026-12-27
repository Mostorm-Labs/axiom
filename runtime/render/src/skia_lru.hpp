#pragma once

#include <cstddef>
#include <iterator>
#include <list>
#include <map>
#include <utility>

namespace canvas::render::internal {
// Renderer-local, owner-thread only. The caller charges variable payloads
// (including the retained verification key) in addition to the entry limit.
template<class Key, class Value, std::size_t Entries, std::size_t Bytes>
class SkiaLru final {
    struct Node { Key key; Value value; std::size_t bytes; };
    using List = std::list<Node>;
    List entries_;
    std::map<Key, typename List::iterator> index_;
    std::size_t bytes_ = 0;

    void remove(typename List::iterator it) {
        bytes_ -= it->bytes;
        index_.erase(it->key);
        entries_.erase(it);
    }
public:
    SkiaLru() = default;
    SkiaLru(const SkiaLru&) = delete;
    SkiaLru& operator=(const SkiaLru&) = delete;
    void clear() {
        index_.clear();
        entries_.clear();
        bytes_ = 0;
    }
    Value* find(const Key& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return nullptr;
        entries_.splice(entries_.begin(), entries_, it->second);
        return &it->second->value;
    }
    // Return true if other entries were evicted.
    bool insert(Key key, Value value, std::size_t bytes) {
        if (bytes > Bytes) return false;
        if (auto it = index_.find(key); it != index_.end()) remove(it->second);
        const auto before = entries_.size();
        while (entries_.size() >= Entries || bytes_ > Bytes - bytes) remove(std::prev(entries_.end()));
        entries_.push_front({std::move(key), std::move(value), bytes});
        try { index_.emplace(entries_.front().key, entries_.begin()); }
        catch (...) { entries_.pop_front(); throw; }
        bytes_ += bytes;
        return entries_.size() <= before;
    }
};
} // namespace canvas::render::internal
