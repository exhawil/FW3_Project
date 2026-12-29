#pragma once

#include <jni.h>
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fw3::android {

using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;

inline Bytes bytes(std::string_view value) {
    return {reinterpret_cast<const Byte*>(value.data()), value.size()};
}

inline void checked(JNIEnv* env) {
    if (env->ExceptionCheck()) throw std::runtime_error("연결 또는 인증 작업에 실패했습니다.");
}

struct IoFailure : std::runtime_error { using std::runtime_error::runtime_error; };

template <class T>
struct LocalReference {
    JNIEnv* env;
    T value;
    LocalReference(JNIEnv* env, T value) : env(env), value(value) {}
    LocalReference(const LocalReference&) = delete;
    LocalReference& operator=(const LocalReference&) = delete;
    LocalReference(LocalReference&& other) noexcept : env(other.env), value(std::exchange(other.value, nullptr)) {}
    ~LocalReference() { if (value) env->DeleteLocalRef(value); }
};
using LocalArray = LocalReference<jbyteArray>;

inline std::string utf_string(JNIEnv* env, jstring value) {
    if (!value) throw std::invalid_argument("문자열을 읽을 수 없습니다.");
    const auto release = [env, value](const char* chars) { env->ReleaseStringUTFChars(value, chars); };
    const std::unique_ptr<const char, decltype(release)> chars(env->GetStringUTFChars(value, nullptr), release);
    checked(env);
    if (!chars) throw std::runtime_error("문자열을 읽을 수 없습니다.");
    return std::string(chars.get());
}

inline LocalArray array(JNIEnv* env, Bytes value) {
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max()))
        throw std::length_error("Java 전송 버퍼 크기 한도를 초과했습니다.");
    LocalArray result{env, env->NewByteArray(static_cast<jsize>(value.size()))};
    checked(env);
    if (!value.empty())
        env->SetByteArrayRegion(result.value, 0, static_cast<jsize>(value.size()),
                                reinterpret_cast<const jbyte*>(value.data()));
    checked(env);
    return result;
}

inline std::string hex(Bytes value) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (const auto byte : value) { result += digits[byte >> 4]; result += digits[byte & 15]; }
    return result;
}

class Link {
public:
    Link(JNIEnv* env, jobject socket)
        : env_(env), socket_(socket), type_{env, env->GetObjectClass(socket)},
          read_(method("read", "([BII)I")), write_(method("write", "([BI)V")) {}
    ~Link() {
        if (buffer_) env_->DeleteLocalRef(buffer_);
    }
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    std::vector<Byte> value(const char* name, const char* signature) {
        return unwrap(static_cast<jbyteArray>(env_->CallObjectMethod(socket_, method(name, signature))));
    }
    std::vector<Byte> random() {
        return unwrap(static_cast<jbyteArray>(env_->CallStaticObjectMethod(type_.value, static_method("nonce", "()[B"))));
    }
    std::vector<Byte> hash(Bytes input) {
        const auto data = array(env_, input);
        return unwrap(static_cast<jbyteArray>(
            env_->CallStaticObjectMethod(type_.value, static_method("hash", "([B)[B"), data.value)));
    }
    std::vector<Byte> hash(std::span<const Bytes> input) {
        const auto data = direct_buffer_fields(input);
        return unwrap(static_cast<jbyteArray>(env_->CallStaticObjectMethod(type_.value,
            static_method("hash", "([Ljava/nio/ByteBuffer;)[B"), data.value)));
    }
    std::vector<Byte> sign(Bytes transcript) {
        const auto data = array(env_, transcript);
        return unwrap(static_cast<jbyteArray>(env_->CallObjectMethod(socket_, method("sign", "([B)[B"), data.value)));
    }
    std::vector<Byte> sign(std::span<const Bytes> transcript) {
        const auto data = direct_buffer_fields(transcript);
        return unwrap(static_cast<jbyteArray>(env_->CallObjectMethod(socket_,
            method("sign", "([Ljava/nio/ByteBuffer;)[B"), data.value)));
    }
    bool verify(Bytes key, Bytes transcript, Bytes proof) {
        const auto k = array(env_, key), t = array(env_, transcript), p = array(env_, proof);
        const bool valid = env_->CallStaticBooleanMethod(type_.value, static_method("verify", "([B[B[B)Z"),
                                                         k.value, t.value, p.value);
        checked(env_);
        return valid;
    }
    bool verify(Bytes key, std::span<const Bytes> transcript, Bytes proof) {
        const auto k = array(env_, key), p = array(env_, proof);
        const auto fields = direct_buffer_fields(transcript);
        const bool valid = env_->CallStaticBooleanMethod(type_.value,
            static_method("verify", "([B[Ljava/nio/ByteBuffer;[B)Z"), k.value, fields.value, p.value);
        checked(env_);
        return valid;
    }
    void send(Bytes value) {
        if (value.empty()) return;
        const auto data = buffer(chunk_size(value.size()));
        while (!value.empty()) {
            const auto size = chunk_size(value.size());
            env_->SetByteArrayRegion(data, 0, size, reinterpret_cast<const jbyte*>(value.data()));
            checked(env_);
            write_array(data, size);
            value = value.subspan(size);
        }
    }
    void read(std::span<Byte> output, std::size_t* partial = nullptr) {
        if (partial) *partial = 0;
        if (output.empty()) return;
        const auto data = buffer(chunk_size(output.size()));
        while (!output.empty()) {
            const auto size = chunk_size(output.size());
            jint received = 0;
            try {
                read_java(data, 0, size, received);
            } catch (const IoFailure&) {
                if (partial && received) {
                    // Copy the last bytes, then restore the Java cause for the retry decision.
                    const LocalReference pending{env_, env_->ExceptionOccurred()};
                    if (pending.value) env_->ExceptionClear();
                    env_->GetByteArrayRegion(data, 0, received, reinterpret_cast<jbyte*>(output.data()));
                    checked(env_);
                    *partial += received;
                    if (pending.value) env_->Throw(pending.value);
                }
                throw;
            }
            env_->GetByteArrayRegion(data, 0, size, reinterpret_cast<jbyte*>(output.data()));
            checked(env_);
            if (partial) *partial += size;
            output = output.subspan(size);
        }
    }
    void read_java(jbyteArray data, jint offset, jint size) {
        jint received = 0;
        read_java(data, offset, size, received);
    }
    void stream_started() {
        env_->CallVoidMethod(socket_, method("sessionStarted", "()V"));
        checked(env_);
    }
    void game_starting() {
        env_->CallVoidMethod(socket_, method("gameStarting", "()V"));
        checked(env_);
    }
    void file_timeout(int ms) {
        if (fileTimeout_ == ms) return;
        env_->CallVoidMethod(socket_, method("fileTimeout", "(I)V"), static_cast<jint>(ms));
        if (env_->ExceptionCheck()) throw IoFailure("전송 응답 대기 시간을 설정할 수 없습니다.");
        fileTimeout_ = ms;
    }
    void finish_file_write() {
        env_->CallVoidMethod(socket_, method("finishFileWrite", "()V"));
        if (env_->ExceptionCheck()) throw IoFailure("전송 연결의 쓰기를 닫을 수 없습니다.");
    }
    void clear_io_exception() { if (env_->ExceptionCheck()) env_->ExceptionClear(); }

private:
    static constexpr jsize bufferLimit = 128 * 1024;

