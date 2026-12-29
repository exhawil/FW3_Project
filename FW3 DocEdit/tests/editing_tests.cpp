#include "../editing.hpp"
#include "../replacement.hpp"
#include <cstdio>

int main() {
    using docedit::Change;
    int failures{};
    auto expect = [&](bool valid, const char* name) {
        if (!valid) { std::fprintf(stderr, "FAIL %s\n", name); ++failures; }
    };
    auto replace = [&](std::string source, const char* query, const char* value,
                       const char* expected, size_t count, bool exact = false) {
        const auto result = docedit::ReplacePlan(query, value, exact)(source);
        source.replace(result.first, result.end-result.first, result.text);
        expect(source == expected && result.count == count, query);
    };
    replace("한글 한글", "한", "한한", "한한글 한한글", 2);
    replace("ABCDEabc", "ABC", "", "DE", 2);
    replace("ABCDEabc", "ABC", "", "DEabc", 1, true);
    replace("aaaaa", "aa", "b", "bba", 2);
    replace("ß ßs ss", "s", "x", "ß ßx xx", 3);
    replace("ß ßs ss", "SS", "😀", "😀 😀s 😀", 3);
    replace("ssßs", "sss", "X", "sXs", 1);
    replace("kKK", "k", "k", "kkk", 3);
    replace("😀한글", "😀", "", "한글", 1);
    replace("ababababac", "ababac", "x", "ababx", 1);
    const auto c = docedit::counts("가 😀\r\nB\tC\n");
    expect(c.bytes == 14 && c.characters == 6 && c.words == 4 && c.nonSpace == 4 &&
           c.lines == 3 && c.crlf == 1 && c.lf == 1 && c.cr == 0, "UTF-8 and newlines");
    expect(docedit::counts("").lines == 0, "empty");
    expect(docedit::counts("한　글").words == 2, "ideographic space");
    const auto change = [&](Change op, std::string_view source, std::string_view expected, const char* name) {
        expect(docedit::transform_lines(source, op, "\n") == expected, name);
    };
    change(Change::trim, "  a  \r\n\tb\t", "  a\r\n\tb", "trim");
    change(Change::blanks, "\t\n \n\nb", "\t\nb", "collapse");
    change(Change::sort, "한\r\na\nB", "B\r\na\n한", "mixed endings");
    change(Change::descending, "가\n다\n나\n", "다\n나\n가\n", "descending");
    change(Change::unique, "a\r\nb\na", "a\r\nb", "stable unique");
    change(Change::unique, "한\n한\n", "한\n", "unique with terminal newline");
    change(Change::crlf, "\n가\r나", "\r\n가\r\n나", "CRLF");
    change(Change::lf, "\r가\r\n나", "\n가\n나", "LF");
    change(Change::heading2, "  ### 기존", "  ## 기존", "heading");
    change(Change::heading1, "", "# ", "new heading");
    change(Change::ordered, "가\n\t나\n", "1. 가\n\t2. 나\n", "ordered list");
    change(Change::quote, "abc", "> abc", "quote");
    change(Change::bullet, "  abc", "  - abc", "bullet");
    const std::string ticks(3, char(96)), fence(4, char(96));
    change(Change::code, ticks, fence + "\n" + ticks + "\n" + fence, "nested code");
    auto headings = docedit::headings("# A\r\n~~~js\n# hidden\n~~~\n ## 목차\n    # code\n#bad");
    expect(headings.size() == 2 && headings.back().line == 5 && headings.back().level == 2 &&
           headings.back().text == "목차", "outline");
    wchar_t folder[MAX_PATH+1]{}, path[MAX_PATH+1]{};
    const DWORD length = GetTempPathW(MAX_PATH, folder);
    if (length && length < MAX_PATH-14 && GetTempFileNameW(folder, L"FW3", 0, path)) {
        try {
            const auto stamp = docedit::save(path, "한글", {CP_UTF8, true}, true);
            const auto first = docedit::load(path);
            expect(first.encoding.bom && first.text == "한글", "UTF-8 BOM");
            docedit::save(path, "external", {}, true, &stamp);
            bool rejected = false;
            try { docedit::save(path, "overwrite", {}, true, &stamp); }
            catch (const docedit::Error&) { rejected = true; }
            expect(rejected && docedit::load(path).text == "external", "external change");
            for (auto bad : {std::string("a\0b",3),std::string("\xc3",1)}) {
                rejected = false;
                try { docedit::save(path, bad, {}, true); }
                catch (const docedit::Error&) { rejected = true; }
                expect(rejected && docedit::load(path).text == "external", "invalid write");
            }
        } catch (...) { expect(false, "save and verify"); }
        DeleteFileW(path);
    } else expect(false, "make temporary file");
    if (!failures) std::puts("Document editing tests passed");
    return failures ? 1 : 0;
}
