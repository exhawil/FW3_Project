#include "transport_link.hpp"
#include "../remote_frame_timing.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace {
using namespace fw3::android;
constexpr std::string_view versions = "12345678ABCDEFGHIJKLMNOPQRSTUVWX";
constexpr unsigned versionSize = 12, firstNative = 16, bitrateVersion = 20;

unsigned decode(Bytes data) {
    unsigned value = 0;
    for (auto it = data.rbegin(); it != data.rend(); ++it) value = (value << 8) | *it;
    return value;
}

void send(Link& link, Byte type, Bytes payload) {
    const auto size = static_cast<unsigned>(payload.size());
    const std::array<Byte, 5> header{type, static_cast<Byte>(size), static_cast<Byte>(size >> 8),
        static_cast<Byte>(size >> 16), static_cast<Byte>(size >> 24)};
    link.send(header);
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
        std::array<Byte, versionSize> version{};
        link.read(version);
        constexpr auto prefix = std::string_view("FW3 Remote ");
        constexpr auto timedVersions = std::string_view("lmno");
        const auto timedIndex = timedVersions.find(static_cast<char>(version.back()));
        const bool timed = timedIndex != timedVersions.npos;
        const auto index = timed ? 40 + timedIndex : versions.find(static_cast<char>(version.back()));
        if (!std::ranges::equal(Bytes(version).first(prefix.size()), bytes(prefix)) ||
            index == versions.npos || index < firstNative)
            throw std::runtime_error("지원하지 않는 원격 접속 버전입니다.");
        std::array<Byte, 72> viewer{};
        std::array<Byte, 16> viewerNonce{};
        std::array<Byte, 4> mode{};
        link.read(viewer);
        link.read(viewerNonce);
        link.read(mode);
        const char* pinned = env->GetStringUTFChars(pin, nullptr);
        checked(env);
        const std::string expected(pinned);
        env->ReleaseStringUTFChars(pin, pinned);
        if (expected != hex(link.hash(viewer)))
            throw std::runtime_error("등록한 PC의 인증 키가 일치하지 않습니다.");
        const auto host = link.value("publicKey", "()[B");
        const auto nonce = link.random();
        const auto binding = link.value("binding", "()[B");
        const auto proof = [&](std::string_view role) {
            return join({version, bytes(role), binding, viewer, host, viewerNonce, nonce, mode});
        };
        link.send(join({host, nonce, link.sign(proof("host"))}));
        std::array<Byte, 64> signature{};
        link.read(signature);
        if (!link.verify(viewer, proof("viewer"), signature))
            throw std::runtime_error("PC의 원격 접속 서명을 확인하지 못했습니다.");
        auto result = env->NewIntArray(5);
        checked(env);
        const std::array<jint, 5> state{static_cast<jint>(decode(Bytes(mode).first(2))),
            static_cast<jint>(decode(Bytes(mode).last(2))), index & 2 ? 1 : 0, index >= bitrateVersion ? 1 : 0, timed};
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

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_RemoteHost_sendTimedFrame(
        JNIEnv* env, jclass, jobject transport, jbyteArray data, jint sequence, jlong timestamp) {
    invoke(env, [&] {
        Link link(env, transport);
        using namespace fw3::transfer::remote;
        const auto length = env->GetArrayLength(data);
        const TimedFrameHeader header{{static_cast<std::uint32_t>(sequence)}, static_cast<std::int64_t>(timestamp)};
        constexpr auto prefix = sizeof(header);
        std::vector<Byte> payload(prefix + length);
        std::memcpy(payload.data(), &header, prefix);
        env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(payload.data() + prefix));
        checked(env);
        send(link, timedFrameMessageId, payload);
    });
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_fw3_transfer_viewer_RemoteHost_receiveMessage(
        JNIEnv* env, jclass, jobject transport) {
    return invoke(env, [&]() -> jbyteArray {
        Link link(env, transport);
        std::array<Byte, 5> header{};
        link.read(header);
        unsigned required{};
        switch (header.front()) {
        case 4: required = 4; break; // pointer
        case 5: required = 2; break; // button
        case 6: case 7: required = 3; break; // wheel, key
        case 8: case 9: break; // release, keep alive
        case 11: case 13: case 16: required = 1; break; // codec, audio, rate
        default: throw std::runtime_error("지원하지 않는 입력 메시지입니다.");
        }
        if (decode(Bytes(header).subspan(1)) != required)
            throw std::runtime_error("입력 메시지 길이가 올바르지 않습니다.");
        std::array<Byte, 5> result{};
        result.front() = header.front();
        link.read(std::span(result).subspan(1, required));
        auto data = array(env, Bytes(result).first(required + 1));
        return static_cast<jbyteArray>(env->NewLocalRef(data.value));
    });
}
