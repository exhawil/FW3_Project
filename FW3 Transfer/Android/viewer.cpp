#include <android/log.h>
#include <android/native_window_jni.h>
#include "transport_link.hpp"
#include "touch_input.hpp"
#include "audio_output.hpp"
#include "../remote_frame_timing.hpp"
#include "../remote_playout.hpp"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <sys/system_properties.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace fw3::android;
using namespace fw3::transfer::remote;
using Clock = std::chrono::steady_clock;
constexpr std::string_view protocol = "FW3 Remote T";
constexpr std::string_view mobileProtocol = "FW3 Remote h";
constexpr std::string_view timedProtocol = "FW3 Remote o";
constexpr std::string_view mobileTimingProtocol = "FW3 Remote p";
constexpr std::string_view gameProtocol = "FW3 Remote i";
constexpr std::string_view gameAvProtocol = "FW3 Remote j";
constexpr std::string_view gameMetricsProtocol = "FW3 Remote k";
constexpr std::string_view highGameProtocol = "FW3 Remote q";
constexpr std::string_view controlProtocol = "FW3 Remote Y";
constexpr std::array<Byte, 4> requested{0x80, 0x07, 0x38, 0x04};
constexpr std::array<Byte, 4> noVideo{};
constexpr Byte ready = 1, denied = 2, frame = 3, pointer = 4, button = 5, wheel = 6,
               release = 8, keepAlive = 9, status = 10, audioSamples = 14, audioStatus = 15, videoRate = 16;
constexpr Byte gameCatalog = 21, gameSelect = 22, gamepadStatus = 24;
constexpr Byte gameClockProbe = 25, gameClockReply = 26;
constexpr int requestedWidth = 1920, requestedHeight = 1080;
constexpr std::size_t maxFrame = 8 * 1024 * 1024;
enum class GameVersion { legacy, audio, timing, displayOptions };

void authenticate(Link& link, std::string_view pinned, std::string_view version, Bytes mode) {
    const auto own = link.value("publicKey", "()[B");
    const auto random = link.random();
    const auto binding = link.value("binding", "()[B");
    if (own.size() != 72 || random.size() != 16 || binding.size() != 32)
        throw std::runtime_error("기기 인증 데이터를 읽지 못했습니다.");
    link.send(join({bytes(version), own, random, mode}));
    std::array<Byte, 72> host{};
    std::array<Byte, 16> nonce{};
    std::array<Byte, 64> proof{};
    link.read(host);
    link.read(nonce);
    link.read(proof);
    if (hex(link.hash(host)) != pinned ||
        !link.verify(host, join({bytes(version), bytes("host"), binding, own, host, random, nonce, mode}), proof))
        throw std::runtime_error("등록한 PC의 인증 키가 일치하지 않습니다.");
    const auto signature = link.sign(join({bytes(version), bytes("viewer"), binding, own, host, random, nonce, mode}));
    if (signature.size() != 64) throw std::runtime_error("기기 서명을 만들지 못했습니다.");
    link.send(signature);
}

GameVersion authenticate_game(Link& link, std::string_view pinned, Bytes dimensions, bool fitDisplay) {
    constexpr std::array versions{
        std::pair{highGameProtocol, GameVersion::displayOptions}, std::pair{gameMetricsProtocol, GameVersion::timing},
        std::pair{gameAvProtocol, GameVersion::audio}
    };
    for (const auto& [protocol, version] : versions) {
        try {
            authenticate(link, pinned, protocol, version == GameVersion::displayOptions ? dimensions : Bytes(requested));
            return version;
        } catch (const IoFailure&) {
            if (fitDisplay) throw std::runtime_error("폰 해상도로 게임을 열려면 PC의 FW3 Transfer를 업데이트하세요.");
            link.reopen_viewer();
        }
    }
    authenticate(link, pinned, gameProtocol, requested);
    return GameVersion::legacy;
}

std::uint32_t number(Bytes value) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < value.size(); ++i) result |= static_cast<std::uint32_t>(value[i]) << (i * 8);
    return result;
}

std::int64_t time_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

struct ReceiveTimes {
    std::int64_t header{}, complete{};
};

