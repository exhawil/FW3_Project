#include "transport_link.hpp"
#include "../folder_offsets.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using namespace fw3::android;
constexpr std::string_view plan = "FW3PLAN2", file = "FW3FILE4", tree = "FW3TREE4", control = "FW3CTRL2";
constexpr size_t maxManifest = 64 * 1024 * 1024;
constexpr size_t maxName = 1020;
constexpr size_t planHeaderSize = 16 + 8 + 8;
constexpr size_t minPlanItem = 32 + 1 + 8 + 8 + 1;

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

uint64_t integer(Link& link) {
    std::array<Byte, 8> data;
    link.read(data);
    return integer(data);
}
Byte get(Link& link) {
    Byte value;
    link.read({&value, 1});
    return value;
}
void send(Link& link, Byte value) { link.send({&value, 1}); }

struct Authentication {
    std::vector<Byte> client, host, clientNonce, hostNonce, binding;

    std::array<Bytes, 7> transcript(std::string_view role, Bytes payload = {}) const {
        return {bytes(role), client, host, clientNonce, hostNonce, payload, binding};
    }
};

Authentication request(Link& link, std::string_view pin, Bytes payload) {
    Authentication auth;
    auth.binding = link.value("binding", "()[B");
    if (auth.binding.size() != 32) invalid();
    auth.client = link.value("publicKey", "()[B");
    auth.clientNonce = link.random();
    link.send(join({auth.client, auth.clientNonce}));
    auth.host = read(link, 72);
    auth.hostNonce = read(link, 16);
    const auto proof = read(link, 64);
    if (hex(link.hash(auth.host)) != pin || !link.verify(auth.host, auth.transcript("FW3 server"), proof))
        throw std::runtime_error("PC 인증 키가 일치하지 않습니다.");
    link.send(number(payload.size()));
    for (auto remaining = payload; !remaining.empty();) {
        const auto block = remaining.first(std::min<size_t>(remaining.size(), 32 * 1024));
        link.send(block);
        remaining = remaining.subspan(block.size());
    }
    link.send(link.sign(auth.transcript("FW3 request", payload)));
    return auth;
}

std::pair<Authentication, std::vector<Byte>> accept_request(Link& link, std::string_view pin, size_t limit) {
    Authentication auth;
    auth.binding = link.value("binding", "()[B");
    if (auth.binding.size() != 32) invalid();
    auth.client = read(link, 72);
    auth.clientNonce = read(link, 16);
    if (!pin.empty() && hex(link.hash(auth.client)) != pin)
        throw std::runtime_error("PC 인증 키가 일치하지 않습니다.");
    auth.host = link.value("publicKey", "()[B");
    auth.hostNonce = link.random();
    link.send(join({auth.host, auth.hostNonce, link.sign(auth.transcript("FW3 server"))}));
    const auto length = integer(link);
    if (length > limit) invalid();
    std::vector<Byte> payload;
    std::array<Byte, 32 * 1024> chunk;
    for (auto remaining = static_cast<size_t>(length); remaining;) {
        const auto block = std::span(chunk).first(std::min(remaining, chunk.size()));
        link.read(block);
        payload.insert(payload.end(), block.begin(), block.end());
        remaining -= block.size();
    }
    const auto proof = read(link, 64);
    if (!link.verify(auth.client, auth.transcript("FW3 request", payload), proof)) invalid();
    return {std::move(auth), std::move(payload)};
}

std::vector<Byte> read_decisions(Link& link, const Authentication& auth, size_t count) {
    link.file_timeout(95000);
    const auto decision = read(link, count);
    const auto proof = read(link, 64);
    if (!link.verify(auth.host, auth.transcript("FW3 response", decision), proof)) invalid();
    link.file_timeout(20000);
    return decision;
}

Byte response(Link& link, const Authentication& auth) { return read_decisions(link, auth, 1).front(); }

void respond(Link& link, const Authentication& auth, Bytes decision, bool close) {
    link.send(decision);
    link.send(link.sign(auth.transcript("FW3 response", decision)));
    if (close) {
        if (get(link) != 'A') invalid();
        link.finish_file_write();
    }
}

