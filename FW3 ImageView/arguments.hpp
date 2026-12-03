#pragma once
#include "archive.hpp"
#include <limits>
#include <string_view>

namespace imageview {
struct UsageError { const wchar_t* message; };
struct Target {
    fs::path path;
    Selection selection;
    bool folder = false;
};

inline Target parse_target(int argc, wchar_t** argv) {
    if (argc < 1 || !*argv[0]) throw UsageError{L"A file path is required."};
    Target target{argv[0], {}};
    if (argc > 1) {
        if (argc != 3 || !*argv[2]) throw UsageError{L"Use --page N or --entry NAME."};
        const std::wstring_view flag = argv[1];
        if (flag == L"--page") {
            for (const auto digit : std::wstring_view(argv[2])) {
                constexpr auto max = std::numeric_limits<uint32_t>::max();
                if (digit < L'0' || digit > L'9' || target.selection.page > (max - (digit - L'0')) / 10)
                    throw UsageError{L"Page numbers start at 1."};
                target.selection.page = target.selection.page * 10 + (digit - L'0');
            }
            if (!target.selection.page) throw UsageError{L"Page numbers start at 1."};
        } else if (flag == L"--entry") target.selection.entry = argv[2];
        else throw UsageError{L"Use --page N or --entry NAME."};
        if (!is_archive(target.path)) throw UsageError{L"--page and --entry require an archive."};
    }
    return target;
}
}
