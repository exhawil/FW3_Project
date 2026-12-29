#include "find.hpp"

#include <windows.h>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace fw3::text {
namespace {

constexpr size_t stride = 128;

std::wstring_view text_at(const Document& doc, bool preview, size_t row, size_t cell, std::wstring& joined) {
    if (!preview) return doc.line(row);
    const auto& runs = doc.preview.rows[row].cells[cell];
    if (runs.empty()) return {};
    if (runs.size() == 1) return runs.front().text;
    joined.clear();
    for (const auto& run : runs) joined.append(run.text);
    return joined;
}

void check_stop(std::stop_token stop) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled.");
}

// Split large cells into ranges of candidate start positions. The overlap
// keeps a match crossing a boundary, including UTF-16 surrogate pairs.
size_t next_match(const TextQuery& query, std::wstring_view text, size_t from, std::stop_token stop) {
    constexpr size_t chunk = 65536;
    while (stop.stop_possible() && text.size() - from > chunk + query.size()) {
        check_stop(stop);
        const size_t boundary = from + chunk;
        const size_t limit = boundary + query.size() - 1;
        const auto hit = query.next(text.substr(0, limit), from);
        if (hit != text.npos) return hit;
        from = boundary;
    }
    return query.next(text, from);
}

// Search a bounded neighbourhood of the viewport before building the full
// index. Never skip an oversized cell: a later result could be incorrect.
std::optional<FindMatch> nearby_match(const Document& doc, const TextQuery& query,
                                      FindOrigin origin, std::stop_token stop) {
    const auto& rows = doc.preview.rows;
    if (rows.empty()) return {};
    size_t row = origin.row < rows.size() ? origin.row : 0;
    size_t budget = 16384;
    std::wstring joined;
    for (size_t i = 0; i < rows.size() && i < 128; ++i) {
        check_stop(stop);
        if (origin.backwards) row = row ? row - 1 : rows.size() - 1;
        const auto& cells = rows[row].cells;
        for (size_t j = 0; j < cells.size(); ++j) {
            const auto cell = origin.backwards ? cells.size() - j - 1 : j;
            if (!budget) return {};
            --budget;
            for (const auto& run : cells[cell]) {
                if (run.text.size() >= budget) return {};
                budget -= run.text.size() + 1;
            }
            const auto text = text_at(doc, true, row, cell, joined);
            auto offset = query.next(text);
            if (offset == text.npos) continue;
            // Reverse navigation uses the same non-overlapping matches as the index.
            if (origin.backwards) {
                for (;;) {
                    const auto next = query.next(text, offset + query.size());
                    if (next == text.npos) break;
                    offset = next;
                }
            }
            return FindMatch{static_cast<uint32_t>(row), static_cast<uint32_t>(cell),
                             static_cast<uint32_t>(offset)};
        }
        if (!origin.backwards && ++row == rows.size()) row = 0;
    }
    return {};
}

} // namespace

TextQuery::TextQuery(std::wstring text, bool matchCase) : text_(std::move(text)), matchCase_(matchCase) {
    if (text_.empty() || text_.size() > 32767 || text_.find_first_of(L"\r\n") != text_.npos)
        throw std::invalid_argument("The query must contain 1–32767 characters on one line.");
    // These UTF-16 ranges have no case variants. Keep Windows ordinal
    // comparison for mixed scripts and for long, repetitive patterns.
    if (!matchCase_ && text_.size() <= 32) {
        matchCase_ = std::all_of(text_.begin(), text_.end(), [](wchar_t ch) {
            return (ch >= 0xAC00 && ch <= 0xD7A3) || (ch >= 0x4E00 && ch <= 0x9FFF) ||
                   (ch >= L'0' && ch <= L'9') || ch == L' ' || ch == L'\t' ||
                   ch == L'.' || ch == L'-' || ch == L'_' || ch == L'/';
        });
    }
}

size_t TextQuery::next(std::wstring_view text, size_t from) const noexcept {
    if (from >= text.size() || text.size() - from < text_.size()) return text.npos;
    if (matchCase_) return text.find(text_, from);
    const auto rest = text.substr(from);
    // FindStringOrdinal leaves offsets in the original UTF-16 text.
    const auto match = FindStringOrdinal(FIND_FROMSTART, rest.data(), static_cast<int>(rest.size()),
                                         text_.data(), static_cast<int>(text_.size()), TRUE);
    return match < 0 ? text.npos : from + static_cast<size_t>(match);
}

void visit_matches(const Document& doc, const TextQuery& query, bool preview,
                   const MatchVisitor& visitor, std::stop_token stop) {
    std::wstring joined;
    const auto rows = preview ? doc.preview.rows.size() : doc.starts.size();
    for (size_t row = 0; row < rows; ++row) {
        if ((row & 127) == 0) check_stop(stop);
        const auto columns = preview ? doc.preview.rows[row].cells.size() : 1;
        for (size_t cell = 0; cell < columns; ++cell) {
            if (cell && (cell & 127) == 0) check_stop(stop);
            const auto text = text_at(doc, preview, row, cell, joined);
            size_t offset = 0;
            for (size_t i = 0; (offset = next_match(query, text, offset, stop)) != text.npos; ++i) {
                if ((i & 4095) == 0) check_stop(stop);
                visitor({static_cast<uint32_t>(row), static_cast<uint32_t>(cell), static_cast<uint32_t>(offset)});
                offset += query.size();
            }
        }
    }
}

