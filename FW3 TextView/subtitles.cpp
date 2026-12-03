#include "document.hpp"

#include <stdexcept>

namespace fw3::text {
namespace {

std::wstring_view trim(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t");
    return first == value.npos ? std::wstring_view{} : value.substr(first, value.find_last_not_of(L" \t") - first + 1);
}

bool digits(std::wstring_view text) {
    return !text.empty() && text.find_first_not_of(L"0123456789") == text.npos;
}

bool subtime(std::wstring_view value, bool vtt) {
    const auto fraction = value.find_last_of(L".,");
    if (fraction == value.npos || value.size() - fraction != 4 || !digits(value.substr(fraction + 1)) ||
        (vtt && value[fraction] != L'.')) return false;
    const auto base = value.substr(0, fraction);
    if (base.size() < 5) return false;
    const auto minuteSecond = base.substr(base.size() - 5);
    if (!digits(minuteSecond.substr(0, 2)) || minuteSecond[2] != L':' ||
        !digits(minuteSecond.substr(3, 2)) || minuteSecond[0] > L'5' || minuteSecond[3] > L'5') return false;
    if (base.size() == 5) return vtt;
    return base.size() >= 8 && base[base.size() - 6] == L':' && digits(base.substr(0, base.size() - 6));
}

std::wstring_view time_pair(std::wstring_view line, bool vtt) {
    line = trim(line);
    const auto arrow = line.find(L"-->");
    if (arrow == line.npos || !subtime(trim(line.substr(0, arrow)), vtt)) return {};
    const auto right = trim(line.substr(arrow + 3));
    const auto time = right.substr(0, right.find_first_of(L" \t"));
    if (!subtime(time, vtt)) return {};
    return line.substr(0, static_cast<size_t>(time.data() - line.data()) + time.size());
}

void add_row(View& view, size_t index, std::wstring_view time, std::wstring_view label, unsigned ink) {
    Row row(index + 1);
    row.cells.resize(2);
    append(row.cells[0], time, accent | mono);
    append(row.cells[1], label, ink);
    measure_cells(view, row);
    view.rows.push_back(std::move(row));
}

} // namespace

View subtitles(const Document& doc, std::stop_token stop) {
    View view;
    view.table = true;
    const bool vtt = doc.extension == L".vtt" || doc.line(0).starts_with(L"WEBVTT");
    size_t i = 0;
    const size_t lines = doc.starts.size();
    if (vtt) {
        const auto header = doc.line(0);
        if (header != L"WEBVTT" && !header.starts_with(L"WEBVTT ") && !header.starts_with(L"WEBVTT\t"))
            throw std::runtime_error("Missing WEBVTT header.");
        for (i = 1; i < lines && !trim(doc.line(i)).empty(); ++i) {}
    }
    while (i < lines) {
        if (stop.stop_requested()) throw std::runtime_error("Cancelled.");
        const auto current = trim(doc.line(i));
        if (current.empty()) { ++i; continue; }

        const auto begin = i;
        while (i < lines && !trim(doc.line(i)).empty()) ++i;
        if (vtt && (current == L"STYLE" || current == L"REGION" || current == L"NOTE" ||
                    current.starts_with(L"NOTE ") || current.starts_with(L"NOTE\t"))) continue;

        auto timing = begin;
        auto time = time_pair(doc.line(timing), vtt);
        if (time.empty() && begin + 1 < i && (vtt || digits(current)))
            time = time_pair(doc.line(++timing), vtt);
        if (time.empty())
            throw std::runtime_error("Invalid subtitle timing at source line " + std::to_string(timing + 1) + '.');
        add_row(view, timing, time, timing != begin ? current : std::wstring_view{}, muted);
        for (auto caption = timing + 1; caption < i; ++caption)
            add_row(view, caption, {}, doc.line(caption), normal);
    }
    return view;
}

} // namespace fw3::text
