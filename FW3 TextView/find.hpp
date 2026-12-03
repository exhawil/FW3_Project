#pragma once

#include "document.hpp"
#include <optional>

namespace fw3::text {

struct FindMatch {
    uint32_t row{}, cell{}, offset{};
    bool operator==(const FindMatch&) const = default;
};

class TextQuery {
public:
    TextQuery(std::wstring text, bool matchCase);
    size_t size() const noexcept { return text_.size(); }
    size_t next(std::wstring_view text, size_t from = 0) const noexcept;

private:
    std::wstring text_;
    bool matchCase_;
};

using MatchVisitor = std::function<void(FindMatch)>;
void visit_matches(const Document& doc, const TextQuery& query, bool preview,
                   const MatchVisitor& visitor, std::stop_token stop = {});

class FindIndex {
public:
    FindIndex(const Document& doc, TextQuery query, bool preview, std::stop_token stop);
    size_t count() const noexcept { return count_; }
    size_t term_size() const noexcept { return query_.size(); }
    bool preview() const noexcept { return preview_; }
    size_t at_or_after(size_t row) const noexcept;
    FindMatch match(const Document& doc, size_t index) const;
    void visit(const Document& doc, uint32_t row, uint32_t cell, size_t from, size_t to,
               const MatchVisitor& visitor) const;

private:
    struct Group {
        size_t index, checkpoints;
        uint32_t row, cell, first;
    };

    TextQuery query_;
    bool preview_;
    size_t count_{};
    std::vector<Group> groups_;
    std::vector<uint32_t> checkpoints_;
};

} // namespace fw3::text
