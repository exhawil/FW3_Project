#pragma once
#include "docedit.hpp"
#include "../FW3 TextView/vendor/scintilla/src/CaseConvert.h"
#include <vector>

namespace docedit {

// Compute the smallest contiguous change covering the matches. Neither Scintilla
// positions nor window handles are accessed by the background search.
struct Replacement {
    size_t first{}, end{}, count{};
    std::string text;
};

class ReplacePlan {
    Scintilla::Internal::ICaseConverter* fold_;
    std::string query_, value_;
public:
    // Initialise Scintilla's lazily built folding table on the window thread.
    ReplacePlan(std::string query, std::string value, bool exact)
        : fold_(exact ? nullptr : Scintilla::Internal::ConverterFor(Scintilla::Internal::CaseConversion::fold)),
          query_(std::move(query)), value_(std::move(value)) {
        if (fold_) {
            std::string folded(query_.size() * Scintilla::Internal::maxExpansionCaseConversion + 1, 0);
            folded.resize(fold_->CaseConvertString(folded.data(), folded.size(), query_.data(), query_.size()));
            query_.swap(folded);
        }
    }

    Replacement operator()(std::string_view source) const {
        Replacement result;
        const auto n = query_.size();
        if (!n) return result;
        // KMP avoids rescanning long repeated prefixes. Keep just the last n byte
        // origins so a fold such as ß -> ss never permits a partial character edit.
        std::vector<size_t> prefix(n), origins(n);
        for (size_t i = 1, k = 0; i < n; ++i) {
            while (k && query_[k] != query_[i]) k = prefix[k-1];
            if (query_[k] == query_[i]) ++k;
            prefix[i] = k;
        }
        size_t matched{}, slot{};
        for (size_t pos = 0; pos < source.size();) {
            const auto start = pos;
            const auto lead = static_cast<unsigned char>(source[pos++]);
            char bytes[4 * Scintilla::Internal::maxExpansionCaseConversion + 1];
            bytes[0] = static_cast<char>(lead);
            size_t length = 1;
            if (fold_ && lead >= 128) {
                while (pos < source.size() && pos-start < 4 && (source[pos] & 0xc0) == 0x80) ++pos;
                // A Hangul syllable cannot start an ASCII match. Skip its case-table lookup.
                if (!matched && static_cast<unsigned char>(query_.front()) < 128 && pos-start == 3) {
                    const auto second = static_cast<unsigned char>(source[start+1]);
                    if ((lead == 0xea && second >= 0xb0) || lead == 0xeb || lead == 0xec ||
                        (lead == 0xed && second < 0x9e)) continue;
                }
                length = fold_->CaseConvertString(bytes, sizeof(bytes), source.data()+start, pos-start);
                if (!length) throw Error(L"검색 문자를 변환할 수 없습니다.");
            } else if (fold_ && lead >= 'A' && lead <= 'Z') bytes[0] += 'a' - 'A';
            if (!matched && length == 1 && bytes[0] != query_.front()) continue;
            for (size_t i = 0; i < length; ++i) {
                origins[slot] = i ? source.npos : start;
                if (++slot == n) slot = 0;
                while (matched && query_[matched] != bytes[i]) matched = prefix[matched-1];
                if (query_[matched] == bytes[i]) ++matched;
                if (matched != n) continue;
                const auto at = origins[slot];
                if (i+1 != length || at == source.npos) {
                    matched = prefix[n-1];
                    continue;
                }
                matched = 0;
                ++result.count;
                if (source.substr(at, pos-at) == value_) continue;
                if (!result.end) result.first = result.end = at;
                if (result.text.size() + (at-result.end) + value_.size() > maxTextBytes - result.first)
                    throw Error(L"바꾸기 결과가 너무 큽니다.");
                result.text.append(source.substr(result.end, at-result.end));
                result.text += value_;
                result.end = pos;
            }
        }
        if (result.end && source.size() - (result.end-result.first) + result.text.size() > maxTextBytes)
            throw Error(L"바꾸기 결과가 너무 큽니다.");
        return result;
    }
};
} // namespace docedit
