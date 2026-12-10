#include "transport_link.hpp"
#include "../remote_frame_timing.hpp"
#include "../remote_screen_protocol.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace {
using namespace fw3::android;
using namespace fw3::transfer::remote;
constexpr std::size_t messageHeaderSize = 5;
constexpr auto timedFramePrefix = messageHeaderSize + sizeof(fw3::transfer::remote::TimedFrameHeader);
constexpr jsize maximumVideoFrame = 8 * 1024 * 1024;

unsigned decode(Bytes data) {
    unsigned value = 0;
    for (auto it = data.rbegin(); it != data.rend(); ++it) value = (value << 8) | *it;
    return value;
}

std::array<Byte, messageHeaderSize> message_header(Byte type, unsigned size) {
    return {type, static_cast<Byte>(size), static_cast<Byte>(size >> 8),
        static_cast<Byte>(size >> 16), static_cast<Byte>(size >> 24)};
}

void send(Link& link, Byte type, Bytes payload) {
    link.send(message_header(type, static_cast<unsigned>(payload.size())));
    if (!payload.empty()) link.send(payload);
}

template <typename Work>
auto invoke(JNIEnv* env, Work work) -> decltype(work()) {
    try { return work(); }
    catch (const std::exception& error) {
        if (!env->ExceptionCheck()) {
            const auto type = env->FindClass("java/io/IOException");
            if (type) env->ThrowNew(type, error.what());
        }
        if constexpr (!std::is_void_v<decltype(work())>) return {};
    }
}
}

extern "C" JNIEXPORT jintArray JNICALL Java_com_fw3_transfer_viewer_RemoteHost_authenticate(
        JNIEnv* env, jclass, jobject transport, jstring pin) {
    return invoke(env, [&]() -> jintArray {
        Link link(env, transport);
        std::array<Byte, screenProtocols.front().size()> version{};
        link.read(version);
        const std::string_view protocol(reinterpret_cast<const char*>(version.data()), version.size());
        const auto selected = std::ranges::find(screenProtocols, protocol);
        if (selected == screenProtocols.end())
            throw std::runtime_error("지원하지 않는 원격 접속 버전입니다.");
        if (!((selected - screenProtocols.begin()) & 2))
            throw std::runtime_error("이 안드로이드 기기는 H.264 화면 전송을 지원합니다.");
        std::array<Byte, 72> viewer{};
        std::array<Byte, 16> viewerNonce{};
        std::array<Byte, 4> mode{};
        std::array<Byte, 1> offered{};
        const std::array<Byte, 1> accepted{};
        link.read(viewer);
        link.read(viewerNonce);
        link.read(mode);
        link.read(offered);
        if (offered[0] & ~screenCapabilities)
            throw std::runtime_error("지원하지 않는 원격 화면 기능을 요청했습니다.");
        const auto expected = utf_string(env, pin);
        if (expected != hex(link.hash(viewer)))
            throw std::runtime_error("등록한 PC의 인증 키가 일치하지 않습니다.");
        const auto host = link.value("publicKey", "()[B");
        const auto nonce = link.random();
        const auto binding = link.value("binding", "()[B");
        const auto proof = [&](std::string_view role) {
            return join({version, bytes(role), binding, viewer, host, viewerNonce, nonce, mode, offered, accepted});
        };
        link.send(join({host, nonce, accepted, link.sign(proof("host"))}));
        std::array<Byte, 64> signature{};
        link.read(signature);
        if (!link.verify(viewer, proof("viewer"), signature))
            throw std::runtime_error("PC의 원격 접속 서명을 확인하지 못했습니다.");
        const auto width = decode(Bytes(mode).first(2));
        const std::array<jint, 3> state{static_cast<jint>(width & ~halfRateWidthFlag),
            static_cast<jint>(decode(Bytes(mode).last(2))), width & halfRateWidthFlag ? 30 : 60};
        auto result = env->NewIntArray(static_cast<jsize>(state.size()));
        checked(env);
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(state.size()), state.data());
        checked(env);
        return result;
    });
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_RemoteHost_sendMessage(
        JNIEnv* env, jclass, jobject transport, jint type, jbyteArray data) {
    invoke(env, [&] {
        Link link(env, transport);
        std::vector<Byte> payload(env->GetArrayLength(data));
        env->GetByteArrayRegion(data, 0, static_cast<jsize>(payload.size()), reinterpret_cast<jbyte*>(payload.data()));
        checked(env);
        send(link, static_cast<Byte>(type), payload);
    });
}

extern "C" JNIEXPORT jint JNICALL Java_com_fw3_transfer_viewer_RemoteHost_timedFramePrefixSize(JNIEnv*, jclass) {
    return static_cast<jint>(timedFramePrefix);
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_RemoteHost_prepareTimedFrame(
        JNIEnv* env, jclass, jbyteArray packet, jsize size, jint sequence, jlong captureElapsed,
        jlong queueMicros, jlong previousSendMicros) {
    invoke(env, [&] {
        using namespace fw3::transfer::remote;
        constexpr auto prefix = static_cast<jsize>(timedFramePrefix);
        if (!packet || size <= prefix || size > prefix + maximumVideoFrame || size > env->GetArrayLength(packet))
            throw std::runtime_error("잘못된 원격 영상 프레임 크기입니다.");
        FrameMeasurements measurements{};
        measurements[capturedCount] = static_cast<std::uint32_t>(sequence);
        measurements[captureElapsedUs] = static_cast<std::uint32_t>(captureElapsed);
        const auto duration = [](jlong micros) {
            return static_cast<std::uint32_t>(std::clamp<jlong>(micros, 0, std::numeric_limits<std::uint32_t>::max()));
        };
        measurements[queueUs] = duration(queueMicros);
        measurements[previousSendUs] = duration(previousSendMicros);
        const auto timestamp = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const TimedFrameHeader timing{measurements, timestamp};
        std::array<Byte, timedFramePrefix> header;
        const auto framing = message_header(timedFrameMessageId, static_cast<unsigned>(size) - messageHeaderSize);
        std::memcpy(header.data(), framing.data(), framing.size());
        std::memcpy(header.data() + framing.size(), &timing, sizeof(timing));
        env->SetByteArrayRegion(packet, 0, prefix, reinterpret_cast<const jbyte*>(header.data()));
        checked(env);
    });
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_RemoteHost_receiveMessage(
        JNIEnv* env, jclass, jobject transport, jbyteArray message) {
    invoke(env, [&] {
        if (!message || env->GetArrayLength(message) != messageHeaderSize)
            throw std::runtime_error("입력 메시지 버퍼 크기가 올바르지 않습니다.");
        Link link(env, transport);
        std::array<Byte, messageHeaderSize> header{};
        link.read_java(message, 0, header.size());
        env->GetByteArrayRegion(message, 0, header.size(), reinterpret_cast<jbyte*>(header.data()));
        checked(env);
        unsigned required{};
        switch (header.front()) {
        case 4: required = 4; break; // pointer
        case 5: required = 2; break; // button
        case 6: case 7: required = 3; break; // wheel, key
        case 8: case 9: break; // release, keep alive
        case 16: required = 1; break; // rate
        default: throw std::runtime_error("지원하지 않는 입력 메시지입니다.");
        }
        if (decode(Bytes(header).subspan(1)) != required)
            throw std::runtime_error("입력 메시지 길이가 올바르지 않습니다.");
        link.read_java(message, 1, static_cast<jint>(required));
    });
}