Byte receive(Link& link, std::vector<Byte>& payload, bool control = false, ReceiveTimes* times = nullptr) {
    std::array<Byte, 5> header{};
    link.read(header);
    const auto length = number(Bytes(header).subspan(1));
    if (control && ((header.front() != ready && header.front() != denied && header.front() != keepAlive &&
                     header.front() != status) || (header.front() != status && length)))
        throw std::runtime_error("올바르지 않은 PC 리모컨 응답입니다.");
    if ((header.front() == timedFrameMessageId && (!times || length <= sizeof(TimedFrameHeader))) ||
        (header.front() == gameClockReply && (!times || length != 16)))
        throw std::runtime_error("게임 측정 메시지 길이가 올바르지 않습니다.");
    std::size_t limit{};
    switch (header.front()) {
    case ready: limit = control ? 0 : 6; break;
    case frame: limit = maxFrame; break;
    case timedFrameMessageId: limit = maxFrame + sizeof(TimedFrameHeader); break;
    case gameClockReply: limit = 16; break;
    case status: limit = 1024; break;
    case gameCatalog: limit = 32 * 1024; break;
    case gamepadStatus: limit = 1; break;
    case 12: case audioStatus: case videoRate: limit = 1; break;
    case audioSamples: limit = AudioOutput::packetBytes; break;
    case denied: case keepAlive: break;
    default: throw std::runtime_error("지원하지 않는 영상 메시지를 받았습니다.");
    }
    if (length > limit) throw std::runtime_error("영상 메시지 길이가 올바르지 않습니다.");
    if (times) times->header = time_us();
    if ((header.front() == audioSamples && (!length || length % AudioOutput::frameBytes)) ||
        (header.front() == audioStatus && length != 1))
        throw std::runtime_error("오디오 메시지 길이가 올바르지 않습니다.");
    payload.resize(length);
    link.read(payload);
    if (times) times->complete = time_us();
    if (header.front() == status) throw std::runtime_error(std::string(payload.begin(), payload.end()));
    if (header.front() == denied) throw std::runtime_error("PC에서 이 폰의 원격 제어를 허용해 주세요.");
    return header.front();
}

std::size_t start_code(Bytes unit, std::size_t from) {
    for (auto i = from; i + 2 < unit.size(); ++i)
        if (!unit[i] && !unit[i+1] && (unit[i+2] == 1 || (!unit[i+2] && i+3 < unit.size() && unit[i+3] == 1)))
            return i;
    return unit.size();
}

class Decoder {
public:
    Decoder(ANativeWindow* window, unsigned width, unsigned height, bool game, bool timed, bool diagnostic)
        : window_(window), width_(width), height_(height), game_(game), timed_(timed),
          diagnostic_(diagnostic) {}
    ~Decoder() {
        stopOutput_.store(true);
        if (output_.joinable()) output_.join();
        if (codec_) { if (started_) AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); }
    }
    unsigned submit(Bytes unit, std::uint32_t frameId = 0, std::int64_t captureTime = 0, unsigned budgetMs = 50) {
        if (timed_) budgetMs_.store(budgetMs, std::memory_order_relaxed);
        if (!started_ && !start(unit)) return 0;
        unsigned rendered = poll();
        ssize_t index = -1;
        for (int attempt = 0; attempt < 12 && index < 0; ++attempt) {
            index = AMediaCodec_dequeueInputBuffer(codec_, 5000);
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) rendered += poll();
            else if (index < 0) fail();
        }
        if (index < 0) fail();
        std::size_t capacity{};
        auto* input = AMediaCodec_getInputBuffer(codec_, static_cast<std::size_t>(index), &capacity);
        if (!input || unit.empty() || unit.size() > capacity) fail();
        std::memcpy(input, unit.data(), unit.size());
        const auto at = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - clock_).count();
        if (frameId) {
            // One record per codec input slot, indexed by a monotonically increasing input count.
            std::lock_guard hold(samplesMutex_);
            samples_[nextSample_++ % samples_.size()] = {at, time_us(), frameId, captureTime};
        }
        if (AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(index), 0, unit.size(), at, 0) != AMEDIA_OK)
            fail();
        if (!timed_) rendered += drain(shown_ ? 2000 : 30000);
        shown_ = shown_ || rendered != 0;
        return rendered;
    }

    unsigned poll() {
        if (!started_) return 0;
        if (outputFailed_.load()) fail();
        const auto rendered = timed_ ? presented_.exchange(0) : drain(0);
        shown_ = shown_ || rendered != 0;
        return rendered;
    }

