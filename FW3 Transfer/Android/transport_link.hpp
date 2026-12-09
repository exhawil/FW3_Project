#pragma once

#include <jni.h>
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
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

struct LocalArray {
    JNIEnv* env;
    jbyteArray value;
    LocalArray(JNIEnv* env, jbyteArray value) : env(env), value(value) {}
    LocalArray(const LocalArray&) = delete;
    LocalArray& operator=(const LocalArray&) = delete;
    LocalArray(LocalArray&& other) noexcept : env(other.env), value(std::exchange(other.value, nullptr)) {}
    ~LocalArray() { if (value) env->DeleteLocalRef(value); }
};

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
        : env_(env), socket_(socket), type_(env->GetObjectClass(socket)),
          read_(method("read", "([BII)I")), write_(method("write", "([BI)V")) {}
    ~Link() {
        if (buffer_) env_->DeleteLocalRef(buffer_);
        env_->DeleteLocalRef(type_);
    }
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    std::vector<Byte> value(const char* name, const char* signature) {
        return unwrap(static_cast<jbyteArray>(env_->CallObjectMethod(socket_, method(name, signature))));
    }
    std::vector<Byte> random() {
        return unwrap(static_cast<jbyteArray>(env_->CallStaticObjectMethod(type_, static_method("nonce", "()[B"))));
    }
    std::vector<Byte> hash(Bytes input) {
        const auto data = array(env_, input);
        return unwrap(static_cast<jbyteArray>(
            env_->CallStaticObjectMethod(type_, static_method("hash", "([B)[B"), data.value)));
    }
    std::vector<Byte> sign(Bytes transcript) {
        const auto data = array(env_, transcript);
        return unwrap(static_cast<jbyteArray>(env_->CallObjectMethod(socket_, method("sign", "([B)[B"), data.value)));
    }
    bool verify(Bytes key, Bytes transcript, Bytes proof) {
        const auto k = array(env_, key), t = array(env_, transcript), p = array(env_, proof);
        const bool valid = env_->CallStaticBooleanMethod(type_, static_method("verify", "([B[B[B)Z"),
                                                         k.value, t.value, p.value);
        checked(env_);
        return valid;
    }
    void send(Bytes value) {
        constexpr std::size_t reusableWriteLimit = 128 * 1024;
        if (value.size() > reusableWriteLimit) {
            const auto data = array(env_, value);
            write_array(data.value, static_cast<jint>(value.size()));
            return;
        }
        const auto size = static_cast<jsize>(value.size());
        const auto data = buffer(std::max<jsize>(size, 1));
        if (size) {
            env_->SetByteArrayRegion(data, 0, size, reinterpret_cast<const jbyte*>(value.data()));
            checked(env_);
        }
        write_array(data, size);
    }
    void read(std::span<Byte> output) {
        if (output.empty()) return;
        if (output.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max()))
            throw std::length_error("Java 수신 버퍼 크기 한도를 초과했습니다.");
        const auto size = static_cast<jsize>(output.size());
        const auto data = buffer(size);
        for (jint used = 0; used < size;) {
            const auto count = env_->CallIntMethod(socket_, read_, data, used, size - used);
            if (env_->ExceptionCheck()) throw IoFailure("연결 또는 인증 작업에 실패했습니다.");
            if (count <= 0) throw IoFailure("PC가 연결을 닫았습니다.");
            if (count > size - used) throw IoFailure("Java에서 올바르지 않은 수신 크기를 반환했습니다.");
            used += count;
        }
        env_->GetByteArrayRegion(data, 0, size, reinterpret_cast<jbyte*>(output.data()));
        checked(env_);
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
        env_->CallVoidMethod(socket_, method("fileTimeout", "(I)V"), static_cast<jint>(ms));
        if (env_->ExceptionCheck()) throw IoFailure("전송 응답 대기 시간을 설정할 수 없습니다.");
    }
    void finish_file_write() {
        env_->CallVoidMethod(socket_, method("finishFileWrite", "()V"));
        if (env_->ExceptionCheck()) throw IoFailure("전송 연결의 쓰기를 닫을 수 없습니다.");
    }
    void clear_io_exception() { if (env_->ExceptionCheck()) env_->ExceptionClear(); }

private:
    jbyteArray buffer(jsize size) {
        if (size <= capacity_) return buffer_;
        const auto capacity = std::max(size, capacity_ <= std::numeric_limits<jsize>::max() / 2 ? capacity_ * 2 : size);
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
        const auto result = env_->GetMethodID(type_, name, signature);
        checked(env_);
        return result;
    }
    jmethodID static_method(const char* name, const char* signature) {
        const auto result = env_->GetStaticMethodID(type_, name, signature);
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
    jclass type_;
    jmethodID read_, write_;
    jbyteArray buffer_{};
    jint capacity_{};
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
