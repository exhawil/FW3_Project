#pragma once
#include <algorithm>
#include <cstdint>

namespace fw3::guard {
struct ResourceHistory {
    unsigned uses{}, misses{};
    std::uint64_t retryAt{};
    void observe(bool useful, std::uint64_t now) {
        if (useful) {
            uses=std::min(uses+1,8u);
            misses=0;
            retryAt=0;
        } else {
            uses/=2;
            if (++misses>=2) {
                retryAt=now+300000;
                misses=0;
            }
        }
    }
    unsigned score(unsigned priority) const { return 10*priority+uses; }
};
struct NetworkQuality {
    unsigned delay{}, samples{}, failures{};
    void observe(unsigned elapsed,bool ok) {
        elapsed=std::min(elapsed,3000u);
        delay=samples ? (delay*7+elapsed)/8 : elapsed;
        samples=std::min(samples+1,8u);
        failures=ok ? 0 : std::min(failures+1,3u);
    }
    bool constrained() const { return failures>=2 || (samples>=4 && delay>=450); }
    unsigned slots() const { return constrained()?1:4; }
    unsigned tls_slots() const { return constrained()?0:2; }
};
} // namespace fw3::guard
