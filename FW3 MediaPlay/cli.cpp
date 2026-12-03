#include "audio_output.hpp"
#include "play_options.hpp"
#include "playback.hpp"
#include "subtitle_text.hpp"

#include <mfreadwrite.h>
#include <propvarutil.h>
#include <cstdio>
#include <cwchar>
#include <span>
#include <string>
#include <string_view>

namespace {
namespace media = fw3::media;
using media::ComPtr;

class ComApartment final {
public:
    ComApartment() = default;
    ~ComApartment() { if (SUCCEEDED(result_)) CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
    explicit operator bool() const {
        if (SUCCEEDED(result_)) return true;
        std::fprintf(stderr, "COM initialization failed (0x%08lX).\n", static_cast<unsigned long>(result_));
        return false;
    }
private:
    HRESULT result_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
};

int report(const wchar_t* path) {
    const ComApartment apartment;
    if (!apartment) return 1;
    int status = 1;
    {
        media::Platform platform;
        ComPtr<IMFSourceReader> reader;
        HRESULT hr = platform.start();
        if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(path, nullptr, &reader);
        if (SUCCEEDED(hr)) {
            PROPVARIANT value;
            PropVariantInit(&value);
            const bool hasDuration = SUCCEEDED(reader->GetPresentationAttribute(
                static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &value)) && value.vt == VT_UI8;
            std::printf("{\"duration100ns\":");
            if (hasDuration) std::printf("%llu", value.uhVal.QuadPart);
            else std::printf("null");
            PropVariantClear(&value);
            std::printf(",\"tracks\":[");
            bool first = true;
            for (DWORD index = 0;; ++index) {
                ComPtr<IMFMediaType> type;
                const HRESULT result = reader->GetNativeMediaType(index, 0, &type);
                if (FAILED(result)) break;
                GUID kind{}, codec{};
                type->GetGUID(MF_MT_MAJOR_TYPE, &kind);
                type->GetGUID(MF_MT_SUBTYPE, &codec);
                const char* name = kind == MFMediaType_Video ? "video" : kind == MFMediaType_Audio ? "audio" : "other";
                char subtype[39]{};
                wchar_t guid[39]{};
                StringFromGUID2(codec, guid, 39);
                WideCharToMultiByte(CP_UTF8, 0, guid, -1, subtype, 39, nullptr, nullptr);
                std::printf("%s{\"index\":%lu,\"type\":\"%s\",\"subtype\":\"%s\"", first ? "" : ",", index, name, subtype);
                first = false;
                UINT32 a{}, b{};
                if (kind == MFMediaType_Video && SUCCEEDED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &a, &b)))
                    std::printf(",\"width\":%u,\"height\":%u", a, b);
                if (kind == MFMediaType_Audio) {
                    if (SUCCEEDED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &a))) std::printf(",\"channels\":%u", a);
                    if (SUCCEEDED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &a))) std::printf(",\"sampleRate\":%u", a);
                }
                std::printf("}");
            }
            std::puts("]}");
            status = 0;
        } else {
            std::fprintf(stderr, "Cannot open media file (0x%08lX).\n", static_cast<unsigned long>(hr));
        }
    }
    return status;
}

void write_json_string(std::wstring_view value) {
    std::putchar('"');
    if (!value.empty()) {
        const int units = static_cast<int>(value.size());
        const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), units, nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<size_t>(size), '\0');
        if (size && WideCharToMultiByte(CP_UTF8, 0, value.data(), units, utf8.data(), size, nullptr, nullptr)) {
            for (const unsigned char byte : utf8) {
                if (byte == '"' || byte == '\\') std::putchar('\\');
                if (byte < 0x20) std::printf("\\u%04x", static_cast<unsigned>(byte));
                else std::putchar(byte);
            }
        }
    }
    std::putchar('"');
}

int report_audio_outputs() {
    const ComApartment apartment;
    if (!apartment) return 1;
    std::vector<media::AudioOutput> outputs;
    std::wstring defaultId;
    const auto result = media::list_audio_outputs(outputs, &defaultId);
    if (FAILED(result)) {
        std::fprintf(stderr, "Cannot enumerate audio outputs (0x%08lX).\n", static_cast<unsigned long>(result));
        return 1;
    }
    std::fputs("{\"default\":", stdout);
    if (defaultId.empty()) std::fputs("null", stdout);
    else write_json_string(defaultId);
    std::fputs(",\"outputs\":[", stdout);
    for (const auto& output : outputs) {
        if (&output != outputs.data()) std::putchar(',');
        std::fputs("{\"id\":", stdout);
        write_json_string(output.id);
        std::fputs(",\"name\":", stdout);
        write_json_string(output.name);
        std::putchar('}');
    }
    std::puts("]}");
    return 0;
}

