#include "document.hpp"

#include <md4c.h>
extern "C" {
#include <entity.h>
}
#include <algorithm>
#include <exception>
#include <stdexcept>

namespace fw3::text {
namespace {

void codepoint(std::wstring& value, unsigned cp) {
    if (!cp || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    if (cp > 0xffff) {
        value += static_cast<wchar_t>(0xd800 + ((cp - 0x10000) >> 10));
        cp = 0xdc00 + ((cp - 0x10000) & 0x3ff);
    }
    value += static_cast<wchar_t>(cp);
}

std::wstring entity(std::wstring_view value) {
    std::wstring output;
    if (value.starts_with(L"&#")) {
        value.remove_prefix(2);
        const unsigned base = value.starts_with(L"x") || value.starts_with(L"X") ? 16 : 10;
        if (base == 16) value.remove_prefix(1);
        unsigned cp = 0;
        for (const auto ch : value) {
            if (ch == L';' || cp > 0x10ffff) break;
            const auto digit = ch >= L'a' ? ch - L'a' + 10 : ch >= L'A' ? ch - L'A' + 10 : ch - L'0';
            cp = cp * base + digit;
        }
        codepoint(output, cp);
        return output;
    }
    std::string key;
    key.reserve(value.size());
    for (const auto ch : value) key.push_back(static_cast<char>(ch));
    if (const auto* entry = entity_lookup(key.data(), key.size())) {
        codepoint(output, entry->codepoints[0]);
        if (entry->codepoints[1]) codepoint(output, entry->codepoints[1]);
        return output;
    }
    return std::wstring(value);
}

struct List {
    bool ordered;
    unsigned next;
    std::wstring prefix;
    size_t line{};
};

struct Markdown {
    const Document& doc;
    std::stop_token stop;
    View view;
    Row row;
    std::vector<List> lists;
    std::vector<unsigned> spans;
    std::exception_ptr failure;
    size_t codeLine{};
    size_t shown{};
    size_t nextSourceLine = 1;
    unsigned heading{};
    unsigned quoteDepth{};
    unsigned underlineDepth{};
    bool inCode{};
    bool inTable{};
    bool header{};

    Markdown(const Document& doc, std::stop_token stop) : doc(doc), stop(stop) {}

    void restore_tab_indent() {
        if (!row.line || row.line > doc.starts.size() || row.cells.front().empty()) return;
        const auto source = doc.line(row.line - 1);
        const auto prefix = source.substr(0, source.find_first_not_of(L" \t"));
        if (prefix.find(L'\t') == prefix.npos) return;

        // Markdown consumes leading tabs as block syntax and expands the rest
        // into spaces. Replace that indentation once, including nested list depth.
        auto& first = row.cells.front().front().text;
        const auto expanded = inCode ? first.find_first_not_of(L" \t") : 0;
        first.replace(0, expanded, prefix);
        row.indent = 0;
    }

    void add_blank_lines_before(size_t line) {
        while (nextSourceLine < line && nextSourceLine <= doc.starts.size()) {
            const auto index = nextSourceLine++ - 1;
            // A final newline already ends the preceding rendered row.
            if (doc.starts[index] == doc.text.size()) break;
            if (doc.line(index).find_first_not_of(L" \t") == std::wstring_view::npos)
                view.rows.emplace_back(index + 1).cells.emplace_back();
        }
    }

    void finish() {
        if (row.cells.empty() && !row.rule) return;
        if (row.line) {
            add_blank_lines_before(row.line);
            nextSourceLine = std::max(nextSourceLine, row.line + 1);
        }
        if (inTable) measure_cells(view, row);
        else if (!row.cells.empty()) {
            restore_tab_indent();
            size_t width = 0;
            for (const auto& run : row.cells.front())
                for (const auto ch : run.text) width += ch == L'\t' ? 4 : (ch >= 0x2e80 ? 2 : 1);
            if (row.heading <= 3 && row.heading) width *= 2;
            view.widest = std::max(view.widest, width + row.indent * 2);
        }
        view.rows.push_back(std::move(row));
        row = Row();
        shown = 0;
    }

    void start_cell() {
        if (row.cells.empty()) {
            row.heading = heading;
            row.indent = quoteDepth + static_cast<unsigned>(lists.size());
            row.tableHeader = header;
            row.tabular = inTable;
            row.codeBlock = inCode;
            row.quoted = quoteDepth != 0;
            row.cells.emplace_back();
            for (auto& list : lists) {
                if (!list.prefix.empty() && !inTable) {
                    append(row.cells.back(), list.prefix, accent);
                    shown += list.prefix.size();
                    list.prefix.clear();
                    row.line = std::max(row.line, list.line);
                }
            }
        } else {
            ++shown; // cell separator
            row.cells.emplace_back();
        }
    }

    void ensure_cell() {
        if (row.cells.empty()) start_cell();
    }

    void note_line(const wchar_t* pointer) {
        if (row.line || std::less<const wchar_t*>{}(pointer, doc.text.data()) ||
            !std::less<const wchar_t*>{}(pointer, doc.text.data() + doc.text.size())) return;
        row.line = doc.line_at(static_cast<size_t>(pointer - doc.text.data()));
    }

    void enter(MD_BLOCKTYPE block, void* detail) {
        switch (block) {
        case MD_BLOCK_H:
            heading = static_cast<MD_BLOCK_H_DETAIL*>(detail)->level;
            break;
        case MD_BLOCK_QUOTE:
            ++quoteDepth;
            break;
        case MD_BLOCK_UL:
            finish();
            lists.push_back({false, 0, {}});
            break;
        case MD_BLOCK_OL:
            finish();
            lists.push_back({true, static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start, {}});
            break;
        case MD_BLOCK_LI: {
            finish();
            const auto& item = *static_cast<MD_BLOCK_LI_DETAIL*>(detail);
            auto& list = lists.back();
            list.line = item.is_task ? doc.line_at(item.task_mark_offset) : 0;
            list.prefix = list.ordered ? std::to_wstring(list.next++) + L". " : L"• ";
            if (item.is_task) list.prefix += item.task_mark == L' ' ? L"☐ " : L"☑ ";
            break;
        }
        case MD_BLOCK_CODE: {
            const auto& code = *static_cast<MD_BLOCK_CODE_DETAIL*>(detail);
            inCode = true;
            codeLine = doc.line_at(code.source_offset) + (code.fence_char ? 1 : 0);
            break;
        }
        case MD_BLOCK_HR:
            row.rule = true;
            row.line = doc.line_at(static_cast<MD_BLOCK_HR_DETAIL*>(detail)->source_offset);
            break;
        case MD_BLOCK_TABLE:
            inTable = true;
            break;
        case MD_BLOCK_THEAD:
            header = true;
            break;
        case MD_BLOCK_TD:
        case MD_BLOCK_TH: {
            start_cell();
            const auto align = static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
            row.alignments.push_back(align == MD_ALIGN_CENTER ? Alignment::center :
                                     align == MD_ALIGN_RIGHT ? Alignment::right : Alignment::left);
            break;
        }
        default:
            break;
        }
    }

    void leave(MD_BLOCKTYPE block) {
        underlineDepth = 0;
        switch (block) {
        case MD_BLOCK_P:
        case MD_BLOCK_TR:
        case MD_BLOCK_HR:
            finish();
            break;
        case MD_BLOCK_LI:
            if (!lists.back().prefix.empty()) ensure_cell();
            finish();
            break;
        case MD_BLOCK_H:
            finish();
            heading = 0;
            break;
        case MD_BLOCK_CODE:
            finish();
            inCode = false;
            break;
        case MD_BLOCK_QUOTE:
            --quoteDepth;
            break;
        case MD_BLOCK_OL:
        case MD_BLOCK_UL:
            lists.pop_back();
            break;
        case MD_BLOCK_TABLE:
            inTable = false;
            break;
        case MD_BLOCK_THEAD:
            header = false;
            break;
        default:
            break;
        }
    }

    void text(MD_TEXTTYPE kind, std::wstring_view value) {
        if (kind == MD_TEXT_BR || kind == MD_TEXT_SOFTBR) {
            finish();
            return;
        }
        if (kind == MD_TEXT_HTML) {
            if (value == L"<u>") { ++underlineDepth; return; }
            if (value == L"</u>" && underlineDepth) { --underlineDepth; return; }
        }
        unsigned ink = kind == MD_TEXT_CODE ? mono : normal;
        if (underlineDepth) ink |= underline;
        for (const auto flags : spans) ink |= flags;
        if (inCode) {
            while (!value.empty()) {
                const auto end = value.find(L'\n');
                ensure_cell();
                row.line = codeLine;
                append(row.cells.back(), kind == MD_TEXT_NULLCHAR ? std::wstring_view(L"\ufffd") :
                       value.substr(0, end), ink | mono);
                if (end == value.npos) break;
                finish();
                ++codeLine;
                value.remove_prefix(end + 1);
            }
            return;
        }
        ensure_cell();
        note_line(value.data());
        if (row.line) add_blank_lines_before(row.line);
        std::wstring decoded;
        if (kind == MD_TEXT_ENTITY) decoded = entity(value);
        else if (kind == MD_TEXT_NULLCHAR) decoded = L"\ufffd";
        const auto display = decoded.empty() ? value : std::wstring_view(decoded);
        if (row.line && row.line <= doc.starts.size()) {
            const auto base = doc.text.data() + doc.starts[row.line - 1];
            const auto less = std::less<const wchar_t*>{};
            if (!less(value.data(), base) && less(value.data(), base + doc.line(row.line - 1).size())) {
                const auto column = static_cast<size_t>(value.data() - base);
                if (column != shown || ink || display.size() != value.size() || inTable)
                    view.markdownSpans.push_back({uint32_t(view.rows.size()), uint32_t(shown),
                        uint32_t(display.size()), uint32_t(column), uint32_t(value.size()), ink});
            }
        }
        append(row.cells.back(), display, ink);
        shown += display.size();
    }

    template <class Function>
    static int invoke(void* state, Function&& function) noexcept {
        auto& self = *static_cast<Markdown*>(state);
        if (self.stop.stop_requested()) return -1;
        try {
            function(self);
            return 0;
        } catch (...) {
            self.failure = std::current_exception();
            return -1;
        }
    }
};

unsigned span_ink(MD_SPANTYPE type) {
    switch (type) {
    case MD_SPAN_STRONG: return bold;
    case MD_SPAN_EM: return italic;
    case MD_SPAN_DEL: return strike;
    case MD_SPAN_CODE: return mono;
    case MD_SPAN_A: return accent | underline;
    case MD_SPAN_IMG: return muted | italic;
    default: return normal;
    }
}

} // namespace

View markdown(const Document& doc, std::stop_token stop) {
    Markdown state(doc, stop);
    const MD_PARSER parser{
        0, MD_DIALECT_GITHUB | MD_FLAG_NOHTMLBLOCKS |
           (doc.extension == L".fw3doc" ? MD_FLAG_FW3_DASH_RULE : 0u),
        [](MD_BLOCKTYPE block, void* detail, void* data) {
            return Markdown::invoke(data, [&](auto& md) { md.enter(block, detail); });
        },
        [](MD_BLOCKTYPE block, void*, void* data) {
            return Markdown::invoke(data, [&](auto& md) { md.leave(block); });
        },
        [](MD_SPANTYPE type, void*, void* data) {
            return Markdown::invoke(data, [&](auto& md) { md.spans.push_back(span_ink(type)); });
        },
        [](MD_SPANTYPE, void*, void* data) {
            return Markdown::invoke(data, [](auto& md) { md.spans.pop_back(); });
        },
        [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* data) {
            return Markdown::invoke(data, [&](auto& md) { md.text(type, {text, size}); });
        },
        nullptr, nullptr
    };
    const int result = md_parse(doc.text.data(), static_cast<MD_SIZE>(doc.text.size()), &parser, &state);
    if (state.failure) std::rethrow_exception(state.failure);
    if (result) throw std::runtime_error("Could not render Markdown.");
    state.finish();
    state.add_blank_lines_before(doc.starts.size() + 1);
    return std::move(state.view);
}

} // namespace fw3::text