private:
    struct Sample {
        std::int64_t pts{}, input{};
        std::uint32_t frameId{};
        std::int64_t captureTime{};
    };

    Sample take_sample(std::int64_t pts) {
        std::lock_guard hold(samplesMutex_);
        for (auto& sample : samples_) {
            if (sample.frameId && sample.pts == pts) {
                const auto found = sample;
                sample.frameId = 0;
                return found;
            }
        }
        return {};
    }

    unsigned release_timed_output(ssize_t index, Sample sample, std::int64_t dequeued, bool show) {
        const auto now = time_us();
        auto deadline = now;
        if (timed_ && sample.frameId) {
            const auto delay = 1000ll * budgetMs_.load(std::memory_order_relaxed);
            deadline = playout_.deadline(sample.captureTime, now, delay);
            // Do not submit a burst of stale frames at the same display refresh.
            show = deadline >= now - RemotePlayout::frameIntervalUs;
        }
        const auto result = show
            ? AMediaCodec_releaseOutputBufferAtTime(codec_, static_cast<std::size_t>(index), std::max(now, deadline) * 1000)
            : AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(index), false);
        if (result != AMEDIA_OK) fail();
        if (diagnostic_ && sample.frameId)
            __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "output,%u,%lld,%lld,%lld,%d",
                sample.frameId, static_cast<long long>(sample.input), static_cast<long long>(dequeued),
                static_cast<long long>(deadline), show);
        return show ? 1 : 0;
    }

    [[noreturn]] static void fail() { throw std::runtime_error("H.264 영상을 디코딩하지 못했습니다."); }
    bool start(Bytes unit) {
        Bytes sps, pps;
        for (auto pos = start_code(unit, 0); pos < unit.size();) {
            const auto header = pos + (unit[pos+2] == 1 ? 3 : 4);
            if (header >= unit.size()) break;
            const auto next = start_code(unit, header + 1);
            if ((unit[header] & 31) == 7) sps = unit.subspan(pos, next - pos);
            if ((unit[header] & 31) == 8) pps = unit.subspan(pos, next - pos);
            pos = next;
        }
        if (sps.empty() || pps.empty()) return false;
        std::unique_ptr<AMediaFormat, decltype(&AMediaFormat_delete)> format(AMediaFormat_new(), AMediaFormat_delete);
        if (!format) fail();
        AMediaFormat_setString(format.get(), AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_WIDTH, width_);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_HEIGHT, height_);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_LOW_LATENCY, 1);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 1024 * 1024);
        AMediaFormat_setBuffer(format.get(), "csd-0", sps.data(), sps.size());
        AMediaFormat_setBuffer(format.get(), "csd-1", pps.data(), pps.size());
        codec_ = AMediaCodec_createDecoderByType("video/avc");
        if (!codec_ || AMediaCodec_configure(codec_, format.get(), window_, nullptr, 0) != AMEDIA_OK ||
            AMediaCodec_start(codec_) != AMEDIA_OK) fail();
        started_ = true;
        if (timed_) {
            output_ = std::thread([this] {
                try {
                    while (!stopOutput_.load()) {
                        const auto count = drain(16'000);
                        if (count) presented_.fetch_add(count);
                    }
                } catch (...) { outputFailed_.store(true); }
            });
        }
        return true;
    }
    unsigned drain(std::int64_t wait) {
        unsigned rendered = 0;
        ssize_t newest = -1;
        Sample latest{};
        std::int64_t latestAt{};
        for (;;) {
            AMediaCodecBufferInfo info{};
            const auto index = AMediaCodec_dequeueOutputBuffer(codec_, &info, wait);
            wait = 0;
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) break;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED || index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                continue;
            if (index < 0) fail();
            if (game_ || timed_) {
                const auto at = time_us();
                const auto sample = take_sample(info.presentationTimeUs);
                if (timed_) {
                    rendered += release_timed_output(index, sample, at, true);
                    continue;
                }
                if (newest >= 0) release_timed_output(newest, latest, latestAt, false);
                newest = index;
                latest = sample;
                latestAt = at;
            } else {
                if (AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(index), true) != AMEDIA_OK) fail();
                ++rendered;
            }
        }
        if (newest >= 0) rendered += release_timed_output(newest, latest, latestAt, true);
        return rendered;
    }
    ANativeWindow* window_;
    unsigned width_, height_;
    AMediaCodec* codec_{};
    bool started_{};
    bool shown_{};
    bool game_{};
    bool timed_{};
    bool diagnostic_{};
    std::mutex samplesMutex_;
    std::array<Sample, 64> samples_{};
    std::size_t nextSample_{};
    RemotePlayout playout_;
    std::atomic<bool> stopOutput_{}, outputFailed_{};
    std::atomic<unsigned> presented_{}, budgetMs_{50};
    std::thread output_;
    Clock::time_point clock_{Clock::now()};
};