void finish_saved_item(Link& link, bool sender) {
    try {
        if (sender) send(link, 'A');
        else {
            link.file_timeout(8000);
            if (get(link) != 'A') return;
        }
        link.finish_file_write();
    } catch (const IoFailure&) {
        link.clear_io_exception();
    }
}

std::vector<Byte> byte_array(JNIEnv* env, jbyteArray data) {
    checked(env);
    if (!data) invalid();
    std::vector<Byte> result(env->GetArrayLength(data));
    if (result.empty()) return result;
    env->GetByteArrayRegion(data, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte*>(result.data()));
    checked(env);
    return result;
}

class Transfer {
public:
    Transfer(JNIEnv* env, jobject job) : env_(env), job_(job), type_{env, env->GetObjectClass(job)},
        checkpoint_(method("checkpoint", "()V")), updateProgress_(method("updateProgress", "(JJ)V")),
        closeSocket_(method("closeSocket", "(Lcom/fw3/transfer/viewer/Transport;)V")) {}

    std::span<Byte> payload_buffer() {
        constexpr size_t capacity = 128 * 1024;
        if (!payloadBuffer_) payloadBuffer_ = std::make_unique_for_overwrite<Byte[]>(capacity);
        return {payloadBuffer_.get(), capacity};
    }

    class Connection {
    public:
        Connection(Transfer& job, jobject socket) try : job_(job), socket_(socket), link_(job.env_, socket) {}
        catch (...) {
            job.close_socket(socket);
            throw;
        }
        ~Connection() { job_.close_socket(socket_); }
        Link& link() { return link_; }
        jobject transport() const { return socket_; }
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

