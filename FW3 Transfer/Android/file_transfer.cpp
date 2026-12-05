#include "transport_link.hpp"

#include <array>
#include <cerrno>
#include <limits>
#include <unistd.h>

namespace {
using namespace fw3::android;
constexpr std::string_view plan = "FW3PLAN1", file = "FW3FILE3", control = "FW3CTRL1";
constexpr size_t maxName = 1020;

[[noreturn]] void invalid() { throw std::runtime_error("FW3 파일 전송 응답이 올바르지 않습니다."); }

std::array<Byte, 8> number(uint64_t value) {
    std::array<Byte, 8> out{};
    for (auto& byte : out) {
        byte = static_cast<Byte>(value);
        value >>= 8;
    }
    return out;
}

Bytes take(Bytes& source, size_t count) {
    if (count > source.size()) invalid();
    const auto result = source.first(count);
    source = source.subspan(count);
    return result;
}

uint64_t integer(Bytes source) {
    uint64_t value = 0;
    for (auto it = source.rbegin(); it != source.rend(); ++it) value = (value << 8) | *it;
    return value;
}

std::vector<Byte> read(Link& link, size_t count) {
    std::vector<Byte> result(count);
    link.read(result);
    return result;
}

uint64_t integer(Link& link) { return integer(read(link, 8)); }
Byte get(Link& link) { return read(link, 1).front(); }
void send(Link& link, Byte value) { link.send({&value, 1}); }

struct Authentication {
    std::vector<Byte> client, host, clientNonce, hostNonce;

    std::vector<Byte> transcript(std::string_view role, Bytes payload = {}) const {
        return join({bytes(role), client, host, clientNonce, hostNonce, payload});
    }
};

Authentication request(Link& link, std::string_view pin, Bytes payload) {
    Authentication auth;
    auth.client = link.value("publicKey", "()[B");
    auth.clientNonce = link.random();
    link.send(join({auth.client, auth.clientNonce}));
    auth.host = read(link, 72);
    auth.hostNonce = read(link, 16);
    const auto proof = read(link, 64);
    if (hex(link.hash(auth.host)) != pin || !link.verify(auth.host, auth.transcript("FW3 server"), proof))
        throw std::runtime_error("PC 인증 키가 일치하지 않습니다.");
    link.send(number(payload.size()));
    link.send(payload);
    link.send(link.sign(auth.transcript("FW3 request", payload)));
    return auth;
}

std::pair<Authentication, std::vector<Byte>> accept_request(Link& link, std::string_view pin, size_t limit) {
    Authentication auth;
    auth.client = read(link, 72);
    auth.clientNonce = read(link, 16);
    if (!pin.empty() && hex(link.hash(auth.client)) != pin)
        throw std::runtime_error("PC 인증 키가 일치하지 않습니다.");
    auth.host = link.value("publicKey", "()[B");
    auth.hostNonce = link.random();
    link.send(join({auth.host, auth.hostNonce, link.sign(auth.transcript("FW3 server"))}));
    const auto length = integer(link);
    if (length > limit) invalid();
    auto payload = read(link, static_cast<size_t>(length));
    const auto proof = read(link, 64);
    if (!link.verify(auth.client, auth.transcript("FW3 request", payload), proof)) invalid();
    return {std::move(auth), std::move(payload)};
}

Byte response(Link& link, const Authentication& auth) {
    link.file_timeout(95000);
    const auto decision = read(link, 1);
    const auto proof = read(link, 64);
    if (!link.verify(auth.host, auth.transcript("FW3 response", decision), proof)) invalid();
    link.file_timeout(20000);
    return decision.front();
}

void respond(Link& link, const Authentication& auth, Bytes decision, bool close) {
    link.send(decision);
    link.send(link.sign(auth.transcript("FW3 response", decision)));
    if (close) {
        if (get(link) != 'A') invalid();
        link.finish_file_write();
    }
}

class Transfer {
public:
    Transfer(JNIEnv* env, jobject job) : env_(env), job_(job), type_(env->GetObjectClass(job)) {}
    ~Transfer() { env_->DeleteLocalRef(type_); }

    class Connection {
    public:
        Connection(Transfer& job, jobject socket) : job_(job), socket_(socket), link_(job.env_, socket) {}
        ~Connection() {
            const auto pending = job_.env_->ExceptionOccurred();
            if (pending) job_.env_->ExceptionClear();
            job_.env_->CallVoidMethod(job_.job_, job_.env_->GetMethodID(job_.type_, "closeSocket",
                "(Lcom/fw3/transfer/viewer/Transport;)V"), socket_);
            if (pending) {
                job_.env_->Throw(pending);
                job_.env_->DeleteLocalRef(pending);
            }
            job_.env_->DeleteLocalRef(socket_);
        }
        Link& link() { return link_; }
        void attach_control(bool receiver) {
            job_.env_->CallVoidMethod(job_.job_, job_.method("attachControl", "(Lcom/fw3/transfer/viewer/Transport;Z)V"),
                socket_, static_cast<jboolean>(receiver));
            checked(job_.env_);
        }
    private:
        Transfer& job_;
        jobject socket_;
        Link link_;
    };