void append(std::vector<Byte>& packet, Byte type, Bytes payload = {}) {
    packet.insert(packet.end(), {type, static_cast<Byte>(payload.size()), 0, 0, 0});
    packet.insert(packet.end(), payload.begin(), payload.end());
}

void measure_clock(Link& link, std::vector<Byte>& payload) {
    std::vector<Byte> packet;
    append(packet, gameClockProbe);
    std::int64_t bestRtt = INT64_MAX, bestOffset{};
    for (int probe = 0; probe < 8; ++probe) {
        ReceiveTimes times;
        const auto start = time_us();
        link.send(packet);
        if (receive(link, payload, false, &times) != gameClockReply || payload.size() != 16)
            throw std::runtime_error("게임 호스트 시계를 측정하지 못했습니다.");
        std::array<std::int64_t, 2> host{};
        std::memcpy(host.data(), payload.data(), payload.size());
        if (host[0] < 0 || host[1] < host[0] || host[1] > INT64_MAX / 2)
            throw std::runtime_error("게임 호스트 시각이 올바르지 않습니다.");
        const auto rtt = (times.complete - start) - (host[1] - host[0]);
        if (rtt < 0 || rtt >= bestRtt) continue;
        bestRtt = rtt;
        bestOffset = ((start - host[0]) + (times.complete - host[1])) / 2;
    }
    __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "clock,%lld,%lld",
        static_cast<long long>(bestOffset), static_cast<long long>(bestRtt));
}

