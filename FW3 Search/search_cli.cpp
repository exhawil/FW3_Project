#include "index.hpp"
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <vector>
#include <stdexcept>

namespace {
constexpr auto usage =
    "FW3 Search CLI\n"
    "  fw3search-cli catalog-filter QUERY EXTENSIONS [CATALOG]\n"
    "  fw3search-cli benchmark-index FOLDER\n"
    "Reads UTF-8 'id<TAB>filename' rows from stdin or a catalog file.\n"
    "Writes matching decimal IDs, one per line, in input order.\n"
    "Use an empty argument for an unrestricted query or extension filter.\n";

std::wstring_view filename(std::string_view input, std::vector<wchar_t>& buffer) {
    if (input.empty()) return {};
    // A UTF-8 byte string never expands to more UTF-16 units than its byte count.
    if (buffer.size() < input.size()) buffer.resize(input.size());
    const auto length = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),
        static_cast<int>(input.size()),buffer.data(),static_cast<int>(buffer.size()));
    if (!length) throw std::runtime_error("Invalid UTF-8 filename");
    return {buffer.data(),static_cast<size_t>(length)};
}

void benchmarkIndex(const wchar_t* path) {
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    struct TemporaryCache {
        std::filesystem::path file;
        ~TemporaryCache() { DeleteFileW(file.c_str()); }
    };
    const TemporaryCache cache{std::filesystem::temp_directory_path() /
        (L"FW3Search-Benchmark-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()) + L".bin")};
    std::puts("source,index_ms,list_ms,total_ms,rows,updated_records");
    for (const bool rebuild : {true, false}) {
        const auto start = Clock::now();
        const auto folder = ntfs::identify(path);
        const auto loaded = ntfs::readCachedIndex(folder.volume, cache.file, rebuild, {});
        const auto indexed = Clock::now();
        auto listing = ntfs::collect(loaded.index, folder, true, {});
        ntfs::sort(listing, ntfs::nameColumn, false, {});
        const auto finished = Clock::now();
        if (!rebuild && !loaded.updatedRecords) throw std::runtime_error("The benchmark could not reuse the cache.");
        const auto updated = loaded.updatedRecords ? std::to_string(*loaded.updatedRecords) : std::string{};
        std::printf("%s,%.3f,%.3f,%.3f,%zu,%s\n", rebuild ? "full" : "cache",
            Milliseconds(indexed - start).count(), Milliseconds(finished - indexed).count(),
            Milliseconds(finished - start).count(), listing.rows.size(), updated.c_str());
        if (rebuild && (!loaded.checkpoint || !ntfs::saveIndexCache(*loaded.index, *loaded.checkpoint, {})))
            throw std::runtime_error("A valid NTFS change journal and a writable cache folder are required.");
    }
    std::printf("cache_bytes,%llu\n", static_cast<unsigned long long>(std::filesystem::file_size(cache.file)));
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        if (argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--help")) {
            std::fputs(usage,stdout);
            return 0;
        }
        if (argc == 3 && std::wstring_view(argv[1]) == L"benchmark-index") {
            benchmarkIndex(argv[2]);
            return 0;
        }
        if ((argc != 4 && argc != 5) || std::wstring_view(argv[1]) != L"catalog-filter")
            throw std::runtime_error("Use --help for usage");
        _setmode(_fileno(stdin),_O_BINARY);
        _setmode(_fileno(stdout),_O_BINARY);
        if (argc == 5) {
            FILE* input{};
            if (_wfreopen_s(&input,argv[4],L"rb",stdin)) throw std::runtime_error("Could not open catalog");
        }
        const auto filter = ntfs::makeFilter(argv[2],ntfs::ItemKind::Files,argv[3]);
        std::vector<wchar_t> name;
        char row[65536];
        while (std::fgets(row,sizeof(row),stdin)) {
            std::string_view line(row);
            if (!line.ends_with('\n') && !std::feof(stdin)) throw std::runtime_error("Catalog row is too long");
            while (line.ends_with('\r') || line.ends_with('\n')) line.remove_suffix(1);
            const auto boundary = line.find('\t');
            if (!boundary || boundary == line.npos) throw std::runtime_error("Invalid catalog row");
            std::uint64_t id{};
            const auto parsed = std::from_chars(line.data(),line.data()+boundary,id);
            if (parsed.ec != std::errc{} || parsed.ptr != line.data()+boundary)
                throw std::runtime_error("Invalid catalog ID");
            if (ntfs::catalogNameMatches(filename(line.substr(boundary+1),name),filter)) {
                // The ID has already been validated. Reuse its decimal representation.
                size_t start = 0;
                while (start + 1 < boundary && row[start] == '0') ++start;
                row[boundary] = '\n';
                const auto size = boundary + 1 - start;
                if (std::fwrite(row+start,1,size,stdout) != size)
                    throw std::runtime_error("Could not write matching IDs");
            }
        }
        if (std::ferror(stdin) || std::fflush(stdout)) throw std::runtime_error("Catalog stream failed");
        return 0;
    } catch (const ntfs::Error& error) {
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, error.text.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (bytes > 0) {
            std::string message(bytes, '\0');
            WideCharToMultiByte(CP_UTF8, 0, error.text.c_str(), -1, message.data(), bytes, nullptr, nullptr);
            std::fprintf(stderr, "%s\n", message.c_str());
        }
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what());
        return 2;
    }
}