    Connection socket(bool accept) {
        const auto socket = env_->CallObjectMethod(job_, method("fileSocket", "(Z)Lcom/fw3/transfer/viewer/Transport;"),
            static_cast<jboolean>(accept));
        checked(env_);
        if (!socket) invalid();
        return Connection(*this, socket);
    }
    bool approve(const std::string& fingerprint, Bytes name, uint64_t length, int count) {
        const auto data = array(env_, name);
        const auto key = env_->NewStringUTF(fingerprint.c_str());
        checked(env_);
        const auto result = env_->CallBooleanMethod(job_, method("approve", "(Ljava/lang/String;[BJI)Z"),
            key, data.value, static_cast<jlong>(length), static_cast<jint>(count));
        env_->DeleteLocalRef(key);
        checked(env_);
        return result;
    }
    int download(Bytes name) {
        const auto data = array(env_, name);
        const auto fd = env_->CallIntMethod(job_, method("createDownload", "([B)I"), data.value);
        checked(env_);
        return fd;
    }
    void publish() { call("publishDownload"); }
    void checkpoint() { call("checkpoint"); }
    std::vector<Byte> sender_name() {
        const LocalArray data{env_, static_cast<jbyteArray>(
            env_->CallObjectMethod(job_, method("senderName", "()[B")))};
        checked(env_);
        if (!data.value) invalid();
        std::vector<Byte> result(env_->GetArrayLength(data.value));
        env_->GetByteArrayRegion(data.value, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte*>(result.data()));
        checked(env_);
        if (result.empty() || result.size() > 192) invalid();
        return result;
    }

private:
    jmethodID method(const char* name, const char* signature) {
        const auto result = env_->GetMethodID(type_, name, signature);
        checked(env_);
        return result;
    }
    void call(const char* name) {
        env_->CallVoidMethod(job_, method(name, "()V"));
        checked(env_);
    }
    JNIEnv* env_;
    jobject job_;
    jclass type_;
};

void header(Link& link, std::string_view magic) {
    if (!std::ranges::equal(read(link, magic.size()), bytes(magic))) invalid();
}

void copy_payload(Transfer& job, Link& link, int fd, uint64_t size, bool incoming) {
    std::vector<Byte> buffer(128 * 1024);
    for (uint64_t remaining = size; remaining;) {
        job.checkpoint();
        const auto chunk = std::span(buffer).first(static_cast<size_t>(std::min<uint64_t>(remaining, buffer.size())));
        if (incoming) link.read(chunk);
        for (size_t used = 0; used < chunk.size();) {
            const auto count = incoming ? ::write(fd, chunk.data() + used, chunk.size() - used)
                                        : ::read(fd, chunk.data() + used, chunk.size() - used);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw std::runtime_error("파일을 읽거나 저장하는 중 문제가 발생했습니다.");
            used += static_cast<size_t>(count);
        }
        if (!incoming) link.send(chunk);
        remaining -= chunk.size();
    }
}

void send_file(Transfer& job, std::string_view pin, Bytes name, int fd, uint64_t size) {
    if (name.empty() || name.size() > maxName) invalid();
    std::vector<Byte> token, id;
    {
        auto socket = job.socket(false);
        auto& link = socket.link();
        token = link.random();
        const auto nonce = link.random();
        id = link.hash(join({token, nonce, name}));
        const auto sender = job.sender_name();
        const auto payload = join({token, number(sender.size()), sender, number(1), id, bytes("F"),
                                   number(size), number(name.size()), name});
        link.send(bytes(plan));
        const auto auth = request(link, pin, payload);
        const auto decision = response(link, auth);
        send(link, 'A');
        link.finish_file_write();
        if (decision != 'Y') throw std::runtime_error("PC에서 파일을 받지 않았습니다.");
    }
    auto socket = job.socket(false);
    auto& link = socket.link();
    link.send(bytes(file));
    const auto auth = request(link, pin, join({token, number(0)}));
    const auto decision = response(link, auth);
    if (decision != 'Y') {
        send(link, 'A');
        link.finish_file_write();
        invalid();
    }
    const auto key = link.random();
    link.send(key);
    if (get(link) != 'T') invalid();
    auto commands = job.socket(false);
    commands.link().send(join({bytes(control), key}));
    if (get(commands.link()) != 'C') invalid();
    commands.attach_control(false);
    link.send(join({id, number(size), number(name.size()), name}));
    if (get(link) != 'Y') throw std::runtime_error("PC에서 파일을 저장할 수 없습니다.");
    if (const auto offset = integer(link); offset != 0) {
        if (offset > size) invalid();
        read(link, 32);
        send(link, 'R');
    }
    copy_payload(job, link, fd, size, false);
    if (get(link) != 'D') invalid();
    send(link, 'A');
    link.finish_file_write();
}

struct IncomingFile {
    std::vector<Byte> id, name;
    uint64_t size{};
    size_t index{};
};

void receive_item(Transfer& job, std::string_view pin, Bytes token, const IncomingFile& item) {
    const auto& [id, name, size, index] = item;
    auto socket = job.socket(true);
    auto& link = socket.link();
    header(link, file);
    const auto [auth, payload] = accept_request(link, pin, 24);
    const bool accepted = payload == join({token, number(index)});
    respond(link, auth, bytes(accepted ? "Y" : "N"), !accepted);
    if (!accepted) invalid();
    const auto key = read(link, 16);
    send(link, 'T');
    auto commands = job.socket(true);
    header(commands.link(), control);
    if (read(commands.link(), 16) != key) invalid();
    send(commands.link(), 'C');
    commands.attach_control(true);
    if (read(link, 32) != id || integer(link) != size || integer(link) != name.size() ||
        read(link, name.size()) != name) invalid();
    int fd = job.download(name);
    if (fd < 0) {
        send(link, 'Z');
        link.finish_file_write();
        throw std::runtime_error("다운로드 폴더에 파일을 만들지 못했습니다.");
    }
    send(link, 'Y');
    link.send(number(0));
    link.file_timeout(20000);
    copy_payload(job, link, fd, size, true);
    if (::fsync(fd) < 0) throw std::runtime_error("다운로드 파일을 저장하지 못했습니다.");
    job.publish();
    send(link, 'D');
    if (get(link) != 'A') invalid();
    link.finish_file_write();
}

void receive_files(Transfer& job) {
    std::vector<Byte> token;
    std::vector<IncomingFile> files;
    std::string pin;
    {
        auto socket = job.socket(true);
        auto& link = socket.link();
        header(link, plan);
        const auto [auth, payload] = accept_request(link, {}, 512 * 1024);
        pin = hex(link.hash(auth.client));
        Bytes fields(payload);
        const auto session = take(fields, 16);
        token.assign(session.begin(), session.end());
        const auto senderLength = integer(take(fields, 8));
        if (!senderLength || senderLength > 1020) invalid();
        take(fields, static_cast<size_t>(senderLength));
        const auto count = integer(take(fields, 8));
        if (!count || count > 256) invalid();
        std::vector<Byte> decision(static_cast<size_t>(count), 'N');
        constexpr uint64_t maximumTotal = std::numeric_limits<int64_t>::max();
        uint64_t total = 0;
        for (size_t index = 0; index < count; ++index) {
            const auto digest = take(fields, 32);
            const auto type = take(fields, 1).front();
            const auto size = integer(take(fields, 8));
            const auto length = integer(take(fields, 8));
            if (!length || length > maxName || size > maximumTotal) invalid();
            const auto name = take(fields, static_cast<size_t>(length));
            if (type != 'F') continue;
            files.push_back({{digest.begin(), digest.end()}, {name.begin(), name.end()}, size, index});
            total += std::min(size, maximumTotal - total);
        }
        if (!fields.empty()) invalid();
        if (!files.empty() && job.approve(pin, files.front().name, total, static_cast<int>(files.size()))) {
            for (const auto& item : files) decision[item.index] = 'Y';
        } else {
            files.clear();
        }
        respond(link, auth, decision, true);
    }
    for (const auto& item : files) receive_item(job, pin, token, item);
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_FileTransfer_runTransfer(
        JNIEnv* env, jobject job, jstring pin, jbyteArray filename, jint fd, jlong size) {
    try {
        const char* value = env->GetStringUTFChars(pin, nullptr);
        checked(env);
        const std::string expected(value);
        env->ReleaseStringUTFChars(pin, value);
        Transfer transfer(env, job);
        if (!filename) {
            receive_files(transfer);
        } else {
            std::vector<Byte> name(env->GetArrayLength(filename));
            env->GetByteArrayRegion(filename, 0, static_cast<jsize>(name.size()), reinterpret_cast<jbyte*>(name.data()));
            checked(env);
            send_file(transfer, expected, name, fd, static_cast<uint64_t>(size));
        }
        return nullptr;
    } catch (const std::exception& problem) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return env->NewStringUTF(problem.what());
    }
}
