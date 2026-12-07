#include <android/log.h>
#include <android/native_window_jni.h>
#include "transport_link.hpp"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace fw3::android;
using Clock = std::chrono::steady_clock;
constexpr std::string_view protocol = "FW3 Remote T";
constexpr std::string_view mobileProtocol = "FW3 Remote h";
constexpr std::string_view controlProtocol = "FW3 Remote Y";
constexpr std::array<Byte, 4> requested{0x80, 0x07, 0x38, 0x04};
constexpr std::array<Byte, 4> noVideo{};
constexpr Byte ready = 1, denied = 2, frame = 3, pointer = 4, button = 5,
               release = 8, keepAlive = 9, status = 10, videoRate = 16;
constexpr int requestedWidth = 1920, requestedHeight = 1080;
constexpr std::size_t maxFrame = 8 * 1024 * 1024;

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

std::uint32_t number(Bytes value) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < value.size(); ++i) result |= static_cast<std::uint32_t>(value[i]) << (i * 8);
    return result;
}

Byte receive(Link& link, std::vector<Byte>& payload, bool control = false) {
    std::array<Byte, 5> header{};
    link.read(header);
    const auto length = number(Bytes(header).subspan(1));
    if (control && ((header.front() != ready && header.front() != denied && header.front() != keepAlive &&
                     header.front() != status) || (header.front() != status && length)))
        throw std::runtime_error("올바르지 않은 PC 리모컨 응답입니다.");
    std::size_t limit{};
    switch (header.front()) {
    case ready: limit = control ? 0 : 6; break;
    case frame: limit = maxFrame; break;
    case status: limit = 1024; break;
    case 12: case 15: case videoRate: limit = 1; break; // Cursor, audio state, bitrate.
    case denied: case keepAlive: break;
    default: throw std::runtime_error("지원하지 않는 영상 메시지를 받았습니다.");
    }
    if (length > limit) throw std::runtime_error("영상 메시지 길이가 올바르지 않습니다.");
    payload.resize(length);
    link.read(payload);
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
    Decoder(ANativeWindow* window, unsigned width, unsigned height) : window_(window), width_(width), height_(height) {}
    ~Decoder() {
        if (codec_) { if (started_) AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); }
    }
    unsigned submit(Bytes unit) {
        if (!started_ && !start(unit)) return 0;
        unsigned rendered = drain(0);
        ssize_t index = -1;
        for (int attempt = 0; attempt < 12 && index < 0; ++attempt) {
            index = AMediaCodec_dequeueInputBuffer(codec_, 5000);
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) rendered += drain(0);
            else if (index < 0) fail();
        }
        if (index < 0) fail();
        std::size_t capacity{};
        auto* input = AMediaCodec_getInputBuffer(codec_, static_cast<std::size_t>(index), &capacity);
        if (!input || unit.empty() || unit.size() > capacity) fail();
        std::memcpy(input, unit.data(), unit.size());
        const auto at = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - clock_).count();
        if (AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(index), 0, unit.size(), at, 0) != AMEDIA_OK)
            fail();
        rendered += drain(shown_ ? 2000 : 30000);
        shown_ = shown_ || rendered != 0;
        return rendered;
    }

    unsigned poll() {
        if (!started_) return 0;
        const auto rendered = drain(0);
        shown_ = shown_ || rendered != 0;
        return rendered;
    }

private:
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
        return true;
    }
    unsigned drain(std::int64_t wait) {
        unsigned rendered = 0;
        for (;;) {
            AMediaCodecBufferInfo info{};
            const auto index = AMediaCodec_dequeueOutputBuffer(codec_, &info, wait);
            wait = 0;
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return rendered;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED || index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                continue;
            if (index < 0 || AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(index), true) != AMEDIA_OK)
                fail();
            ++rendered;
        }
    }
    ANativeWindow* window_;
    unsigned width_, height_;
    AMediaCodec* codec_{};
    bool started_{};
    bool shown_{};
    Clock::time_point clock_{Clock::now()};
};

void append(std::vector<Byte>& packet, Byte type, Bytes payload = {}) {
    packet.insert(packet.end(), {type, static_cast<Byte>(payload.size()), 0, 0, 0});
    packet.insert(packet.end(), payload.begin(), payload.end());
}

