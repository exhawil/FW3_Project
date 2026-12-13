#include "mpv_engine.hpp"
#include "Fw3Data.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace fw3::media {
std::string utf8(std::wstring_view value) {
    const auto length = static_cast<int>(value.size());
    const auto size = WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    if (size) WideCharToMultiByte(CP_UTF8, 0, value.data(), length, result.data(), size, nullptr, nullptr);
    return result;
}

template<class Function>
static bool resolve(HMODULE module, Function& function, const char* name) {
    const auto symbol = GetProcAddress(module, name);
    static_assert(sizeof(function) == sizeof(symbol));
    std::memcpy(&function, &symbol, sizeof(symbol));
    return symbol != nullptr;
}

bool MpvEngine::set_shaders(std::vector<std::string> paths) {
    decltype(&mpv_set_property) setProperty{};
    if (!handle_ || !resolve(module_,setProperty,"mpv_set_property")) return false;
    // Preserve UTF-8 paths as separate items even with Windows drive letters and list delimiters.
    std::vector<mpv_node> items(paths.size());
    for(size_t i=0;i<paths.size();++i){
        items[i].format=MPV_FORMAT_STRING;
        items[i].u.string=paths[i].data();
    }
    mpv_node_list list{static_cast<int>(items.size()),items.data(),nullptr};
    mpv_node root{};
    root.format=MPV_FORMAT_NODE_ARRAY;
    root.u.list=&list;
    return setProperty(handle_,"glsl-shaders",MPV_FORMAT_NODE,&root)>=0;
}

bool MpvEngine::initialize(HMODULE module, HWND owner, HWND surface) {
    module_ = module;
    decltype(&mpv_client_api_version) version{};
    decltype(&mpv_create) create{};
    decltype(&mpv_initialize) init{};
    decltype(&mpv_set_option_string) option{};
    decltype(&mpv_observe_property) observe{};
    if (!module || !resolve(module, version, "mpv_client_api_version") || (version() >> 16) != 2 ||
        !resolve(module, create, "mpv_create") || !resolve(module, init, "mpv_initialize") ||
        !resolve(module, option, "mpv_set_option_string") || !resolve(module, observe, "mpv_observe_property") ||
        !resolve(module, get_, "mpv_get_property") || !resolve(module, string_, "mpv_get_property_string") ||
        !resolve(module, free_, "mpv_free") || !resolve(module, set_, "mpv_set_property_string") ||
        !resolve(module, command_, "mpv_command_async") || !resolve(module, wait_, "mpv_wait_event") ||
        !resolve(module, wake_, "mpv_set_wakeup_callback") || !resolve(module, destroy_, "mpv_terminate_destroy"))
        return false;
    handle_ = create();
    if (!handle_) return false;
    const auto wid = std::to_string(reinterpret_cast<uintptr_t>(surface));
    const std::pair<const char*, const char*> options[] = {
        {"wid", wid.c_str()}, {"config","no"}, {"load-scripts","no"}, {"osc","no"},
        {"input-default-bindings","no"}, {"input-vo-keyboard","no"}, {"input-cursor","no"},
        {"osd-level","0"}, {"hwdec","auto-safe"}, {"vo","gpu-next"}, {"gpu-api","d3d11"},
        {"keep-open","yes"}, {"force-window","yes"}, {"idle","yes"}, {"sub-auto","exact"},
        {"sub-codepage","auto"}, {"audio-display","embedded-first"}, {"screenshot-format","png"}
    };
    for (auto [key, value] : options)
        if (option(handle_, key, value) < 0) return false;
    if(const auto root=fw3::data::directory(L"FW3 MediaPlay");!root.empty()){
        const auto cache=utf8((root/L"ShaderCache").native());
        option(handle_,"gpu-shader-cache-dir",cache.c_str());
    }
    if (init(handle_) < 0) return false;
    wake_(handle_, [](void* target) { PostMessageW(static_cast<HWND>(target), mpv_wakeup, 0, 0); }, owner);
    for (const auto* name : {"pause","eof-reached","sid","duration","vid","chapter-list"})
        observe(handle_, 0, name, MPV_FORMAT_NONE);
    return true;
}

bool MpvEngine::preview_from(const MpvEngine& player, HWND owner, HWND surface) {
    HMODULE module{};
    if (!player.module_ || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(player.module_), &module)) return false;
    if (!initialize(module,owner,surface) || !set("aid","no") || !set("pause","yes")) {
        close();
        return false;
    }
    set("mute","yes");
    set("sid","no");
    return true;
}

MpvEngine::~MpvEngine() { close(); }

