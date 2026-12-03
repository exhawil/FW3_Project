#pragma once
#include <cstddef>
#include <optional>
#include <string_view>

namespace fw3::mail {
struct RecipientRange { std::size_t first, last; };

template<class Char>
bool valid_recipient_address(std::basic_string_view<Char> address) {
    const auto at = address.find('@');
    if (address.size() > 254 || at == 0 || at == address.npos || at > 64 || at == address.size()-1)
        return false;
    const auto alphanumeric = [](Char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    };
    bool dot = true;
    for (const auto c : address.substr(0,at)) {
        if (c == '.') {
            if (dot) return false;
        } else if (!alphanumeric(c) && (c < 33 || c > 126 ||
                    std::string_view("!#$%&'*+-/=?^_`{|}~").find(static_cast<char>(c)) == std::string_view::npos)) {
            return false;
        }
        dot = c == '.';
    }
    if (dot) return false;
    auto domain = address.substr(at+1);
    for (;;) {
        const auto end = domain.find('.');
        const auto label = domain.substr(0,end);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
        for (const auto c : label) if (!alphanumeric(c) && c != '-') return false;
        if (end == domain.npos) return true;
        domain.remove_prefix(end+1);
    }
}

// Report the first invalid token in the input's own code units.
template<class Char,class Visit>
std::optional<RecipientRange> visit_recipients(std::basic_string_view<Char> input,Visit&& visit) {
    const auto horizontal_space = [](Char c) { return c == ' ' || c == '\t'; };
    std::size_t first = 0, opening = input.npos, closing = input.npos;
    bool quoted = false, escaped = false, malformed = false;
    for (std::size_t i = 0; i <= input.size(); ++i) {
        if (i < input.size()) {
            const auto c = input[i];
            if ((static_cast<unsigned>(c) < 32 && c != '\t') || c == 127) malformed = true;
            if (escaped) { escaped = false; continue; }
            if (quoted && c == '\\') { escaped = true; continue; }
            if (c == '"' && opening == input.npos) { quoted = !quoted; continue; }
            if (quoted) continue;
            if (c == '<') {
                if (opening != input.npos) malformed = true;
                else opening = i;
            }
            if (c == '>') {
                if (opening == input.npos || closing != input.npos) malformed = true;
                else closing = i;
            }
            if (opening != input.npos && closing == input.npos) continue;
            if (c != ',' && c != ';') continue;
        }
        auto last = i;
        while (first < last && horizontal_space(input[first])) ++first;
        while (last > first && horizontal_space(input[last-1])) --last;
        if (first < last) {
            if (malformed || quoted || escaped || (opening != input.npos && closing != last-1))
                return RecipientRange{first,last};
            auto address = opening == input.npos ? input.substr(first,last-first) :
                input.substr(opening+1,closing-opening-1);
            while (!address.empty() && horizontal_space(address.front())) address.remove_prefix(1);
            while (!address.empty() && horizontal_space(address.back())) address.remove_suffix(1);
            if (!valid_recipient_address(address)) return RecipientRange{first,last};
            visit(input.substr(first,last-first),address);
        }
        first = i+1;
        opening = closing = input.npos;
        malformed = false;
    }
    return {};
}
}