std::string pinned_key(JNIEnv* env, jstring hostKey) {
    const char* chars = env->GetStringUTFChars(hostKey, nullptr);
    checked(env);
    const std::string key(chars);
    env->ReleaseStringUTFChars(hostKey, chars);
    return key;
}

} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_runViewer(
        JNIEnv* env, jobject activity, jobject transport, jobject surface, jstring hostKey, jint ratePreset,
        jint outputWidth, jint outputHeight, jint displayScale, jboolean singleDisplay) {
    try {
        Link link(env, transport);
        const bool mobile = displayScale != 0;
        const auto scale = static_cast<unsigned>(displayScale) | (singleDisplay ? 0x8000u : 0u);
        const std::array<Byte, 6> mobileRequest{static_cast<Byte>(outputWidth), static_cast<Byte>(outputWidth >> 8),
            static_cast<Byte>(outputHeight), static_cast<Byte>(outputHeight >> 8), static_cast<Byte>(scale),
            static_cast<Byte>(scale >> 8)};
        authenticate(link, pinned_key(env, hostKey), mobile ? mobileProtocol : protocol,
                     mobile ? Bytes(mobileRequest) : Bytes(requested));
        std::vector<Byte> payload;
        if (receive(link, payload) != ready || payload.size() != (mobile ? 6u : 4u))
            throw std::runtime_error("PC의 원격 화면을 시작할 수 없습니다.");
        const auto width = number(Bytes(payload).first(2)), height = number(Bytes(payload).subspan(2, 2));
        const auto appliedScale = mobile ? number(Bytes(payload).last(2)) : 0u;
        if (width < 320 || height < 200 || width % 2 || height % 2 ||
            (mobile ? width != static_cast<unsigned>(outputWidth) || height != static_cast<unsigned>(outputHeight) ||
                      appliedScale < 100 || appliedScale > 300 || appliedScale % 25
                    : width > requestedWidth || height > requestedHeight))
            throw std::runtime_error("PC에서 잘못된 영상 크기를 보냈습니다.");
        std::vector<Byte> rate;
        constexpr std::array presets{32, 48, 64, 72, 80};
        if (std::ranges::find(presets, ratePreset) == presets.end())
            throw std::runtime_error("지원하지 않는 영상 비트레이트입니다.");
        const std::array<Byte, 1> limit{static_cast<Byte>(ratePreset)};
        append(rate, videoRate, limit);
        link.send(rate);
        if (receive(link, payload) != videoRate || !std::ranges::equal(payload, limit))
            throw std::runtime_error("PC에 영상 비트레이트를 적용하지 못했습니다.");
        link.stream_started();
        std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
            ANativeWindow_fromSurface(env, surface), ANativeWindow_release);
        if (!window) throw std::runtime_error("폰 화면을 열 수 없습니다.");
        const auto type = env->GetObjectClass(activity);
        const auto opened = env->GetMethodID(type, "streamOpened", "(III)V");
        const auto first = env->GetMethodID(type, "firstFrame", "()V");
        checked(env);
        env->CallVoidMethod(activity, opened, static_cast<jint>(width), static_cast<jint>(height),
                            static_cast<jint>(appliedScale));
        checked(env);
        Decoder decoder(window.get(), width, height);
        unsigned rendered = 0;
        unsigned frameNumber = 0, loggedKeyframes = 0;
        for (;;) {
            const auto message = receive(link, payload);
            if (message != frame && message != keepAlive) continue;
            if (message == frame) ++frameNumber;
            if (message == frame && loggedKeyframes < 4) {
                const Bytes image(payload);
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
            const auto count = message == frame ? decoder.submit(payload) : decoder.poll();
            if (!rendered && count) {
                env->CallVoidMethod(activity, first);
                checked(env);
                const auto kbps = (1000ull * ratePreset * width * height) / (3840ull * 2160ull);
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
        JNIEnv* env, jclass, jint action, jint x, jint y, jint videoWidth, jint videoHeight, jint targetWidth, jint targetHeight) {
    std::vector<Byte> packet;
    if (action >= 0 && action <= 2 && videoWidth > 0 && videoHeight > 0) {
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
        if (action == 0 || action == 2) {
            const std::array<Byte, 2> click{0, static_cast<Byte>(action == 0)};
            append(packet, button, click);
        }
    }
    if (action == 4) append(packet, release);
    if (action == 5) append(packet, keepAlive);
    auto result = env->NewByteArray(static_cast<jsize>(packet.size()));
    if (result) env->SetByteArrayRegion(result, 0, static_cast<jsize>(packet.size()),
                                       reinterpret_cast<const jbyte*>(packet.data()));
    return result;
}
