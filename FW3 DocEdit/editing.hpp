#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace docedit {
struct Counts {
    size_t bytes{}, characters{}, nonSpace{}, words{}, lines{}, crlf{}, lf{}, cr{};
};
Counts counts(std::string_view text);
enum class Change {
    trim, blanks, sort, descending, unique, lf, crlf, heading1, heading2, heading3, bullet, ordered, quote, code
};
std::string transform_lines(std::string_view text, Change change, std::string_view newline);
struct Heading { size_t line; unsigned level; std::string_view text; };
std::vector<Heading> headings(std::string_view text);
}
