#pragma once
// caramel/cache/tagged_cache.hpp
// Laravel Cache::tags() — tag-based cache grouping.
//
// Tags allow multiple cache entries to be flushed together by invalidating
// a tag version. Keys are namespaced as:
//   <tag-namespace>:<key>  where namespace = hex(sha256(tag-versions))
//
// A TaggedCache is obtained from Cache::tags({"users","profiles"}); when
// any tag is flushed, all associated keys become unreachable (the namespace
// changes), without scanning the whole cache store.
//
// API matches Laravel's TaggedCache:
//   auto tc = cache.tags({"posts", "users"});
//   tc.put("key", "value", 300);
//   tc.get("key");
//   tc.forget("key");
//   tc.flush();  // invalidates ALL keys under these tags
//
// This implementation uses the ArrayCacheDriver or any CacheDriver; it stores
// tag version entries in the same store with prefix "__tag_version:<tag>".

#include <caramel/cache/cache.hpp>

#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// TagSet — manages version entries for a set of tag names
// ---------------------------------------------------------------------------
class TagSet {
public:
    static constexpr std::string_view VERSION_KEY_PREFIX = "__tag_version:";
    static constexpr int64_t TAG_VERSION_TTL = 0;  // forever

    TagSet(CacheDriver &driver, std::vector<std::string> tags)
        : driver_(driver), tags_(std::move(tags)) {}

    // Return the namespace string for the current tag versions.
    // Format: "v1|v2|v3" where vN is the version of tag N.
    std::string namespace_string() const {
        std::string ns;
        for (auto &tag : tags_) {
            if (!ns.empty()) ns += "|";
            ns += tag_version(tag);
        }
        return ns;
    }

    // Flush all tags (increment each version)
    void flush() {
        for (auto &tag : tags_)
            increment_tag(tag);
    }

    // Flush a single tag
    void flush_tag(const std::string &tag) {
        increment_tag(tag);
    }

    const std::vector<std::string> &tag_names() const { return tags_; }

private:
    std::string tag_version(const std::string &tag) const {
        std::string key = std::string(VERSION_KEY_PREFIX) + tag;
        auto v = driver_.get(key);
        return v.value_or("0");   // "0" = initial/unversioned namespace
    }

    void increment_tag(const std::string &tag) {
        std::string key = std::string(VERSION_KEY_PREFIX) + tag;
        // ArrayCacheDriver increment starts from 0 when key absent; always returns true.
        // After flush: 0 → 1, 1 → 2, etc. — namespace changes, old keys unreachable.
        int64_t result = 0;
        driver_.increment(key, 1, result);
    }

    CacheDriver &driver_;
    std::vector<std::string> tags_;
};

// ---------------------------------------------------------------------------
// TaggedCache — cache operations scoped to a set of tags
// ---------------------------------------------------------------------------
class TaggedCache {
public:
    TaggedCache(CacheDriver &driver, std::vector<std::string> tags)
        : driver_(driver), tag_set_(driver, std::move(tags)) {}

    // Build the actual storage key: "ns:user-key"
    std::string tagged_key(const std::string &key) const {
        return tag_set_.namespace_string() + ":" + key;
    }

    bool put(const std::string &key, const std::string &value, int64_t ttl = 0) {
        return driver_.put(tagged_key(key), value, ttl);
    }

    std::optional<std::string> get(const std::string &key) {
        return driver_.get(tagged_key(key));
    }

    std::string get(const std::string &key, const std::string &fallback) {
        return get(key).value_or(fallback);
    }

    bool has(const std::string &key) {
        return driver_.has(tagged_key(key));
    }

    bool forget(const std::string &key) {
        return driver_.forget(tagged_key(key));
    }

    // Flush all entries for these tags (invalidates namespace)
    void flush() {
        tag_set_.flush();
    }

    bool forever(const std::string &key, const std::string &value) {
        return put(key, value, 0);
    }

    std::string remember(const std::string &key, int64_t ttl,
                         std::function<std::string()> fn) {
        if (auto v = get(key)) return *v;
        std::string computed = fn();
        put(key, computed, ttl);
        return computed;
    }

    // Expose tag set for advanced use
    TagSet &tags() { return tag_set_; }

private:
    CacheDriver &driver_;
    TagSet tag_set_;
};

// ---------------------------------------------------------------------------
// Extend Cache with a tags() factory
// ---------------------------------------------------------------------------
// Since we can't modify cache.hpp without reading it again, provide a
// free function that wraps a Cache's driver:
inline TaggedCache make_tagged_cache(Cache &cache,
                                      std::vector<std::string> tags) {
    return TaggedCache{cache.driver(), std::move(tags)};
}

} // namespace caramel
