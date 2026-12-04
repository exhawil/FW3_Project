#pragma once

#include <array>
#include <functional>
#include <string>
#include <string_view>

namespace mail {
// A search keeps a small, exact memo of names it has already checked.
// The full comparison resolves collisions and keeps Windows name matching unchanged.
template<class Char>
class FileHistoryNameMatch {
public:
    bool operator()(std::basic_string_view<Char> name,const auto& match) {
        if (uncached_) {
            --uncached_;
            return match(name);
        }
        if (name.empty() || name.size() > 128) return match(name);
        auto& entry = entries_[std::hash<std::basic_string_view<Char>>{}(name) % entries_.size()];
        if (entry.name == name) {
            misses_ = 0;
            return entry.matches;
        }
        entry.matches = match(name);
        entry.name.assign(name);
        if (++misses_ == entries_.size()) {
            misses_ = 0;
            // Retry later so a unique run does not hide repeated names elsewhere.
            uncached_ = 4096;
        }
        return entry.matches;
    }

private:
    struct Entry {
        std::basic_string<Char> name;
        bool matches{};
    };
    std::array<Entry,256> entries_;
    std::size_t misses_{}, uncached_{};
};
}
