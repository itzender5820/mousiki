#pragma once
#include <cstddef>
#include <list>
#include <unordered_map>
#include <utility>

namespace muisc {

// Bounded O(1) Least-Recently-Used cache backed by std::list + std::unordered_map.
// List iterators remain stable across inserts, splices, and erasures.
// External synchronization is required when shared across threads.
template <typename Key, typename Value>
class LruCache {
public:
    explicit LruCache(size_t capacity = 16384) : capacity_(capacity > 0 ? capacity : 1) {}

    bool get(const Key& key, Value& out) {
        auto it = index_.find(key);
        if (it == index_.end()) return false;
        entries_.splice(entries_.begin(), entries_, it->second);
        out = it->second->second;
        return true;
    }

    bool peek(const Key& key, Value& out) const {
        auto it = index_.find(key);
        if (it == index_.end()) return false;
        out = it->second->second;
        return true;
    }

    bool contains(const Key& key) const {
        return index_.find(key) != index_.end();
    }

    void put(const Key& key, const Value& value) {
        auto it = index_.find(key);
        if (it != index_.end()) {
            it->second->second = value;
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }
        evict_if_needed();
        entries_.emplace_front(key, value);
        index_[entries_.front().first] = entries_.begin();
    }

    void put(const Key& key, Value&& value) {
        auto it = index_.find(key);
        if (it != index_.end()) {
            it->second->second = std::move(value);
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }
        evict_if_needed();
        entries_.emplace_front(key, std::move(value));
        index_[entries_.front().first] = entries_.begin();
    }

    bool erase(const Key& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return false;
        entries_.erase(it->second);
        index_.erase(it);
        return true;
    }

    void clear() {
        index_.clear();
        entries_.clear();
    }

    void set_capacity(size_t capacity) {
        capacity_ = capacity > 0 ? capacity : 1;
        while (entries_.size() > capacity_) {
            index_.erase(entries_.back().first);
            entries_.pop_back();
        }
    }

    size_t size() const { return entries_.size(); }
    size_t capacity() const { return capacity_; }
    bool empty() const { return entries_.empty(); }

private:
    void evict_if_needed() {
        while (entries_.size() >= capacity_) {
            index_.erase(entries_.back().first);
            entries_.pop_back();
        }
    }

    size_t capacity_;
    std::list<std::pair<Key, Value>> entries_;
    std::unordered_map<Key, typename std::list<std::pair<Key, Value>>::iterator> index_;
};

} // namespace muisc
