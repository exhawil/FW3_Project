#pragma once

#include "Fw3DocumentUi.hpp"
#include "syntax_profile.hpp"
#include "file_state.hpp"
#include "find.hpp"
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fw3::text {

std::string source_utf8(std::wstring_view text);
std::vector<std::string> available_lexers();

class SourceView {
public:
    explicit SourceView(const ui::Context& ui) : ui_(ui) {}
    bool create(HWND parent, HINSTANCE instance);
    HWND hwnd() const noexcept { return hwnd_; }
    void set_document(std::string_view utf8, size_t lines);
    void set_syntax(const SyntaxProfile* syntax, const char* lexer);
    void appearance();
    void set_zoom(int points);
    void set_wrap(bool enabled);
    size_t first_line() const;
    void go_to_line(size_t line);
    void focus_line(size_t line);
    void update_braces();
    std::optional<TextRange> selection() const;
    void clear_selection();
    void set_marks(std::span<const Mark> marks);
    void paint_find(const Document* doc, const FindIndex* index, std::optional<FindMatch> active = {});
    void reveal_match(FindMatch hit, size_t length);

private:
    LRESULT send(UINT message, WPARAM wp = 0, LPARAM lp = 0) const;
    void colors();
    void margins();

    const ui::Context& ui_;
    HWND hwnd_{};
    size_t lines_{};
    int zoom_{};
    const SyntaxProfile* profile_{};
    std::string lexer_;
    bool marked_{};
    LRESULT findFirst_{}, findLast_{};
};

} // namespace fw3::text