    Connection socket(bool accept, bool allowRouteChange = true) {
        const auto socket = env_->CallObjectMethod(job_, method("fileSocket", "(ZZ)Lcom/fw3/transfer/viewer/Transport;"),
            static_cast<jboolean>(accept), static_cast<jboolean>(allowRouteChange));
        if (env_->ExceptionCheck()) throw IoFailure("전송 연결을 열 수 없습니다.");
        if (!socket) invalid();
        return Connection(*this, socket);
    }
    bool approve(jobject transport, const std::string& fingerprint, Bytes name, uint64_t length, int count) {
        const auto data = array(env_, name);
        const auto key = env_->NewStringUTF(fingerprint.c_str());
        checked(env_);
        const auto result = env_->CallBooleanMethod(job_, method("approve",
            "(Lcom/fw3/transfer/viewer/Transport;Ljava/lang/String;[BJI)Z"),
            transport, key, data.value, static_cast<jlong>(length), static_cast<jint>(count));
        env_->DeleteLocalRef(key);
        checked(env_);
        return result;
    }
    bool received_commit(std::string_view peer, Bytes token, uint64_t index, bool folder, bool remember) {
        const auto wireToken = array(env_, token);
        const auto key = env_->NewStringUTF(std::string(peer).c_str());
        checked(env_);
        const auto lookup = method("receivedCommit", "(Ljava/lang/String;[BJZZ)Z");
        const auto result = env_->CallBooleanMethod(job_, lookup, key, wireToken.value, static_cast<jlong>(index),
            static_cast<jboolean>(folder), static_cast<jboolean>(remember));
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
    std::array<Byte, 32> prefix_hash(int fd, uint64_t size) {
        const LocalArray data{env_, static_cast<jbyteArray>(
            env_->CallObjectMethod(job_, method("prefixHash", "(IJ)[B"), fd, static_cast<jlong>(size)))};
        checked(env_);
        if (!data.value || env_->GetArrayLength(data.value) != 32) invalid();
        std::array<Byte, 32> digest;
        env_->GetByteArrayRegion(data.value, 0, 32, reinterpret_cast<jbyte*>(digest.data()));
        checked(env_);
        return digest;
    }
    bool can_receive_folder() {
        const auto result = env_->CallBooleanMethod(job_, method("canReceiveFolder", "()Z"));
        checked(env_);
        return result;
    }
    std::vector<Byte> receive_folder(Bytes name, Bytes id, Bytes manifest, uint64_t size, std::string_view peer) {
        const auto label = array(env_, name), digest = array(env_, id);
        // The Java callback parses the listing synchronously and only keeps decoded entries.
        const LocalReference listing{env_, env_->NewDirectByteBuffer(const_cast<Byte*>(manifest.data()), manifest.size())};
        checked(env_);
        const LocalReference sender{env_, env_->NewStringUTF(std::string(peer).c_str())};
        checked(env_);
        const LocalArray parts{env_, static_cast<jbyteArray>(env_->CallObjectMethod(job_,
            method("prepareFolder", "([B[BLjava/nio/ByteBuffer;JLjava/lang/String;)[B"),
            label.value, digest.value, listing.value, static_cast<jlong>(size), sender.value))};
        return byte_array(env_, parts.value);
    }
    int folder_count() {
        if (!openFolder_) {
            openFolder_ = method("openFolderFile", "(I)I");
            sizeFolder_ = method("folderSize", "(I)J");
            closeFolder_ = method("closeFolderFile", "()V");
        }
        const auto count = env_->CallIntMethod(job_, method("folderCount", "()I"));
        checked(env_);
        return count;
    }
    uint64_t folder_size(int index) {
        const auto size = env_->CallLongMethod(job_, sizeFolder_, static_cast<jint>(index));
        checked(env_);
        if (size < 0) invalid();
        return static_cast<uint64_t>(size);
    }
    int open_folder_file(int index) {
        const auto fd = env_->CallIntMethod(job_, openFolder_, static_cast<jint>(index));
        checked(env_);
        if (fd < 0) invalid();
        return fd;
    }
    void verify_folder_file(int index) {
        if (!verifyFolder_) verifyFolder_ = method("verifyFolderFile", "(I)V");
        env_->CallVoidMethod(job_, verifyFolder_, static_cast<jint>(index));
        checked(env_);
    }
    void close_folder_file() {
        env_->CallVoidMethod(job_, closeFolder_);
        checked(env_);
    }
    void publish_folder() { call("publishFolder"); }
    void publish(uint64_t size) {
        env_->CallVoidMethod(job_, method("publishDownload", "(J)V"), static_cast<jlong>(size));
        checked(env_);
    }
    void checkpoint() {
        env_->CallVoidMethod(job_, checkpoint_);
        checked(env_);
    }
    void clear_io_exception() { if (env_->ExceptionCheck()) env_->ExceptionClear(); }
    std::vector<Byte> prepare_send_source(int index) {
        const LocalArray label{env_, static_cast<jbyteArray>(env_->CallObjectMethod(job_,
            method("prepareSendSource", "(I)[B"), static_cast<jint>(index)))};
        return byte_array(env_, label.value);
    }
    int send_descriptor() {
        const auto fd = env_->CallIntMethod(job_, method("sendDescriptor", "()I"));
        checked(env_);
        return fd;
    }
    uint64_t send_length() {
        const auto size = env_->CallLongMethod(job_, method("sendLength", "()J"));
        checked(env_);
        if (size < 0) invalid();
        return static_cast<uint64_t>(size);
    }
    int open_send_source(int index) {
        const auto fd = env_->CallIntMethod(job_, method("openSendSource", "(I)I"), static_cast<jint>(index));
        checked(env_);
        if (fd < 0) invalid();
        return fd;
    }
    void close_send_source() { call("closeSendSource"); }
    void sent_source(int index) {
        env_->CallVoidMethod(job_, method("sentSource", "(I)V"), static_cast<jint>(index));
        checked(env_);
    }
    void discard_rejected_sources(Bytes decisions) {
        const auto data = array(env_, decisions);
        env_->CallVoidMethod(job_, method("discardRejectedSources", "([B)V"), data.value);
        checked(env_);
    }
    void waiting_for_approval() { call("waitingForApproval"); }
    bool retry(unsigned attempt, bool awaitingCompletion = false) {
        const auto previous = env_->ExceptionOccurred();
        if (previous) env_->ExceptionClear();
        const bool retrying = env_->CallBooleanMethod(job_, method("waitForFileRetry", "(ILjava/lang/Throwable;Z)Z"),
            static_cast<jint>(attempt), previous, static_cast<jboolean>(awaitingCompletion));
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
        env_->CallVoidMethod(job_, updateProgress_, static_cast<jlong>(resumed),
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
    void close_socket(jobject socket) noexcept {
        const LocalReference owned{env_, socket};
        const LocalReference pending{env_, env_->ExceptionOccurred()};
        if (pending.value) env_->ExceptionClear();
        env_->CallVoidMethod(job_, closeSocket_, owned.value);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (pending.value) env_->Throw(pending.value);
    }

    jmethodID method(const char* name, const char* signature) {
        checked(env_);
        const auto result = env_->GetMethodID(type_.value, name, signature);
        checked(env_);
        return result;
    }
    void call(const char* name) {
        env_->CallVoidMethod(job_, method(name, "()V"));
        checked(env_);
    }
    JNIEnv* env_;
    jobject job_;
    LocalReference<jclass> type_;
    const jmethodID checkpoint_, updateProgress_, closeSocket_;
    jmethodID openFolder_{}, sizeFolder_{}, closeFolder_{}, verifyFolder_{};
    std::unique_ptr<Byte[]> payloadBuffer_;
};

void header(Link& link, std::string_view magic) {
    if (!std::ranges::equal(read(link, magic.size()), bytes(magic))) invalid();
}

struct SourceCheck {
    const struct stat* identity{};
    int folderIndex{-1};

    void verify(Transfer& job, int fd) const {
        if (folderIndex >= 0) return job.verify_folder_file(folderIndex);
        if (!identity) return;
        struct stat current{};
        if (::fstat(fd, &current) != 0 || current.st_dev != identity->st_dev ||
            current.st_ino != identity->st_ino || current.st_size != identity->st_size ||
            current.st_mtim.tv_sec != identity->st_mtim.tv_sec || current.st_mtim.tv_nsec != identity->st_mtim.tv_nsec ||
            current.st_ctim.tv_sec != identity->st_ctim.tv_sec || current.st_ctim.tv_nsec != identity->st_ctim.tv_nsec)
            throw std::runtime_error("승인 요청 후 원본 파일이 변경되었습니다.");
    }
};

void copy_payload(Transfer& job, Link& link, int fd, uint64_t size, uint64_t offset, const SourceCheck* source) {
    const bool incoming = !source;
    job.progress(offset, 0);
    if (size == offset) return;
    const auto buffer = job.payload_buffer();
    uint64_t pending = 0;
    auto last = std::chrono::steady_clock::now();
    for (uint64_t remaining = size - offset; remaining;) {
        job.checkpoint();
        auto chunk = buffer.first(static_cast<size_t>(std::min<uint64_t>(remaining, buffer.size())));
        std::exception_ptr interrupted;
        if (incoming) {
            size_t received = 0;
            try {
                link.read(chunk, &received);
            } catch (const IoFailure&) {
                interrupted = std::current_exception();
                chunk = chunk.first(received);
            }
        }
        for (size_t used = 0; used < chunk.size();) {
            const auto count = incoming ? ::write(fd, chunk.data() + used, chunk.size() - used)
                                        : ::read(fd, chunk.data() + used, chunk.size() - used);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) {
                if (interrupted) link.clear_io_exception();
                throw std::runtime_error("파일을 읽거나 저장하는 중 문제가 발생했습니다.");
            }
            used += static_cast<size_t>(count);
        }
        if (interrupted) std::rethrow_exception(interrupted);
        if (source) {
            // The receiver may publish immediately on the last byte.
            if (remaining == chunk.size()) source->verify(job, fd);
            link.send(chunk);
        }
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

void send_payload(Transfer& job, Link& link, int fd, uint64_t size, SourceCheck source) {
    const auto offset = integer(link);
    if (offset > size) invalid();
    bool matched = false;
    if (offset) {
        link.file_timeout(120000);
        // The receiver has already sent the offset and is hashing its copy.
        // Hash locally in parallel. Always consume the peer digest, including
        // for a non-seekable source which must restart from the beginning.
        const bool seekable = ::lseek(fd, 0, SEEK_SET) == 0;
        std::array<Byte, 32> local{}, remote{};
        if (seekable) local = job.prefix_hash(fd, offset);
        link.read(remote);
        matched = seekable && local == remote;
        if (seekable && ::lseek(fd, matched ? static_cast<off_t>(offset) : 0, SEEK_SET) < 0) invalid();
        if (matched && offset == size) source.verify(job, fd);
        send(link, matched ? 'C' : 'R');
    }
    link.file_timeout(20000);
    copy_payload(job, link, fd, size, matched ? offset : 0, &source);
}

struct SendItem {
    std::vector<Byte> name;
    uint64_t size{};
    Bytes manifest{};
    std::optional<struct stat> identity{};
    std::vector<Byte> id{};
};

struct BatchSockets {
    std::unique_ptr<Transfer::Connection> data, control;
    void reset() { control.reset(); data.reset(); }
};

void send_approved(Transfer& job, std::string_view pin, Bytes token, const SendItem& item, size_t index,
                   bool& awaitingCompletion, BatchSockets& batch, bool more) {
    const auto& [name, size, manifest, identity, id] = item;
    const bool folder = !manifest.empty();
    const bool continuing = bool(batch.data);
    if (!continuing) batch.data.reset(new Transfer::Connection(job.socket(false)));
    auto& socket = *batch.data;
    auto& link = socket.link();
    if (continuing) {
        link.file_timeout(20000);
        link.send(number(index));
    } else {
        link.send(bytes(folder ? tree : file));
        const auto auth = request(link, pin, join({token, number(index)}));
        const auto decision = response(link, auth);
        if (decision == 'D') {
            finish_saved_item(link, true);
            batch.reset();
            return;
        }
        if (decision != 'Y') {
            send(link, 'A');
            link.finish_file_write();
            invalid();
        }
    }
    awaitingCompletion = false;
    const int fd = folder ? -1 : job.open_send_source(static_cast<int>(index));
    const SourceCheck source{identity ? &*identity : nullptr};
    if (!folder) {
        if (job.send_length() != size) throw std::runtime_error("승인 요청 후 원본 파일이 변경되었습니다.");
        source.verify(job, fd);
    }
    if (!continuing) {
        const auto key = link.random();
        link.send(key);
        if (get(link) != 'T') invalid();
        batch.control.reset(new Transfer::Connection(job.socket(false, false)));
        auto& commands = *batch.control;
        commands.link().send(bytes(control));
        const auto controlAuth = request(commands.link(), pin, key);
        if (response(commands.link(), controlAuth) != 'Y') invalid();
        commands.attach_control(false);
    }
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
            send_payload(job, link, job.open_folder_file(index), job.folder_size(index), {nullptr, index});
            job.close_folder_file();
        }
    } else {
        send_payload(job, link, fd, size, source);
    }
    awaitingCompletion = true;
    if (folder) {
        const auto commitTime = 600000 + (size / (4 * 1024 * 1024)) * 1000;
        link.file_timeout(static_cast<int>(std::min<uint64_t>(commitTime, std::numeric_limits<int>::max())));
    }
    if (get(link) != 'D') invalid();
    if (more) {
        try { send(link, 'N'); }
        catch (const IoFailure&) { link.clear_io_exception(); batch.reset(); }
    } else finish_saved_item(link, true);
}

void send_batch(Transfer& job, std::string_view pin, Bytes sender, std::span<SendItem> items, size_t payloadSize) {
    if (items.empty()) invalid();
    std::vector<Byte> token, decisions;
    {
        job.waiting_for_approval();
        auto socket = job.socket(false);
        auto& link = socket.link();
        token = link.random();
        auto payload = join({token, number(sender.size()), sender, number(items.size())});
        payload.reserve(payloadSize);
        for (size_t index = 0; index < items.size(); ++index) {
            job.checkpoint();
            auto& [name, size, manifest, identity, id] = items[index];
            const bool folder = !manifest.empty();
            if (name.empty() || name.size() > maxName || manifest.size() > maxManifest ||
                minPlanItem - 1 + name.size() > maxManifest - payload.size()) invalid();
            if (folder) {
                const auto nameLength = number(name.size());
                const std::array<Bytes, 3> fields{nameLength, name, manifest};
                id = link.hash(fields);
            } else if (identity) {
                const auto& source = *identity;
                id = link.hash(join({bytes("FW3 Android file"), number(source.st_dev), number(source.st_ino),
                    number(size), number(source.st_mtim.tv_sec), number(source.st_mtim.tv_nsec), name}));
            } else {
                id = link.hash(join({token, number(index), name}));
            }
            payload.insert(payload.end(), id.begin(), id.end());
            payload.push_back(folder ? 'T' : 'F');
            const auto length = number(size), nameLength = number(name.size());
            payload.insert(payload.end(), length.begin(), length.end());
            payload.insert(payload.end(), nameLength.begin(), nameLength.end());
            payload.insert(payload.end(), name.begin(), name.end());
        }
        link.send(bytes(plan));
        const auto auth = request(link, pin, payload);
        decisions = read_decisions(link, auth, items.size());
        send(link, 'A');
        link.finish_file_write();
    }
    if (std::ranges::find(decisions, 'Z') != decisions.end())
        throw std::runtime_error("상대 기기의 저장 공간이 부족합니다.");
    if (!std::ranges::all_of(decisions, [](Byte value) { return value == 'Y' || value == 'N'; })) invalid();
    if (std::ranges::find(decisions, 'Y') == decisions.end())
        throw std::runtime_error("상대 기기에서 전송 요청을 승인하지 않았습니다.");
    if (std::ranges::find(decisions, 'N') != decisions.end()) job.discard_rejected_sources(decisions);
    BatchSockets batch;
    auto remaining = std::ranges::count(decisions, 'Y');
    for (size_t index = 0; index < items.size(); ++index) {
        if (decisions[index] != 'Y') continue;
        bool awaitingCompletion = false;
        for (unsigned attempt = 0; ; ++attempt) {
            try {
                send_approved(job, pin, token, items[index], index, awaitingCompletion, batch, remaining > 1);
                --remaining;
                break;
            } catch (const IoFailure&) {
                batch.reset();
                if (!job.retry(attempt, awaitingCompletion)) throw;
            }
        }
        if (items[index].manifest.empty()) job.sent_source(static_cast<int>(index));
    }
}

void send_files(Transfer& job, std::string_view pin, int count) {
    if (count <= 0 || static_cast<size_t>(count) > maxManifest / minPlanItem) invalid();
    std::vector<SendItem> items;
    const auto sender = job.sender_name();
    size_t payloadSize = planHeaderSize + sender.size();
    for (int index = 0; index < count; ++index) {
        auto name = job.prepare_send_source(index);
        if (name.empty() || name.size() > maxName || minPlanItem - 1 + name.size() > maxManifest - payloadSize)
            invalid();
        payloadSize += minPlanItem - 1 + name.size();
        SendItem item{std::move(name), job.send_length()};
        struct stat info{};
        if (::fstat(job.send_descriptor(), &info) == 0 && S_ISREG(info.st_mode)) item.identity = info;
        job.close_send_source();
        items.push_back(std::move(item));
    }
    send_batch(job, pin, sender, items, payloadSize);
}

// Java BitSet.toByteArray stores entry zero in the low bit and omits
// trailing zeros. Only missing runs can share a zero-offset window.
template<class Receive>
void receive_folder_files(Link& link, Bytes parts, int count, Receive receive) {
    if (count < 0) invalid();
    using Offsets = fw3::transfer::FolderOffsets<Byte>;
    const auto missing = [&](int first) {
        int end = first;
        while (end < count) {
            if (static_cast<size_t>(end / 8) >= parts.size()) return Offsets(count - first);
            if (parts[end / 8] & (1u << (end % 8))) break;
            ++end;
        }
        return Offsets(end - first);
    };
    auto offsets = missing(0);
    link.send(offsets.initial());
    for (int entry = 0; entry < count; ++entry) {
        const bool announced = offsets.announced();
        receive(entry, announced);
        if (announced) {
            if (const auto refill = offsets.advance(); !refill.empty()) link.send(refill);
        } else if (entry + 1 < count) {
            offsets = missing(entry + 1);
            if (offsets.announced()) link.send(offsets.initial().subspan(1));
        }
    }
}

void receive_payload(Transfer& job, Link& link, int fd, uint64_t size, bool offsetSent = false) {
    uint64_t offset = 0;
    {
        struct stat output{};
        if (::fstat(fd, &output) != 0 || output.st_size < 0) invalid();
        offset = static_cast<uint64_t>(output.st_size);
        if (offsetSent && offset) invalid();
        if (offset > size) {
            if (::ftruncate(fd, 0) != 0) invalid();
            offset = 0;
        }
    }
    if (!offsetSent) link.send(number(offset));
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
    copy_payload(job, link, fd, size, offset, nullptr);
    if (::fsync(fd) < 0) throw std::runtime_error("받은 파일을 저장하지 못했습니다.");
}

struct IncomingFile {
    Bytes id, name;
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
    const auto item = std::ranges::lower_bound(files, index, {}, &IncomingFile::index);
    const auto position = static_cast<size_t>(item - files.begin());
    if (item == files.end() || item->index != index || position > next || item->folder != folder ||
        !std::ranges::equal(selection.first(16), token)) {
        respond(link, auth, bytes("N"), true);
        invalid();
    }
    if (position < next) {
        // The sender may have lost the final reply after the item was published.
        respond(link, auth, bytes("D"), false);
        finish_saved_item(link, false);
        return;
    }
    respond(link, auth, bytes("Y"), false);
    const auto key = read(link, 16);
    send(link, 'T');
    auto commands = job.socket(true);
    header(commands.link(), control);
    const auto [controlAuth, session] = accept_request(commands.link(), pin, key.size());
    if (session != key) invalid();
    respond(commands.link(), controlAuth, bytes("Y"), false);
    commands.attach_control(true);
    for (;;) {
        const auto& current = files[next];
        const auto& id = current.id;
        const auto& name = current.name;
        const auto size = current.size;
        if (!std::ranges::equal(read(link, 32), id) || integer(link) != size || integer(link) != name.size() ||
            !std::ranges::equal(read(link, name.size()), name)) invalid();
        socket.show_path();
        job.begin_item(name, size);
        if (current.folder) {
            send(link, 'Y');
            const auto length = integer(link);
            if (length < 32 || length > maxManifest) invalid();
            const auto parts = job.receive_folder(name, id, read(link, static_cast<size_t>(length)), size, pin);
            receive_folder_files(link, parts, job.folder_count(), [&](int entry, bool announced) {
                receive_payload(job, link, job.open_folder_file(entry), job.folder_size(entry), announced);
                job.close_folder_file();
            });
            job.publish_folder();
        } else {
            const int fd = job.download(name, id);
            if (fd < 0) {
                send(link, 'Z');
                link.finish_file_write();
                throw std::runtime_error("다운로드 폴더에 파일을 만들지 못했습니다.");
            }
            send(link, 'Y');
            receive_payload(job, link, fd, size);
            job.publish(size);
        }
        ++next;
        job.received_commit(pin, token, current.index, current.folder, true);
        send(link, 'D');
        link.file_timeout(8000);
        const auto receipt = get(link);
        if (receipt == 'A') {
            link.finish_file_write();
            return;
        }
        if (receipt != 'N' || next == files.size()) invalid();
        link.file_timeout(120000);
        if (integer(link) != files[next].index) invalid();
        link.file_timeout(20000);
    }
}

void receive_files(Transfer& job, std::string_view expected) {
    std::vector<Byte> token;
    std::vector<Byte> planPayload;
    std::vector<IncomingFile> files;
    std::string pin;
    {
        auto socket = job.socket(true);
        auto& link = socket.link();
        static_assert(plan.size() == tree.size() && tree.size() == file.size());
        const auto requestType = read(link, plan.size());
        if (!std::ranges::equal(requestType, bytes(plan))) {
            const bool folder = std::ranges::equal(requestType, bytes(tree));
            if (!folder && !std::ranges::equal(requestType, bytes(file))) invalid();
            const auto [auth, payload] = accept_request(link, expected, 24);
            if (payload.size() != 24) invalid();
            const auto peer = hex(link.hash(auth.client));
            const Bytes selection(payload);
            const bool saved = job.received_commit(peer, selection.first(16), integer(selection.last(8)), folder, false);
            respond(link, auth, bytes(saved ? "D" : "N"), !saved);
            if (saved) finish_saved_item(link, false);
            return;
        }
        auto [auth, payload] = accept_request(link, expected, maxManifest);
        planPayload = std::move(payload);
        pin = hex(link.hash(auth.client));
        Bytes fields(planPayload);
        const auto session = take(fields, 16);
        token.assign(session.begin(), session.end());
        const auto senderLength = integer(take(fields, 8));
        if (!senderLength || senderLength > 1020) invalid();
        take(fields, static_cast<size_t>(senderLength));
        const auto count = integer(take(fields, 8));
        if (!count || count > fields.size() / minPlanItem) invalid();
        std::vector<Byte> decision(static_cast<size_t>(count), 'N');
        constexpr uint64_t maximumTotal = std::numeric_limits<int64_t>::max();
        uint64_t total = 0;
        const bool receiveFolders = job.can_receive_folder();
        for (size_t index = 0; index < count; ++index) {
            const auto digest = take(fields, 32);
            const auto type = take(fields, 1).front();
            const auto size = integer(take(fields, 8));
            const auto length = integer(take(fields, 8));
            if (!length || length > maxName || size > maximumTotal) invalid();
            const auto name = take(fields, static_cast<size_t>(length));
            if (type != 'F' && type != 'T') invalid();
            if (type == 'T' && !receiveFolders) continue;
            files.push_back({digest, name, size, index, type == 'T'});
            total += std::min(size, maximumTotal - total);
        }
        if (!fields.empty()) invalid();
        if (!files.empty() && job.approve(socket.transport(), pin, files.front().name, total, static_cast<int>(files.size()))) {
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
        const auto before = next;
        try {
            receive_item(job, pin, token, files, next);
            if (next == files.size()) return;
            retries = 0;
        } catch (const IoFailure&) {
            if (next == files.size()) {
                job.clear_io_exception();
                return;
            }
            // A single socket can publish several items before it breaks.
            if (next != before) retries = 0;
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

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_FileTransfer_runReceive(
        JNIEnv* env, jobject job, jstring pin) {
    try {
        const auto expected = utf_string(env, pin);
        Transfer transfer(env, job);
        receive_files(transfer, expected);
        return nullptr;
    } catch (const std::exception& problem) {
        return file_failure(env, problem);
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_FileTransfer_runFiles(
        JNIEnv* env, jobject job, jstring pin, jint count) {
    try {
        const auto expected = utf_string(env, pin);
        Transfer transfer(env, job);
        send_files(transfer, expected, count);
        return nullptr;
    } catch (const std::exception& problem) {
        return file_failure(env, problem);
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_FileTransfer_runFolder(
        JNIEnv* env, jobject job, jstring pin, jbyteArray filename, jobject manifest, jlong size) {
    try {
        const auto expected = utf_string(env, pin);
        if (!manifest || size < 0) invalid();
        // The Java encoder supplies an exactly sized buffer and keeps it alive throughout this call.
        const auto length = env->GetDirectBufferCapacity(manifest);
        const auto data = static_cast<const Byte*>(env->GetDirectBufferAddress(manifest));
        checked(env);
        if (!data || length < 32 || length > static_cast<jlong>(maxManifest)) invalid();
        const Bytes listing{data, static_cast<size_t>(length)};
        Transfer transfer(env, job);
        SendItem item{byte_array(env, filename), static_cast<uint64_t>(size), listing};
        const auto sender = transfer.sender_name();
        send_batch(transfer, expected, sender, {&item, 1}, planHeaderSize + sender.size() + minPlanItem - 1 + item.name.size());
        return nullptr;
    } catch (const std::exception& problem) {
        return file_failure(env, problem);
    }
}
