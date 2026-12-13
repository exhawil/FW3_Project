#include "audio_output.hpp"
#include "audio_tools.hpp"
#include <cmath>
#include "play_options.hpp"
#include "motion.hpp"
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
    if(options.interpolation)command+=*options.interpolation?L" --interpolation on":L" --interpolation off";
    if(options.flow){
        command+=L" --flow-scale ";
        command+=media::flowNames[*options.flow];
    }
    if(options.quality){
        command+=L" --quality ";
        command+=media::qualityNames[*options.quality];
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

int process_audio(int argc, wchar_t** argv) {
    const ComApartment apartment;
    if (!apartment) return 1;
    media::AudioJob job;
    const std::wstring_view command = argv[1];
    if (command==L"mix") {
        auto& enc=job.encoding;
        bool deviceSpecified=false;
        int last=argc;
        while(last>3&&std::wstring_view(argv[last-1]).starts_with(L"--")){
            std::wstring_view arg=argv[--last];
            if(arg.starts_with(L"--encoder="))deviceSpecified=true;
            if(arg==L"--fast")enc.fast=true;
            else if(arg==L"--zero-copy")enc.zeroCopy=true;
            else if(arg==L"--copy-video")enc.copy=true;
            else if(arg==L"--codec=h264")enc.codec=0;
            else if(arg==L"--codec=hevc")enc.codec=1;
            else if(arg==L"--codec=av1")enc.codec=2;
            else if(arg==L"--encoder=auto")enc.device=0;
            else if(arg==L"--encoder=nvenc")enc.device=1;
            else if(arg==L"--encoder=qsv")enc.device=2;
            else if(arg==L"--encoder=cpu")enc.device=3;
            else if(arg==L"--quality=best")enc.quality=0;
            else if(arg==L"--quality=high")enc.quality=1;
            else if(arg==L"--quality=normal")enc.quality=2;
            else if(arg==L"--quality=small")enc.quality=3;
            else{
                auto number=[&](const wchar_t* prefix,int& field,std::initializer_list<int> values){
                    for(int n:values)if(arg==prefix+std::to_wstring(n)){field=n;return true;}
                    return false;
                };
                if(!number(L"--size=",enc.shortEdge,{480,720,1080,1440,2160})&&!number(L"--fps=",enc.fps,{24,25,30,50,60})&&
                   !number(L"--audio-kbps=",enc.audio,{128,192,256,320})){std::fputs("Invalid mix option. See --help.\n",stderr);return 2;}
            }
        }
        if(enc.zeroCopy){
            if(!deviceSpecified)enc.device=0;
            if(enc.copy||enc.device==3)return 2;
            enc.state=std::make_shared<media::EncodeState>();
        }
        if(last!=3&&last!=4)return 2;
        if(last==4){
            job.input=local_path(argv[2]);
            if(job.input.empty()){std::fputs("Project file not found.\n",stderr);return 2;}
        }
        job.output=argv[last-1];
        if(last!=argc&&_wcsicmp(job.output.extension().c_str(),L".mp4")&&_wcsicmp(job.output.extension().c_str(),L".mkv"))return 2;
        std::error_code ec;
        if (job.output.empty() || std::filesystem::exists(job.output,ec) || ec) {
            std::fputs("Choose a new output file.\n",stderr);
            return 2;
        }
        job.action=media::loadSession;
        auto session=media::run_audio(job,[]{return false;});
        if (!session.error.empty() || session.job.layers.empty()) {
            std::fputs("Cannot restore the saved mix. Check the source files.\n",stderr);
            return 1;
        }
        job.action=media::renderMix;
        job.layers=std::move(session.job.layers);
        std::erase_if(job.layers,[](const auto& layer){return layer.empty()||layer.disabled;});
        if(job.layers.empty()){std::fputs("No enabled clips.\n",stderr);return 1;}
        job.input=job.layers.front().file;
        job.end=media::mix_duration(job.layers);
        if (!media::run_audio(job,[]{return false;}).error.empty()) {
            std::fputs("Mix export failed.\n",stderr);
            return 1;
        }
        if(enc.zeroCopy){
            if(!enc.state->gpuFrames)return 1;
            std::printf("{\"clips\":%zu,\"seconds\":%.6f,\"zeroCopy\":true,\"encoder\":\"%s\"}\n",
                job.layers.size(),job.end,enc.state->device==1?"nvenc":"qsv");
            return 0;
        }
        std::printf("{\"clips\":%zu,\"seconds\":%.6f}\n",job.layers.size(),job.end);
        return 0;
    }
    job.action = command == L"spectrum" ? media::spectrum : command == L"waveform" ? media::waveform : media::exportAudio;
    job.input = local_path(argv[2]);
    job.output = argv[3];
    const auto parse = [](const wchar_t* text) {
        wchar_t* end{};
        const double value = std::wcstod(text, &end);
        return end != text && !*end && std::isfinite(value) ? value : -1.;
    };
    job.begin = argc == 6 ? parse(argv[4]) : 0;
    job.end = argc == 6 ? parse(argv[5]) : 8640000;
    std::error_code error;
    if (job.input.empty() || job.begin < 0 || job.end <= job.begin || job.output.empty() ||
        std::filesystem::exists(job.output,error) || error ||
        (job.action != media::exportAudio && (argc != 6 || _wcsicmp(job.output.extension().c_str(),L".png")))) {
        std::fputs("Check the input, time range and unused output path.\n", stderr);
        return 2;
    }
    auto result = media::run_audio(job, [] { return false; });
    if (!result.error.empty() || (job.action != media::exportAudio && !media::save_graph(job.output,result.pixels))) {
        std::fputs("Audio processing failed. Check the module download, audio track and output format.\n",stderr);
        return 1;
    }
    std::puts("{\"ok\":true}");
    return 0;
}

int interpolate(int argc,wchar_t** argv){
    auto invalid=[](){
        std::fputs("Expected interpolate WIDTH HEIGHT FACTOR [--flow-scale auto|50|75|100]. See --help.\n",stderr);
        return 2;
    };
    if(argc!=5&&argc!=7)return invalid();
    auto number=[](std::wstring_view arg){
        unsigned value=0;
        for(auto c:arg){
            if(c<L'0'||c>L'9'||value>4096)return 0u;
            value=value*10+unsigned(c-L'0');
        }
        return value;
    };
    unsigned w=number(argv[2]),h=number(argv[3]),factor=number(argv[4]);
    if(w<160||h<96||w>4096||h>4096||((w|h)&1)||factor<2||factor>4)return invalid();
    auto options=media::parse_play_options(argc-5,argv+5);
    if(!options||(argc==7&&!options->flow))return invalid();
    HANDLE in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode{};
    if(GetConsoleMode(in,&mode)||GetConsoleMode(out,&mode)){
        std::fputs("Redirect binary stdin and stdout.\n",stderr);
        return 2;
    }
    using Result=media::Motion::Result;
    try{
        media::Motion motion;
        switch(motion.interpolate(w,h,factor,media::flowValues[options->flow.value_or(0)],in,out)){
        case Result::ok:return 0;
        case Result::input:std::fputs("Empty, incomplete or unreadable BGRA stream.\n",stderr);return 3;
        case Result::output:std::fputs("BGRA output write failed.\n",stderr);return 4;
        case Result::gpu:std::fputs("NVIDIA optical flow or D3D11 failed. Check GPU, driver and dimensions.\n",stderr);return 5;
        }
    }catch(const std::bad_alloc&){std::fputs("Insufficient memory.\n",stderr);}
    return 1;
}

void help(FILE* output) {
    std::fputs("Usage: fw3media --help\n"
               "       fw3media mix [project.fw3mix] <new.wav|flac|mp3|m4a|mp4|mkv> [options]   Default to the last saved project.\n"
               "       --zero-copy requires GPU video input, composition and hardware encoding (no raw video fallback).\n"
               "       Video: --codec=h264|hevc|av1 --encoder=auto|nvenc|qsv|cpu --fast --zero-copy --quality=best|high|normal|small\n"
               "              --size=480|720|1080|1440|2160 --fps=24|25|30|50|60 --audio-kbps=128|192|256|320 --copy-video\n"
               "       fw3media export <input> <new.wav|flac|mp3|m4a> [start_sec end_sec]\n"
               "       fw3media spectrum|waveform <input> <new.png> <start_sec> <end_sec>  (48 kHz)\n"
               "       fw3media info <file>   Print container duration and track metadata as JSON.\n"
               "       fw3media audio-outputs   Print active output devices and the default device ID as JSON.\n"
               "       fw3media interpolate-d3d11-v1 <9 inherited handles>  FW3 GPU IPC (gpu_protocol.hpp)\n"
               "       fw3media interpolate WIDTH HEIGHT FACTOR [--flow-scale auto|50|75|100]\n"
               "          NVIDIA GPU, packed opaque BGRA8 stdin -> stdout, even 160x96 to 4096x4096.\n"
               "          FACTOR 2/3/4, N frames produce (N-1)*FACTOR+1 frames. No audio.\n"
               "       fw3media play <file> [--subtitle <file>] [--audio-output <id|default>]\n"
               "                     [--interpolation on|off] [--flow-scale auto|50|75|100]\n"
               "                     [--quality off|natural|anime4k|cunny|fsr]\n"
               "       fw3media play <playlist.m3u8>   Open a local UTF-8 playlist.\n"
               "       fw3media play-list <file> [<file> ...]   Play the files in order.\n", output);
}
}

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view command = argc > 1 ? argv[1] : L"";
    if(command==media::gpu::command){
        media::gpu::Handles handles{};
        if(argc!=int(handles.size())+2)return 2;
        for(size_t i=0;i<handles.size();++i){
            wchar_t* end{};
            auto value=std::wcstoull(argv[i+2],&end,10);
            if(!value||*end||value>UINT_MAX)return 2;
            handles[i]=reinterpret_cast<HANDLE>(value);
            DWORD flags{};
            if(!GetHandleInformation(handles[i],&flags))return 2;
        }
        if(media::Motion{}.serve(handles))return 0;
        std::fputs("D3D11 shared interpolation session failed.\n",stderr);
        return 5;
    }
    if(command==L"interpolate")return interpolate(argc,argv);
    if (argc>=3 && command==L"mix") return process_audio(argc,argv);
    if ((argc == 4 || argc == 6) && (command == L"export" || command == L"spectrum" || command == L"waveform"))
        return process_audio(argc,argv);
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