void MpvEngine::close() {
    monitoring_=false;
    if (handle_) {
        wake_(handle_, nullptr, nullptr);
        // The Win32 video thread may send synchronous window messages during teardown.
        std::thread shutdown(destroy_, handle_);
        HANDLE thread = shutdown.native_handle();
        while (MsgWaitForMultipleObjects(1, &thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
            MSG msg{};
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
        }
        shutdown.join();
        handle_ = nullptr;
    }
    if (module_) FreeLibrary(module_);
    module_ = nullptr;
}

// This measures notification timing relative to the media clock, not scanout.
constexpr uint64_t clockTag=0x465733434c4b;
void MpvEngine::monitor_clock(bool enabled) {
    if (!handle_ || enabled==monitoring_) return;
    decltype(&mpv_observe_property) observe{};
    decltype(&mpv_unobserve_property) unobserve{};
    if (!resolve(module_,observe,"mpv_observe_property") ||
        !resolve(module_,unobserve,"mpv_unobserve_property")) return;
    if (enabled) {
        clockSpeed_=std::max(.01,number("speed",1));
        monitoring_=observe(handle_,clockTag,"time-pos",MPV_FORMAT_DOUBLE)>=0;
        if (monitoring_) observe(handle_,clockTag,"speed",MPV_FORMAT_DOUBLE);
    }
    else {
        unobserve(handle_,clockTag);
        monitoring_=false;
    }
    lastPts_=-1;
    intervalIndex_=intervalCount_=0;
}

void MpvEngine::clock_event(const mpv_event& event) {
    if (event.event_id==MPV_EVENT_SEEK || event.event_id==MPV_EVENT_PLAYBACK_RESTART ||
        event.event_id==MPV_EVENT_FILE_LOADED) {
        lastPts_=-1;
        intervalIndex_=intervalCount_=0;
    }
    if (event.event_id!=MPV_EVENT_PROPERTY_CHANGE || !event.data) return;
    const auto& property=*static_cast<const mpv_event_property*>(event.data);
    if (event.reply_userdata!=clockTag) {
        if (std::strcmp(property.name,"pause")==0) lastPts_=-1;
        return;
    }
    if (property.format!=MPV_FORMAT_DOUBLE || !property.data) return;
    if (std::strcmp(property.name,"speed")==0) {
        clockSpeed_=std::max(.01,*static_cast<const double*>(property.data));
        lastPts_=-1;
        intervalIndex_=intervalCount_=0;
        return;
    }
    const auto t=std::chrono::steady_clock::now();
    const double pts=*static_cast<const double*>(property.data);
    const double elapsed=std::chrono::duration<double>(t-lastTick_).count();
    if (lastPts_>=0 && pts!=lastPts_ && elapsed>0 && elapsed<.5 && std::abs(pts-lastPts_)<1.) {
        intervals_[intervalIndex_]=1000*(elapsed-std::abs(pts-lastPts_)/clockSpeed_);
        intervalIndex_=(intervalIndex_+1)%intervals_.size();
        intervalCount_=std::min(intervalCount_+1,intervals_.size());
    }
    lastTick_=t;
    lastPts_=pts;
}

std::optional<double> MpvEngine::clock_jitter_ms() const {
    if (!monitoring_ || intervalCount_<6) return {};
    double sum=0,squares=0;
    for (size_t i=0;i<intervalCount_;++i) {
        sum+=intervals_[i];
        squares+=intervals_[i]*intervals_[i];
    }
    const double count=double(intervalCount_), mean=sum/count;
    return std::sqrt(std::max(0.,squares/count-mean*mean));
}

const mpv_event* MpvEngine::poll() {
    if (!handle_) return nullptr;
    const auto event = wait_(handle_, 0);
    if (monitoring_) clock_event(*event);
    return event->event_id == MPV_EVENT_NONE ? nullptr : event;
}

bool MpvEngine::command(std::initializer_list<std::string> args, uint64_t tag) {
    std::vector<const char*> argv;
    for (const auto& arg : args) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    return handle_ && command_(handle_, tag, argv.data()) >= 0;
}

bool MpvEngine::set(const char* property, const std::string& value) {
    return handle_ && set_(handle_, property, value.c_str()) >= 0;
}

std::wstring MpvEngine::text(const char* property) const {
    char* value = handle_ ? string_(handle_, property) : nullptr;
    if (!value) return {};
    const auto length = static_cast<int>(std::strlen(value));
    const auto size = MultiByteToWideChar(CP_UTF8, 0, value, length, nullptr, 0);
    std::wstring result(size, L'\0');
    if (size) MultiByteToWideChar(CP_UTF8, 0, value, length, result.data(), size);
    free_(value);
    return result;
}

double MpvEngine::number(const char* property, double fallback) const {
    double value{};
    return handle_ && get_(handle_, property, MPV_FORMAT_DOUBLE, &value) >= 0 && std::isfinite(value)
        ? value : fallback;
}

bool MpvEngine::flag(const char* property) const {
    int value{};
    return handle_ && get_(handle_, property, MPV_FORMAT_FLAG, &value) >= 0 && value;
}

std::optional<ULONG> MpvEngine::count(const char* property) const {
    const double value = number(property, -1);
    if (value < 0 || value > ULONG_MAX) return {};
    return static_cast<ULONG>(value);
}

std::vector<Track> MpvEngine::tracks(const char* type) const {
    std::vector<Track> result;
    const auto size = std::min(number("track-list/count"), 1000.0);
    const bool audio = std::strcmp(type, "audio") == 0;
    for (int i = 0; i < size; ++i) {
        const auto prefix = "track-list/" + std::to_string(i) + "/";
        if (text((prefix+"type").c_str()) != (audio ? L"audio" : L"sub")) continue;
        const int id = static_cast<int>(number((prefix+"id").c_str()));
        auto label = text((prefix+"title").c_str());
        const auto lang = text((prefix+"lang").c_str());
        auto file = text((prefix+"external-filename").c_str());
        if (label.empty() && !file.empty()) label = file.substr(file.find_last_of(L"\\/") + 1);
        if (label.empty()) label = text((prefix+"codec").c_str());
        if (!lang.empty()) label += L" · " + lang;
        std::replace(label.begin(), label.end(), L'&', L'＆');
        result.push_back({id, std::move(label), flag((prefix+"selected").c_str()), std::move(file)});
    }
    return result;
}

std::vector<Chapter> MpvEngine::chapters() const {
    std::vector<Chapter> result;
    const auto size = std::min(number("chapter-list/count"), 2000.0);
    for (int i = 0; i < size; ++i) {
        const auto prefix = "chapter-list/" + std::to_string(i) + "/";
        const double time = number((prefix+"time").c_str());
        result.push_back({std::llround(time * 1000), text((prefix+"title").c_str())});
    }
    return result;
}
}