std::wstring local_path(const wchar_t* path) {
    if (!*path) return {};
    std::wstring full(MAX_PATH, L'\0');
    DWORD length = GetFullPathNameW(path, static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (length >= full.size()) {
        full.resize(length);
        length = GetFullPathNameW(path, static_cast<DWORD>(full.size()), full.data(), nullptr);
    }
    if (!length || length >= full.size()) return {};
    const DWORD attributes = GetFileAttributesW(full.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    full.resize(length);
    return full;
}

void append_argument(std::wstring& command, std::wstring_view argument) {
    if (!command.empty()) command += L' ';
    command += L'"';
    size_t slashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        command.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        command += ch;
        slashes = 0;
    }
    command.append(slashes * 2, L'\\');
    command += L'"';
}

int launch(std::span<wchar_t* const> paths, const media::PlayOptions& options, bool playlist = false) {
    std::wstring exe(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!length || length >= exe.size()) return 1;
    exe.resize(exe.find_last_of(L'\\', length - 1) + 1);
    exe += L"FW3MediaPlay.exe";
    std::wstring command;
    append_argument(command, exe);
    if (playlist) command += L" --play-list";
    bool hasMedia = !playlist;
    for (const auto path : paths) {
        const auto full = local_path(path);
        if (full.empty()) {
            std::fputs(playlist ? "A requested file was not found.\n" : "Media file was not found.\n", stderr);
            return 1;
        }
        hasMedia = hasMedia || !media::is_subtitle_path(full);
        append_argument(command, full);
    }
    if (!hasMedia) {
        std::fputs("The playlist needs at least one media file.\n", stderr);
        return 1;
    }
    if (options.subtitle) {
        const auto subPath = local_path(options.subtitle);
        if (subPath.empty()) {
            std::fputs("Subtitle file was not found.\n", stderr);
            return 1;
        }
        command += L" --subtitle";
        append_argument(command, subPath);
    }
    if (options.audioOutput) {
        if (std::wstring_view(options.audioOutput) != L"default") {
            const ComApartment apartment;
            if (!apartment) return 1;
            if (!media::find_audio_output(options.audioOutput)) {
                std::fputs("Audio output device was not found or is inactive.\n", stderr);
                return 1;
            }
        }
        command += L" --audio-output";
        append_argument(command, options.audioOutput);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (command.size() >= 32767) {
        std::fputs("The file list exceeds the Windows command-line length limit.\n", stderr);
        return 1;
    }
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        std::fprintf(stderr, "Cannot launch FW3 MediaPlay (error %lu).\n", GetLastError());
        return 1;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}

void help(FILE* output) {
    std::fputs("Usage: fw3media --help\n"
               "       fw3media info <file>   Print container duration and track metadata as JSON.\n"
               "       fw3media audio-outputs   Print active output devices and the default device ID as JSON.\n"
               "       fw3media play <file> [--subtitle <file>] [--audio-output <id|default>]\n"
               "       fw3media play <playlist.m3u8>   Open a local UTF-8 playlist.\n"
               "       fw3media play-list <file> [<file> ...]   Play the files in order.\n", output);
}
}

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view command = argc > 1 ? argv[1] : L"";
    if (argc == 2 && (command == L"--help" || command == L"-h")) {
        help(stdout);
        return 0;
    }
    if (argc == 2 && command == L"audio-outputs") return report_audio_outputs();
    if (argc == 3 && *argv[2] && command == L"info") return report(argv[2]);
    if (argc >= 3 && *argv[2] && command == L"play") {
        if (const auto options = media::parse_play_options(argc - 3, argv + 3)) return launch({argv + 2, 1}, *options);
    }
    if (argc >= 3 && command == L"play-list") return launch({argv + 2, static_cast<size_t>(argc - 2)}, {}, true);
    help(stderr);
    return 2;
}