FindIndex::FindIndex(const Document& doc, TextQuery query, bool preview, std::stop_token stop)
    : query_(std::move(query)), preview_(preview) {
    visit_matches(doc, query_, preview_, [&](FindMatch hit) {
        if (groups_.empty() || groups_.back().row != hit.row || groups_.back().cell != hit.cell)
            groups_.push_back({count_, checkpoints_.size(), hit.row, hit.cell, hit.offset});
        const auto local = count_ - groups_.back().index;
        if (local && local % stride == 0) checkpoints_.push_back(hit.offset);
        ++count_;
    }, stop);
}

size_t FindIndex::at_or_after(size_t row) const noexcept {
    const auto group = std::lower_bound(groups_.begin(), groups_.end(), row,
        [](const Group& group, size_t row) { return group.row < row; });
    return group == groups_.end() ? count_ : group->index;
}

FindMatch FindIndex::match(const Document& doc, size_t index) const {
    const auto next = std::upper_bound(groups_.begin(), groups_.end(), index,
        [](size_t value, const Group& group) { return value < group.index; });
    const auto& group = *std::prev(next);
    auto steps = index - group.index;
    auto offset = static_cast<size_t>(group.first);
    if (const auto checkpoint = steps / stride) offset = checkpoints_[group.checkpoints + checkpoint - 1];
    steps %= stride;
    if (steps) {
        std::wstring joined;
        const auto text = text_at(doc, preview_, group.row, group.cell, joined);
        for (size_t i = 0; i < steps; ++i) offset = query_.next(text, offset + query_.size());
    }
    return {group.row, group.cell, static_cast<uint32_t>(offset)};
}

void FindIndex::visit(const Document& doc, uint32_t row, uint32_t cell, size_t from, size_t to,
                      const MatchVisitor& visitor) const {
    if (from >= to) return;
    const auto group = std::lower_bound(groups_.begin(), groups_.end(), std::pair{row, cell},
        [](const Group& group, auto key) { return std::pair{group.row, group.cell} < key; });
    if (group == groups_.end() || group->row != row || group->cell != cell || group->first >= to) return;
    const auto next = std::next(group);
    const auto end = next == groups_.end() ? checkpoints_.end() : checkpoints_.begin() + next->checkpoints;
    const auto begin = checkpoints_.begin() + group->checkpoints;
    const auto low = from >= query_.size() ? from - query_.size() + 1 : 0;
    const auto checkpoint = std::upper_bound(begin, end, low);
    size_t offset = checkpoint == begin ? group->first : *std::prev(checkpoint);
    std::wstring joined;
    const auto text = text_at(doc, preview_, row, cell, joined).substr(0, to + query_.size() - 1);
    while (offset < to && offset != text.npos) {
        if (offset + query_.size() > from) visitor({row, cell, static_cast<uint32_t>(offset)});
        offset = query_.next(text, offset + query_.size());
    }
}

FindWorker::FindWorker() : thread_([this](std::stop_token stop) { run(stop); }) {}

void FindWorker::submit(std::shared_ptr<FindTask> task, std::shared_ptr<const Document> document,
                        TextQuery query, bool preview) {
    {
        const std::lock_guard lock(mutex_);
        pending_.emplace(Request{std::move(task), std::move(document), std::move(query), preview});
    }
    changed_.notify_one();
}

void FindWorker::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, stop, [&] { return pending_.has_value(); });
        if (stop.stop_requested()) return;
        auto request = std::move(*pending_);
        pending_.reset();
        lock.unlock();

        auto& task = *request.task;
        std::stop_callback onExit(stop, [&] { task.cancellation.request_stop(); });
        if (task.cancellation.stop_requested()) continue;
        try {
            if (request.preview && task.origin) {
                if (const auto hit = nearby_match(*request.document, request.query, *task.origin,
                                                  task.cancellation.get_token())) {
                    task.first = *hit;
                    task.firstLength = static_cast<uint32_t>(request.query.size());
                    task.firstReady.store(true, std::memory_order_release);
                    if (task.notify && !task.cancellation.stop_requested()) task.notify();
                }
            }
            task.index.emplace(*request.document, std::move(request.query), request.preview,
                               task.cancellation.get_token());
        } catch (...) {
            // A completed request without an index reports failure to its owner.
        }
        task.ready.store(true, std::memory_order_release);
        // The UI reads only its current task. No result pointer is posted,
        // so a cancelled job cannot install an index for a different document.
        if (task.notify && !task.cancellation.stop_requested()) task.notify();
    }
}

} // namespace fw3::text