    void read_java(jbyteArray data, jint offset, jint size, jint& received) {
        while (received < size) {
            const auto remaining = size - received;
            const auto count = env_->CallIntMethod(socket_, read_, data, offset + received, remaining);
            if (env_->ExceptionCheck()) throw IoFailure("연결 또는 인증 작업에 실패했습니다.");
            if (count <= 0) throw IoFailure("PC가 연결을 닫았습니다.");
            if (count > remaining) throw IoFailure("Java에서 올바르지 않은 수신 크기를 반환했습니다.");
            received += count;
        }
    }

    static jsize chunk_size(std::size_t size) {
        return static_cast<jsize>(std::min(size, static_cast<std::size_t>(bufferLimit)));
    }

    LocalReference<jobjectArray> direct_buffer_fields(std::span<const Bytes> fields) {
        // Java consumes these views synchronously before the caller releases their backing storage.
        const LocalReference type{env_, env_->FindClass("java/nio/ByteBuffer")};
        checked(env_);
        LocalReference result{env_, env_->NewObjectArray(static_cast<jsize>(fields.size()), type.value, nullptr)};
        checked(env_);
        for (jsize index = 0; index < static_cast<jsize>(fields.size()); ++index) {
            const auto field = fields[index];
            if (field.empty()) continue;
            const LocalReference view{env_, env_->NewDirectByteBuffer(const_cast<Byte*>(field.data()), field.size())};
            checked(env_);
            env_->SetObjectArrayElement(result.value, index, view.value);
            checked(env_);
        }
        return result;
    }

    jbyteArray buffer(jsize size) {
        if (size <= capacity_) return buffer_;
        const auto capacity = std::max(size, std::min(capacity_ * 2, bufferLimit));
        const auto replacement = env_->NewByteArray(capacity);
        checked(env_);
        if (buffer_) env_->DeleteLocalRef(buffer_);
        buffer_ = replacement;
        capacity_ = capacity;
        return buffer_;
    }
    void write_array(jbyteArray data, jint size) {
        env_->CallVoidMethod(socket_, write_, data, size);
        if (env_->ExceptionCheck()) throw IoFailure("연결 또는 인증 작업에 실패했습니다.");
    }
    jmethodID method(const char* name, const char* signature) {
        checked(env_);
        const auto result = env_->GetMethodID(type_.value, name, signature);
        checked(env_);
        return result;
    }
    jmethodID static_method(const char* name, const char* signature) {
        const auto result = env_->GetStaticMethodID(type_.value, name, signature);
        checked(env_);
        return result;
    }
    std::vector<Byte> unwrap(jbyteArray value) {
        LocalArray data{env_, value};
        checked(env_);
        if (!value) throw std::runtime_error("기기 인증 데이터를 읽지 못했습니다.");
        std::vector<Byte> result(env_->GetArrayLength(value));
        env_->GetByteArrayRegion(value, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte*>(result.data()));
        checked(env_);
        return result;
    }

    JNIEnv* env_;
    jobject socket_;
    LocalReference<jclass> type_;
    jmethodID read_, write_;
    jbyteArray buffer_{};
    jint capacity_{};
    int fileTimeout_{-1};
};

inline std::vector<Byte> join(std::initializer_list<Bytes> fields) {
    std::size_t size = 0;
    for (const auto value : fields) size += value.size();
    std::vector<Byte> result;
    result.reserve(size);
    for (const auto value : fields) result.insert(result.end(), value.begin(), value.end());
    return result;
}

} // namespace fw3::android
