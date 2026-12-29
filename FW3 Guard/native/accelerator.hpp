#pragma once
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace fw3::guard {
struct CachedAsset {
    std::string headers, body, validator;
    bool validated(std::string_view response) const;
    std::uint64_t born{}, expiry{}, age{}, used{};
    std::size_t removed{};
    std::string response_headers(std::uint64_t now) const;
};
struct CacheKey {
    std::string variant;
    std::uint64_t generation{};
    explicit operator bool() const { return !variant.empty(); }
};
class AssetCache {
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<CachedAsset>> assets;
    std::size_t bytes{};
    std::uint64_t generation{}, clock{};
    std::atomic_bool enabled{true};
public:
    static constexpr std::size_t maxObject = 512 * 1024, budget = 12 * 1024 * 1024;
    void reset(bool active);
    void invalidate(std::string_view host, std::string_view target);
    bool active() const { return enabled.load(std::memory_order_relaxed); }
    CacheKey key(std::string_view host, std::string_view path, std::string_view headers, std::wstring_view app);
    std::shared_ptr<const CachedAsset> find(const CacheKey& key, std::uint64_t now);
    static std::unique_ptr<CachedAsset> prepare(std::string_view headers, std::string_view filtered, std::size_t removed, std::uint64_t started, std::uint64_t now);
    bool put(const CacheKey& key, std::unique_ptr<CachedAsset> data, std::uint64_t now);
};
// A waiter may only consume a published cache entry, never the leader's raw response.
class AssetFlight {
    struct State { std::condition_variable ready; bool done=false; };
    inline static std::mutex gate;
    inline static std::unordered_map<std::string,std::shared_ptr<State>> pending;
    std::string key;
    std::shared_ptr<State> owner;
public:
    AssetFlight()=default;
    AssetFlight(const AssetFlight&)=delete;
    bool join(const CacheKey& cache) {
        key=cache.variant+":"+std::to_string(cache.generation);
        std::unique_lock lock(gate);
        auto it=pending.find(key);
        if (it==pending.end()) {
            if (pending.size()<128) {owner=std::make_shared<State>(); pending.emplace(key,owner);}
            return false;
        }
        auto state=it->second;
        return state->ready.wait_for(lock,std::chrono::milliseconds(350),[&]{return state->done;});
    }
    ~AssetFlight() { release(); }
    void release() {
        if (!owner) return;
        { std::lock_guard lock(gate); pending.erase(key); owner->done=true; }
        owner->ready.notify_all();
        owner.reset();
    }
};
inline std::atomic_uint64_t assetJoined{}, h2Responses{}, h2Multiplexed{};
inline AssetCache webCache;
inline std::atomic_uint64_t accelerationEpoch{1}, decisionHits{}, planHits{}, reusedClients{}, earlyBodies{}, skippedWarmups{};
std::string fingerprint(std::string_view input);
} // namespace fw3::guard