std::string pinned_key(JNIEnv* env, jstring hostKey) {
    const char* chars = env->GetStringUTFChars(hostKey, nullptr);
    checked(env);
    const std::string key(chars);
    env->ReleaseStringUTFChars(hostKey, chars);
    return key;
}

} // namespace

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_fetchGameCatalog(
        JNIEnv* env, jobject, jobject transport, jstring hostKey) {
    try {
        Link link(env, transport);
        authenticate(link, pinned_key(env, hostKey), gameProtocol, requested);
        std::vector<Byte> payload;
        if (receive(link, payload) != gameCatalog)
            throw std::runtime_error("게임 호스트에서 이 폰의 접속을 허용하세요.");
        auto result = env->NewByteArray(static_cast<jsize>(payload.size()));
        if (result && !payload.empty())
            env->SetByteArrayRegion(result, 0, static_cast<jsize>(payload.size()),
                                    reinterpret_cast<const jbyte*>(payload.data()));
        return result;
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->ThrowNew(env->FindClass("java/io/IOException"), error.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_runViewer(
        JNIEnv* env, jobject activity, jobject transport, jobject surface, jstring hostKey, jint ratePreset,
        jint outputWidth, jint outputHeight, jint displayScale, jboolean singleDisplay, jstring gameId) {
    try {
        Link link(env, transport);
        const bool mobile = displayScale != 0;
        const auto scale = static_cast<unsigned>(displayScale) | (singleDisplay ? 0x8000u : 0u);
        const std::array<Byte, 6> mobileRequest{static_cast<Byte>(outputWidth), static_cast<Byte>(outputWidth >> 8),
            static_cast<Byte>(outputHeight), static_cast<Byte>(outputHeight >> 8), static_cast<Byte>(scale),
            static_cast<Byte>(scale >> 8)};
        const bool game = gameId != nullptr;
        const bool fitGame = game && (outputWidth != requestedWidth || outputHeight != requestedHeight);
        const auto gameRequest = Bytes(mobileRequest).first(requested.size());
        bool legacyGame = false;
        bool timed = false;
        bool highGameRate = false;
        const auto pinned = pinned_key(env, hostKey);
        char timingProperty[PROP_VALUE_MAX]{};
        const bool diagnostic = __system_property_get("debug.fw3.game_timing", timingProperty) == 1 &&
            timingProperty[0] == '1';
        if (game) {
            const auto version = authenticate_game(link, pinned, gameRequest, fitGame);
            highGameRate = version == GameVersion::displayOptions;
            timed = version >= GameVersion::timing;
            legacyGame = version == GameVersion::legacy;
        } else {
            const auto request = mobile ? Bytes(mobileRequest) : Bytes(requested);
            try {
                authenticate(link, pinned, mobile ? mobileTimingProtocol : timedProtocol, request);
                timed = true;
            } catch (const IoFailure&) {
                link.reopen_viewer();
                authenticate(link, pinned, mobile ? mobileProtocol : protocol, request);
            }
        }
        std::vector<Byte> payload;
        if (game) {
            if (receive(link, payload) != gameCatalog)
                throw std::runtime_error("게임 호스트에서 이 폰의 접속을 허용하세요.");
            if (timed && diagnostic) measure_clock(link, payload);
            const auto selected = pinned_key(env, gameId);
            if (selected.empty() || selected.size() > 32 || selected.front() == '-' ||
                selected.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != selected.npos)
                throw std::runtime_error("등록된 게임 ID를 선택하세요.");
            std::vector<Byte> command;
            append(command, gameSelect, bytes(selected));
            link.game_starting();
            link.send(command);
        }
        if (receive(link, payload) != ready || payload.size() != (mobile ? 6u : 4u))
            throw std::runtime_error("PC의 원격 화면을 시작할 수 없습니다.");
        const auto width = number(Bytes(payload).first(2)), height = number(Bytes(payload).subspan(2, 2));
        const auto appliedScale = mobile ? number(Bytes(payload).last(2)) : 0u;
        if (width < 320 || height < 200 || width % 2 || height % 2 ||
            (mobile || fitGame ? width != static_cast<unsigned>(outputWidth) || height != static_cast<unsigned>(outputHeight) ||
                      (mobile && (appliedScale < 100 || appliedScale > 300 || appliedScale % 25))
                    : width > requestedWidth || height > requestedHeight))
            throw std::runtime_error("PC에서 잘못된 영상 크기를 보냈습니다.");
        std::vector<Byte> rate;
        constexpr std::array presets{32, 48, 64, 72, 80};
        const auto validRate = [&](int value) {
            return std::ranges::find(presets, value) != presets.end() || (highGameRate && value == 160);
        };
        if (game && ratePreset == 160 && !highGameRate) ratePreset = 80;
        if (!validRate(ratePreset))
            throw std::runtime_error("지원하지 않는 영상 비트레이트입니다.");
        const std::array<Byte, 1> limit{static_cast<Byte>(ratePreset)};
        append(rate, videoRate, limit);
        if (!legacyGame) {
            link.send(rate);
            if (receive(link, payload) != videoRate || !std::ranges::equal(payload, limit))
                throw std::runtime_error("PC에 영상 비트레이트를 적용하지 못했습니다.");
        }
        link.stream_started();
        std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
            ANativeWindow_fromSurface(env, surface), ANativeWindow_release);
        if (!window) throw std::runtime_error("폰 화면을 열 수 없습니다.");
        const auto type = env->GetObjectClass(activity);
        const auto opened = env->GetMethodID(type, "streamOpened", "(IIIZ)V");
        const auto bufferSetting = env->GetMethodID(type, "videoBufferBudget", "()I");
        const auto first = env->GetMethodID(type, "firstFrame", "()V");
        const auto audioChanged = env->GetMethodID(type, "remoteAudioChanged", "(Z)V");
        const auto controllerChanged = env->GetMethodID(type, "gamepadChanged", "(Z)V");
        const auto rateChanged = env->GetMethodID(type, "gameVideoRateChanged", "(I)V");
        checked(env);
        env->CallVoidMethod(activity, opened, static_cast<jint>(width), static_cast<jint>(height),
                            static_cast<jint>(appliedScale), static_cast<jboolean>(timed));
        if (highGameRate) env->CallVoidMethod(activity, rateChanged, ratePreset);
        checked(env);
        Decoder decoder(window.get(), width, height, game, timed, diagnostic);
        AudioOutput audio;
        unsigned rendered = 0;
        unsigned frameNumber = 0, loggedKeyframes = 0;
        for (;;) {
            ReceiveTimes times;
            const auto message = receive(link, payload, false, timed ? &times : nullptr);
            if (message == videoRate && highGameRate) {
                if (payload.size() != 1 || !validRate(payload[0]))
                    throw std::runtime_error("PC에서 올바르지 않은 게임 비트레이트를 보냈습니다.");
                ratePreset = payload[0];
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Game video bitrate: %d kbps",
                                    ratePreset * 250);
                env->CallVoidMethod(activity, rateChanged, ratePreset);
                checked(env);
                continue;
            }
            if (message == gamepadStatus) {
                if (!game || payload.size() != 1 || payload[0] > 1)
                    throw std::runtime_error("PC에서 잘못된 게임패드 상태를 보냈습니다.");
                env->CallVoidMethod(activity, controllerChanged, static_cast<jboolean>(payload[0] == 1));
                checked(env);
                continue;
            }
            if (message == audioStatus) {
                // Android senders do not advertise audio. Start it only when a host offers it.
                env->CallVoidMethod(activity, audioChanged, static_cast<jboolean>(payload.front() == 1));
                checked(env);
                continue;
            }
            if (message == audioSamples) {
                audio.submit(payload);
                continue;
            }
            audio.drain();
            const bool video = message == frame || message == timedFrameMessageId;
            if (!video && message != keepAlive) continue;
            Bytes image(payload);
            TimedFrameHeader timing{};
            std::int64_t captureTime{};
            auto budgetMs = 50;
            if (message == timedFrameMessageId) {
                timing = read_timed_frame_header(payload.data());
                const auto& metrics = timing.measurements;
                if (!metrics[capturedCount] || !timing.valid())
                    throw std::runtime_error("게임 프레임 시각이 올바르지 않습니다.");
                captureTime = timing.capture_time();
                budgetMs = env->CallIntMethod(activity, bufferSetting);
                checked(env);
                image = image.subspan(sizeof(timing));
                if (diagnostic) __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "frame,%u,%u,%u,%u,%u,%u,%lld,%lld,%lld,%zu",
                    metrics[capturedCount], metrics[skippedCount], metrics[captureElapsedUs], metrics[encodeUs],
                    metrics[queueUs], metrics[previousSendUs],
                    static_cast<long long>(timing.sendStartUs), static_cast<long long>(times.header),
                    static_cast<long long>(times.complete), image.size());
            }
            if (video) ++frameNumber;
            if (video && loggedKeyframes < 4) {
                for (auto pos = start_code(image, 0); pos < image.size();) {
                    const auto nal = pos + (image[pos + 2] == 1 ? 3 : 4);
                    if (nal >= image.size()) break;
                    const auto kind = image[nal] & 31;
                    if (kind == 5) {
                        ++loggedKeyframes;
                        __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "H.264 keyframe %u: %zu bytes",
                                            frameNumber, image.size());
                    }
                    if (kind >= 1 && kind <= 5) break;
                    pos = start_code(image, nal + 1);
                }
            }
            const auto count = video ? decoder.submit(image, timing.measurements[capturedCount], captureTime,
                                                       std::clamp(budgetMs, 0, 100)) : decoder.poll();
            if (!rendered && count) {
                env->CallVoidMethod(activity, first);
                checked(env);
                const auto kbps = highGameRate ? 250ull * ratePreset :
                    (1000ull * ratePreset * width * height) / (3840ull * 2160ull);
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "H.264 first frame %ux%u, %llu kbps",
                                    width, height, kbps);
            }
            if (const auto before = rendered; (rendered += count) / 120 != before / 120)
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Presented frames: %u", rendered);
        }
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Session ended: %s", error.what());
        return env->NewStringUTF(error.what());
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_runController(
        JNIEnv* env, jobject activity, jobject transport, jstring hostKey) {
    try {
        Link link(env, transport);
        authenticate(link, pinned_key(env, hostKey), controlProtocol, noVideo);
        std::vector<Byte> payload;
        if (receive(link, payload, true) != ready)
            throw std::runtime_error("PC 리모컨을 시작할 수 없습니다.");
        link.stream_started();
        const auto opened = env->GetMethodID(env->GetObjectClass(activity), "controllerOpened", "(Lcom/fw3/transfer/viewer/Transport;)V");
        checked(env);
        env->CallVoidMethod(activity, opened, transport);
        checked(env);
        for (;;) {
            if (receive(link, payload, true) != keepAlive)
                throw std::runtime_error("올바르지 않은 PC 리모컨 응답입니다.");
        }
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return env->NewStringUTF(error.what());
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_makeInputPacket(
        JNIEnv* env, jclass, jint action, jint x, jint y, jint videoWidth, jint videoHeight, jint targetWidth,
        jint targetHeight, jint wheelDelta) {
    std::vector<Byte> packet;
    const auto input = static_cast<InputAction>(action);
    if ((input == InputAction::down || input == InputAction::move || input == InputAction::up ||
         input == InputAction::tap || input == InputAction::rightTap || input == InputAction::wheel) &&
        videoWidth > 0 && videoHeight > 0) {
        const bool widthLimited = targetWidth * videoHeight <= targetHeight * videoWidth;
        const auto width = widthLimited ? targetWidth : targetHeight * videoWidth / videoHeight;
        const auto height = widthLimited ? targetWidth * videoHeight / videoWidth : targetHeight;
        const auto scale = [](int axis, int source, int target) {
            return (target - source) / 2 +
                (std::clamp(axis, 0, 65535) * (source - 1) + 32767) / 65535;
        };
        x = scale(x, width, targetWidth);
        y = scale(y, height, targetHeight);
        const std::array position{static_cast<Byte>(x), static_cast<Byte>(x >> 8),
                                  static_cast<Byte>(y), static_cast<Byte>(y >> 8)};
        append(packet, pointer, position);
        const auto click = [&](Byte which, bool pressed) {
            const std::array<Byte, 2> value{which, static_cast<Byte>(pressed)};
            append(packet, button, value);
        };
        if (input == InputAction::down || input == InputAction::up) click(0, input == InputAction::down);
        else if (input == InputAction::tap || input == InputAction::rightTap) {
            const Byte which = input == InputAction::rightTap ? 1 : 0;
            click(which, true);
            click(which, false);
        } else if (input == InputAction::wheel) {
            const auto delta = static_cast<std::uint16_t>(wheelDelta);
            const std::array scroll{static_cast<Byte>(delta), static_cast<Byte>(delta >> 8), Byte{0}};
            append(packet, wheel, scroll);
        }
    }
    if (input == InputAction::release) append(packet, release);
    if (input == InputAction::keepAlive) append(packet, keepAlive);
    auto result = env->NewByteArray(static_cast<jsize>(packet.size()));
    if (result) env->SetByteArrayRegion(result, 0, static_cast<jsize>(packet.size()),
                                       reinterpret_cast<const jbyte*>(packet.data()));
    return result;
}

extern "C" JNIEXPORT jlong JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_createTouchInput(
        JNIEnv*, jclass) {
    return reinterpret_cast<jlong>(new TouchInput);
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_destroyTouchInput(
        JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<TouchInput*>(handle);
}

extern "C" JNIEXPORT jlong JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_updateTouchInput(
        JNIEnv*, jclass, jlong handle, jint action, jint fingers, jfloat x, jfloat y, jfloat secondX, jfloat secondY,
        jint width, jint height, jfloat slop, jboolean mouse, jlong time) {
    return reinterpret_cast<TouchInput*>(handle)->update(static_cast<TouchAction>(action),
        fingers, x, y, secondX, secondY, width, height, slop, mouse, time);
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_centerTouchInput(
        JNIEnv*, jclass, jlong handle) {
    reinterpret_cast<TouchInput*>(handle)->center();
}
