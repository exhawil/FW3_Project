#include "transport_link.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using namespace fw3::android;
constexpr std::string_view plan = "FW3PLAN1", file = "FW3FILE3", tree = "FW3TREE3", control = "FW3CTRL1";
constexpr size_t maxManifest = 64 * 1024 * 1024;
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
    std::vector<Byte> client, host, clientNonce, hostNonce, binding;

    std::vector<Byte> transcript(std::string_view role, Bytes payload = {}) const {
        return join({bytes(role), client, host, clientNonce, hostNonce, payload, binding});
    }
};

Authentication request(Link& link, std::string_view pin, Bytes payload) {
    Authentication auth;
    auth.binding = link.value("binding", "()[B");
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
    auth.binding = link.value("binding", "()[B");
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
        void show_path() {
            job_.env_->CallVoidMethod(job_.job_, job_.method("activeTransport", "(Lcom/fw3/transfer/viewer/Transport;)V"),
                socket_);
            checked(job_.env_);
        }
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
        if (env_->ExceptionCheck()) throw IoFailure("전송 연결을 열 수 없습니다.");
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
    int download(Bytes name, Bytes id) {
        const auto data = array(env_, name);
        const auto key = array(env_, id);
        const auto fd = env_->CallIntMethod(job_, method("createDownload", "([B[B)I"), data.value, key.value);
        checked(env_);
        return fd;
    }
    std::vector<Byte> prefix_hash(int fd, uint64_t size) {
        const LocalArray data{env_, static_cast<jbyteArray>(
            env_->CallObjectMethod(job_, method("prefixHash", "(IJ)[B"), fd, static_cast<jlong>(size)))};
        checked(env_);
        if (!data.value || env_->GetArrayLength(data.value) != 32) invalid();
        std::vector<Byte> digest(32);
        env_->GetByteArrayRegion(data.value, 0, 32, reinterpret_cast<jbyte*>(digest.data()));
        checked(env_);
        return digest;
    }
    bool can_receive_folder() {
        const auto result = env_->CallBooleanMethod(job_, method("canReceiveFolder", "()Z"));
        checked(env_);
        return result;
    }
    void receive_folder(Bytes name, Bytes id, Bytes manifest, uint64_t size, std::string_view peer) {
        const auto label = array(env_, name), digest = array(env_, id), listing = array(env_, manifest);
        const auto sender = env_->NewStringUTF(std::string(peer).c_str());
        checked(env_);
        env_->CallVoidMethod(job_, method("prepareFolder", "([B[B[BJLjava/lang/String;)V"),
            label.value, digest.value, listing.value, static_cast<jlong>(size), sender);
        env_->DeleteLocalRef(sender);
        checked(env_);
    }
    int folder_count() {
        const auto count = env_->CallIntMethod(job_, method("folderCount", "()I"));
        checked(env_);
        return count;
    }
    uint64_t folder_size(int index) {
        const auto size = env_->CallLongMethod(job_, method("folderSize", "(I)J"), static_cast<jint>(index));
        checked(env_);
        if (size < 0) invalid();
        return static_cast<uint64_t>(size);
    }
    int open_folder_file(int index) {
        const auto fd = env_->CallIntMethod(job_, method("openFolderFile", "(I)I"), static_cast<jint>(index));
        checked(env_);
        if (fd < 0) invalid();
        return fd;
    }
    void close_folder_file() { call("closeFolderFile"); }
    void publish_folder() { call("publishFolder"); }
    void publish() { call("publishDownload"); }
    void checkpoint() { call("checkpoint"); }
    bool retry(unsigned attempt) {
        const auto previous = env_->ExceptionOccurred();
        if (previous) env_->ExceptionClear();
        const bool retrying = env_->CallBooleanMethod(job_, method("waitForFileRetry", "(ILjava/lang/Throwable;)Z"),
            static_cast<jint>(attempt), previous);
        if (previous) {
            if (!retrying && !env_->ExceptionCheck()) env_->Throw(previous);
            env_->DeleteLocalRef(previous);
        }
        return retrying && !env_->ExceptionCheck();
    }
    void begin_item(Bytes name, uint64_t size) {
        const auto label = array(env_, name);
        env_->CallVoidMethod(job_, method("beginProgress", "([BJ)V"), label.value, static_cast<jlong>(size));
        checked(env_);
    }
    void progress(uint64_t resumed, uint64_t transferred) {
        env_->CallVoidMethod(job_, method("updateProgress", "(JJ)V"), static_cast<jlong>(resumed),
            static_cast<jlong>(transferred));
        checked(env_);
    }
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

void copy_payload(Transfer& job, Link& link, int fd, uint64_t size, uint64_t offset, bool incoming) {
    std::vector<Byte> buffer(128 * 1024);
    job.progress(offset, 0);
    uint64_t pending = 0;
    auto last = std::chrono::steady_clock::now();
    for (uint64_t remaining = size - offset; remaining;) {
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
        pending += chunk.size();
        const auto now = std::chrono::steady_clock::now();
        if (remaining == 0 || now - last >= std::chrono::milliseconds(250)) {
            job.progress(0, pending);
            pending = 0;
            last = now;
        }
    }
}

void send_payload(Transfer& job, Link& link, int fd, uint64_t size, bool resumable) {
    const auto offset = integer(link);
    if (offset > size) invalid();
    bool matched = false;
    if (offset) {
        link.file_timeout(120000);
        const auto prefix = read(link, 32);
        if (resumable && ::lseek(fd, 0, SEEK_SET) == 0) {
            matched = job.prefix_hash(fd, offset) == prefix;
            if (::lseek(fd, matched ? static_cast<off_t>(offset) : 0, SEEK_SET) < 0) invalid();
        }
        send(link, matched ? 'C' : 'R');
    }
    link.file_timeout(20000);
    copy_payload(job, link, fd, size, matched ? offset : 0, false);
}

void send_approved(Transfer& job, std::string_view pin, Bytes token, Bytes id, Bytes name, int fd, uint64_t size,
                   Bytes manifest, bool retrying) {
    const bool folder = !manifest.empty();
    if (retrying && !folder && ::lseek(fd, 0, SEEK_SET) < 0)
        throw std::runtime_error("원본 파일을 처음부터 다시 읽을 수 없습니다.");
    auto socket = job.socket(false);
    auto& link = socket.link();
    link.send(bytes(folder ? tree : file));
    const auto auth = request(link, pin, join({token, number(0)}));
    const auto decision = response(link, auth);
    if (decision != 'Y') {
        send(link, 'A');
        link.finish_file_write();
        if (decision == 'D') return;
        invalid();
    }
    const auto key = link.random();
    link.send(key);
    if (get(link) != 'T') invalid();
    auto commands = job.socket(false);
    if (!commands.link().value("binding", "()[B").empty()) {
        const auto controlAuth = request(commands.link(), pin, {});
        if (response(commands.link(), controlAuth) != 'Y') invalid();
    }
    commands.link().send(join({bytes(control), key}));
    if (get(commands.link()) != 'C') invalid();
    commands.attach_control(false);
    link.send(join({id, number(size), number(name.size()), name}));
    if (get(link) != 'Y') throw std::runtime_error("상대 기기에서 항목을 저장할 수 없습니다.");
    socket.show_path();
    job.begin_item(name, size);
    if (folder) {
        link.send(number(manifest.size()));
        link.send(manifest);
        link.file_timeout(120000);
        if (get(link) != 'M') invalid();
        for (int index = 0, count = job.folder_count(); index < count; ++index) {
            send_payload(job, link, job.open_folder_file(index), job.folder_size(index), true);
            job.close_folder_file();
        }
    } else {
        send_payload(job, link, fd, size, !auth.binding.empty());
    }
    if (folder) {
        const auto commitTime = 600000 + (size / (4 * 1024 * 1024)) * 1000;
        link.file_timeout(static_cast<int>(std::min<uint64_t>(commitTime, std::numeric_limits<int>::max())));
    }
    if (get(link) != 'D') invalid();
    send(link, 'A');
    link.finish_file_write();
}

void send_item(Transfer& job, std::string_view pin, Bytes name, int fd, uint64_t size, Bytes manifest = {}) {
    if (name.empty() || name.size() > maxName || manifest.size() > maxManifest) invalid();
    const bool folder = !manifest.empty();
    std::vector<Byte> token, id;
    struct stat source{};
    bool regular = false;
    {
        auto socket = job.socket(false);
        auto& link = socket.link();
        token = link.random();
        if (folder) {
            id = link.hash(join({number(name.size()), name, manifest}));
        } else if (!link.value("binding", "()[B").empty() && ::fstat(fd, &source) == 0 && S_ISREG(source.st_mode)) {
            regular = true;
            id = link.hash(join({bytes("FW3 Android file"), number(source.st_dev), number(source.st_ino),
                number(size), number(source.st_mtim.tv_sec), number(source.st_mtim.tv_nsec), name}));
        } else {
            const auto nonce = link.random();
            id = link.hash(join({token, nonce, name}));
        }
        const auto sender = job.sender_name();
        const auto payload = join({token, number(sender.size()), sender, number(1), id, bytes(folder ? "T" : "F"),
                                   number(size), number(name.size()), name});
        link.send(bytes(plan));
        const auto auth = request(link, pin, payload);
        const auto decision = response(link, auth);
        send(link, 'A');
        link.finish_file_write();
        if (decision != 'Y') throw std::runtime_error("상대 기기에서 전송 요청을 승인하지 않았습니다.");
    }
    for (unsigned attempt = 0; ; ++attempt) {
        if (attempt && regular) {
            struct stat current{};
            if (::fstat(fd, &current) != 0 || current.st_size != source.st_size ||
                current.st_mtim.tv_sec != source.st_mtim.tv_sec || current.st_mtim.tv_nsec != source.st_mtim.tv_nsec)
                throw std::runtime_error("전송 중 원본 파일이 변경되었습니다.");
        }
        try {
            send_approved(job, pin, token, id, name, fd, size, manifest, attempt != 0);
            return;
        } catch (const IoFailure&) {
            if (!job.retry(attempt)) throw;
        }
    }
}

void receive_payload(Transfer& job, Link& link, int fd, uint64_t size, bool resumable) {
    uint64_t offset = 0;
    if (resumable) {
        struct stat output{};
        if (::fstat(fd, &output) != 0 || output.st_size < 0) invalid();
        offset = static_cast<uint64_t>(output.st_size);
        if (offset > size) {
            if (::ftruncate(fd, 0) != 0) invalid();
            offset = 0;
        }
    }
    link.send(number(offset));
    if (offset) {
        link.file_timeout(120000);
        if (::lseek(fd, 0, SEEK_SET) != 0) invalid();
        link.send(job.prefix_hash(fd, offset));
        const auto decision = get(link);
        if (decision == 'R') {
            if (::ftruncate(fd, 0) != 0) invalid();
            offset = 0;
        } else if (decision != 'C') invalid();
        if (::lseek(fd, static_cast<off_t>(offset), SEEK_SET) < 0) invalid();
    }
    link.file_timeout(20000);
    copy_payload(job, link, fd, size, offset, true);
    if (::fsync(fd) < 0) throw std::runtime_error("받은 파일을 저장하지 못했습니다.");
}

struct IncomingFile {
    std::vector<Byte> id, name;
    uint64_t size{};
    size_t index{};
    bool folder{};
};

void receive_item(Transfer& job, std::string_view pin, Bytes token, const std::vector<IncomingFile>& files,
                  size_t& next) {
    auto socket = job.socket(true);
    auto& link = socket.link();
    static_assert(tree.size() == file.size());
    const auto type = read(link, file.size());
    const bool folder = std::ranges::equal(type, bytes(tree));
    if (!folder && !std::ranges::equal(type, bytes(file))) invalid();
    const auto [auth, payload] = accept_request(link, pin, 24);
    const Bytes selection(payload);
    if (selection.size() != 24) invalid();
    const auto index = integer(selection.last(8));
    const auto item = std::ranges::find(files, index, &IncomingFile::index);
    const auto position = static_cast<size_t>(item - files.begin());
    if (item == files.end() || position > next || item->folder != folder ||
        !std::ranges::equal(selection.first(16), token)) {
        respond(link, auth, bytes("N"), true);
        invalid();
    }
    if (position < next) {
        // The sender may have lost the final reply after the item was published.
        respond(link, auth, bytes("D"), true);
        return;
    }
    respond(link, auth, bytes("Y"), false);
    const auto& id = item->id;
    const auto& name = item->name;
    const auto size = item->size;
    const auto key = read(link, 16);
    send(link, 'T');
    auto commands = job.socket(true);
    if (!commands.link().value("binding", "()[B").empty()) {
        const auto controlAuth = accept_request(commands.link(), pin, 0).first;
        respond(commands.link(), controlAuth, bytes("Y"), false);
    }
    header(commands.link(), control);
    if (read(commands.link(), 16) != key) invalid();
    send(commands.link(), 'C');
    commands.attach_control(true);
    if (read(link, 32) != id || integer(link) != size || integer(link) != name.size() ||
        read(link, name.size()) != name) invalid();
    socket.show_path();
    job.begin_item(name, size);
    if (folder) {
        send(link, 'Y');
        const auto length = integer(link);
        if (length < 32 || length > maxManifest) invalid();
        const auto manifest = read(link, static_cast<size_t>(length));
        job.receive_folder(name, id, manifest, size, pin);
        send(link, 'M');
        for (int entry = 0, count = job.folder_count(); entry < count; ++entry) {
            receive_payload(job, link, job.open_folder_file(entry), job.folder_size(entry), true);
            job.close_folder_file();
        }
        job.publish_folder();
    } else {
        const int fd = job.download(name, id);
        if (fd < 0) {
            send(link, 'Z');
            link.finish_file_write();
            throw std::runtime_error("다운로드 폴더에 파일을 만들지 못했습니다.");
        }
        send(link, 'Y');
        receive_payload(job, link, fd, size, !auth.binding.empty());
        job.publish();
    }
    ++next;
    send(link, 'D');
    if (get(link) != 'A') invalid();
    link.finish_file_write();
}

void receive_files(Transfer& job, std::string_view expected) {
    std::vector<Byte> token;
    std::vector<IncomingFile> files;
    std::string pin;
    {
        auto socket = job.socket(true);
        auto& link = socket.link();
        header(link, plan);
        const auto [auth, payload] = accept_request(link, expected, 512 * 1024);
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
            if (type != 'F' && type != 'T') invalid();
            if (type == 'T' && !job.can_receive_folder()) continue;
            files.push_back({{digest.begin(), digest.end()}, {name.begin(), name.end()}, size, index, type == 'T'});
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
    if (files.empty()) return;
    size_t next = 0;
    unsigned retries = 0;
    for (;;) {
        try {
            receive_item(job, pin, token, files, next);
            if (next == files.size()) return;
            retries = 0;
        } catch (const IoFailure&) {
            if (!job.retry(retries++)) throw;
        }
    }
}
jstring file_failure(JNIEnv* env, const std::exception& problem) {
    const auto cause = env->ExceptionOccurred();
    if (cause) {
        env->ExceptionClear();
        const auto type = env->GetObjectClass(cause);
        const auto message = type ? env->GetMethodID(type, "getMessage", "()Ljava/lang/String;") : nullptr;
        const auto value = message ? static_cast<jstring>(env->CallObjectMethod(cause, message)) : nullptr;
        if (type) env->DeleteLocalRef(type);
        env->DeleteLocalRef(cause);
        if (!env->ExceptionCheck() && value) return value;
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    return env->NewStringUTF(problem.what());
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
            receive_files(transfer, expected);
        } else {
            std::vector<Byte> name(env->GetArrayLength(filename));
            env->GetByteArrayRegion(filename, 0, static_cast<jsize>(name.size()), reinterpret_cast<jbyte*>(name.data()));
            checked(env);
            send_item(transfer, expected, name, fd, static_cast<uint64_t>(size));
        }
        return nullptr;
    } catch (const std::exception& problem) {
        return file_failure(env, problem);
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_FileTransfer_runFolder(
        JNIEnv* env, jobject job, jstring pin, jbyteArray filename, jbyteArray manifest, jlong size) {
    try {
        const char* value = env->GetStringUTFChars(pin, nullptr);
        checked(env);
        const std::string expected(value);
        env->ReleaseStringUTFChars(pin, value);
        const auto bytes_from = [&](jbyteArray data) {
            std::vector<Byte> result(env->GetArrayLength(data));
            env->GetByteArrayRegion(data, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte*>(result.data()));
            checked(env);
            return result;
        };
        const auto name = bytes_from(filename), listing = bytes_from(manifest);
        Transfer transfer(env, job);
        send_item(transfer, expected, name, -1, static_cast<uint64_t>(size), listing);
        return nullptr;
    } catch (const std::exception& problem) {
        return file_failure(env, problem);
    }
}
